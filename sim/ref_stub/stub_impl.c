/* 出厂 demo 在 PC 上的桩实现：一个假的播放器状态机 + 5 首歌 */
#include "board.h"
#include <string.h>

struct file_iterator_instance_t {
    int count;
};

static struct file_iterator_instance_t s_iter = { .count = 5 };
static int  s_index = 0;
static bool s_playing = false;
static audio_player_state_t s_state = AUDIO_PLAYER_STATE_IDLE;

file_iterator_instance_t *ref_stub_iterator(void)
{
    return &s_iter;
}

int file_iterator_get_count(file_iterator_instance_t *it)
{
    return (it != NULL) ? it->count : 0;
}

const char *file_iterator_get_name_from_index(file_iterator_instance_t *it, int index)
{
    static const char *names[] = {
        "BGM 1.mp3", "BGM 2.mp3", "For Elise.mp3", "Something.mp3", "Waka Waka.mp3"
    };
    if (it == NULL || index < 0 || index >= it->count) {
        return "";
    }
    return names[index % 5];
}

bool board_player_is_playing_by_index(file_iterator_instance_t *it, int index)
{
    (void)it;
    return s_playing && (s_index == index);
}

esp_err_t board_player_play_index(file_iterator_instance_t *it, int index)
{
    (void)it;
    s_index = index;
    s_playing = true;
    s_state = AUDIO_PLAYER_STATE_PLAYING;
    return ESP_OK;
}

audio_player_state_t audio_player_get_state(void)
{
    return s_state;
}

esp_err_t audio_player_pause(void)
{
    s_playing = false;
    s_state = AUDIO_PLAYER_STATE_IDLE;
    return ESP_OK;
}

esp_err_t audio_player_resume(void)
{
    s_playing = true;
    s_state = AUDIO_PLAYER_STATE_PLAYING;
    return ESP_OK;
}
