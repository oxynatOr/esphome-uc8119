#pragma once
#include "esphome/core/hal.h"

namespace esphome {
namespace i2c {

enum ErrorCode { ERROR_OK = 0, ERROR_NOT_ACKNOWLEDGED = 2 };

// Implemented by the simulated display; returns false for a NACK
bool simulated_write(uint8_t reg, const uint8_t *data, size_t len);

class I2CDevice {
 public:
  ErrorCode write(const uint8_t *data, size_t len) {
    return simulated_write(data[0], data + 1, len - 1) ? ERROR_OK : ERROR_NOT_ACKNOWLEDGED;
  }
  bool write_byte(uint8_t reg, uint8_t value) { return simulated_write(reg, &value, 1); }
  bool write_bytes(uint8_t reg, const uint8_t *data, uint8_t len) { return simulated_write(reg, data, len); }

 protected:
  uint8_t address_{0x50};
};

}  // namespace i2c
}  // namespace esphome
