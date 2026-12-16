
#pragma once
#include "Arduino.h"
#include "esp_err.h"
typedef void* sdm_channel_handle_t;
typedef int sdm_clock_source_t;
#define SDM_CLK_SRC_DEFAULT 0
#define SDM_CLK_SRC_APB 0
typedef struct {
  int gpio_num; sdm_clock_source_t clk_src; uint32_t sample_rate_hz;
  struct { uint32_t invert_out:1; uint32_t io_loop_back:1; } flags;
} sdm_config_t;
esp_err_t sdm_new_channel(const sdm_config_t*, sdm_channel_handle_t*);
esp_err_t sdm_del_channel(sdm_channel_handle_t);
esp_err_t sdm_channel_enable(sdm_channel_handle_t);
esp_err_t sdm_channel_disable(sdm_channel_handle_t);
esp_err_t sdm_channel_set_pulse_density(sdm_channel_handle_t, int8_t);
