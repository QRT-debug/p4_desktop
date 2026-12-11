#pragma once
#include <stdint.h>
/* 模拟器桩：固定 32MB，和板子一致 */
int sim_flash_get_size(void *chip, uint32_t *size);
#define esp_flash_get_size(chip, size) sim_flash_get_size((chip), (size))
