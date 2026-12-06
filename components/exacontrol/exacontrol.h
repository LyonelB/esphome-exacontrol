#pragma once

#include "esphome/core/component.h"
#include "esphome/core/defines.h"
#include "esphome/components/cc1101/cc1101.h"
#ifdef USE_SENSOR
#include "esphome/components/sensor/sensor.h"
#endif
#ifdef USE_BINARY_SENSOR
#include "esphome/components/binary_sensor/binary_sensor.h"
#endif
#ifdef USE_TEXT_SENSOR
#include "esphome/components/text_sensor/text_sensor.h"
#endif

#include "exacontrol_protocol.h"

#include <deque>
#include <vector>

namespace esphome::exacontrol {

class ExacontrolComponent : public Component, public cc1101::CC1101Listener {
 public:
  // ---- configuration
  void set_cc1101(cc1101::CC1101Component *radio) { this->radio_ = radio; }
  void set_network_id(uint32_t id) {
    this->network_id_ = id;
    this->network_known_ = true;
  }
  void set_thermostat_address(uint8_t a) { this->thermostat_addr_ = a; }
  void set_receiver_address(uint8_t a) { this->receiver_addr_ = a; }
  void set_allow_transmit(bool v) { this->allow_transmit_ = v; }

#ifdef USE_SENSOR
  void set_room_temperature_sensor(sensor::Sensor *s) { this->room_temperature_sensor_ = s; }
  void set_setpoint_sensor(sensor::Sensor *s) { this->setpoint_sensor_ = s; }
  void set_rssi_sensor(sensor::Sensor *s) { this->rssi_sensor_ = s; }
#endif
#ifdef USE_BINARY_SENSOR
  void set_override_active_binary_sensor(binary_sensor::BinarySensor *s) { this->override_active_sensor_ = s; }
  void set_receiver_link_binary_sensor(binary_sensor::BinarySensor *s) { this->receiver_link_sensor_ = s; }
#endif
#ifdef USE_TEXT_SENSOR
  void set_setpoint_until_text_sensor(text_sensor::TextSensor *s) { this->setpoint_until_sensor_ = s; }
  void set_boiler_time_text_sensor(text_sensor::TextSensor *s) { this->boiler_time_sensor_ = s; }
  void set_last_frame_text_sensor(text_sensor::TextSensor *s) { this->last_frame_sensor_ = s; }
#endif

  // ---- component
  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::DATA; }

  // ---- cc1101 listener
  void on_packet(const std::vector<uint8_t> &packet, float freq_offset, float rssi, uint8_t lqi) override;

  // ---- thermostat role (EXPERIMENTAL, needs allow_transmit: true)
  // Temporary override: setpoint `temperature` for `duration_minutes` (boiler clock).
  bool send_override(float temperature, uint32_t duration_minutes);
  // End the temporary override.
  bool cancel_override();
  // Report a room temperature to the receiver.
  bool send_room_temperature(float temperature);
  // Ask the receiver for its date/time (also refreshes the boiler clock).
  bool request_datetime();

  // ---- state for lambdas
  bool has_boiler_clock() const { return this->clock_valid_; }
  bool receiver_link_ok() const;
  uint32_t get_network_id() const { return this->network_id_; }

 protected:
  struct Pending {
    exacontrol_proto::Frame frame;
    bool expect_ack{false};
    uint16_t reg{0};
    uint8_t tries{0};
    uint32_t next_ms{0};
  };

  bool can_transmit_(const char *what);
  void enqueue_(const exacontrol_proto::Frame &frame, bool expect_ack, uint16_t reg);
  void process_queue_();
  void handle_frame_(const exacontrol_proto::Frame &f, float rssi);
  void handle_register_value_(uint16_t reg, const uint8_t *v, size_t n);
  bool boiler_minutes_(uint32_t &out) const;

  cc1101::CC1101Component *radio_{nullptr};
  uint32_t network_id_{0};
  bool network_known_{false};
  uint8_t thermostat_addr_{0x30};
  uint8_t receiver_addr_{0x15};
  bool allow_transmit_{false};

  std::deque<Pending> queue_;
  uint32_t last_receiver_ms_{0};
  bool receiver_seen_{false};

  // Boiler clock, from the last date/time answer of the receiver.
  bool clock_valid_{false};
  uint32_t clock_minutes_{0};  // minutes since 2009-01-01
  uint8_t clock_seconds_{0};
  uint32_t clock_at_ms_{0};

  uint32_t last_link_check_ms_{0};

#ifdef USE_SENSOR
  sensor::Sensor *room_temperature_sensor_{nullptr};
  sensor::Sensor *setpoint_sensor_{nullptr};
  sensor::Sensor *rssi_sensor_{nullptr};
#endif
#ifdef USE_BINARY_SENSOR
  binary_sensor::BinarySensor *override_active_sensor_{nullptr};
  binary_sensor::BinarySensor *receiver_link_sensor_{nullptr};
#endif
#ifdef USE_TEXT_SENSOR
  text_sensor::TextSensor *setpoint_until_sensor_{nullptr};
  text_sensor::TextSensor *boiler_time_sensor_{nullptr};
  text_sensor::TextSensor *last_frame_sensor_{nullptr};
#endif
};

}  // namespace esphome::exacontrol
