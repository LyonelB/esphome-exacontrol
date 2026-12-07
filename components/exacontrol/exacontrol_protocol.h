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
      if (n >= 2) {
        snprintf(buf, sizeof(buf), "%.2f C", decode_temp(v[0], v[1]));
        return buf;
      }
      break;
    case REG_SETPOINT_UNTIL:
      if (n >= 4)
        return format_minutes_2009(read_u32_le(v));
      break;
    case REG_OVERRIDE_ACTIVE:
      if (n >= 1)
        return v[0] ? "on" : "off";
      break;
    default:
      break;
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
    default:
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
