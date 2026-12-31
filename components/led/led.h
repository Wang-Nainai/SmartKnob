#ifndef LED_H
#define LED_H

#include <stdint.h>

void led_init(void);
void led_set_color(uint8_t r, uint8_t g, uint8_t b);
/* 色相按 360 度回绕，饱和度和亮度为 0..100%。 */
void led_set_hsv(uint16_t h, uint8_t s, uint8_t v);
void led_off(void);

#endif
