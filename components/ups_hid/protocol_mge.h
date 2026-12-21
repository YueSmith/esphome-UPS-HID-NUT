#pragma once

#include "ups_hid.h"
#include "data_composite.h"
#include "data_device.h"

namespace esphome {
namespace ups_hid {

/**
 * MGE HID protocol implementation
 *
 * Supports MGE/Eaton-style HID UPS devices, in particular the SANTAK
 * TG-BOX 850 (USB 0463:ffff). Report layout follows the USB HID Power
 * Device Class descriptor exposed by the device and the mappings used by
 * NUT's mge-hid subdriver.
 */
class MgeHidProtocol : public UpsProtocolBase {
 public:
  explicit MgeHidProtocol(UpsHidComponent *parent) : UpsProtocolBase(parent) {}
  ~MgeHidProtocol() override = default;

  DeviceInfo::DetectedProtocol get_protocol_type() const override {
    return DeviceInfo::PROTOCOL_MGE_HID;
  }
  std::string get_protocol_name() const override { return "MGE HID"; }

  bool detect() override;
  bool initialize() override;
  bool read_data(UpsData &data) override;

  bool beeper_enable() override;
  bool beeper_disable() override;
  bool beeper_mute() override;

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
  void parse_load(const uint8_t *buffer, size_t len, UpsData &data);
  void parse_voltage(const uint8_t *buffer, size_t len, UpsData &data);
  void parse_config(const uint8_t *buffer, size_t len, UpsData &data);
  bool read_delay_value(uint8_t report_id, int &raw_value);
  void apply_delay_value(bool is_start, int raw_value, UpsData &data);
  static void set_beeper_status(UpsData &data, uint8_t value);

  static constexpr uint16_t MGE_VENDOR_ID = 0x0463;
  static constexpr uint16_t MGE_PRODUCT_ID = 0xFFFF;

  static constexpr uint8_t REPORT_ID_STATUS = 0x01;
  static constexpr uint8_t REPORT_ID_BATTERY = 0x06;
  static constexpr uint8_t REPORT_ID_LOAD = 0x07;
  static constexpr uint8_t REPORT_ID_CHARGE_LOW = 0x08;
  static constexpr uint8_t REPORT_ID_DELAY_SHUTDOWN = 0x09;
  static constexpr uint8_t REPORT_ID_DELAY_START = 0x0A;
  static constexpr uint8_t REPORT_ID_CONFIG_POWER_FREQ = 0x0D;
  static constexpr uint8_t REPORT_ID_VOLTAGE = 0x0E;
  static constexpr uint8_t REPORT_ID_DEVICE_INFO = 0x10;
  static constexpr uint8_t REPORT_ID_CONFIG_VOLTAGE = 0x12;
  static constexpr uint8_t REPORT_ID_HIGH_TRANSFER = 0x13;
  static constexpr uint8_t REPORT_ID_LOW_TRANSFER = 0x14;
  static constexpr uint8_t REPORT_ID_BEEPER = 0x1F;

  static constexpr int DEFAULT_SHUTDOWN_DELAY = 20;
  static constexpr int DEFAULT_START_DELAY = 30;
};

}  // namespace ups_hid
}  // namespace esphome
