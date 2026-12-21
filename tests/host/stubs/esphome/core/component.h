#pragma once
#include "esphome/core/hal.h"

namespace esphome {

namespace setup_priority {
constexpr float HARDWARE = 800.0f;
}

struct Component {
  virtual ~Component() = default;
  virtual void setup() {}
  virtual void dump_config() {}
  virtual void on_powerdown() {}
  virtual float get_setup_priority() const { return 0.0f; }
  void status_set_warning() {}
  void status_clear_warning() {}
};

}  // namespace esphome
