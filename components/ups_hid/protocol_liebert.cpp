#include "protocol_liebert.h"
#include "ups_hid.h"
#include "constants_hid.h"
#include "constants_ups.h"
#include "protocol_factory.h"
#include "esphome/core/log.h"
#include <cmath>
#include <cstring>

namespace esphome {
namespace ups_hid {

static const char *const LIEBERT_TAG = "ups_hid.liebert";

// Total HID report size including the Report ID byte, from the device's
// report descriptor. The UPS firmware expects GET_REPORT to ask for exactly
// the declared report length.
static size_t liebert_report_size(uint8_t report_id) {
  switch (report_id) {
    case 0x01: return 8;  // status (7 x uint8 flags)
    case 0x06: return 4;  // battery (charge uint8 + runtime uint16)
    case 0x07: return 4;  // load uint8 + battery voltage uint16
    case 0x09: return 5;  // delay before shutdown (uint32)
    case 0x0A: return 5;  // delay before startup (uint32)
    case 0x0B: return 5;  // capacity info (4 x uint8)
    case 0x10: return 6;  // device info string indices (5 x uint8)
    case 0x13: return 2;  // audible alarm control
    case 0x24: return 2;  // battery test
    case 0x31: return 3;  // input voltage (uint16)
    case 0x42: return 5;  // output frequency + output voltage (2 x uint16)
    case 0x72: return 2;  // nominal output voltage (uint8)
    case 0x74: return 3;  // nominal apparent power (uint16)
    default: return limits::MAX_HID_REPORT_SIZE;
  }
}

bool LiebertHidProtocol::read_feature_report(uint8_t report_id, uint8_t *buffer, size_t &buffer_len) {
  if (!parent_->is_connected()) {
    return false;
  }
  buffer_len = liebert_report_size(report_id);
  memset(buffer, 0, buffer_len);
  esp_err_t ret = parent_->hid_get_report(HID_REPORT_TYPE_FEATURE, report_id, buffer, &buffer_len,
                                          parent_->get_protocol_timeout());
  return ret == ESP_OK && buffer_len >= 2;
}

bool LiebertHidProtocol::read_report(uint8_t report_id, uint8_t *buffer, size_t &buffer_len) {
  if (read_feature_report(report_id, buffer, buffer_len)) {
    return true;
  }
  if (!parent_->is_connected()) {
    return false;
  }
  buffer_len = liebert_report_size(report_id);
  memset(buffer, 0, buffer_len);
  esp_err_t ret = parent_->hid_get_report(HID_REPORT_TYPE_INPUT, report_id, buffer, &buffer_len,
                                          parent_->get_protocol_timeout());
  return ret == ESP_OK && buffer_len >= 2;
}

bool LiebertHidProtocol::write_feature_report(uint8_t report_id, const uint8_t *payload, size_t payload_len) {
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

bool LiebertHidProtocol::detect() {
  if (parent_->get_vendor_id() != LIEBERT_VENDOR_ID || parent_->get_product_id() != LIEBERT_PRODUCT_ID) {
    return false;
  }
  uint8_t buffer[limits::MAX_HID_REPORT_SIZE];
  size_t len = sizeof(buffer);
  if (read_feature_report(REPORT_ID_STATUS, buffer, len) && len >= 2) {
    ESP_LOGI(LIEBERT_TAG, "Detected Phoenixtec/Liebert HID UPS (vid=0x%04X pid=0x%04X)", LIEBERT_VENDOR_ID,
             LIEBERT_PRODUCT_ID);
    return true;
  }
  len = sizeof(buffer);
  if (read_feature_report(REPORT_ID_BATTERY, buffer, len) && len >= 3) {
    return true;
  }
  return false;
}

bool LiebertHidProtocol::initialize() {
  ESP_LOGD(LIEBERT_TAG, "Initializing Phoenixtec/Liebert HID protocol");
  return true;
}

bool LiebertHidProtocol::read_string_indexed(uint8_t index, std::string &result) {
  result.clear();
  if (index == 0) {
    return false;
  }
  esp_err_t ret = parent_->usb_get_string_descriptor(index, result);
  return ret == ESP_OK && !result.empty();
}

void LiebertHidProtocol::read_device_strings(UpsData &data) {
  if (!device_strings_loaded_) {
    uint8_t chem_idx = 1;
    uint8_t mfr_idx = 1;
    uint8_t product_idx = 2;
    uint8_t serial_idx = 4;

    uint8_t info[limits::MAX_HID_REPORT_SIZE];
    size_t len = sizeof(info);
    if (read_feature_report(REPORT_ID_DEVICE_INFO, info, len) && len >= 6) {
      chem_idx = info[1];
      if (info[2] != 0) mfr_idx = info[2];
      if (info[4] != 0) product_idx = info[4];
      if (info[5] != 0) serial_idx = info[5];
    }

    std::string value;
    if (read_string_indexed(mfr_idx, value)) {
      cached_manufacturer_ = value;
    }
    if (read_string_indexed(product_idx, value)) {
      cached_model_ = value;
    } else if (product_idx != 2 && read_string_indexed(2, value)) {
      cached_model_ = value;
    }
    if (read_string_indexed(serial_idx, value)) {
      cached_serial_ = value;
    } else if (serial_idx != 3 && read_string_indexed(3, value)) {
      cached_serial_ = value;
    }
    if (read_string_indexed(chem_idx, value)) {
      cached_battery_type_ = value;
    }
    if (!cached_manufacturer_.empty() && !cached_model_.empty()) {
      device_strings_loaded_ = true;
    }
  }

  if (!cached_manufacturer_.empty()) data.device.manufacturer = cached_manufacturer_;
  if (!cached_model_.empty()) data.device.model = cached_model_;
  if (!cached_serial_.empty()) data.device.serial_number = cached_serial_;
  if (!cached_battery_type_.empty()) data.battery.type = cached_battery_type_;
}

void LiebertHidProtocol::parse_status(const uint8_t *buffer, size_t len, UpsData &data) {
  auto flag = [&](size_t index) -> bool { return index < len && buffer[index] != 0; };

  bool ac_present = flag(1);
  bool below_capacity = flag(2);
  bool charging = flag(3);
  bool discharging = flag(4);
  bool good = flag(5);
  bool internal_failure = flag(6);
  bool overload = flag(7);

  data.power.ac_present = ac_present ? 1 : 0;
  data.power.overload = overload ? 1 : 0;
  data.power.internal_failure = internal_failure ? 1 : 0;
  data.battery.below_capacity_limit = below_capacity ? 1 : 0;
  data.battery.charging = charging ? 1 : 0;
  data.battery.discharging = discharging ? 1 : 0;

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
  if (below_capacity) {
    data.battery.status += " - Low";
  }
  if (internal_failure) {
    data.battery.status += " - Internal Failure";
  }
  if (!good) {
    ESP_LOGD(LIEBERT_TAG, "Liebert status reports Good=0");
  }
}

void LiebertHidProtocol::parse_battery(const uint8_t *buffer, size_t len, UpsData &data) {
  if (len < 2) {
    return;
  }
  if (buffer[1] <= 100) {
    data.battery.level = static_cast<float>(buffer[1]);
  }
  if (len >= 4) {
    uint16_t runtime_s = static_cast<uint16_t>(buffer[2]) |
                         (static_cast<uint16_t>(buffer[3]) << 8);
    if (runtime_s > 0) {
      data.battery.runtime_minutes = static_cast<float>(runtime_s) / 60.0f;
    }
  }
}

void LiebertHidProtocol::parse_load_voltage(const uint8_t *buffer, size_t len, UpsData &data) {
  if (len >= 2 && buffer[1] <= 100) {
    data.power.load_percent = static_cast<float>(buffer[1]);
  }
  if (len >= 4) {
    uint16_t raw = static_cast<uint16_t>(buffer[2]) |
                   (static_cast<uint16_t>(buffer[3]) << 8);
    if (raw > 0) {
      // Battery voltage is reported in 0.1 V units (e.g. 275 -> 27.5 V)
      data.battery.voltage = static_cast<float>(raw) / 10.0f;
    }
  }
}

void LiebertHidProtocol::parse_frequency_voltage(const uint8_t *buffer, size_t len, UpsData &data) {
  if (len >= 3) {
    uint16_t freq_raw = static_cast<uint16_t>(buffer[1]) |
                        (static_cast<uint16_t>(buffer[2]) << 8);
    if (freq_raw > 0) {
      // Frequency is reported in 0.1 Hz units (e.g. 500 -> 50.0 Hz)
      data.power.frequency = static_cast<float>(freq_raw) / 10.0f;
    }
  }
  if (len >= 5) {
    uint16_t voltage = static_cast<uint16_t>(buffer[3]) |
                       (static_cast<uint16_t>(buffer[4]) << 8);
    if (voltage >= static_cast<uint16_t>(voltage::MIN_VALID_VOLTAGE) &&
        voltage <= static_cast<uint16_t>(voltage::MAX_VALID_VOLTAGE)) {
      data.power.output_voltage = static_cast<float>(voltage);
    }
  }
}

void LiebertHidProtocol::apply_delay_value(bool is_start, int raw_value, UpsData &data) {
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

bool LiebertHidProtocol::read_delay_value(uint8_t report_id, int &raw_value) {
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

void LiebertHidProtocol::set_beeper_status(UpsData &data, uint8_t value) {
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

void LiebertHidProtocol::set_test_result(UpsData &data, uint8_t value) {
  switch (value) {
    case 1:
      data.test.ups_test_result = test::RESULT_DONE_PASSED;
      break;
    case 2:
      data.test.ups_test_result = test::RESULT_DONE_WARNING;
      break;
    case 3:
      data.test.ups_test_result = test::RESULT_DONE_ERROR;
      break;
    case 4:
      data.test.ups_test_result = test::RESULT_ABORTED;
      break;
    case 5:
      data.test.ups_test_result = test::RESULT_IN_PROGRESS;
      break;
    case 6:
      data.test.ups_test_result = test::RESULT_NO_TEST;
      break;
    case 7:
      data.test.ups_test_result = test::RESULT_SCHEDULED;
      break;
    default:
      data.test.ups_test_result = "Unknown test result";
      break;
  }
}

static void log_liebert_report(const char *name, const uint8_t *buffer, size_t len) {
  if (len == 0) {
    ESP_LOGD(LIEBERT_TAG, "%s: empty", name);
    return;
  }
  char hex[3 * 32 + 1];
  size_t pos = 0;
  size_t n = len < 32 ? len : 32;
  for (size_t i = 0; i < n; i++) {
    pos += snprintf(hex + pos, sizeof(hex) - pos, "%02X ", buffer[i]);
  }
  ESP_LOGD(LIEBERT_TAG, "%s len=%zu: %s", name, len, hex);
}

bool LiebertHidProtocol::read_data(UpsData &data) {
  bool success = false;
  data.device.detected_protocol = DeviceInfo::PROTOCOL_LIEBERT_HID;

  uint8_t buffer[limits::MAX_HID_REPORT_SIZE];
  size_t len = sizeof(buffer);
  if (read_report(REPORT_ID_STATUS, buffer, len)) {
    log_liebert_report("status 0x01", buffer, len);
    parse_status(buffer, len, data);
    success = true;
  }

  len = sizeof(buffer);
  if (read_report(REPORT_ID_BATTERY, buffer, len)) {
    log_liebert_report("battery 0x06", buffer, len);
    parse_battery(buffer, len, data);
    success = true;
  }

  len = sizeof(buffer);
  if (read_feature_report(REPORT_ID_LOAD_VOLTAGE, buffer, len)) {
    log_liebert_report("load/voltage 0x07", buffer, len);
    parse_load_voltage(buffer, len, data);
    success = true;
  }

  len = sizeof(buffer);
  if (read_feature_report(REPORT_ID_FREQUENCY_VOLTAGE, buffer, len)) {
    log_liebert_report("freq/outv 0x42", buffer, len);
    parse_frequency_voltage(buffer, len, data);
    success = true;
  }

  len = sizeof(buffer);
  if (read_feature_report(REPORT_ID_VOLTAGE, buffer, len) && len >= 3) {
    log_liebert_report("input voltage 0x31", buffer, len);
    uint16_t voltage = static_cast<uint16_t>(buffer[1]) |
                       (static_cast<uint16_t>(buffer[2]) << 8);
    if (voltage >= static_cast<uint16_t>(voltage::MIN_VALID_VOLTAGE) &&
        voltage <= static_cast<uint16_t>(voltage::MAX_VALID_VOLTAGE)) {
      data.power.input_voltage = static_cast<float>(voltage);
    }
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
  if (read_feature_report(REPORT_ID_CONFIG_APPARENT_POWER, buffer, len) && len >= 2) {
    uint16_t apparent = len >= 3
                            ? static_cast<uint16_t>(buffer[1]) | (static_cast<uint16_t>(buffer[2]) << 8)
                            : static_cast<uint16_t>(buffer[1]);
    if (apparent > 0 && apparent < 10000) {
      data.power.apparent_power_nominal = static_cast<float>(apparent);
    }
    success = true;
  }

  len = sizeof(buffer);
  if (read_feature_report(REPORT_ID_BEEPER, buffer, len) && len >= 2) {
    log_liebert_report("beeper 0x13", buffer, len);
    set_beeper_status(data, buffer[1]);
    success = true;
  }

  len = sizeof(buffer);
  if (read_feature_report(REPORT_ID_TEST, buffer, len) && len >= 2) {
    log_liebert_report("test 0x24", buffer, len);
    set_test_result(data, buffer[1]);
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
  return success;
}

bool LiebertHidProtocol::beeper_enable() {
  uint8_t value = 2;
  return write_feature_report(REPORT_ID_BEEPER, &value, 1);
}

bool LiebertHidProtocol::beeper_disable() {
  uint8_t value = 1;
  return write_feature_report(REPORT_ID_BEEPER, &value, 1);
}

bool LiebertHidProtocol::beeper_mute() {
  uint8_t value = 3;
  return write_feature_report(REPORT_ID_BEEPER, &value, 1);
}

bool LiebertHidProtocol::start_battery_test_quick() {
  uint8_t value = 1;
  return write_feature_report(REPORT_ID_TEST, &value, 1);
}

bool LiebertHidProtocol::start_battery_test_deep() {
  uint8_t value = 2;
  return write_feature_report(REPORT_ID_TEST, &value, 1);
}

bool LiebertHidProtocol::stop_battery_test() {
  uint8_t value = 3;
  return write_feature_report(REPORT_ID_TEST, &value, 1);
}

bool LiebertHidProtocol::set_shutdown_delay(int seconds) {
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

bool LiebertHidProtocol::set_start_delay(int seconds) {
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

bool LiebertHidProtocol::read_timer_data(UpsData &data) {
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

std::unique_ptr<UpsProtocolBase> create_liebert_protocol(UpsHidComponent *parent) {
  return std::make_unique<LiebertHidProtocol>(parent);
}

}  // namespace ups_hid
}  // namespace esphome
