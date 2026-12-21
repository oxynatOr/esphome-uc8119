// Host test for the UC8119 driver: runs the real driver against a simulated
// display (I2C, BUSY, RESET, ENABLE and time). Run it with docker/check.sh host
#define USE_ESP32
#include "../../components/uc8119/uc8119.cpp"

#include <initializer_list>
#include <memory>

using esphome::uc8119::UC8119;
using namespace esphome::uc8119;

bool log_enabled = false;

// ── Simulated display ───────────────────────────────────────────

static const uint32_t REFRESH_MS = 874;

struct Display {
  uint32_t now{0};
  uint32_t busy_until{0};
  bool hung{false};          // BUSY stays LOW until a hardware reset
  bool dead{false};          // BUSY stays LOW, a reset does not help
  int nack_register{-1};     // the next write to this register fails once
  esp_reset_reason_t reset_reason{ESP_RST_POWERON};

  uint8_t panel[FB_DATA_SIZE];   // last framebuffer written (0x18)
  uint8_t old_fb[FB_DATA_SIZE];  // last old framebuffer written (0x1C)
  int old_fb_writes{0};
  int refreshes{0};
  int resets{0};
  int sleep_commands{0};
  int supply_cuts{0};
  int writes_while_busy{0};
  int supply_cuts_while_busy{0};

  bool busy() const { return this->dead || this->hung || this->now < this->busy_until; }
  bool segment(uint8_t i) const { return !((this->panel[i / 8] >> (7 - i % 8)) & 1); }
  void clear_counters() {
    this->old_fb_writes = this->refreshes = this->resets = 0;
    this->writes_while_busy = this->supply_cuts_while_busy = 0;
    this->sleep_commands = this->supply_cuts = 0;
  }
};
static Display sim;

struct ResetPin : esphome::GPIOPin {
  void digital_write(bool value) override {
    if (value) return;
    sim.resets++;
    sim.hung = false;
    sim.busy_until = 0;
  }
  bool digital_read() override { return true; }
} reset_pin;

struct BusyPin : esphome::GPIOPin {
  void digital_write(bool) override {}
  bool digital_read() override { return !sim.busy(); }
} busy_pin;

struct EnablePin : esphome::GPIOPin {
  void digital_write(bool value) override {
    if (value) return;
    sim.supply_cuts++;
    if (sim.busy()) sim.supply_cuts_while_busy++;
  }
  bool digital_read() override { return true; }
} enable_pin;

namespace esphome {
Application App;
uint32_t millis() { return sim.now; }
void delay(uint32_t ms) { sim.now += ms; }

bool i2c::simulated_write(uint8_t reg, const uint8_t *data, size_t len) {
  if (sim.busy()) sim.writes_while_busy++;
  if (reg == sim.nack_register) {
    sim.nack_register = -1;
    return false;
  }
  if (reg == REG_FB && len == FB_TOTAL_SIZE) memcpy(sim.panel, data, FB_DATA_SIZE);
  if (reg == REG_OLDFB && len == FB_TOTAL_SIZE) {
    memcpy(sim.old_fb, data, FB_DATA_SIZE);
    sim.old_fb_writes++;
  }
  if (reg == REG_DRF) {
    sim.refreshes++;
    sim.busy_until = sim.now + REFRESH_MS;
  }
  if (reg == REG_DSLP && len == 1 && data[0] == 0xA5) sim.sleep_commands++;
  if (reg == REG_PON) sim.busy_until = sim.now + 40;
  if (reg == REG_POF) sim.busy_until = sim.now + 10;
  return true;
}
}  // namespace esphome

esp_reset_reason_t esp_reset_reason() { return sim.reset_reason; }

// ── Test helpers ────────────────────────────────────────────────

static int checks = 0;
static int failures = 0;
static const char *test_name = "";

#define CHECK(condition) check((condition), #condition, __LINE__)
static void check(bool ok, const char *what, int line) {
  checks++;
  if (ok) return;
  failures++;
  printf("FAIL  %s, line %d: %s\n", test_name, line, what);
}

using Driver = std::unique_ptr<UC8119>;

// Boots a new driver instance. RTC memory is kept, as on a real reset.
static Driver boot(esp_reset_reason_t reason = ESP_RST_POWERON, bool with_enable_pin = true) {
  sim.reset_reason = reason;
  Driver epd(new UC8119());
  epd->set_reset_pin(&reset_pin);
  epd->set_busy_pin(&busy_pin);
  if (with_enable_pin) epd->set_enable_pin(&enable_pin);
  epd->setup();
  sim.clear_counters();
  return epd;
}

template<typename F> static uint32_t duration(F &&function) {
  uint32_t start = sim.now;
  function();
  return sim.now - start;
}

// ── Tests ───────────────────────────────────────────────────────

