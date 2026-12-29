/* 模拟器桩总头：只声明设置页真正用到的板级接口。
 * 真实实现在 sim/stubs_settings.c；板子上用 components/board 的真实现。 */
#pragma once
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* --- audio / backlight --- */
uint8_t board_audio_get_volume(void);
void    board_audio_set_volume(uint8_t pct);
void    board_backlight_set(uint8_t pct);
uint8_t board_backlight_get(void);

/* --- lvgl adapter 锁 --- */
typedef int esp_err_t_sim;
esp_err_t_sim sim_lv_lock(int timeout_ms);
void          sim_lv_unlock(void);

/* --- nvs --- */
typedef int nvs_handle_t;
int  sim_nvs_open(const char *ns, int mode, nvs_handle_t *out);
int  sim_nvs_set_u8(nvs_handle_t h, const char *k, uint8_t v);
int  sim_nvs_get_u8(nvs_handle_t h, const char *k, uint8_t *v);
int  sim_nvs_commit(nvs_handle_t h);
void sim_nvs_close(nvs_handle_t h);

/* --- misc --- */
int64_t  sim_esp_timer_get_time(void);
uint32_t sim_esp_get_free_heap_size(void);

#ifdef __cplusplus
}
#endif
