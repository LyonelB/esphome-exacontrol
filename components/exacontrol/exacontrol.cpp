#include "exacontrol.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome::exacontrol {

using namespace exacontrol_proto;

static const char *const TAG = "exacontrol";

// The thermostat exchanges with the receiver every 10 minutes.
static const uint32_t LINK_TIMEOUT_MS = 25 * 60 * 1000;
static const uint32_t ACK_TIMEOUT_MS = 1500;
static const uint8_t MAX_TRIES = 4;

void ExacontrolComponent::setup() {
  if (this->radio_ == nullptr) {
    ESP_LOGE(TAG, "No cc1101 component");
    this->mark_failed();
    return;
  }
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
  this->process_queue_();
}

// ------------------------------------------------------------------ reception

void ExacontrolComponent::on_packet(const std::vector<uint8_t> &packet, float freq_offset, float rssi, uint8_t lqi) {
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
    if (!this->queue_.empty() && this->queue_.front().expect_ack && this->queue_.front().reg == reg &&
        this->queue_.front().tries > 0) {
      ESP_LOGI(TAG, "Receiver acknowledged register 0x%04X", reg);
      this->queue_.pop_front();
    }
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
    if (!this->queue_.empty() && this->queue_.front().frame.sb == SB_DATETIME && this->queue_.front().tries > 0)
      this->queue_.pop_front();
    return;
  }
}

void ExacontrolComponent::handle_register_value_(uint16_t reg, const uint8_t *v, size_t n) {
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

void ExacontrolComponent::enqueue_(const Frame &frame, bool expect_ack, uint16_t reg) {
  Pending p;
  p.frame = frame;
  p.expect_ack = expect_ack;
  p.reg = reg;
  p.next_ms = millis();
  this->queue_.push_back(p);
}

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
  p.tries++;
  p.next_ms = now + ACK_TIMEOUT_MS + (p.tries * 250);
}

bool ExacontrolComponent::send_override(float temperature, uint32_t duration_minutes) {
  if (!this->can_transmit_("send_override"))
    return false;
  uint32_t now_min;
  if (!this->boiler_minutes_(now_min)) {
    ESP_LOGW(TAG, "send_override refused: boiler clock unknown yet (call request_datetime first)");
    return false;
  }
  if (temperature < 5.0f || temperature > 30.0f) {
    ESP_LOGW(TAG, "send_override refused: %.1f C out of range 5..30", temperature);
    return false;
  }
  const uint32_t until = now_min + duration_minutes;
  // Same order as the real thermostat: setpoint, active flag, end time, register 0x38.
  this->enqueue_(make_write_temp(this->network_id_, this->thermostat_addr_, this->receiver_addr_, REG_SETPOINT,
                                 temperature),
                 true, REG_SETPOINT);
  this->enqueue_(make_write(this->network_id_, this->thermostat_addr_, this->receiver_addr_, REG_OVERRIDE_ACTIVE, {1}),
                 true, REG_OVERRIDE_ACTIVE);
  this->enqueue_(make_write_minutes(this->network_id_, this->thermostat_addr_, this->receiver_addr_,
                                    REG_SETPOINT_UNTIL, until),
                 true, REG_SETPOINT_UNTIL);
  this->enqueue_(make_write(this->network_id_, this->thermostat_addr_, this->receiver_addr_, REG_UNKNOWN_38, {0}),
                 true, REG_UNKNOWN_38);
  ESP_LOGI(TAG, "Override %.1f C until %s queued", temperature, format_minutes_2009(until).c_str());
  return true;
}

bool ExacontrolComponent::cancel_override() {
  if (!this->can_transmit_("cancel_override"))
    return false;
  this->enqueue_(make_write(this->network_id_, this->thermostat_addr_, this->receiver_addr_, REG_OVERRIDE_ACTIVE, {0}),
                 true, REG_OVERRIDE_ACTIVE);
  this->enqueue_(make_write(this->network_id_, this->thermostat_addr_, this->receiver_addr_, REG_UNKNOWN_38, {0}),
                 true, REG_UNKNOWN_38);
  return true;
}

bool ExacontrolComponent::send_room_temperature(float temperature) {
  if (!this->can_transmit_("send_room_temperature"))
    return false;
  uint8_t lo, hi;
  encode_temp(temperature, lo, hi);
  this->enqueue_(
      make_write(this->network_id_, this->thermostat_addr_, this->receiver_addr_, REG_ROOM_TEMP, {lo, hi, 0x00}), true,
      REG_ROOM_TEMP);
  return true;
}

bool ExacontrolComponent::request_datetime() {
  if (!this->can_transmit_("request_datetime"))
    return false;
  // Retried until the date/time answer arrives (handled in handle_frame_).
  this->enqueue_(make_datetime_request(this->network_id_, this->thermostat_addr_, this->receiver_addr_), false, 0);
  return true;
}

}  // namespace esphome::exacontrol
