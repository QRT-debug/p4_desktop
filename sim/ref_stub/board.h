#pragma once
/* PC 侧最小桩：demo 只用到这几个函数，board.h 在本机原本还带一堆硬件宏 */
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "audio_player.h"

typedef struct file_iterator_instance_t file_iterator_instance_t;

int         file_iterator_get_count(file_iterator_instance_t *it);
const char *file_iterator_get_name_from_index(file_iterator_instance_t *it, int index);
bool        board_player_is_playing_by_index(file_iterator_instance_t *it, int index);
esp_err_t   board_player_play_index(file_iterator_instance_t *it, int index);