static void test_normal_operation() {
  Driver epd = boot();
  CHECK(epd->is_ready());
  CHECK(!epd->is_dirty());
  CHECK(!epd->commit());  // nothing to do
  CHECK(sim.refreshes == 0);

  epd->set_segment(3, true);
  CHECK(epd->get_segment(3));
  CHECK(epd->is_dirty());
  CHECK(epd->commit());
  CHECK(sim.refreshes == 1);  // partial
  CHECK(sim.segment(3));
  CHECK(epd->refresh(true));
  CHECK(sim.refreshes == 4);  // full: clear, white, content
  CHECK(sim.writes_while_busy == 0);

  epd->power_off();
  CHECK(sim.supply_cuts_while_busy == 0);
  CHECK(!epd->refresh());  // off
}

static void test_segment_bounds() {
  Driver epd = boot();
  epd->set_segment(136, true);
  epd->set_segment(255, true);
  CHECK(!epd->is_dirty());
  CHECK(!epd->get_segment(136));
  epd->set_segment(135, true);
  CHECK(epd->get_segment(135));
}

static void test_nack_on_every_register() {
  for (bool full : {false, true}) {
    for (int reg : {REG_PON, REG_PSR, REG_PWR, REG_PLL, REG_PFS, REG_VCOM, REG_LUTC, REG_LUTWB, REG_LUTBB, REG_LUT3,
                    REG_LUTBD, REG_FB, REG_DRF, REG_POF}) {
      Driver epd = boot();
      epd->set_segment(3, true);
      sim.nack_register = reg;
      CHECK(!epd->refresh(full));
      CHECK(sim.nack_register == -1);  // the failure was really triggered
      CHECK(epd->is_dirty());
      CHECK(sim.writes_while_busy == 0);
      if (reg == REG_POF) {
        CHECK(sim.refreshes == 1);
      } else if (full && (reg == REG_VCOM || reg == REG_LUTBB || reg == REG_LUT3)) {
        CHECK(sim.refreshes == 1);  // not used in the clear phase
      } else {
        CHECK(sim.refreshes == 0);  // never refresh with incomplete settings
      }
      epd->power_off();
      CHECK(sim.supply_cuts_while_busy == 0);
      CHECK(sim.writes_while_busy == 0);
      epd->power_on();
      CHECK(epd->commit());
      CHECK(sim.segment(3));
    }
  }
}

static void test_nack_on_old_framebuffer() {
  Driver epd = boot();
  epd->set_segment(3, true);
  CHECK(epd->commit());
  epd->power_off();
  epd->power_on();
  epd->set_segment(7, true);
  sim.clear_counters();
  sim.nack_register = REG_OLDFB;
  CHECK(!epd->commit());
  CHECK(sim.refreshes == 0);
  CHECK(epd->commit());
}

static void test_hang_recovers_with_reset() {
  Driver epd = boot();
  epd->set_segment(3, true);
  sim.hung = true;
  CHECK(!epd->commit());
  CHECK(epd->is_dirty());
  CHECK(sim.resets == 0);
  CHECK(epd->commit());
  CHECK(sim.resets == 1);
  CHECK(!epd->is_dirty());
}

static void test_hang_before_power_off() {
  Driver epd = boot();
  epd->set_segment(3, true);
  sim.hung = true;
  CHECK(!epd->commit());
  epd->power_off();
  CHECK(sim.supply_cuts_while_busy == 0);

  epd = boot();
  sim.hung = true;
  CHECK(duration([&] { epd->power_off(); }) < 5500);  // new hang: one timeout
  CHECK(sim.supply_cuts_while_busy == 0);
}

static void test_dead_display_waits() {
  sim.dead = true;
  Driver epd;
  CHECK(duration([&] { epd = boot(); }) < 5500);  // one timeout, not two
  epd->set_segment(3, true);
  CHECK(duration([&] { CHECK(!epd->commit()); }) < 5500);  // one retry
  CHECK(duration([&] { CHECK(!epd->commit()); }) == 0);    // then back off
  CHECK(duration([&] { epd->power_off(); }) < 500);
  CHECK(duration([&] { epd->power_on(); }) < 5500);
  sim.clear_counters();
  CHECK(duration([&] { epd->deep_sleep_cmd(); }) < 500);
  CHECK(sim.writes_while_busy == 0);

  sim.dead = false;
  epd->power_on();  // a power cycle also ends the back-off
  CHECK(epd->commit());
  CHECK(sim.segment(3));
}

static void test_retry_after_backoff() {
  Driver epd = boot();
  epd->set_segment(3, true);
  sim.dead = true;
  CHECK(!epd->commit());
  CHECK(!epd->commit());
  sim.dead = false;
  CHECK(!epd->commit());  // still backing off
  sim.now += 30000;
  CHECK(epd->commit());
}

