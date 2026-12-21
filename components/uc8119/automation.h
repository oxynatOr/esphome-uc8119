#pragma once
// SPDX-License-Identifier: MIT

#include "esphome/core/automation.h"
#include "esphome/core/helpers.h"
#include "uc8119.h"

namespace esphome {
namespace uc8119 {

template<typename... Ts> class SetSegmentAction : public Action<Ts...>, public Parented<UC8119> {
 public:
  TEMPLATABLE_VALUE(uint8_t, segment)
  TEMPLATABLE_VALUE(bool, state)
  void play(const Ts &...x) override { this->parent_->set_segment(this->segment_.value(x...), this->state_.value(x...)); }
};

template<typename... Ts> class ClearAction : public Action<Ts...>, public Parented<UC8119> {
 public:
  void play(const Ts &...x) override { this->parent_->clear(); }
};

template<typename... Ts> class CommitAction : public Action<Ts...>, public Parented<UC8119> {
 public:
  void play(const Ts &...x) override { this->parent_->commit(); }
};

template<typename... Ts> class RefreshAction : public Action<Ts...>, public Parented<UC8119> {
 public:
  TEMPLATABLE_VALUE(bool, full)
  void play(const Ts &...x) override { this->parent_->refresh(this->full_.value(x...)); }
};

template<typename... Ts> class RequestGhostClearAction : public Action<Ts...>, public Parented<UC8119> {
 public:
  void play(const Ts &...x) override { this->parent_->request_ghost_clear(); }
};

template<typename... Ts> class PowerOnAction : public Action<Ts...>, public Parented<UC8119> {
 public:
  void play(const Ts &...x) override { this->parent_->power_on(); }
};

template<typename... Ts> class PowerOffAction : public Action<Ts...>, public Parented<UC8119> {
 public:
  void play(const Ts &...x) override { this->parent_->power_off(); }
};

}  // namespace uc8119
}  // namespace esphome
