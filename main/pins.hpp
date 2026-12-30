#pragma once
#include "driver/gpio.h"
namespace pins {
constexpr gpio_num_t LCD_CS = GPIO_NUM_12;
constexpr gpio_num_t LCD_CLK = GPIO_NUM_38;
constexpr gpio_num_t LCD_RESET = GPIO_NUM_39;
constexpr gpio_num_t LCD_D0 = GPIO_NUM_4;
constexpr gpio_num_t LCD_D1 = GPIO_NUM_5;
constexpr gpio_num_t LCD_D2 = GPIO_NUM_6;
constexpr gpio_num_t LCD_D3 = GPIO_NUM_7;
constexpr gpio_num_t SDA = GPIO_NUM_15;
constexpr gpio_num_t SCL = GPIO_NUM_14;
constexpr gpio_num_t TOUCH_RESET = GPIO_NUM_40;
constexpr gpio_num_t TOUCH_IRQ = GPIO_NUM_11;
constexpr gpio_num_t MCLK = GPIO_NUM_42;
constexpr gpio_num_t BCLK = GPIO_NUM_9;
constexpr gpio_num_t WS = GPIO_NUM_45;
constexpr gpio_num_t DOUT = GPIO_NUM_8;
constexpr gpio_num_t DIN = GPIO_NUM_10;
constexpr gpio_num_t AMP = GPIO_NUM_46;
}
