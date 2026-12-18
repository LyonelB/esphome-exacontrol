#include "exacontrol.h"
#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

#include <cmath>

namespace esphome::exacontrol {

using namespace exacontrol_proto;

static const char *const TAG = "exacontrol";

// The thermostat exchanges with the receiver every 10 minutes.
static const uint32_t LINK_TIMEOUT_MS = 25 * 60 * 1000;
static const uint32_t ACK_TIMEOUT_MS = 1500;
static const uint8_t MAX_TRIES = 4;
// Flash: register values are saved this long after the last change (fewer writes).
static const uint32_t SAVE_DELAY_MS = 30 * 1000;
static const uint32_t STORE_VERSION = 1;
// Longer than the ESPHome API batch window (100 ms by default).
static const uint32_t RAW_PUBLISH_SPACING_MS = 250;
// A full rewrite by the thermostat is about 60 frames in 8 s: keep them all for the raw history
// (published one by one, 250 ms apart, so about 30 s to drain).
static const size_t RAW_QUEUE_MAX = 96;

void ExacontrolComponent::setup() {
  if (this->radio_ == nullptr) {
    ESP_LOGE(TAG, "No cc1101 component");
    this->mark_failed();
    return;
  }
  // Settings seen on the radio are kept across reboots: the thermostat only sends them when
  // they change.
  this->store_.clear();
  this->pref_ = global_preferences->make_preference<RegisterStore>(fnv1_hash("exacontrol_registers") + STORE_VERSION);
  if (!this->pref_.load(&this->store_))
    this->store_.clear();
  this->store_.clear_volatile();
  this->publish_all_();
#ifdef USE_BINARY_SENSOR
  if (this->receiver_link_sensor_ != nullptr)
    this->receiver_link_sensor_->publish_initial_state(false);
#endif
}

void ExacontrolComponent::dump_config() {
  ESP_LOGCONFIG(TAG, "Exacontrol:");
  if (this->network_known_) {
    ESP_LOGCONFIG(TAG, "  Network id: %08X", (unsigned) this->network_id_);
  } else {
    ESP_LOGCONFIG(TAG, "  Network id: not set (listening to every network, see logs)");
  }
  ESP_LOGCONFIG(TAG, "  Thermostat address: 0x%02X", this->thermostat_addr_);
  ESP_LOGCONFIG(TAG, "  Receiver address: 0x%02X", this->receiver_addr_);
  ESP_LOGCONFIG(TAG, "  Transmit: %s", this->allow_transmit_ ? "ALLOWED (experimental)" : "disabled (listen only)");
  size_t known = 0;
  for (size_t i = 0; i < TRACKED_COUNT; i++)
    known += this->store_.len[i] > 0;
  ESP_LOGCONFIG(TAG, "  Settings known: %u of %u registers", (unsigned) known, (unsigned) TRACKED_COUNT);
}

bool ExacontrolComponent::receiver_link_ok() const {
  return this->receiver_seen_ && (millis() - this->last_receiver_ms_) < LINK_TIMEOUT_MS;
}

void ExacontrolComponent::loop() {
  const uint32_t now = millis();
  if (now - this->last_link_check_ms_ > 10000) {
    this->last_link_check_ms_ = now;
#ifdef USE_BINARY_SENSOR
    if (this->receiver_link_sensor_ != nullptr)
      this->receiver_link_sensor_->publish_state(this->receiver_link_ok());
#endif
  }
#ifdef USE_TEXT_SENSOR
  if (!this->raw_queue_.empty() && now - this->last_raw_publish_ms_ >= RAW_PUBLISH_SPACING_MS) {
    this->last_raw_publish_ms_ = now;
    this->raw_frame_sensor_->publish_state(this->raw_queue_.front());
    this->raw_queue_.pop_front();
  }
#endif
  this->process_queue_();
}

// ------------------------------------------------------------------ reception

void ExacontrolComponent::on_packet(const std::vector<uint8_t> &packet, float freq_offset, float rssi, uint8_t lqi) {
#ifdef USE_TEXT_SENSOR
  // Every packet as received (CRC already checked by the radio), so Home Assistant keeps the
  // complete bytes in its history, including those not decoded yet.
  // The ESPHome API keeps only the last state of an entity within a short batch window, and
  // the frames of one exchange arrive a few milliseconds apart: they are queued and published
  // one by one (see loop()).
  if (this->raw_frame_sensor_ != nullptr && this->raw_queue_.size() < RAW_QUEUE_MAX) {
    // Level and frequency offset (the offset of the receiver's frames tells how far to move
    // `frequency` before transmitting).
    char tail[40];
    snprintf(tail, sizeof(tail), " | %.0f dBm | %+.0f kHz", rssi, freq_offset / 1000.0f);
    this->raw_queue_.push_back(hex(packet) + tail);
  }
#endif
  Frame f;
  if (!parse_frame(packet, f)) {
    ESP_LOGD(TAG, "Unknown packet (%u bytes, rssi %.0f dBm): %s", (unsigned) packet.size(), rssi,
             hex(packet).c_str());
    return;
  }
  if (!this->network_known_) {
    ESP_LOGI(TAG, "Frame from network %08X (set network_id to this value): %s", (unsigned) f.network,
             describe(f).c_str());
  } else if (f.network != this->network_id_) {
    ESP_LOGD(TAG, "Ignoring network %08X: %s", (unsigned) f.network, describe(f).c_str());
    return;
  }
  ESP_LOGD(TAG, "rssi %.0f dBm, offset %.1f kHz, lqi %u: %s", rssi, freq_offset / 1000.0f, lqi,
           describe(f).c_str());
#ifdef USE_TEXT_SENSOR
  if (this->last_frame_sensor_ != nullptr)
    this->last_frame_sensor_->publish_state(describe(f));
#endif
  this->handle_frame_(f, rssi);
}

void ExacontrolComponent::handle_frame_(const Frame &f, float rssi) {
  if (f.src == this->receiver_addr_) {
    this->receiver_seen_ = true;
    this->last_receiver_ms_ = millis();
  }
#ifdef USE_SENSOR
  if (f.src == this->thermostat_addr_ && this->rssi_sensor_ != nullptr)
    this->rssi_sensor_->publish_state(rssi);
#endif

  if (is_register_write(f, this->receiver_addr_) && f.src == this->thermostat_addr_) {
    // Value written by the real thermostat.
    this->handle_register_value_(write_register(f), f.data.data() + 3, f.data.size() - 3);
    return;
  }

  if (is_register_ack(f, this->receiver_addr_)) {
    const uint16_t reg = ack_register(f);
    // The last byte is left over from the receiver's buffer; the value sits in between.
    if (f.data.size() > 3)
      this->handle_register_value_(reg, f.data.data() + 2, f.data.size() - 3);
    if (!this->queue_.empty() && this->queue_.front().await == Await::ACK && this->queue_.front().reg == reg &&
        this->queue_.front().tries > 0) {
      ESP_LOGI(TAG, "Receiver acknowledged register 0x%04X", reg);
      this->queue_.pop_front();
    }
    return;
  }

  if (is_sync_answer(f, this->receiver_addr_)) {
    uint16_t reg;
    std::vector<uint8_t> v;
    const uint16_t answered = uint16_t(f.data[0]) | (uint16_t(f.data[1]) << 8);
    if (answered == REG_OUTDOOR_LINK && f.data.size() >= 4) {
      // Two bytes, most significant first (like every read answer).
      const uint16_t q = (uint16_t(f.data[2]) << 8) | f.data[3];
      ESP_LOGI(TAG, "Outdoor sensor link quality: %u", q);
#ifdef USE_SENSOR
      if (this->outdoor_link_sensor_ != nullptr)
        this->outdoor_link_sensor_->publish_state(q);
#endif
    }
    if (decode_sync_answer(f, reg, v))
      this->handle_register_value_(reg, v.data(), v.size());
    else
      reg = uint16_t(f.data[0]) | (uint16_t(f.data[1]) << 8);
    if (!this->queue_.empty() && this->queue_.front().await == Await::READ && this->queue_.front().reg == reg &&
        this->queue_.front().tries > 0)
      this->queue_.pop_front();
    return;
  }

  if (is_datetime_answer(f) && f.src == this->receiver_addr_) {
    DateTime dt = decode_datetime(f);
    if (dt.month >= 1 && dt.month <= 12 && dt.day >= 1 && dt.day <= 31 && dt.hour < 24 && dt.minute < 60) {
      this->clock_minutes_ = minutes_since_2009(dt.year, dt.month, dt.day, dt.hour, dt.minute);
      this->clock_seconds_ = dt.second;
      this->clock_at_ms_ = millis();
      this->clock_valid_ = true;
#ifdef USE_TEXT_SENSOR
      if (this->boiler_time_sensor_ != nullptr)
        this->boiler_time_sensor_->publish_state(format_minutes_2009(this->clock_minutes_));
#endif
    }
#ifdef USE_SENSOR
    // Outdoor temperature (whole degrees, signed), relayed from the outdoor sensor.
    if (f.data.size() >= 9 && this->outdoor_temperature_sensor_ != nullptr)
      this->outdoor_temperature_sensor_->publish_state(float(int8_t(f.data[8])));
#endif
    if (!this->queue_.empty() && this->queue_.front().await == Await::DATETIME && this->queue_.front().tries > 0)
      this->queue_.pop_front();
    return;
  }
}

void ExacontrolComponent::handle_register_value_(uint16_t reg, const uint8_t *v, size_t n) {
  // Live values, published every time.
  switch (reg) {
    case REG_ROOM_TEMP:
#ifdef USE_SENSOR
      if (n >= 2 && this->room_temperature_sensor_ != nullptr)
        this->room_temperature_sensor_->publish_state(decode_temp(v[0], v[1]));
#endif
      break;
    case REG_SETPOINT:
#ifdef USE_SENSOR
      if (n >= 2 && this->setpoint_sensor_ != nullptr)
        this->setpoint_sensor_->publish_state(decode_temp(v[0], v[1]));
#endif
      break;
    case REG_SETPOINT_UNTIL:
#ifdef USE_TEXT_SENSOR
      if (n >= 4 && this->setpoint_until_sensor_ != nullptr)
        this->setpoint_until_sensor_->publish_state(format_minutes_2009(read_u32_le(v)));
#endif
      break;
    case REG_OVERRIDE_ACTIVE:
#ifdef USE_BINARY_SENSOR
      if (n >= 1 && this->override_active_sensor_ != nullptr)
        this->override_active_sensor_->publish_state(v[0] != 0);
#endif
      break;
    default:
      break;
  }
  // Settings, kept in memory (and in flash for the persistent ones).
  const int idx = tracked_index(reg);
  if (idx < 0)
    return;
  // A programme register must be complete; ignore short values.
  if (n < TRACKED_REGISTERS[idx].width)
    return;
  if (this->store_.set(reg, v, n)) {
    if (TRACKED_REGISTERS[idx].persistent)
      this->schedule_save_();
    this->publish_register_(reg);
  }
}

void ExacontrolComponent::schedule_save_() {
  this->set_timeout("save", SAVE_DELAY_MS, [this]() {
    if (this->pref_.save(&this->store_))
      ESP_LOGD(TAG, "Settings saved");
  });
}

void ExacontrolComponent::publish_register_(uint16_t reg) {
  const uint8_t *v = this->store_.get(reg);
  if (v == nullptr)
    return;
  switch (reg) {
#ifdef USE_SENSOR
    case REG_CONSTANT_SETPOINT:
      if (this->constant_setpoint_sensor_ != nullptr)
        this->constant_setpoint_sensor_->publish_state(decode_temp(v[0], v[1]));
      return;
    case REG_DHW_SETPOINT:
      if (this->dhw_setpoint_sensor_ != nullptr)
        this->dhw_setpoint_sensor_->publish_state(decode_temp(v[0], v[1]));
      return;
    case REG_VACATION_TEMP:
      if (this->vacation_temperature_sensor_ != nullptr)
        this->vacation_temperature_sensor_->publish_state(decode_temp(v[0], v[1]));
      return;
#endif
#ifdef USE_BINARY_SENSOR
    case REG_HEATING_ENABLE:
      if (this->heating_enabled_sensor_ != nullptr)
        this->heating_enabled_sensor_->publish_state(v[0] != 0);
      return;
    case REG_HEATING_PROGRAM_ENABLE:
      if (this->heating_program_enabled_sensor_ != nullptr)
        this->heating_program_enabled_sensor_->publish_state(v[0] != 0);
      return;
    case REG_DHW_ENABLE:
      if (this->dhw_enabled_sensor_ != nullptr)
        this->dhw_enabled_sensor_->publish_state(v[0] != 0);
      return;
    case REG_DHW_PROGRAM_ENABLE:
      if (this->dhw_program_enabled_sensor_ != nullptr)
        this->dhw_program_enabled_sensor_->publish_state(v[0] != 0);
      return;
    case REG_VACATION_ENABLE:
      if (this->vacation_active_sensor_ != nullptr)
        this->vacation_active_sensor_->publish_state(v[0] != 0);
      return;
#endif
#ifdef USE_TEXT_SENSOR
    case REG_VACATION_START:
      if (this->vacation_start_sensor_ != nullptr)
        this->vacation_start_sensor_->publish_state(format_minutes_2009(read_u32_le(v)));
      return;
    case REG_VACATION_END:
      if (this->vacation_end_sensor_ != nullptr)
        this->vacation_end_sensor_->publish_state(format_minutes_2009(read_u32_le(v)));
      return;
#endif
    default:
      break;
  }
#ifdef USE_TEXT_SENSOR
  // Programmes: a day needs both its times and its values.
  int day = -1;
  bool dhw = false;
  if (reg >= REG_HEATING_TIMES_MON && reg < REG_HEATING_TIMES_MON + 7)
    day = reg - REG_HEATING_TIMES_MON;
  else if (reg >= REG_HEATING_TEMPS_MON && reg < REG_HEATING_TEMPS_MON + 7)
    day = reg - REG_HEATING_TEMPS_MON;
  else if (reg >= REG_DHW_TIMES_MON && reg < REG_DHW_TIMES_MON + 7)
    day = reg - REG_DHW_TIMES_MON, dhw = true;
  else if (reg >= REG_DHW_STATES_MON && reg < REG_DHW_STATES_MON + 7)
    day = reg - REG_DHW_STATES_MON, dhw = true;
  if (day < 0)
    return;
  text_sensor::TextSensor *ts = dhw ? this->dhw_program_sensor_[day] : this->heating_program_sensor_[day];
  if (ts == nullptr)
    return;
  const std::string text = this->get_day_program(dhw, uint8_t(day));
  if (!text.empty())
    ts->publish_state(text);
#endif
}

void ExacontrolComponent::publish_all_() {
  for (size_t i = 0; i < TRACKED_COUNT; i++)
    if (this->store_.len[i] > 0)
      this->publish_register_(TRACKED_REGISTERS[i].reg);
}

optional<bool> ExacontrolComponent::get_flag(uint16_t reg) const {
  const uint8_t *v = this->store_.get(reg);
  if (v == nullptr)
    return {};
  return v[0] != 0;
}

optional<float> ExacontrolComponent::get_temperature(uint16_t reg) const {
  if (!this->store_.has(reg, 2))
    return {};
  const uint8_t *v = this->store_.get(reg);
  return decode_temp(v[0], v[1]);
}

std::string ExacontrolComponent::get_day_program(bool dhw, uint8_t day) const {
  if (day > 6)
    return "";
  const uint16_t times_reg = (dhw ? REG_DHW_TIMES_MON : REG_HEATING_TIMES_MON) + day;
  const uint16_t values_reg = (dhw ? REG_DHW_STATES_MON : REG_HEATING_TEMPS_MON) + day;
  if (!this->store_.has(times_reg, 7) || !this->store_.has(values_reg, dhw ? 7 : 14))
    return "";
  const uint8_t *t = this->store_.get(times_reg);
  const uint8_t *v = this->store_.get(values_reg);
  return format_day(dhw ? decode_dhw_day(t, v) : decode_heating_day(t, v), dhw);
}

// ------------------------------------------------------------------ transmission (experimental)

bool ExacontrolComponent::boiler_minutes_(uint32_t &out) const {
  if (!this->clock_valid_)
    return false;
  const uint32_t elapsed_s = (millis() - this->clock_at_ms_) / 1000 + this->clock_seconds_;
  out = this->clock_minutes_ + elapsed_s / 60;
  return true;
}

bool ExacontrolComponent::can_transmit_(const char *what) {
  if (!this->allow_transmit_) {
    ESP_LOGW(TAG, "%s refused: allow_transmit is false (listen only)", what);
    return false;
  }
  if (!this->network_known_) {
    ESP_LOGW(TAG, "%s refused: network_id is not configured", what);
    return false;
  }
  return true;
}

void ExacontrolComponent::enqueue_(const Frame &frame, Await await, uint16_t reg) {
  Pending p;
  p.frame = frame;
  p.await = await;
  p.reg = reg;
  p.next_ms = millis();
  this->queue_.push_back(p);
}

void ExacontrolComponent::write_register_(uint16_t reg, const std::vector<uint8_t> &value) {
  this->enqueue_(make_write(this->network_id_, this->thermostat_addr_, this->receiver_addr_, reg, value), Await::ACK,
                 reg);
}

void ExacontrolComponent::write_temp_(uint16_t reg, float t) {
  uint8_t lo, hi;
  encode_temp(t, lo, hi);
  this->write_register_(reg, {lo, hi});
}

// The real thermostat ends each change with register 0x38 = 0.
void ExacontrolComponent::commit_() { this->write_register_(REG_UNKNOWN_38, {0}); }

void ExacontrolComponent::process_queue_() {
  if (this->queue_.empty())
    return;
  Pending &p = this->queue_.front();
  const uint32_t now = millis();
  if ((int32_t) (now - p.next_ms) < 0)
    return;
  if (p.tries >= MAX_TRIES) {
    ESP_LOGW(TAG, "No answer from the receiver for: %s", describe(p.frame).c_str());
    this->queue_.pop_front();
    return;
  }
  const std::vector<uint8_t> payload = build_frame(p.frame);
  ESP_LOGI(TAG, "TX (try %u): %s", p.tries + 1, describe(p.frame).c_str());
  const cc1101::CC1101Error err = this->radio_->transmit_packet(payload);
  if (err != cc1101::CC1101Error::NONE)
    ESP_LOGW(TAG, "Transmit error %d", (int) err);
#ifdef USE_TEXT_SENSOR
  // Our own frames go into the raw history too, so a test can be read back in Home Assistant:
  // "TX" line, then the receiver's answer (or nothing).
  if (this->raw_frame_sensor_ != nullptr && this->raw_queue_.size() < RAW_QUEUE_MAX) {
    char head[32];
    snprintf(head, sizeof(head), "TX %u/%u | ", p.tries + 1, MAX_TRIES);
    this->raw_queue_.push_back(head + hex(payload) +
                               (err == cc1101::CC1101Error::NONE ? std::string() : " | erreur " + std::to_string((int) err)));
  }
#endif
  if (p.await == Await::NOTHING) {
    this->queue_.pop_front();
    return;
  }
  p.tries++;
  p.next_ms = now + ACK_TIMEOUT_MS + (p.tries * 250);
}

bool ExacontrolComponent::request_datetime() {
  if (!this->can_transmit_("request_datetime"))
    return false;
  // Retried until the date/time answer arrives (handled in handle_frame_).
  this->enqueue_(make_datetime_request(this->network_id_, this->thermostat_addr_, this->receiver_addr_),
                 Await::DATETIME, 0);
  return true;
}

bool ExacontrolComponent::send_room_temperature(float temperature) {
  if (!this->can_transmit_("send_room_temperature"))
    return false;
  if (std::isnan(temperature) || temperature < -10.0f || temperature > 45.0f) {
    ESP_LOGW(TAG, "send_room_temperature refused: %.1f C", temperature);
    return false;
  }
  uint8_t lo, hi;
  encode_temp(temperature, lo, hi);
  this->write_register_(REG_ROOM_TEMP, {lo, hi, 0x00});
  return true;
}

bool ExacontrolComponent::send_override(float temperature, uint32_t duration_minutes) {
  if (!this->can_transmit_("send_override"))
    return false;
  uint32_t now_min;
  if (!this->boiler_minutes_(now_min)) {
    ESP_LOGW(TAG, "send_override refused: boiler clock unknown yet (call request_datetime first)");
    return false;
  }
  if (std::isnan(temperature) || temperature < 5.0f || temperature > 30.0f) {
    ESP_LOGW(TAG, "send_override refused: %.1f C out of range 5..30", temperature);
    return false;
  }
  if (duration_minutes == 0 || duration_minutes > 7 * 1440) {
    ESP_LOGW(TAG, "send_override refused: duration %u min out of range", (unsigned) duration_minutes);
    return false;
  }
  const uint32_t until = now_min + duration_minutes;
  // Same order as the real thermostat: setpoint, active flag, end time, register 0x38.
  this->write_temp_(REG_SETPOINT, temperature);
  this->write_register_(REG_OVERRIDE_ACTIVE, {1});
  this->enqueue_(make_write_minutes(this->network_id_, this->thermostat_addr_, this->receiver_addr_,
                                    REG_SETPOINT_UNTIL, until),
                 Await::ACK, REG_SETPOINT_UNTIL);
  this->commit_();
  ESP_LOGI(TAG, "Override %.1f C until %s queued", temperature, format_minutes_2009(until).c_str());
  return true;
}

bool ExacontrolComponent::send_override_until(float temperature, uint8_t hour, uint8_t minute) {
  uint32_t now_min;
  if (!this->boiler_minutes_(now_min)) {
    ESP_LOGW(TAG, "send_override_until refused: boiler clock unknown yet (call request_datetime first)");
    return false;
  }
  if (hour > 23 || minute > 59) {
    ESP_LOGW(TAG, "send_override_until refused: bad time %u:%02u", hour, minute);
    return false;
  }
  const uint32_t now_of_day = now_min % 1440u;
  const uint32_t target = uint32_t(hour) * 60u + minute;
  const uint32_t duration = target > now_of_day ? target - now_of_day : target + 1440u - now_of_day;
  return this->send_override(temperature, duration);
}

bool ExacontrolComponent::cancel_override() {
  if (!this->can_transmit_("cancel_override"))
    return false;
  this->write_register_(REG_OVERRIDE_ACTIVE, {0});
  this->commit_();
  return true;
}

bool ExacontrolComponent::set_heating_enabled(bool on) {
  if (!this->can_transmit_("set_heating_enabled"))
    return false;
  this->write_register_(REG_HEATING_ENABLE, {uint8_t(on ? 1 : 0)});
  this->commit_();
  return true;
}

bool ExacontrolComponent::set_heating_program_enabled(bool on) {
  if (!this->can_transmit_("set_heating_program_enabled"))
    return false;
  // Captured 10/12: the thermostat sends no 0x38 after this one.
  this->write_register_(REG_HEATING_PROGRAM_ENABLE, {uint8_t(on ? 1 : 0)});
  return true;
}

bool ExacontrolComponent::set_constant_setpoint(float temperature) {
  if (!this->can_transmit_("set_constant_setpoint"))
    return false;
  if (std::isnan(temperature) || temperature < 5.0f || temperature > 30.0f) {
    ESP_LOGW(TAG, "set_constant_setpoint refused: %.1f C out of range 5..30", temperature);
    return false;
  }
  // Captured 10/12: no 0x38 after the constant temperature either.
  this->write_temp_(REG_CONSTANT_SETPOINT, temperature);
  return true;
}

bool ExacontrolComponent::set_program_(bool dhw, const std::string &days, const std::string &program) {
  const char *what = dhw ? "set_dhw_program" : "set_heating_program";
  if (!this->can_transmit_(what))
    return false;
  const uint8_t mask = parse_days(days);
  if (mask == 0) {
    ESP_LOGW(TAG, "%s refused: days \"%s\" not understood (examples: lundi, lun-ven, 1-5, tous)", what,
             days.c_str());
    return false;
  }
  DayProgram p;
  std::string error;
  if (!parse_day_program(program, dhw, p, error)) {
    ESP_LOGW(TAG, "%s refused: %s", what, error.c_str());
    return false;
  }
  uint8_t times[7];
  encode_day_times(p, times);
  // Like the thermostat: all the times first, then all the values.
  for (uint8_t d = 0; d < 7; d++)
    if (mask & (1 << d))
      this->write_register_((dhw ? REG_DHW_TIMES_MON : REG_HEATING_TIMES_MON) + d,
                            std::vector<uint8_t>(times, times + 7));
  for (uint8_t d = 0; d < 7; d++) {
    if (!(mask & (1 << d)))
      continue;
    if (dhw) {
      uint8_t states[7];
      encode_dhw_states(p, states);
      this->write_register_(REG_DHW_STATES_MON + d, std::vector<uint8_t>(states, states + 7));
    } else {
      uint8_t temps[14];
      encode_heating_temps(p, temps);
      this->write_register_(REG_HEATING_TEMPS_MON + d, std::vector<uint8_t>(temps, temps + 14));
    }
  }
  this->commit_();
  ESP_LOGI(TAG, "%s queued: days mask %02X, %s", what, mask, format_day(p, dhw).c_str());
  return true;
}

bool ExacontrolComponent::set_heating_program(const std::string &days, const std::string &program) {
  return this->set_program_(false, days, program);
}

bool ExacontrolComponent::set_dhw_enabled(bool on) {
  if (!this->can_transmit_("set_dhw_enabled"))
    return false;
  this->write_register_(REG_DHW_ENABLE, {uint8_t(on ? 1 : 0)});
  this->commit_();
  return true;
}

bool ExacontrolComponent::set_dhw_program_enabled(bool on) {
  if (!this->can_transmit_("set_dhw_program_enabled"))
    return false;
  this->write_register_(REG_DHW_PROGRAM_ENABLE, {uint8_t(on ? 1 : 0)});
  this->commit_();
  return true;
}

bool ExacontrolComponent::set_dhw_setpoint(float temperature) {
  if (!this->can_transmit_("set_dhw_setpoint"))
    return false;
  // Limits stored in the receiver (38 and 60 C here), or the manual's range.
  const float lo = this->get_temperature(REG_DHW_MIN).value_or(38.0f);
  const float hi = this->get_temperature(REG_DHW_MAX).value_or(60.0f);
  if (std::isnan(temperature) || temperature < lo || temperature > hi) {
    ESP_LOGW(TAG, "set_dhw_setpoint refused: %.1f C out of range %.0f..%.0f", temperature, lo, hi);
    return false;
  }
  this->write_temp_(REG_DHW_SETPOINT, temperature);
  this->commit_();
  return true;
}

bool ExacontrolComponent::set_dhw_program(const std::string &days, const std::string &program) {
  return this->set_program_(true, days, program);
}

bool ExacontrolComponent::set_vacation(const std::string &start, const std::string &end, float temperature) {
  if (!this->can_transmit_("set_vacation"))
    return false;
  uint32_t s, e;
  if (!parse_datetime_text(start, s) || !parse_datetime_text(end, e)) {
    ESP_LOGW(TAG, "set_vacation refused: dates must look like 2026-12-24 18:00");
    return false;
  }
  if (e <= s) {
    ESP_LOGW(TAG, "set_vacation refused: the end is not after the start");
    return false;
  }
  if (std::isnan(temperature) || temperature < 5.0f || temperature > 30.0f) {
    ESP_LOGW(TAG, "set_vacation refused: %.1f C out of range 5..30", temperature);
    return false;
  }
  // Order captured from the thermostat: start, enable, 0x56, end, temperature.
  this->enqueue_(make_write_minutes(this->network_id_, this->thermostat_addr_, this->receiver_addr_,
                                    REG_VACATION_START, s),
                 Await::ACK, REG_VACATION_START);
  this->write_register_(REG_VACATION_ENABLE, {1});
  this->write_register_(REG_VACATION_FLAG_56, {1});
  this->enqueue_(make_write_minutes(this->network_id_, this->thermostat_addr_, this->receiver_addr_,
                                    REG_VACATION_END, e),
                 Await::ACK, REG_VACATION_END);
  this->write_temp_(REG_VACATION_TEMP, temperature);
  ESP_LOGI(TAG, "Absence %s -> %s at %.1f C queued", format_minutes_2009(s).c_str(),
           format_minutes_2009(e).c_str(), temperature);
  return true;
}

bool ExacontrolComponent::cancel_vacation() {
  if (!this->can_transmit_("cancel_vacation"))
    return false;
  this->write_register_(REG_VACATION_ENABLE, {0});
  return true;
}

bool ExacontrolComponent::set_boiler_datetime(uint16_t year, uint8_t month, uint8_t day, uint8_t hour,
                                              uint8_t minute, uint8_t second) {
  if (!this->can_transmit_("set_boiler_datetime"))
    return false;
  if (year < 2009 || year > 2099 || month < 1 || month > 12 || day < 1 || day > 31 || hour > 23 || minute > 59 ||
      second > 59) {
    ESP_LOGW(TAG, "set_boiler_datetime refused: bad date");
    return false;
  }
  // The receiver's answer to this frame is not known yet: send it once, then read the clock.
  this->enqueue_(make_datetime_write(this->network_id_, this->thermostat_addr_, this->receiver_addr_, year, month,
                                     day, hour, minute, second),
                 Await::NOTHING, 0);
  this->enqueue_(make_datetime_request(this->network_id_, this->thermostat_addr_, this->receiver_addr_),
                 Await::DATETIME, 0);
  return true;
}

bool ExacontrolComponent::read_register(uint16_t reg) {
  if (!this->can_transmit_("read_register"))
    return false;
  this->enqueue_(make_read_request(this->network_id_, this->thermostat_addr_, this->receiver_addr_, reg), Await::READ,
                 reg);
  return true;
}

bool ExacontrolComponent::read_settings() {
  if (!this->can_transmit_("read_settings"))
    return false;
  static const uint16_t REGS[] = {REG_HEATING_PROGRAM_ENABLE, REG_HEATING_ENABLE,  REG_CONSTANT_SETPOINT,
                                  REG_OVERRIDE_ACTIVE,        REG_SETPOINT,        REG_SETPOINT_UNTIL,
                                  REG_DHW_SETPOINT,           REG_DHW_ENABLE,      REG_DHW_PROGRAM_ENABLE,
                                  REG_VACATION_ENABLE,        REG_VACATION_START,  REG_VACATION_END,
                                  REG_VACATION_TEMP,          REG_DHW_MIN,         REG_DHW_MAX};
  for (uint16_t reg : REGS)
    this->read_register(reg);
  return true;
}

}  // namespace esphome::exacontrol
