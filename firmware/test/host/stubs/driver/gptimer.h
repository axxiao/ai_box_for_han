
#pragma once
#include "Arduino.h"
#include "esp_err.h"
typedef void* gptimer_handle_t;
typedef int gptimer_clock_source_t;
typedef int gptimer_count_direction_t;
#define GPTIMER_CLK_SRC_DEFAULT 0
#define GPTIMER_COUNT_UP 0
typedef struct {
  gptimer_clock_source_t clk_src; gptimer_count_direction_t direction;
  uint32_t resolution_hz; struct { uint32_t intr_shared:1; } flags;
} gptimer_config_t;
typedef struct { uint64_t count_value; uint64_t alarm_value; } gptimer_alarm_event_data_t;
typedef struct {
  uint32_t alarm_count; uint32_t reload_count;
  struct { uint32_t auto_reload_on_alarm:1; } flags;
} gptimer_alarm_config_t;
typedef struct {
  bool (*on_alarm)(gptimer_handle_t, const gptimer_alarm_event_data_t*, void*);
  bool (*on_reload)(gptimer_handle_t, const gptimer_alarm_event_data_t*, void*);
} gptimer_event_callbacks_t;
esp_err_t gptimer_new_timer(const gptimer_config_t*, gptimer_handle_t*);
esp_err_t gptimer_register_event_callbacks(gptimer_handle_t, const gptimer_event_callbacks_t*, void*);
esp_err_t gptimer_set_alarm_action(gptimer_handle_t, const gptimer_alarm_config_t*);
esp_err_t gptimer_enable(gptimer_handle_t);
esp_err_t gptimer_start(gptimer_handle_t);
