// Host unit test: g++ -std=c++17 -I components/exacontrol tests/test_protocol.cpp -o /tmp/t && /tmp/t tests/frames_ok.txt
#include "exacontrol_protocol.h"
#include <algorithm>
#include <cassert>
#include <fstream>
#include <iostream>
#include <sstream>
using namespace exacontrol_proto;

static int fails = 0;
#define CHECK(c) do { if (!(c)) { std::cerr << "FAIL line " << __LINE__ << ": " #c "\n"; fails++; } } while (0)

int main(int argc, char **argv) {
  // Calendar: values observed on 2026-12-06 against user's notes.
  CHECK(format_minutes_2009(0x008FE3BE) == "2026-12-06 13:50");
  CHECK(format_minutes_2009(0x008FE3E6) == "2026-12-06 14:30");
  CHECK(minutes_since_2009(2026, 12, 6, 13, 50) == 0x008FE3BE);
  CHECK(days_from_civil(2009, 1, 1) == EPOCH_2009_DAYS);
  // Temperatures
  CHECK(decode_temp(0x30, 0x01) == 19.0f);
  CHECK(decode_temp(0x58, 0x01) == 21.5f);
  uint8_t lo, hi; encode_temp(22.0f, lo, hi); CHECK(lo == 0x60 && hi == 0x01);
  encode_temp(-3.5f, lo, hi); CHECK(decode_temp(lo, hi) == -3.5f);

  // Builders reproduce captured thermostat frames byte for byte.
  const uint32_t net = 0xA1B2C3D4;
  CHECK(hex(build_frame(make_write_temp(net, 0x30, 0x15, REG_SETPOINT, 21.5f))) ==
        "A1 B2 C3 D4 30 15 B5 09 0E 05 0E 24 00 58 01");
  CHECK(hex(build_frame(make_write_minutes(net, 0x30, 0x15, REG_SETPOINT_UNTIL, 0x008FE418))) ==
        "A1 B2 C3 D4 30 15 B5 09 0E 07 0E 25 00 18 E4 8F 00");
  CHECK(hex(build_frame(make_write(net, 0x30, 0x15, REG_OVERRIDE_ACTIVE, {1}))) ==
        "A1 B2 C3 D4 30 15 B5 09 0E 04 0E 23 00 01");
  CHECK(hex(build_frame(make_datetime_request(net, 0x30, 0x15))) == "A1 B2 C3 D4 30 15 B5 16 04 01 04");

  // Day programme, as captured on Monday: times 7h50 then 22h30 (repeated), 17/19/17 C.
  {
    const uint8_t times[7] = {0x2F, 0x87, 0x87, 0x87, 0x87, 0x87, 0x87};
    const uint8_t temps[14] = {0x10, 1, 0x30, 1, 0x10, 1, 0x10, 1, 0x10, 1, 0x10, 1, 0x10, 1};
    DayProgram p = decode_heating_day(times, temps);
    CHECK(p.count == 3);
    CHECK(format_day(p, false) == "00:00 17\xC2\xB0 \xC2\xB7 07:50 19\xC2\xB0 \xC2\xB7 22:30 17\xC2\xB0");
    uint8_t t2[7], c2[14];
    encode_day_times(p, t2);
    encode_heating_temps(p, c2);
    CHECK(std::equal(t2, t2 + 7, times));
    CHECK(std::equal(c2, c2 + 14, temps));
    // The displayed text parses back to the same programme.
    DayProgram q;
    std::string err;
    CHECK(parse_day_program(format_day(p, false), false, q, err));
    CHECK(q.count == 3 && q.start[1] == 470 && q.value[1] == 19.0f && q.start[2] == 1350);
    CHECK(parse_day_program("0:00 17, 6h30 19.5; 22:00 16", false, q, err) && q.count == 3 && q.value[1] == 19.5f);
    CHECK(!parse_day_program("06:00 19", false, q, err));          // must start at 00:00
    CHECK(!parse_day_program("00:00 17, 07:55 19", false, q, err));  // 10 minute steps
    CHECK(!parse_day_program("00:00 17, 08:00 19, 07:00 17", false, q, err));
    CHECK(!parse_day_program("00:00 40", false, q, err));
    // Hot water: 6h00 ON, 22h00 OFF.
    CHECK(parse_day_program("00:00 off, 06:00 on, 22:00 off", true, q, err));
    uint8_t ht[7], hs[7];
    encode_day_times(q, ht);
    encode_dhw_states(q, hs);
    CHECK(ht[0] == 36 && ht[1] == 132 && ht[6] == 132);
    CHECK(hs[0] == 0 && hs[1] == 1 && hs[2] == 0 && hs[6] == 0);
    CHECK(format_day(decode_dhw_day(ht, hs), true) == "00:00 OFF \xC2\xB7 06:00 ON \xC2\xB7 22:00 OFF");
  }
  // Days
  CHECK(parse_days("lundi") == 0x01);
  CHECK(parse_days("lun-ven") == 0x1F);
  CHECK(parse_days("Samedi, dimanche") == 0x60);
  CHECK(parse_days("tous") == 0x7F);
  CHECK(parse_days("6-1") == 0x61);
  CHECK(parse_days("nimporte") == 0);
  CHECK(weekday_from_civil(2026, 12, 7) == 0);  // Monday
  CHECK(weekday_from_civil(2026, 12, 13) == 6);
  uint32_t m;
  CHECK(parse_datetime_text("2026-12-06 13:50", m) && m == 0x008FE3BE);
  CHECK(!parse_datetime_text("06/12/2026", m));

  // Register store
  {
    RegisterStore st;
    st.clear();
    const uint8_t on = 1;
    CHECK(st.set(REG_HEATING_ENABLE, &on, 1));
    CHECK(!st.set(REG_HEATING_ENABLE, &on, 1));
    CHECK(st.has(REG_HEATING_ENABLE) && st.get(REG_HEATING_ENABLE)[0] == 1);
    CHECK(!st.set(0x0099, &on, 1));
    const uint8_t sp[2] = {0x30, 0x01};
    st.set(REG_SETPOINT, sp, 2);
    st.clear_volatile();
    CHECK(!st.has(REG_SETPOINT) && st.has(REG_HEATING_ENABLE));
  }

  // Read back (cmd 29): request as sent by the thermostat, answer most significant byte first.
  CHECK(hex(build_frame(make_read_request(net, 0x30, 0x15, 0x0002))) == "A1 B2 C3 D4 30 15 B5 09 29 03 29 02 00");
  {
    Frame a;
    std::vector<uint8_t> raw = {0xA1, 0xB2, 0xC3, 0xD4, 0x15, 0x30, 0xB5, 0x09, 0x29, 0x04, 0x24, 0x00, 0x01, 0x30};
    CHECK(parse_frame(raw, a) && is_sync_answer(a));
    uint16_t reg;
    std::vector<uint8_t> v;
    CHECK(decode_sync_answer(a, reg, v) && reg == REG_SETPOINT && v.size() == 2 && decode_temp(v[0], v[1]) == 19.0f);
  }
  // Clock write, as captured: B516 00 08 00 ss mm hh DD MM wd YY.
  CHECK(hex(build_frame(make_datetime_write(net, 0x30, 0x15, 2026, 12, 7, 13, 21, 5))) ==
        "A1 B2 C3 D4 30 15 B5 16 00 08 00 05 21 13 07 12 00 26");

  // Every captured CRC-valid frame must parse, round trip and be described.
  if (argc > 1) {
    std::ifstream in(argv[1]);
    std::string line;
    int n = 0;
    while (std::getline(in, line)) {
      std::istringstream ss(line);
      std::vector<uint8_t> bytes;
      std::string tok;
      while (ss >> tok) bytes.push_back(uint8_t(std::stoul(tok, nullptr, 16)));
      if (bytes.empty()) continue;
      std::vector<uint8_t> payload(bytes.begin() + 1, bytes.end());
      CHECK(bytes[0] == payload.size());
      Frame f;
      bool ok = parse_frame(payload, f);
      CHECK(ok);
      if (!ok) { std::cerr << "  " << line << "\n"; continue; }
      CHECK(build_frame(f) == payload);
      CHECK(f.network == net);
      std::cout << describe(f) << "\n";
      n++;
    }
    std::cout << n << " frames\n";
  }
  std::cout << (fails ? "FAILED" : "ALL OK") << "\n";
  return fails ? 1 : 0;
}
