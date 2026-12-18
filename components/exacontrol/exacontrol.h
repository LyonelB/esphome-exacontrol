#pragma once

#include "esphome/core/component.h"
#include "esphome/core/defines.h"
#include "esphome/core/optional.h"
#include "esphome/core/preferences.h"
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
#include <string>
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
  void set_outdoor_temperature_sensor(sensor::Sensor *s) { this->outdoor_temperature_sensor_ = s; }
  void set_outdoor_link_sensor(sensor::Sensor *s) { this->outdoor_link_sensor_ = s; }
  void set_constant_setpoint_sensor(sensor::Sensor *s) { this->constant_setpoint_sensor_ = s; }
  void set_dhw_setpoint_sensor(sensor::Sensor *s) { this->dhw_setpoint_sensor_ = s; }
  void set_vacation_temperature_sensor(sensor::Sensor *s) { this->vacation_temperature_sensor_ = s; }
#endif
#ifdef USE_BINARY_SENSOR
  void set_override_active_binary_sensor(binary_sensor::BinarySensor *s) { this->override_active_sensor_ = s; }
  void set_receiver_link_binary_sensor(binary_sensor::BinarySensor *s) { this->receiver_link_sensor_ = s; }
  void set_heating_enabled_binary_sensor(binary_sensor::BinarySensor *s) { this->heating_enabled_sensor_ = s; }
  void set_heating_program_enabled_binary_sensor(binary_sensor::BinarySensor *s) {
    this->heating_program_enabled_sensor_ = s;
  }
  void set_dhw_enabled_binary_sensor(binary_sensor::BinarySensor *s) { this->dhw_enabled_sensor_ = s; }
  void set_dhw_program_enabled_binary_sensor(binary_sensor::BinarySensor *s) {
    this->dhw_program_enabled_sensor_ = s;
  }
  void set_vacation_active_binary_sensor(binary_sensor::BinarySensor *s) { this->vacation_active_sensor_ = s; }
#endif
#ifdef USE_TEXT_SENSOR
  void set_setpoint_until_text_sensor(text_sensor::TextSensor *s) { this->setpoint_until_sensor_ = s; }
  void set_boiler_time_text_sensor(text_sensor::TextSensor *s) { this->boiler_time_sensor_ = s; }
  void set_last_frame_text_sensor(text_sensor::TextSensor *s) { this->last_frame_sensor_ = s; }
  void set_raw_frame_text_sensor(text_sensor::TextSensor *s) { this->raw_frame_sensor_ = s; }
  void set_heating_program_text_sensor(uint8_t day, text_sensor::TextSensor *s) {
    if (day < 7)
      this->heating_program_sensor_[day] = s;
  }
  void set_dhw_program_text_sensor(uint8_t day, text_sensor::TextSensor *s) {
    if (day < 7)
      this->dhw_program_sensor_[day] = s;
  }
  void set_vacation_start_text_sensor(text_sensor::TextSensor *s) { this->vacation_start_sensor_ = s; }
  void set_vacation_end_text_sensor(text_sensor::TextSensor *s) { this->vacation_end_sensor_ = s; }
