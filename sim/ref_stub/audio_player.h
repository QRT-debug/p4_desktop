#pragma once
/* PC 侧最小桩：只为让出厂 demo 的播放逻辑能编过并"看起来在播" */
#include <stdbool.h>
#include "esp_err.h"

typedef struct file_iterator_instance_t file_iterator_instance_t;

typedef enum {
    AUDIO_PLAYER_STATE_IDLE = 0,
    AUDIO_PLAYER_STATE_PLAYING,
    AUDIO_PLAYER_STATE_PAUSED,
} audio_player_state_t;

audio_player_state_t audio_player_get_state(void);
esp_err_t audio_player_pause(void);
esp_err_t audio_player_resume(void);
