#pragma once
#include <cstddef>
#include <cstdint>

#define RTC_DATA_ATTR

namespace esphome {

uint32_t millis();
void delay(uint32_t ms);

struct GPIOPin {
  virtual ~GPIOPin() = default;
  virtual void setup() {}
  virtual void digital_write(bool value) = 0;
  virtual bool digital_read() = 0;
};

}  // namespace esphome
