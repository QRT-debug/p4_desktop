#pragma once
#include <stdint.h>
#include "esp_system.h"   /* 设置页用 esp_get_free_heap_size() */

uint8_t board_audio_get_volume(void);
void    board_audio_set_volume(uint8_t pct);
void    board_backlight_set(uint8_t pct);
uint8_t board_backlight_get(void);