static void test_wake_restores_framebuffer() {
  Driver epd = boot();
  epd->set_segment(3, true);
  CHECK(epd->commit());
  epd->power_off();

  epd = boot(ESP_RST_DEEPSLEEP);
  CHECK(epd->get_segment(3));
  CHECK(!epd->is_dirty());
  uint8_t before[FB_DATA_SIZE];
  memcpy(before, epd->get_framebuffer(), FB_DATA_SIZE);
  epd->set_segment(7, true);
  CHECK(epd->commit());
  CHECK(sim.refreshes == 1);  // partial, with the old content
  CHECK(sim.old_fb_writes == 1);
  CHECK(memcmp(sim.old_fb, before, FB_DATA_SIZE) == 0);
  CHECK(sim.segment(3) && sim.segment(7));

  epd->deep_sleep_cmd();
  epd = boot(ESP_RST_DEEPSLEEP);
  CHECK(epd->get_segment(7));
}

static void test_rtc_content_is_rejected() {
  // Software reset: the content of the panel is unknown
  Driver epd = boot();
  epd->set_segment(3, true);
  CHECK(epd->commit());
  epd->power_off();
  epd = boot();
  CHECK(!epd->get_segment(3));

  // New content after power_off() / power_on(), then sleep without power_off()
  epd->set_segment(3, true);
  CHECK(epd->commit());
  epd->power_off();
  epd->power_on();
  epd->set_segment(60, true);
  CHECK(epd->commit());
  epd = boot(ESP_RST_DEEPSLEEP);
  CHECK(!epd->get_segment(3));

  // Failed refresh before sleeping
  epd->set_segment(3, true);
  sim.nack_register = REG_FB;
  CHECK(!epd->commit());
  epd->power_off();
  epd = boot(ESP_RST_DEEPSLEEP);
  CHECK(!epd->get_segment(3));
}

static void test_hang_on_wake() {
  Driver epd = boot();
  epd->set_segment(3, true);
  CHECK(epd->commit());
  epd->power_off();
  sim.dead = true;
  epd = boot(ESP_RST_DEEPSLEEP);
  sim.dead = false;
  CHECK(epd->commit());
  CHECK(sim.refreshes == 3);  // full
  CHECK(sim.writes_while_busy == 0);
  CHECK(sim.segment(3));
}

static void test_automatic_power_down() {
  for (bool with_enable_pin : {true, false}) {
    Driver epd = boot(ESP_RST_POWERON, with_enable_pin);
    epd->set_segment(3, true);
    CHECK(epd->commit());
    epd->on_powerdown();
    CHECK(sim.supply_cuts == (with_enable_pin ? 1 : 0));
    CHECK(sim.sleep_commands == (with_enable_pin ? 0 : 1));
    CHECK(sim.writes_while_busy == 0 && sim.supply_cuts_while_busy == 0);
    epd = boot(ESP_RST_DEEPSLEEP, with_enable_pin);
    CHECK(epd->get_segment(3));  // content was saved

    // Already switched off by the user, e.g. in on_shutdown
    epd->power_off();
    sim.clear_counters();
    epd->on_powerdown();
    CHECK(sim.supply_cuts == 0 && sim.sleep_commands == 0);
  }
}

static void test_ghost_clear() {
  Driver epd = boot();
  epd->set_ghost_clear_interval(0);
  epd->set_full_update_every(3);
  for (int expected : {1, 1, 3, 1}) {
    epd->set_segment(10, !epd->get_segment(10));
    sim.clear_counters();
    CHECK(epd->commit());
    CHECK(sim.refreshes == expected);
  }

  epd = boot();
  epd->set_full_update_every(0);
  epd->set_ghost_clear_interval(60000);
  epd->set_segment(1, true);
  sim.now += 60000;
  CHECK(epd->commit());
  CHECK(sim.refreshes == 3);  // interval elapsed
  sim.now += 60000;
  CHECK(!epd->commit());  // unchanged content is never refreshed on its own
  epd->request_ghost_clear();
  sim.clear_counters();
  CHECK(epd->commit());
  CHECK(sim.refreshes == 3);
}

static void test_millis_overflow() {
  sim.now = UINT32_MAX - 100000;
  sim.busy_until = 0;
  Driver epd = boot();
  epd->set_ghost_clear_interval(60000);
  sim.now += 110000;  // wraps around
  sim.busy_until = 0;
  epd->set_segment(3, true);
  CHECK(epd->commit());
  CHECK(sim.refreshes == 3);
}

int main() {
#define RUN(test) \
  do { \
    sim = Display(); \
    rtc_magic = 0; \
    test_name = #test; \
    int before = failures; \
    test(); \
    printf("%s  %s\n", failures == before ? "ok  " : "FAIL", #test); \
  } while (0)
  RUN(test_normal_operation);
  RUN(test_segment_bounds);
  RUN(test_nack_on_every_register);
  RUN(test_nack_on_old_framebuffer);
  RUN(test_hang_recovers_with_reset);
  RUN(test_hang_before_power_off);
  RUN(test_dead_display_waits);
  RUN(test_retry_after_backoff);
  RUN(test_wake_restores_framebuffer);
  RUN(test_rtc_content_is_rejected);
  RUN(test_hang_on_wake);
  RUN(test_automatic_power_down);
  RUN(test_ghost_clear);
  RUN(test_millis_overflow);
  printf("%d checks, %d failed\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
