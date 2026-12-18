#pragma once
// Exacontrol radio protocol (Saunier Duval / Vaillant, 868 MHz).
//
// Pure C++ (no ESPHome dependency) so it can be unit tested on a PC.
// See docs/protocole.md for the reverse engineering notes.
//
// Radio layer (handled by the CC1101 itself):
//   2-FSK, ~38.4 kBd, deviation ~20 kHz, 4 bytes preamble 0xAA,
//   sync word D391 D391 (30/32), variable length, PN9 whitening, CRC16 (0x8005).
//
// Payload (after the length byte, as delivered by the ESPHome cc1101 component):
//   [0..3] network id (4 bytes, per installation)
//   [4]    source address      (0x30 = thermostat, 0x15 = receiver)
//   [5]    destination address
//   [6]    PB (0xB5, Vaillant specific eBUS command)
//   [7]    SB (0x09 = registers, 0x16 = date/time)
//   [8]    command code
//   [9]    NN, number of data bytes
//   [10..] data (NN bytes)

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace exacontrol_proto {

static const uint8_t PB_VAILLANT = 0xB5;
static const uint8_t SB_REGISTER = 0x09;
static const uint8_t SB_DATETIME = 0x16;

static const uint8_t CMD_WRITE = 0x0E;      // write register (thermostat -> receiver)
static const uint8_t CMD_SYNC_READ = 0x29;  // burst sent by the thermostat after a reboot
static const uint8_t CMD_DATETIME = 0x04;   // date/time request and answer

static const uint16_t REG_OVERRIDE_ACTIVE = 0x0023;  // u8, 1 = temporary override active
static const uint16_t REG_SETPOINT = 0x0024;         // temp, current setpoint (program or override)
static const uint16_t REG_SETPOINT_UNTIL = 0x0025;   // u32, minutes since 2009-01-01 00:00 (local)
static const uint16_t REG_UNKNOWN_38 = 0x0038;       // u8, always 0 so far
static const uint16_t REG_ROOM_TEMP = 0x003A;        // temp + 1 byte (0)
// Read only (B509 29): quality of the radio link between the receiver and the outdoor sensor, as shown by the
// thermostat's installer test (seen 18/12/2026: the thermostat reads it once a second, answer 00 08).
static const uint16_t REG_OUTDOOR_LINK = 0x003E;

static const size_t HEADER_LEN = 10;

struct Frame {
  uint32_t network{0};
  uint8_t src{0};
  uint8_t dst{0};
  uint8_t pb{PB_VAILLANT};
  uint8_t sb{0};
  uint8_t cmd{0};
  std::vector<uint8_t> data;
};

// ---------------------------------------------------------------- framing

inline bool parse_frame(const uint8_t *p, size_t len, Frame &out) {
  if (p == nullptr || len < HEADER_LEN)
    return false;
  const uint8_t nn = p[9];
  if (len != HEADER_LEN + nn)
    return false;
  out.network = (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
  out.src = p[4];
  out.dst = p[5];
  out.pb = p[6];
  out.sb = p[7];
  out.cmd = p[8];
  out.data.assign(p + HEADER_LEN, p + len);
  return true;
}

inline bool parse_frame(const std::vector<uint8_t> &v, Frame &out) { return parse_frame(v.data(), v.size(), out); }

inline std::vector<uint8_t> build_frame(const Frame &f) {
  std::vector<uint8_t> v;
  v.reserve(HEADER_LEN + f.data.size());
  v.push_back(uint8_t(f.network >> 24));
  v.push_back(uint8_t(f.network >> 16));
  v.push_back(uint8_t(f.network >> 8));
  v.push_back(uint8_t(f.network));
  v.push_back(f.src);
  v.push_back(f.dst);
  v.push_back(f.pb);
  v.push_back(f.sb);
  v.push_back(f.cmd);
  v.push_back(uint8_t(f.data.size()));
  v.insert(v.end(), f.data.begin(), f.data.end());
  return v;
}

// ---------------------------------------------------------------- values

// eBUS "D2C": signed 16 bit little endian, 1/16 degree.
inline float decode_temp(uint8_t lo, uint8_t hi) { return float(int16_t(uint16_t(lo) | (uint16_t(hi) << 8))) / 16.0f; }

inline void encode_temp(float t, uint8_t &lo, uint8_t &hi) {
  float scaled = t * 16.0f;
  int32_t v = int32_t(scaled < 0 ? scaled - 0.5f : scaled + 0.5f);
  if (v > 32767)
    v = 32767;
  if (v < -32768)
    v = -32768;
  uint16_t u = uint16_t(int16_t(v));
  lo = uint8_t(u & 0xFF);
  hi = uint8_t(u >> 8);
}

inline uint8_t bcd(uint8_t b) { return uint8_t((b >> 4) * 10 + (b & 0x0F)); }
inline uint8_t to_bcd(uint8_t v) { return uint8_t(((v / 10) << 4) | (v % 10)); }

// Days since 1970-01-01 for a civil date (Howard Hinnant's algorithm).
inline int32_t days_from_civil(int32_t y, uint32_t m, uint32_t d) {
  y -= m <= 2;
  const int32_t era = (y >= 0 ? y : y - 399) / 400;
  const uint32_t yoe = uint32_t(y - era * 400);
  const uint32_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const uint32_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + int32_t(doe) - 719468;
}

inline void civil_from_days(int32_t z, int32_t &y, uint32_t &m, uint32_t &d) {
  z += 719468;
  const int32_t era = (z >= 0 ? z : z - 146096) / 146097;
  const uint32_t doe = uint32_t(z - era * 146097);
  const uint32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  y = int32_t(yoe) + era * 400;
  const uint32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const uint32_t mp = (5 * doy + 2) / 153;
  d = doy - (153 * mp + 2) / 5 + 1;
  m = mp < 10 ? mp + 3 : mp - 9;
  y += (m <= 2);
}

static const int32_t EPOCH_2009_DAYS = 14245;  // days_from_civil(2009, 1, 1)

// Exacontrol time stamps: minutes since 2009-01-01 00:00, local time.
inline uint32_t minutes_since_2009(int32_t y, uint32_t mo, uint32_t d, uint32_t h, uint32_t mi) {
  return uint32_t(days_from_civil(y, mo, d) - EPOCH_2009_DAYS) * 1440u + h * 60u + mi;
}

inline std::string format_minutes_2009(uint32_t minutes) {
  int32_t y;
  uint32_t mo, d;
  civil_from_days(int32_t(minutes / 1440u) + EPOCH_2009_DAYS, y, mo, d);
  const uint32_t rem = minutes % 1440u;
  char buf[48];
  snprintf(buf, sizeof(buf), "%04d-%02u-%02u %02u:%02u", int(y), unsigned(mo), unsigned(d), unsigned(rem / 60),
           unsigned(rem % 60));
  return std::string(buf);
}

inline uint32_t read_u32_le(const uint8_t *p) {
  return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}

// ---------------------------------------------------------------- semantics

static const uint8_t DEFAULT_RECEIVER_ADDR = 0x15;

// Register write (thermostat -> receiver) and its acknowledge (receiver -> thermostat) share
// command 0x0E. Only the direction tells them apart: an ack of register 0x000E also starts
// with 0x0E. Write: data = [CMD_WRITE][reg lo][reg hi][value...]
inline bool is_register_cmd(const Frame &f) {
  return f.pb == PB_VAILLANT && f.sb == SB_REGISTER && f.cmd == CMD_WRITE && f.data.size() >= 3;
}
inline bool is_register_write(const Frame &f, uint8_t receiver = DEFAULT_RECEIVER_ADDR) {
  return is_register_cmd(f) && f.src != receiver && f.data[0] == CMD_WRITE;
}

// Acknowledge sent back by the receiver: data = [reg lo][reg hi][value...][last byte]. The
// last byte is not a status: it is left over from the receiver's previous frame.
inline bool is_register_ack(const Frame &f, uint8_t receiver = DEFAULT_RECEIVER_ADDR) {
  return is_register_cmd(f) && f.src == receiver;
}

inline uint16_t write_register(const Frame &f) { return uint16_t(f.data[1]) | (uint16_t(f.data[2]) << 8); }
inline uint16_t ack_register(const Frame &f) { return uint16_t(f.data[0]) | (uint16_t(f.data[1]) << 8); }

inline bool is_datetime_request(const Frame &f) {
  return f.pb == PB_VAILLANT && f.sb == SB_DATETIME && f.cmd == CMD_DATETIME && f.data.size() == 1;
}

inline bool is_datetime_answer(const Frame &f) {
  return f.pb == PB_VAILLANT && f.sb == SB_DATETIME && f.cmd == CMD_DATETIME && f.data.size() >= 8;
}

struct DateTime {
  uint8_t second, minute, hour, day, month, weekday;
  uint16_t year;
};

// Answer data: [00][ss][mm][hh][DD][MM][WW][YY][8 unknown bytes], BCD.
inline DateTime decode_datetime(const Frame &f) {
  DateTime dt{};
  dt.second = bcd(f.data[1]);
  dt.minute = bcd(f.data[2]);
  dt.hour = bcd(f.data[3]);
  dt.day = bcd(f.data[4]);
  dt.month = bcd(f.data[5]);
  dt.weekday = bcd(f.data[6]);
  dt.year = uint16_t(2000 + bcd(f.data[7]));
  return dt;
}

// Builders for the thermostat role.
inline Frame make_write(uint32_t network, uint8_t src, uint8_t dst, uint16_t reg, const std::vector<uint8_t> &value) {
  Frame f;
  f.network = network;
  f.src = src;
  f.dst = dst;
  f.sb = SB_REGISTER;
  f.cmd = CMD_WRITE;
  f.data = {CMD_WRITE, uint8_t(reg & 0xFF), uint8_t(reg >> 8)};
  f.data.insert(f.data.end(), value.begin(), value.end());
  return f;
}

inline Frame make_write_temp(uint32_t network, uint8_t src, uint8_t dst, uint16_t reg, float t) {
  uint8_t lo, hi;
  encode_temp(t, lo, hi);
  return make_write(network, src, dst, reg, {lo, hi});
}

inline Frame make_write_minutes(uint32_t network, uint8_t src, uint8_t dst, uint16_t reg, uint32_t minutes) {
  return make_write(network, src, dst, reg,
                    {uint8_t(minutes), uint8_t(minutes >> 8), uint8_t(minutes >> 16), uint8_t(minutes >> 24)});
}

inline Frame make_datetime_request(uint32_t network, uint8_t src, uint8_t dst) {
  Frame f;
  f.network = network;
  f.src = src;
  f.dst = dst;
  f.sb = SB_DATETIME;
  f.cmd = CMD_DATETIME;
  f.data = {CMD_DATETIME};
  return f;
}

// ---------------------------------------------------------------- register map
// Numbers and types are those of the wired Exacontrol E7 C (ebusd-configuration), see
// docs/protocole.md. Widths are the value sizes in bytes.

static const uint16_t REG_HEATING_PROGRAM_ENABLE = 0x0002;  // u8, heating > programme ON/OFF
static const uint16_t REG_HEATING_ENABLE = 0x0003;          // u8, heating ON/OFF
static const uint16_t REG_HEATING_TIMES_MON = 0x0005;       // TTM x7, 0x05..0x0B = Monday..Sunday
static const uint16_t REG_HEATING_TEMPS_MON = 0x000C;       // temp x7, 0x0C..0x12 = Monday..Sunday
static const uint16_t REG_CONSTANT_SETPOINT = 0x0022;       // temp, used when the programme is OFF
static const uint16_t REG_DHW_SETPOINT = 0x0040;            // temp, hot water setpoint
static const uint16_t REG_DHW_ENABLE = 0x0041;              // u8
static const uint16_t REG_DHW_PROGRAM_ENABLE = 0x0042;      // u8
static const uint16_t REG_DHW_TIMES_MON = 0x0043;           // TTM x7, 0x43..0x49
static const uint16_t REG_DHW_STATES_MON = 0x004A;          // on/off x7, 0x4A..0x50
static const uint16_t REG_VACATION_ENABLE = 0x0054;         // u8
static const uint16_t REG_VACATION_START = 0x0055;          // DTM
static const uint16_t REG_VACATION_FLAG_56 = 0x0056;        // u8, sent as 01 with every absence
static const uint16_t REG_VACATION_END = 0x0057;            // DTM
static const uint16_t REG_VACATION_TEMP = 0x0058;           // temp
static const uint16_t REG_HEAT_CURVE = 0x005C;              // /100
static const uint16_t REG_DHW_MIN = 0x005D;                 // temp
static const uint16_t REG_DHW_MAX = 0x005E;                 // temp

static const uint8_t CMD_DATETIME_WRITE = 0x00;  // B516 00: set the receiver clock

// Registers kept by the component (value as last written or acknowledged), and whether they
// survive a reboot (configuration) or not (live values).
struct RegisterInfo {
  uint16_t reg;
  uint8_t width;
  bool persistent;
};

static const RegisterInfo TRACKED_REGISTERS[] = {
    {0x0002, 1, true},  {0x0003, 1, true},  {0x0005, 7, true},  {0x0006, 7, true},  {0x0007, 7, true},
    {0x0008, 7, true},  {0x0009, 7, true},  {0x000A, 7, true},  {0x000B, 7, true},  {0x000C, 14, true},
    {0x000D, 14, true}, {0x000E, 14, true}, {0x000F, 14, true}, {0x0010, 14, true}, {0x0011, 14, true},
    {0x0012, 14, true}, {0x0022, 2, true},  {0x0023, 1, false}, {0x0024, 2, false}, {0x0025, 4, false},
    {0x0040, 2, true},  {0x0041, 1, true},  {0x0042, 1, true},  {0x0043, 7, true},  {0x0044, 7, true},
    {0x0045, 7, true},  {0x0046, 7, true},  {0x0047, 7, true},  {0x0048, 7, true},  {0x0049, 7, true},
    {0x004A, 7, true},  {0x004B, 7, true},  {0x004C, 7, true},  {0x004D, 7, true},  {0x004E, 7, true},
    {0x004F, 7, true},  {0x0050, 7, true},  {0x0054, 1, true},  {0x0055, 4, true},  {0x0056, 1, true},
    {0x0057, 4, true},  {0x0058, 2, true},  {0x005D, 2, true},  {0x005E, 2, true},
};
static const size_t TRACKED_COUNT = sizeof(TRACKED_REGISTERS) / sizeof(TRACKED_REGISTERS[0]);
static const size_t MAX_REGISTER_WIDTH = 14;

inline int tracked_index(uint16_t reg) {
  for (size_t i = 0; i < TRACKED_COUNT; i++)
    if (TRACKED_REGISTERS[i].reg == reg)
      return int(i);
  return -1;
}

// Value width of a register, 0 when unknown.
inline uint8_t register_width(uint16_t reg) {
  const int i = tracked_index(reg);
  return i < 0 ? 0 : TRACKED_REGISTERS[i].width;
}

// Register values seen on the radio. Plain data (no pointers) so it can be saved to flash as is.
struct RegisterStore {
  uint8_t len[TRACKED_COUNT];
  uint8_t value[TRACKED_COUNT][MAX_REGISTER_WIDTH];

  void clear() {
    for (size_t i = 0; i < TRACKED_COUNT; i++)
      len[i] = 0;
  }
  // Returns true when the stored value changed.
  bool set(uint16_t reg, const uint8_t *v, size_t n) {
    const int i = tracked_index(reg);
    if (i < 0 || n == 0)
      return false;
    if (n > MAX_REGISTER_WIDTH)
      n = MAX_REGISTER_WIDTH;
    bool same = len[i] == n;
    for (size_t k = 0; same && k < n; k++)
      same = value[i][k] == v[k];
    if (same)
      return false;
    len[i] = uint8_t(n);
    for (size_t k = 0; k < n; k++)
      value[i][k] = v[k];
    return true;
  }
  bool has(uint16_t reg, size_t min_len = 1) const {
    const int i = tracked_index(reg);
    return i >= 0 && len[i] >= min_len;
  }
  const uint8_t *get(uint16_t reg) const {
    const int i = tracked_index(reg);
    return (i >= 0 && len[i] > 0) ? value[i] : nullptr;
  }
  // Forget the live values (not persistent), after loading from flash.
  void clear_volatile() {
    for (size_t i = 0; i < TRACKED_COUNT; i++)
      if (!TRACKED_REGISTERS[i].persistent)
        len[i] = 0;
  }
};

// ---------------------------------------------------------------- day programmes
// A day holds up to 7 slots starting at 00:00. On the radio: 7 switch times (TTM, 10 minute
// steps) and 7 values. Slot 0 runs from 00:00 with value[0]; at time[j] the value becomes
// value[j + 1]. Unused times repeat the last switch time (shown "--:--" on the thermostat) and
// unused values repeat the last value. Heating values are temperatures, hot water values on/off.

static const uint8_t TTM_END_OF_DAY = 144;  // 24:00
static const size_t SLOTS_PER_DAY = 7;

struct DayProgram {
  uint8_t count{0};                  // number of slots, 1..7
  uint16_t start[SLOTS_PER_DAY]{};   // minutes since 00:00, start[0] = 0
  float value[SLOTS_PER_DAY]{};      // temperature, or 0/1 for hot water
};

inline DayProgram decode_day(const uint8_t *times, const float *values) {
  DayProgram p;
  p.count = 1;
  p.start[0] = 0;
  p.value[0] = values[0];
  int prev = -1;
  for (size_t j = 0; j + 1 < SLOTS_PER_DAY; j++) {
    const int t = times[j];
    if (t != prev && t > 0 && t < TTM_END_OF_DAY) {
      p.start[p.count] = uint16_t(t * 10);
      p.value[p.count] = values[j + 1];
      p.count++;
    }
    prev = t;
  }
  return p;
}

inline DayProgram decode_heating_day(const uint8_t *times7, const uint8_t *temps14) {
  float v[SLOTS_PER_DAY];
  for (size_t j = 0; j < SLOTS_PER_DAY; j++)
    v[j] = decode_temp(temps14[2 * j], temps14[2 * j + 1]);
  return decode_day(times7, v);
}

inline DayProgram decode_dhw_day(const uint8_t *times7, const uint8_t *states7) {
  float v[SLOTS_PER_DAY];
  for (size_t j = 0; j < SLOTS_PER_DAY; j++)
    v[j] = states7[j] ? 1.0f : 0.0f;
  return decode_day(times7, v);
}

// Radio form of a day: times padded with the last switch time, values with the last value.
// A single slot day uses 24:00 as switch time (assumption, not observed).
inline void encode_day_times(const DayProgram &p, uint8_t *times7) {
  const size_t k = p.count > 0 ? p.count - 1 : 0;  // number of switch times
  for (size_t j = 0; j < SLOTS_PER_DAY; j++) {
    if (j < k)
      times7[j] = uint8_t(p.start[j + 1] / 10);
    else
      times7[j] = k > 0 ? uint8_t(p.start[k] / 10) : TTM_END_OF_DAY;
  }
}

inline void encode_heating_temps(const DayProgram &p, uint8_t *temps14) {
  for (size_t j = 0; j < SLOTS_PER_DAY; j++) {
    const float t = p.value[j < p.count ? j : p.count - 1];
    encode_temp(t, temps14[2 * j], temps14[2 * j + 1]);
  }
}

inline void encode_dhw_states(const DayProgram &p, uint8_t *states7) {
  for (size_t j = 0; j < SLOTS_PER_DAY; j++)
    states7[j] = p.value[j < p.count ? j : p.count - 1] != 0.0f ? 1 : 0;
}

inline std::string format_temp_short(float t) {
  char buf[16];
  const int tenths = int(t * 10.0f + (t < 0 ? -0.5f : 0.5f));
  if (tenths % 10 == 0)
    snprintf(buf, sizeof(buf), "%d", tenths / 10);
  else
    snprintf(buf, sizeof(buf), "%.1f", tenths / 10.0f);
  return buf;
}

// "00:00 17° · 07:50 19° · 22:30 17°" (heating) or "00:00 OFF · 06:00 ON · 22:00 OFF" (hot water).
// The same text is accepted by parse_day_program().
inline std::string format_day(const DayProgram &p, bool dhw) {
  std::string s;
  for (size_t i = 0; i < p.count; i++) {
    char buf[32];
    snprintf(buf, sizeof(buf), "%s%02u:%02u ", i ? " \xC2\xB7 " : "", unsigned(p.start[i] / 60),
             unsigned(p.start[i] % 60));
    s += buf;
    if (dhw)
      s += p.value[i] != 0.0f ? "ON" : "OFF";
    else
      s += format_temp_short(p.value[i]) + "\xC2\xB0";
  }
  return s;
}

inline std::string lower_ascii(const std::string &in) {
  std::string s = in;
  for (auto &c : s)
    if (c >= 'A' && c <= 'Z')
      c = char(c - 'A' + 'a');
  return s;
}

// Split on anything that is not a letter, digit, ':', '.', '+' or '-' (so "·", "°", ",", ";"
// and spaces all separate tokens).
inline std::vector<std::string> tokenize(const std::string &text) {
  std::vector<std::string> out;
  std::string cur;
  for (char ch : text) {
    const unsigned char c = (unsigned char) ch;
    const bool keep = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == ':' ||
                      c == '.' || c == '+' || c == '-';
    if (keep) {
      cur += ch;
    } else if (!cur.empty()) {
      out.push_back(cur);
      cur.clear();
    }
  }
  if (!cur.empty())
    out.push_back(cur);
  return out;
}

// "7:50", "07:50", "7h50", "7h" -> minutes. -1 if not a time.
inline int parse_time_token(const std::string &tok) {
  size_t sep = tok.find(':');
  if (sep == std::string::npos)
    sep = tok.find('h');
  if (sep == std::string::npos || sep == 0 || sep > 2)
    return -1;
  int h = 0, m = 0;
  for (size_t i = 0; i < sep; i++) {
    if (tok[i] < '0' || tok[i] > '9')
      return -1;
    h = h * 10 + (tok[i] - '0');
  }
  const std::string rest = tok.substr(sep + 1);
  if (rest.size() > 2)
    return -1;
  for (char c : rest) {
    if (c < '0' || c > '9')
      return -1;
    m = m * 10 + (c - '0');
  }
  if (h > 24 || m > 59 || (h == 24 && m != 0))
    return -1;
  return h * 60 + m;
}

inline bool parse_number_token(const std::string &tok, float &out) {
  if (tok.empty())
    return false;
  char *end = nullptr;
  out = strtof(tok.c_str(), &end);
  return end != nullptr && *end == '\0';
}

// Parse "00:00 17, 07:50 19, 22:30 17" (heating, 5..30 °C) or "00:00 off, 06:00 on, 22:00 off"
// (hot water). Times: 10 minute steps, increasing, the first one 00:00. Up to 7 slots.
inline bool parse_day_program(const std::string &text, bool dhw, DayProgram &out, std::string &error) {
  const std::vector<std::string> toks = tokenize(text);
  out = DayProgram();
  if (toks.empty() || toks.size() % 2 != 0) {
    error = "expected pairs \"HH:MM value\"";
    return false;
  }
  if (toks.size() / 2 > SLOTS_PER_DAY) {
    error = "7 slots at most";
    return false;
  }
  for (size_t i = 0; i < toks.size(); i += 2) {
    const int t = parse_time_token(toks[i]);
    if (t < 0) {
      error = "bad time \"" + toks[i] + "\"";
      return false;
    }
    if (t % 10 != 0) {
      error = "times must be multiples of 10 minutes: " + toks[i];
      return false;
    }
    if (out.count == 0 && t != 0) {
      error = "the first slot must start at 00:00";
      return false;
    }
    if (out.count > 0 && (t <= out.start[out.count - 1] || t >= 1440)) {
      error = "times must increase and stay before 24:00: " + toks[i];
      return false;
    }
    float v;
    const std::string val = lower_ascii(toks[i + 1]);
    if (dhw) {
      if (val == "on" || val == "1" || val == "marche")
        v = 1.0f;
      else if (val == "off" || val == "0" || val == "arret")
        v = 0.0f;
      else {
        error = "hot water value must be ON or OFF: " + toks[i + 1];
        return false;
      }
    } else {
      if (!parse_number_token(val, v) || v < 5.0f || v > 30.0f) {
        error = "temperature must be 5..30: " + toks[i + 1];
        return false;
      }
    }
    out.start[out.count] = uint16_t(t);
    out.value[out.count] = v;
    out.count++;
  }
  return true;
}

// Days: "lundi", "lun-ven", "1-5", "samedi,dimanche", "tous", "semaine", "weekend".
// Returns a bit mask, bit 0 = Monday, 0 on error.
inline int day_index(const std::string &tok) {
  if (tok.size() == 1 && tok[0] >= '1' && tok[0] <= '7')
    return tok[0] - '1';
  static const char *const FR[] = {"lun", "mar", "mer", "jeu", "ven", "sam", "dim"};
  static const char *const EN[] = {"mon", "tue", "wed", "thu", "fri", "sat", "sun"};
  if (tok.size() < 3)
    return -1;
  const std::string p = tok.substr(0, 3);
  for (int i = 0; i < 7; i++)
    if (p == FR[i] || p == EN[i])
      return i;
  return -1;
}

inline uint8_t parse_days(const std::string &text) {
  uint8_t mask = 0;
  std::string cur;
  const std::string s = lower_ascii(text) + ",";
  for (char c : s) {
    if (c == ',' || c == ';' || c == ' ') {
      if (cur.empty())
        continue;
      if (cur == "tous" || cur == "all" || cur == "toujours") {
        mask |= 0x7F;
      } else if (cur == "semaine" || cur == "weekdays") {
        mask |= 0x1F;
      } else if (cur == "weekend" || cur == "week-end") {
        mask |= 0x60;
      } else {
        const size_t dash = cur.find('-');
        if (dash != std::string::npos) {
          const int a = day_index(cur.substr(0, dash));
          const int b = day_index(cur.substr(dash + 1));
          if (a < 0 || b < 0)
            return 0;
          for (int d = a;; d = (d + 1) % 7) {
            mask |= uint8_t(1 << d);
            if (d == b)
              break;
          }
        } else {
          const int d = day_index(cur);
          if (d < 0)
            return 0;
          mask |= uint8_t(1 << d);
        }
      }
      cur.clear();
    } else {
      cur += c;
    }
  }
  return mask;
}

// "2026-12-24 18:00" -> minutes since 2009-01-01. false if malformed.
inline bool parse_datetime_text(const std::string &text, uint32_t &minutes) {
  int y, mo, d, h = 0, mi = 0;
  const int n = sscanf(text.c_str(), "%d-%d-%d %d:%d", &y, &mo, &d, &h, &mi);
  if (n != 3 && n != 5)
    return false;
  if (y < 2009 || y > 2099 || mo < 1 || mo > 12 || d < 1 || d > 31 || h < 0 || h > 23 || mi < 0 || mi > 59)
    return false;
  minutes = minutes_since_2009(y, uint32_t(mo), uint32_t(d), uint32_t(h), uint32_t(mi));
  return true;
}

// Monday = 0, as on the radio.
inline uint8_t weekday_from_civil(int32_t y, uint32_t m, uint32_t d) {
  const int32_t days = days_from_civil(y, m, d);  // 1970-01-01 was a Thursday
  return uint8_t(((days % 7) + 7 + 3) % 7);
}

// ---------------------------------------------------------------- read back (cmd 29)
// Request (thermostat -> receiver): B509 29, data [29][reg lo][reg hi].
// Answer (receiver -> thermostat): B509 29, data [reg lo][reg hi][value, MOST significant byte
// first]; only the first `width` bytes of the value are meaningful.

inline Frame make_read_request(uint32_t network, uint8_t src, uint8_t dst, uint16_t reg) {
  Frame f;
  f.network = network;
  f.src = src;
  f.dst = dst;
  f.sb = SB_REGISTER;
  f.cmd = CMD_SYNC_READ;
  f.data = {CMD_SYNC_READ, uint8_t(reg & 0xFF), uint8_t(reg >> 8)};
  return f;
}

inline bool is_sync_answer(const Frame &f, uint8_t receiver = DEFAULT_RECEIVER_ADDR) {
  return f.pb == PB_VAILLANT && f.sb == SB_REGISTER && f.cmd == CMD_SYNC_READ && f.src == receiver &&
         f.data.size() >= 3;
}

// Value of a sync answer, converted to the usual little endian order. Only registers of
// width 1 to 4 are decoded (programmes are not complete in these answers).
inline bool decode_sync_answer(const Frame &f, uint16_t &reg, std::vector<uint8_t> &value_le) {
  reg = uint16_t(f.data[0]) | (uint16_t(f.data[1]) << 8);
  const uint8_t w = register_width(reg);
  if (w == 0 || w > 4 || f.data.size() < size_t(2 + w))
    return false;
  value_le.assign(f.data.begin() + 2, f.data.begin() + 2 + w);
  std::vector<uint8_t> r(value_le.rbegin(), value_le.rend());
  value_le = r;
  return true;
}

// Set the receiver clock: B516 00, data [00][ss][mm][hh][DD][MM][weekday][YY], BCD.
inline Frame make_datetime_write(uint32_t network, uint8_t src, uint8_t dst, int32_t y, uint32_t mo, uint32_t d,
                                 uint32_t h, uint32_t mi, uint32_t s) {
  Frame f;
  f.network = network;
  f.src = src;
  f.dst = dst;
  f.sb = SB_DATETIME;
  f.cmd = CMD_DATETIME_WRITE;
  f.data = {0x00,
            to_bcd(uint8_t(s)),
            to_bcd(uint8_t(mi)),
            to_bcd(uint8_t(h)),
            to_bcd(uint8_t(d)),
            to_bcd(uint8_t(mo)),
            weekday_from_civil(y, mo, d),
            to_bcd(uint8_t(y % 100))};
  return f;
}

// ---------------------------------------------------------------- text

inline std::string hex(const std::vector<uint8_t> &v) {
  std::string s;
  char b[4];
  for (size_t i = 0; i < v.size(); i++) {
    snprintf(b, sizeof(b), i ? " %02X" : "%02X", v[i]);
    s += b;
  }
  return s;
}

inline std::string describe_value(uint16_t reg, const uint8_t *v, size_t n) {
  char buf[64];
  switch (reg) {
    case REG_SETPOINT:
    case REG_ROOM_TEMP:
    case REG_CONSTANT_SETPOINT:
    case REG_DHW_SETPOINT:
    case REG_VACATION_TEMP:
    case REG_DHW_MIN:
    case REG_DHW_MAX:
      if (n >= 2) {
        snprintf(buf, sizeof(buf), "%.2f C", decode_temp(v[0], v[1]));
        return buf;
      }
      break;
    case REG_SETPOINT_UNTIL:
    case REG_VACATION_START:
    case REG_VACATION_END:
      if (n >= 4)
        return format_minutes_2009(read_u32_le(v));
      break;
    case REG_OVERRIDE_ACTIVE:
    case REG_HEATING_ENABLE:
    case REG_HEATING_PROGRAM_ENABLE:
    case REG_DHW_ENABLE:
    case REG_DHW_PROGRAM_ENABLE:
    case REG_VACATION_ENABLE:
      if (n == 1)
        return v[0] ? "on" : "off";
      break;
    default:
      break;
  }
  if (reg >= REG_HEATING_TIMES_MON && reg < REG_HEATING_TIMES_MON + 7 && n >= 7) {
    std::string s;
    for (size_t j = 0; j < 7; j++) {
      snprintf(buf, sizeof(buf), "%s%02u:%02u", j ? " " : "", unsigned(v[j] * 10 / 60), unsigned(v[j] * 10 % 60));
      s += buf;
    }
    return s;
  }
  if (reg >= REG_HEATING_TEMPS_MON && reg < REG_HEATING_TEMPS_MON + 7 && n >= 14) {
    std::string s;
    for (size_t j = 0; j < 7; j++)
      s += (j ? " " : "") + format_temp_short(decode_temp(v[2 * j], v[2 * j + 1]));
    return s;
  }
  return hex(std::vector<uint8_t>(v, v + n));
}

inline const char *register_name(uint16_t reg) {
  switch (reg) {
    case REG_OVERRIDE_ACTIVE:
      return "override_active";
    case REG_SETPOINT:
      return "setpoint";
    case REG_SETPOINT_UNTIL:
      return "setpoint_until";
    case REG_UNKNOWN_38:
      return "reg_0038";
    case REG_ROOM_TEMP:
      return "room_temperature";
    case REG_HEATING_PROGRAM_ENABLE:
      return "heating_program_enable";
    case REG_HEATING_ENABLE:
      return "heating_enable";
    case REG_CONSTANT_SETPOINT:
      return "constant_setpoint";
    case REG_DHW_SETPOINT:
      return "dhw_setpoint";
    case REG_DHW_ENABLE:
      return "dhw_enable";
    case REG_DHW_PROGRAM_ENABLE:
      return "dhw_program_enable";
    case REG_VACATION_ENABLE:
      return "vacation_enable";
    case REG_VACATION_START:
      return "vacation_start";
    case REG_VACATION_END:
      return "vacation_end";
    case REG_VACATION_TEMP:
      return "vacation_temperature";
    default:
      if (reg >= REG_HEATING_TIMES_MON && reg < REG_HEATING_TIMES_MON + 7)
        return "heating_times";
      if (reg >= REG_HEATING_TEMPS_MON && reg < REG_HEATING_TEMPS_MON + 7)
        return "heating_temps";
      if (reg >= REG_DHW_TIMES_MON && reg < REG_DHW_TIMES_MON + 7)
        return "dhw_times";
      if (reg >= REG_DHW_STATES_MON && reg < REG_DHW_STATES_MON + 7)
        return "dhw_states";
      return "register";
  }
}

inline std::string describe(const Frame &f) {
  char buf[160];
  if (is_register_write(f)) {
    const uint16_t reg = write_register(f);
    snprintf(buf, sizeof(buf), "%02X->%02X write %s (0x%04X) = %s", f.src, f.dst, register_name(reg), reg,
             describe_value(reg, f.data.data() + 3, f.data.size() - 3).c_str());
    return buf;
  }
  if (is_register_ack(f)) {
    const uint16_t reg = ack_register(f);
    const size_t n = f.data.size() >= 3 ? f.data.size() - 3 : 0;
    snprintf(buf, sizeof(buf), "%02X->%02X ack %s (0x%04X) = %s, status %02X", f.src, f.dst, register_name(reg), reg,
             describe_value(reg, f.data.data() + 2, n).c_str(), f.data.back());
    return buf;
  }
  if (is_sync_answer(f)) {
    uint16_t reg;
    std::vector<uint8_t> v;
    if (decode_sync_answer(f, reg, v)) {
      snprintf(buf, sizeof(buf), "%02X->%02X read answer %s (0x%04X) = %s", f.src, f.dst, register_name(reg), reg,
               describe_value(reg, v.data(), v.size()).c_str());
      return buf;
    }
  }
  if (f.pb == PB_VAILLANT && f.sb == SB_DATETIME && f.cmd == CMD_DATETIME_WRITE && f.data.size() >= 8) {
    snprintf(buf, sizeof(buf), "%02X->%02X set date/time 20%02u-%02u-%02u %02u:%02u:%02u", f.src, f.dst,
             bcd(f.data[7]), bcd(f.data[5]), bcd(f.data[4]), bcd(f.data[3]), bcd(f.data[2]), bcd(f.data[1]));
    return buf;
  }
  if (f.pb == PB_VAILLANT && f.sb == SB_REGISTER && f.cmd == CMD_SYNC_READ) {
    snprintf(buf, sizeof(buf), "%02X->%02X sync/read %s", f.src, f.dst, hex(f.data).c_str());
    return buf;
  }
  if (is_datetime_request(f)) {
    snprintf(buf, sizeof(buf), "%02X->%02X date/time request", f.src, f.dst);
    return buf;
  }
  if (is_datetime_answer(f)) {
    DateTime dt = decode_datetime(f);
    std::string extra = f.data.size() > 8 ? hex(std::vector<uint8_t>(f.data.begin() + 8, f.data.end())) : "";
    snprintf(buf, sizeof(buf), "%02X->%02X date/time %04u-%02u-%02u %02u:%02u:%02u (wd %u) extra [%s]", f.src, f.dst,
             dt.year, dt.month, dt.day, dt.hour, dt.minute, dt.second, dt.weekday, extra.c_str());
    return buf;
  }
  snprintf(buf, sizeof(buf), "%02X->%02X %02X%02X cmd %02X data [%s]", f.src, f.dst, f.pb, f.sb, f.cmd,
           hex(f.data).c_str());
  return buf;
}

}  // namespace exacontrol_proto
