/* 设置页模拟器的桩实现（只在 PC 上编，不进固件） */
#include "sim_board_stub.h"
#include "net_wifi.h"
#include <string.h>
#include <time.h>

uint8_t board_audio_get_volume(void) { return 65; }
void    board_audio_set_volume(uint8_t pct) { (void)pct; }
void    board_backlight_set(uint8_t pct) { (void)pct; }

esp_err_t_sim sim_lv_lock(int timeout_ms) { (void)timeout_ms; return 0; }
void          sim_lv_unlock(void) {}

static uint8_t s_dark = 0;
int  sim_nvs_open(const char *ns, int mode, nvs_handle_t *out) { (void)ns; (void)mode; *out = 1; return 0; }
int  sim_nvs_set_u8(nvs_handle_t h, const char *k, uint8_t v) { (void)h; if (!strcmp(k, "dark")) s_dark = v; return 0; }
int  sim_nvs_get_u8(nvs_handle_t h, const char *k, uint8_t *v) { (void)h; *v = s_dark; (void)k; return 0; }
int  sim_nvs_commit(nvs_handle_t h) { (void)h; return 0; }
void sim_nvs_close(nvs_handle_t h) { (void)h; }

int64_t  sim_esp_timer_get_time(void) { return (int64_t)clock() * 1000000LL / CLOCKS_PER_SEC; }
uint32_t sim_esp_get_free_heap_size(void) { return 27u * 1024u * 1024u; }

static net_wifi_state_t s_st = NET_WIFI_CONNECTED;
net_wifi_state_t net_wifi_state(void) { return s_st; }
bool net_wifi_get_info(net_wifi_info_t *out)
{
    if (s_st != NET_WIFI_CONNECTED) { return false; }
    strcpy(out->ip, "192.168.1.16");
    strcpy(out->ssid, "CU_zruk");
    out->rssi = -45;
    return true;
}
const char *net_wifi_state_text(net_wifi_state_t st)
{
    switch (st) {
    case NET_WIFI_CONNECTED:  return "已连接";
    case NET_WIFI_CONNECTING: return "正在连接";
    case NET_WIFI_FAILED:     return "连接失败";
    default:                  return "未连接";
    }
}

/* 播放页滑条同步：模拟器里没有播放页，空实现 */
void ui_player_bind_set_volume(int pct) { (void)pct; }

/* 模拟器：Flash 固定 32MB（和板子一致） */
int sim_flash_get_size(void *chip, uint32_t *size) { (void)chip; *size = 32u * 1024u * 1024u; return 0; }

/* 模拟器：假 AP 列表（按信号降序，含一个开放网络） */
static const struct { const char *ssid; int8_t rssi; bool auth; } k_fake_ap[] = {
    { "CU_zruk",      -48, true  },
    { "Xiaomi_5G",    -62, true  },
    { "TP-LINK_8A2C", -71, true  },
    { "FreeWiFi",     -80, false },
    { "CMCC-Home",    -86, true  },
};
esp_err_t_sim2 net_wifi_scan_start(void) { return 0; }
int net_wifi_scan_get(net_wifi_ap_t *out, int max)
{
    int n = (int)(sizeof(k_fake_ap) / sizeof(k_fake_ap[0]));
    if (n > max) { n = max; }
    for (int i = 0; i < n; i++) {
        strncpy(out[i].ssid, k_fake_ap[i].ssid, sizeof(out[i].ssid) - 1);
        out[i].ssid[sizeof(out[i].ssid) - 1] = 0;
        out[i].rssi = k_fake_ap[i].rssi;
        out[i].auth = k_fake_ap[i].auth;
    }
    return n;
}

esp_err_t_sim2 net_wifi_start(const char *ssid, const char *pass) { (void)ssid; (void)pass; return 0; }

esp_err_t_sim2 net_wifi_disconnect(void) { s_st = NET_WIFI_FAILED; return 0; }
esp_err_t_sim2 net_wifi_reconnect(void) { s_st = NET_WIFI_CONNECTED; return 0; }

bool net_wifi_scan_done_take(void) { static bool once = false; bool v = !once; once = true; return v; }

bool net_wifi_scan_is_deferred(void) { return false; }
esp_err_t_sim2 net_wifi_connect_open(const char *ssid) { (void)ssid; s_st = NET_WIFI_CONNECTED; return 0; }

bool net_wifi_ready(void) { return true; }
