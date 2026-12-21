#include "protocol_mge.h"
#include "ups_hid.h"
#include "constants_hid.h"
#include "constants_ups.h"
#include "protocol_factory.h"
#include "esphome/core/log.h"
#include <cmath>
#include <cstring>

namespace esphome {
namespace ups_hid {

static const char *const MGE_TAG = "ups_hid.mge";

bool MgeHidProtocol::read_feature_report(uint8_t report_id, uint8_t *buffer, size_t &buffer_len) {
  if (!parent_->is_connected()) {
    return false;
  }
  buffer_len = limits::MAX_HID_REPORT_SIZE;
  memset(buffer, 0, buffer_len);
  esp_err_t ret = parent_->hid_get_report(HID_REPORT_TYPE_FEATURE, report_id, buffer, &buffer_len,
                                          parent_->get_protocol_timeout());
  return ret == ESP_OK && buffer_len >= 2;
}

bool MgeHidProtocol::read_report(uint8_t report_id, uint8_t *buffer, size_t &buffer_len) {
  if (read_feature_report(report_id, buffer, buffer_len)) {
    return true;
  }
  if (!parent_->is_connected()) {
    return false;
  }
  buffer_len = limits::MAX_HID_REPORT_SIZE;
  memset(buffer, 0, buffer_len);
  esp_err_t ret = parent_->hid_get_report(HID_REPORT_TYPE_INPUT, report_id, buffer, &buffer_len,
                                          parent_->get_protocol_timeout());
  return ret == ESP_OK && buffer_len >= 2;
}

bool MgeHidProtocol::write_feature_report(uint8_t report_id, const uint8_t *payload, size_t payload_len) {
  if (!parent_->is_connected()) {
    return false;
  }
  uint8_t data[16] = {0};
  if (payload_len + 1 > sizeof(data)) {
    return false;
  }
  data[0] = report_id;
  if (payload_len > 0) {
    memcpy(&data[1], payload, payload_len);
  }
  esp_err_t ret = parent_->hid_set_report(HID_REPORT_TYPE_FEATURE, report_id, data, payload_len + 1,
                                          parent_->get_protocol_timeout());
  return ret == ESP_OK;
}

bool MgeHidProtocol::detect() {
  if (parent_->get_vendor_id() != MGE_VENDOR_ID || parent_->get_product_id() != MGE_PRODUCT_ID) {
    return false;
  }
  uint8_t buffer[limits::MAX_HID_REPORT_SIZE];
  size_t len = sizeof(buffer);
  if (read_feature_report(REPORT_ID_BATTERY, buffer, len) && len >= 3) {
    ESP_LOGI(MGE_TAG, "Detected MGE HID UPS (vid=0x%04X pid=0x%04X)", MGE_VENDOR_ID, MGE_PRODUCT_ID);
    return true;
  }
  len = sizeof(buffer);
  if (read_feature_report(REPORT_ID_STATUS, buffer, len) && len >= 2) {
    ESP_LOGI(MGE_TAG, "Detected MGE HID UPS from status report");
    return true;
  }
  return false;
}

bool MgeHidProtocol::initialize() {
  ESP_LOGD(MGE_TAG, "Initializing MGE HID protocol");
  return true;
}

bool MgeHidProtocol::read_string_indexed(uint8_t index, std::string &result) {
  result.clear();
  if (index == 0) {
    return false;
  }
  esp_err_t ret = parent_->usb_get_string_descriptor(index, result);
  return ret == ESP_OK && !result.empty();
}

void MgeHidProtocol::read_device_strings(UpsData &data) {
  uint8_t chem_idx = 0;
  uint8_t mfr_idx = 1;
  uint8_t product_idx = 3;
  uint8_t serial_idx = 4;

  uint8_t info[limits::MAX_HID_REPORT_SIZE];
  size_t len = sizeof(info);
  if (read_feature_report(REPORT_ID_DEVICE_INFO, info, len) && len >= 7) {
    chem_idx = info[1];
    if (info[2] != 0) mfr_idx = info[2];
    if (info[4] != 0) product_idx = info[4];
    if (info[6] != 0) serial_idx = info[6];
  }

  std::string value;
  if (read_string_indexed(mfr_idx, value)) {
    data.device.manufacturer = value;
  }
  if (read_string_indexed(product_idx, value)) {
    data.device.model = value;
  } else if (product_idx != 2 && read_string_indexed(2, value)) {
    data.device.model = value;
  }
  if (read_string_indexed(serial_idx, value)) {
    data.device.serial_number = value;
  } else if (serial_idx != 3 && read_string_indexed(3, value)) {
    data.device.serial_number = value;
  }
  if (read_string_indexed(chem_idx, value)) {
    data.battery.type = value;
  }
}

void MgeHidProtocol::parse_status(const uint8_t *buffer, size_t len, UpsData &data) {
  if (len < 2) {
    return;
  }
  uint8_t status = buffer[1];
  bool ac_present = (status & 0x01) != 0;
  bool below_capacity = (status & 0x02) != 0;
  bool charging = (status & 0x04) != 0;
  bool communication_lost = (status & 0x08) != 0;
  bool discharging = (status & 0x10) != 0;
  bool good = (status & 0x20) != 0;
  bool internal_failure = (status & 0x40) != 0;
  bool need_replacement = (status & 0x80) != 0;
  bool overload = len >= 3 && buffer[2] != 0;
  bool shutdown_imminent = len >= 4 && buffer[3] != 0;

  data.power.ac_present = ac_present ? 1 : 0;
  data.power.overload = overload ? 1 : 0;
  data.power.internal_failure = internal_failure ? 1 : 0;
  data.battery.charging = charging ? 1 : 0;
  data.battery.discharging = discharging ? 1 : 0;
  data.battery.below_capacity_limit = below_capacity ? 1 : 0;
  data.battery.shutdown_imminent = shutdown_imminent ? 1 : 0;
  data.battery.need_replacement = need_replacement ? 1 : 0;

  if (ac_present && !discharging) {
    data.power.status = status::ONLINE;
  } else {
    data.power.status = status::ON_BATTERY;
  }
  if (overload) {
    data.power.status += " - Overload";
  }

  if (charging) {
    data.battery.status = battery_status::CHARGING;
  } else if (discharging) {
    data.battery.status = battery_status::DISCHARGING;
  } else {
    data.battery.status = battery_status::NORMAL;
  }
  if (below_capacity || shutdown_imminent) {
    data.battery.status += " - Low";
  }
  if (need_replacement) {
    data.battery.status += " - Replace Battery";
  }
  if (internal_failure) {
    data.battery.status += " - Internal Failure";
  }

  if (communication_lost) {
    data.power.status += " - Communication Lost";
  }
  if (!good) {
    ESP_LOGD(MGE_TAG, "MGE status reports Good=0");
  }
}

void MgeHidProtocol::parse_battery(const uint8_t *buffer, size_t len, UpsData &data) {
  if (len < 2) {
    return;
  }
  if (buffer[1] <= 100) {
    data.battery.level = static_cast<float>(buffer[1]);
  }
  if (len >= 6) {
    uint32_t runtime_s = static_cast<uint32_t>(buffer[2]) |
                         (static_cast<uint32_t>(buffer[3]) << 8) |
                         (static_cast<uint32_t>(buffer[4]) << 16) |
                         (static_cast<uint32_t>(buffer[5]) << 24);
    if (runtime_s > 0 && runtime_s < 0x7FFFFFFFUL) {
      data.battery.runtime_minutes = static_cast<float>(runtime_s) / 60.0f;
    }
  }
}

void MgeHidProtocol::parse_load(const uint8_t *buffer, size_t len, UpsData &data) {
  // Report 0x07 layout: [ID, vendor, vendor, vendor, vendor, vendor, PercentLoad, vendor]
  if (len >= 7 && buffer[6] <= 100) {
    data.power.load_percent = static_cast<float>(buffer[6]);
  }
}

void MgeHidProtocol::parse_voltage(const uint8_t *buffer, size_t len, UpsData &data) {
  if (len < 3) {
    return;
  }
  uint16_t voltage = static_cast<uint16_t>(buffer[1]) | (static_cast<uint16_t>(buffer[2]) << 8);
  if (voltage >= static_cast<uint16_t>(voltage::MIN_VALID_VOLTAGE) &&
      voltage <= static_cast<uint16_t>(voltage::MAX_VALID_VOLTAGE)) {
    data.power.output_voltage = static_cast<float>(voltage);
  }
}

void MgeHidProtocol::parse_config(const uint8_t *buffer, size_t len, UpsData &data) {
  if (len >= 3) {
    uint16_t apparent = static_cast<uint16_t>(buffer[1]) | (static_cast<uint16_t>(buffer[2]) << 8);
    if (apparent > 0 && apparent < 10000) {
      data.power.apparent_power_nominal = static_cast<float>(apparent);
    }
  }
}

void MgeHidProtocol::apply_delay_value(bool is_start, int raw_value, UpsData &data) {
  if (raw_value >= 0) {
    if (is_start) {
      data.config.delay_start = static_cast<int16_t>(raw_value);
      data.test.timer_start = static_cast<int16_t>(raw_value);
    } else {
      data.config.delay_shutdown = static_cast<int16_t>(raw_value);
      data.test.timer_shutdown = static_cast<int16_t>(raw_value);
    }
  } else {
    if (is_start) {
      data.config.delay_start = DEFAULT_START_DELAY;
      data.test.timer_start = -1;
    } else {
      data.config.delay_shutdown = DEFAULT_SHUTDOWN_DELAY;
      data.test.timer_shutdown = -1;
    }
  }
}

bool MgeHidProtocol::read_delay_value(uint8_t report_id, int &raw_value) {
  uint8_t buffer[limits::MAX_HID_REPORT_SIZE];
  size_t len = sizeof(buffer);
  if (!read_feature_report(report_id, buffer, len) || len < 5) {
    return false;
  }
  int32_t value = static_cast<int32_t>(static_cast<uint32_t>(buffer[1]) |
                                       (static_cast<uint32_t>(buffer[2]) << 8) |
                                       (static_cast<uint32_t>(buffer[3]) << 16) |
                                       (static_cast<uint32_t>(buffer[4]) << 24));
  raw_value = value;
  return true;
}

void MgeHidProtocol::set_beeper_status(UpsData &data, uint8_t value) {
  const char *status_text = "unknown";
  switch (value) {
    case 1:
      status_text = "disabled";
      break;
    case 2:
      status_text = "enabled";
      break;
    case 3:
      status_text = "muted";
      break;
    default:
      break;
  }
  data.config.parse_beeper_status(status_text);
  data.config.audible_alarm_enabled = (value == 2);
}

bool MgeHidProtocol::read_data(UpsData &data) {
  bool success = false;
  data.device.detected_protocol = DeviceInfo::PROTOCOL_MGE_HID;

  uint8_t buffer[limits::MAX_HID_REPORT_SIZE];
  size_t len = sizeof(buffer);
  if (read_report(REPORT_ID_STATUS, buffer, len)) {
    parse_status(buffer, len, data);
    success = true;
  }

  len = sizeof(buffer);
  if (read_report(REPORT_ID_BATTERY, buffer, len)) {
    parse_battery(buffer, len, data);
    success = true;
  }

  len = sizeof(buffer);
  if (read_feature_report(REPORT_ID_LOAD, buffer, len)) {
    parse_load(buffer, len, data);
    success = true;
  }

  len = sizeof(buffer);
  if (read_feature_report(REPORT_ID_VOLTAGE, buffer, len)) {
    parse_voltage(buffer, len, data);
    success = true;
  }

  len = sizeof(buffer);
  if (read_feature_report(REPORT_ID_CONFIG_POWER_FREQ, buffer, len)) {
    parse_config(buffer, len, data);
    success = true;
  }

  len = sizeof(buffer);
  if (read_feature_report(REPORT_ID_CONFIG_VOLTAGE, buffer, len) && len >= 2) {
    if (buffer[1] >= 80) {
      data.power.output_voltage_nominal = static_cast<float>(buffer[1]);
    }
    success = true;
  }

  len = sizeof(buffer);
  if (read_feature_report(REPORT_ID_HIGH_TRANSFER, buffer, len) && len >= 3) {
    uint16_t high = static_cast<uint16_t>(buffer[1]) | (static_cast<uint16_t>(buffer[2]) << 8);
    if (high >= 80 && high <= 300) {
      data.power.input_transfer_high = static_cast<float>(high);
    }
    success = true;
  }

  len = sizeof(buffer);
  if (read_feature_report(REPORT_ID_LOW_TRANSFER, buffer, len) && len >= 2) {
    if (buffer[1] >= 80) {
      data.power.input_transfer_low = static_cast<float>(buffer[1]);
    }
    success = true;
  }

  len = sizeof(buffer);
  if (read_feature_report(REPORT_ID_CHARGE_LOW, buffer, len) && len >= 2 && buffer[1] <= 100) {
    data.battery.charge_low = static_cast<float>(buffer[1]);
    success = true;
  }

  len = sizeof(buffer);
  if (read_feature_report(REPORT_ID_BEEPER, buffer, len) && len >= 2) {
    set_beeper_status(data, buffer[1]);
    success = true;
  }

  int raw_delay = 0;
  if (read_delay_value(REPORT_ID_DELAY_SHUTDOWN, raw_delay)) {
    apply_delay_value(false, raw_delay, data);
    success = true;
  }
  if (read_delay_value(REPORT_ID_DELAY_START, raw_delay)) {
    apply_delay_value(true, raw_delay, data);
    success = true;
  }

  read_device_strings(data);
  if (data.device.model == "SANTAK TG-BOX" && !std::isnan(data.power.apparent_power_nominal)) {
    data.device.model += " " + std::to_string(static_cast<int>(data.power.apparent_power_nominal));
  }
  return success;
}

bool MgeHidProtocol::beeper_enable() {
  uint8_t value = 2;
  return write_feature_report(REPORT_ID_BEEPER, &value, 1);
}

bool MgeHidProtocol::beeper_disable() {
  uint8_t value = 1;
  return write_feature_report(REPORT_ID_BEEPER, &value, 1);
}

bool MgeHidProtocol::beeper_mute() {
  uint8_t value = 3;
  return write_feature_report(REPORT_ID_BEEPER, &value, 1);
}

bool MgeHidProtocol::set_shutdown_delay(int seconds) {
  if (seconds < 0 || seconds > 7200) {
    return false;
  }
  uint32_t raw = static_cast<uint32_t>(seconds);
  uint8_t payload[4] = {
      static_cast<uint8_t>(raw & 0xFF),
      static_cast<uint8_t>((raw >> 8) & 0xFF),
      static_cast<uint8_t>((raw >> 16) & 0xFF),
      static_cast<uint8_t>((raw >> 24) & 0xFF),
  };
  return write_feature_report(REPORT_ID_DELAY_SHUTDOWN, payload, sizeof(payload));
}

bool MgeHidProtocol::set_start_delay(int seconds) {
  if (seconds < 0 || seconds > 7200) {
    return false;
  }
  uint32_t raw = static_cast<uint32_t>(seconds);
  uint8_t payload[4] = {
      static_cast<uint8_t>(raw & 0xFF),
      static_cast<uint8_t>((raw >> 8) & 0xFF),
      static_cast<uint8_t>((raw >> 16) & 0xFF),
      static_cast<uint8_t>((raw >> 24) & 0xFF),
  };
  return write_feature_report(REPORT_ID_DELAY_START, payload, sizeof(payload));
}

bool MgeHidProtocol::read_timer_data(UpsData &data) {
  bool updated = false;
  int raw = 0;
  if (read_delay_value(REPORT_ID_DELAY_SHUTDOWN, raw)) {
    apply_delay_value(false, raw, data);
    updated = true;
  }
  if (read_delay_value(REPORT_ID_DELAY_START, raw)) {
    apply_delay_value(true, raw, data);
    updated = true;
  }
  return updated;
}

}  // namespace ups_hid
}  // namespace esphome

#include "protocol_factory.h"

namespace esphome {
namespace ups_hid {

std::unique_ptr<UpsProtocolBase> create_mge_protocol(UpsHidComponent *parent) {
  return std::make_unique<MgeHidProtocol>(parent);
}

}  // namespace ups_hid
}  // namespace esphome
