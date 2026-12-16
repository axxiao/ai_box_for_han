
#pragma once
#include "Arduino.h"
#include "esp_err.h"
typedef int gpio_num_t;
typedef int i2s_port_t;
#define I2S_NUM_0 0
#define I2S_NUM_1 1
typedef enum { I2S_ROLE_MASTER, I2S_ROLE_SLAVE } i2s_role_t;
typedef enum { I2S_DATA_BIT_WIDTH_8BIT=8, I2S_DATA_BIT_WIDTH_16BIT=16,
               I2S_DATA_BIT_WIDTH_24BIT=24, I2S_DATA_BIT_WIDTH_32BIT=32 } i2s_data_bit_width_t;
typedef enum { I2S_SLOT_BIT_WIDTH_AUTO=0 } i2s_slot_bit_width_t;
typedef enum { I2S_SLOT_MODE_MONO, I2S_SLOT_MODE_STEREO } i2s_slot_mode_t;
typedef enum { I2S_STD_SLOT_LEFT, I2S_STD_SLOT_RIGHT, I2S_STD_SLOT_BOTH } i2s_std_slot_mask_t;
typedef enum { I2S_CLK_SRC_DEFAULT } i2s_clock_src_t;
typedef enum { I2S_MCLK_MULTIPLE_256 } i2s_mclk_multiple_t;
typedef void* i2s_chan_handle_t;
#define I2S_GPIO_UNUSED ((gpio_num_t)-1)
typedef struct {
  i2s_port_t id; i2s_role_t role; uint32_t dma_desc_num;
  uint32_t dma_frame_num; bool auto_clear; bool allow_pd;
} i2s_chan_config_t;
typedef struct {
  i2s_data_bit_width_t data_bit_width; i2s_slot_bit_width_t slot_bit_width;
  i2s_slot_mode_t slot_mode; i2s_std_slot_mask_t slot_mask;
  uint32_t ws_width; bool ws_pol; bool bit_shift; bool left_align;
  bool big_endian; bool bit_order_lsb;
} i2s_std_slot_config_t;
typedef struct {
  uint32_t sample_rate_hz; i2s_clock_src_t clk_src; i2s_mclk_multiple_t mclk_multiple;
} i2s_std_clk_config_t;
typedef struct { bool mclk_inv; bool bclk_inv; bool ws_inv; } i2s_std_gpio_invert_t;
typedef struct {
  gpio_num_t mclk; gpio_num_t bclk; gpio_num_t ws;
  gpio_num_t dout; gpio_num_t din; i2s_std_gpio_invert_t invert_flags;
} i2s_std_gpio_config_t;
typedef struct {
  i2s_std_clk_config_t clk_cfg; i2s_std_slot_config_t slot_cfg;
  i2s_std_gpio_config_t gpio_cfg;
} i2s_std_config_t;
#define I2S_CHANNEL_DEFAULT_CONFIG(i2s_num, i2s_role) { \
  .id = i2s_num, .role = i2s_role, .dma_desc_num = 6, .dma_frame_num = 240, \
  .auto_clear = false, .allow_pd = false }
#define I2S_STD_CLK_DEFAULT_CONFIG(rate) { \
  .sample_rate_hz = rate, .clk_src = I2S_CLK_SRC_DEFAULT, \
  .mclk_multiple = I2S_MCLK_MULTIPLE_256 }
#define I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(bits, mode) { \
  .data_bit_width = bits, .slot_bit_width = I2S_SLOT_BIT_WIDTH_AUTO, \
  .slot_mode = mode, .slot_mask = I2S_STD_SLOT_BOTH, .ws_width = bits, \
  .ws_pol = false, .bit_shift = true, .left_align = true, \
  .big_endian = false, .bit_order_lsb = false }
esp_err_t i2s_new_channel(const i2s_chan_config_t*, i2s_chan_handle_t*, i2s_chan_handle_t*);
esp_err_t i2s_channel_init_std_mode(i2s_chan_handle_t, const i2s_std_config_t*);
esp_err_t i2s_channel_enable(i2s_chan_handle_t);
esp_err_t i2s_channel_disable(i2s_chan_handle_t);
esp_err_t i2s_channel_read(i2s_chan_handle_t, void*, size_t, size_t*, uint32_t);
