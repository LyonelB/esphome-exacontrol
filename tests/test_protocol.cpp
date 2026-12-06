// Host unit test: g++ -std=c++17 -I components/exacontrol tests/test_protocol.cpp -o /tmp/t && /tmp/t tests/frames_ok.txt
#include "exacontrol_protocol.h"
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