#endif

  // ---- component
  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::DATA; }

  // ---- cc1101 listener
  void on_packet(const std::vector<uint8_t> &packet, float freq_offset, float rssi, uint8_t lqi) override;

  // ---- thermostat role (EXPERIMENTAL, needs allow_transmit: true)
  // Every change is sent like the real thermostat does, and retried until the receiver
  // acknowledges it. Functions return false when the request is refused (see the logs).

  // Ask the receiver for its date/time (also refreshes the boiler clock). Needed before overrides.
  bool request_datetime();
  // Report a room temperature to the receiver.
  bool send_room_temperature(float temperature);
  // Temporary override ("MODIF TEMPOR."): `temperature` for `duration_minutes` (boiler clock).
  bool send_override(float temperature, uint32_t duration_minutes);
  // Temporary override until the next hour:minute on the boiler clock.
  bool send_override_until(float temperature, uint8_t hour, uint8_t minute);
  // End the temporary override.
  bool cancel_override();

  // Menu CHAUFFAGE
  bool set_heating_enabled(bool on);
  bool set_heating_program_enabled(bool on);
  // Constant temperature used when the programme is OFF.
  bool set_constant_setpoint(float temperature);
  // days: "lundi", "lun-ven", "1-5", "tous"... program: "00:00 17, 07:50 19, 22:30 17".
  bool set_heating_program(const std::string &days, const std::string &program);

  // Menu EAU CHAUDE
  bool set_dhw_enabled(bool on);
  bool set_dhw_program_enabled(bool on);
  bool set_dhw_setpoint(float temperature);
  // program: "00:00 off, 06:00 on, 22:00 off".
  bool set_dhw_program(const std::string &days, const std::string &program);

  // Menu ABSENCE: start/end as "2026-12-24 18:00".
  bool set_vacation(const std::string &start, const std::string &end, float temperature);
  bool cancel_vacation();

  // Menu PARAMETRES > Date/Heure: set the receiver (boiler) clock.
  bool set_boiler_datetime(uint16_t year, uint8_t month, uint8_t day, uint8_t hour, uint8_t minute,
                           uint8_t second = 0);

  // Read back one register from the receiver (EXPERIMENTAL, values of 1 to 4 bytes only).
  bool read_register(uint16_t reg);
  // Read back the main settings (heating, hot water, absence, override).
  bool read_settings();

  // ---- state for lambdas (values as last seen on the radio, kept across reboots)
  bool has_boiler_clock() const { return this->clock_valid_; }
  // Boiler clock, minutes since 00:00 (-1 if unknown).
  int boiler_minute_of_day() const {
    uint32_t m;
    return this->boiler_minutes_(m) ? int(m % 1440u) : -1;
  }
  bool receiver_link_ok() const;
  bool is_transmit_allowed() const { return this->allow_transmit_; }
  bool is_busy() const { return !this->queue_.empty(); }
  uint32_t get_network_id() const { return this->network_id_; }
  optional<bool> get_flag(uint16_t reg) const;
  optional<float> get_temperature(uint16_t reg) const;
  // Text of a day programme (day 0 = Monday), empty if not received yet.
  std::string get_day_program(bool dhw, uint8_t day) const;

 protected:
  enum class Await : uint8_t { ACK, DATETIME, READ, NOTHING };
  struct Pending {
    exacontrol_proto::Frame frame;
    Await await{Await::ACK};
    uint16_t reg{0};
    uint8_t tries{0};
    uint32_t next_ms{0};
  };

  bool can_transmit_(const char *what);
  void enqueue_(const exacontrol_proto::Frame &frame, Await await, uint16_t reg);
  void write_register_(uint16_t reg, const std::vector<uint8_t> &value);
  void write_temp_(uint16_t reg, float t);
  void commit_();
  bool set_program_(bool dhw, const std::string &days, const std::string &program);
  void process_queue_();
  void handle_frame_(const exacontrol_proto::Frame &f, float rssi);
  void handle_register_value_(uint16_t reg, const uint8_t *v, size_t n);
  void publish_register_(uint16_t reg);
  void publish_all_();
  void schedule_save_();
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

  exacontrol_proto::RegisterStore store_{};
  ESPPreferenceObject pref_;

#ifdef USE_SENSOR
  sensor::Sensor *room_temperature_sensor_{nullptr};
  sensor::Sensor *setpoint_sensor_{nullptr};
  sensor::Sensor *rssi_sensor_{nullptr};
  sensor::Sensor *outdoor_temperature_sensor_{nullptr};
  sensor::Sensor *outdoor_link_sensor_{nullptr};
  sensor::Sensor *constant_setpoint_sensor_{nullptr};
  sensor::Sensor *dhw_setpoint_sensor_{nullptr};
  sensor::Sensor *vacation_temperature_sensor_{nullptr};
#endif
#ifdef USE_BINARY_SENSOR
  binary_sensor::BinarySensor *override_active_sensor_{nullptr};
  binary_sensor::BinarySensor *receiver_link_sensor_{nullptr};
  binary_sensor::BinarySensor *heating_enabled_sensor_{nullptr};
  binary_sensor::BinarySensor *heating_program_enabled_sensor_{nullptr};
  binary_sensor::BinarySensor *dhw_enabled_sensor_{nullptr};
  binary_sensor::BinarySensor *dhw_program_enabled_sensor_{nullptr};
  binary_sensor::BinarySensor *vacation_active_sensor_{nullptr};
#endif
#ifdef USE_TEXT_SENSOR
  text_sensor::TextSensor *setpoint_until_sensor_{nullptr};
  text_sensor::TextSensor *boiler_time_sensor_{nullptr};
  text_sensor::TextSensor *last_frame_sensor_{nullptr};
  text_sensor::TextSensor *raw_frame_sensor_{nullptr};
  std::deque<std::string> raw_queue_;
  uint32_t last_raw_publish_ms_{0};
  text_sensor::TextSensor *heating_program_sensor_[7]{};
  text_sensor::TextSensor *dhw_program_sensor_[7]{};
  text_sensor::TextSensor *vacation_start_sensor_{nullptr};
  text_sensor::TextSensor *vacation_end_sensor_{nullptr};
#endif
};

}  // namespace esphome::exacontrol
