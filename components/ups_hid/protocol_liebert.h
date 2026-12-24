#pragma once

#include "ups_hid.h"
#include "data_composite.h"
#include "data_device.h"

namespace esphome {
namespace ups_hid {

/**
 * Phoenixtec/Liebert HID protocol implementation
 *
 * Supports HID Power Device UPS devices with the report layout used by
 * NUT's liebert-hid subdriver, in particular the Santak Orando S2200 Pro
 * (USB 06da:ffff). Status bits are one-byte flags rather than a bitfield.
 */
class LiebertHidProtocol : public UpsProtocolBase {
 public:
  explicit LiebertHidProtocol(UpsHidComponent *parent) : UpsProtocolBase(parent) {}
  ~LiebertHidProtocol() override = default;

  DeviceInfo::DetectedProtocol get_protocol_type() const override {
    return DeviceInfo::PROTOCOL_LIEBERT_HID;
  }
  std::string get_protocol_name() const override { return "Phoenixtec/Liebert HID"; }

  bool detect() override;
  bool initialize() override;
  bool read_data(UpsData &data) override;

  bool beeper_enable() override;
  bool beeper_disable() override;
  bool beeper_mute() override;

  bool start_battery_test_quick() override;
  bool start_battery_test_deep() override;
  bool stop_battery_test() override;

  bool set_shutdown_delay(int seconds) override;
  bool set_start_delay(int seconds) override;

  bool read_timer_data(UpsData &data) override;

 private:
  bool read_report(uint8_t report_id, uint8_t *buffer, size_t &buffer_len);
  bool read_feature_report(uint8_t report_id, uint8_t *buffer, size_t &buffer_len);
  bool write_feature_report(uint8_t report_id, const uint8_t *payload, size_t payload_len);
  bool read_string_indexed(uint8_t index, std::string &result);
  void read_device_strings(UpsData &data);
  void parse_status(const uint8_t *buffer, size_t len, UpsData &data);
  void parse_battery(const uint8_t *buffer, size_t len, UpsData &data);
  void parse_load_voltage(const uint8_t *buffer, size_t len, UpsData &data);
  void parse_frequency_voltage(const uint8_t *buffer, size_t len, UpsData &data);
  bool read_delay_value(uint8_t report_id, int &raw_value);
  void apply_delay_value(bool is_start, int raw_value, UpsData &data);
  static void set_beeper_status(UpsData &data, uint8_t value);
  static void set_test_result(UpsData &data, uint8_t value);

  bool device_strings_loaded_{false};
  std::string cached_manufacturer_;
  std::string cached_model_;
  std::string cached_serial_;
  std::string cached_battery_type_;

  static constexpr uint16_t LIEBERT_VENDOR_ID = 0x06DA;
  static constexpr uint16_t LIEBERT_PRODUCT_ID = 0xFFFF;

  static constexpr uint8_t REPORT_ID_STATUS = 0x01;
  static constexpr uint8_t REPORT_ID_BATTERY = 0x06;
  static constexpr uint8_t REPORT_ID_LOAD_VOLTAGE = 0x07;
  static constexpr uint8_t REPORT_ID_DELAY_SHUTDOWN = 0x09;
  static constexpr uint8_t REPORT_ID_DELAY_START = 0x0A;
  static constexpr uint8_t REPORT_ID_CAPACITY = 0x0B;
  static constexpr uint8_t REPORT_ID_DEVICE_INFO = 0x10;
  static constexpr uint8_t REPORT_ID_BEEPER = 0x13;
  static constexpr uint8_t REPORT_ID_TEST = 0x24;
  static constexpr uint8_t REPORT_ID_VOLTAGE = 0x31;
  static constexpr uint8_t REPORT_ID_CONFIG_FREQUENCY = 0x36;
  static constexpr uint8_t REPORT_ID_FREQUENCY_VOLTAGE = 0x42;
  static constexpr uint8_t REPORT_ID_CONFIG_VOLTAGE = 0x72;
  static constexpr uint8_t REPORT_ID_CONFIG_APPARENT_POWER = 0x74;

  static constexpr int DEFAULT_SHUTDOWN_DELAY = 20;
  static constexpr int DEFAULT_START_DELAY = 30;
};

}  // namespace ups_hid
}  // namespace esphome
