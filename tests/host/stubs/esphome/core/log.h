#pragma once
#include <cstdio>

// Set to true in the test to print the driver's log
extern bool log_enabled;

#define STUB_LOG(tag, format, ...) \
  do { \
    if (log_enabled) \
      printf("    [%s] " format "\n", tag, ##__VA_ARGS__); \
  } while (0)
#define ESP_LOGD STUB_LOG
#define ESP_LOGI STUB_LOG
#define ESP_LOGW STUB_LOG
#define ESP_LOGE STUB_LOG
#define ESP_LOGCONFIG STUB_LOG
#define LOG_PIN(prefix, pin)
