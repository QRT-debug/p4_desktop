/* 设置页模拟器的桩实现（只在 PC 上编，不进固件） */
#include "sim_board_stub.h"
#include "net_wifi.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

uint8_t board_audio_get_volume(void) { return 65; }
void    board_audio_set_volume(uint8_t pct) { (void)pct; }
static uint8_t s_bl_pct = 80;    /* 板子上电 board_backlight_default() 设 80，模拟器保持同一起点 */
void    board_backlight_set(uint8_t pct) { if (pct > 100) pct = 100; s_bl_pct = pct; }
uint8_t board_backlight_get(void) { return s_bl_pct; }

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
static char s_cur_ssid[33] = "CU_zruk";
/* ---- 2026-12-26 切网流程测试用可观测计数（只看；--pw-flow 断言） ---- */
int  sim_wifi_disconnect_calls = 0;
int  sim_wifi_start_calls = 0;
int  sim_wifi_open_calls = 0;
char sim_wifi_last_ssid[33];
char sim_wifi_last_open_ssid[33];

net_wifi_state_t net_wifi_state(void) { return s_st; }
bool net_wifi_get_info(net_wifi_info_t *out)
{
    if (s_st != NET_WIFI_CONNECTED) { return false; }
    strcpy(out->ip, "192.168.1.16");
    strcpy(out->ssid, s_cur_ssid);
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

esp_err_t_sim2 net_wifi_start(const char *ssid, const char *pass)
{
    sim_wifi_start_calls++;
    snprintf(sim_wifi_last_ssid, sizeof(sim_wifi_last_ssid), "%s", ssid ? ssid : "");
    printf("[stub] net_wifi_start(ssid=%s, pass_len=%u) state=%d cur=%s\n",
           ssid ? ssid : "", (unsigned)(pass ? strlen(pass) : 0), (int)s_st, s_cur_ssid);
    /* 模拟 net_wifi_start_internal：真正发起新连接时才会断开旧连接（切网） */
    /* 对应 net_wifi_start_internal：已连接→disconnect 旧；还在连旧→先停旧尝试（2026-12-26 新增保护） */
    if ((s_st == NET_WIFI_CONNECTED || s_st == NET_WIFI_CONNECTING) &&
        ssid != NULL && strcmp(ssid, s_cur_ssid) != 0) {
        sim_wifi_disconnect_calls++;
        printf("[stub]   switch at connect time: old '%s' stopped/disconnected\n", s_cur_ssid);
    }
    s_st = NET_WIFI_CONNECTING;
    snprintf(s_cur_ssid, sizeof(s_cur_ssid), "%s", ssid ? ssid : "");
    return 0;
}

esp_err_t_sim2 net_wifi_disconnect(void)
{
    sim_wifi_disconnect_calls++;
    printf("[stub] net_wifi_disconnect() called (state was %d)\n", (int)s_st);
    s_st = NET_WIFI_FAILED;
    return 0;
}
esp_err_t_sim2 net_wifi_reconnect(void) { s_st = NET_WIFI_CONNECTED; return 0; }

bool net_wifi_scan_done_take(void) { static bool once = false; bool v = !once; once = true; return v; }

bool net_wifi_scan_is_deferred(void) { return false; }
esp_err_t_sim2 net_wifi_connect_open(const char *ssid)
{
    sim_wifi_open_calls++;
    snprintf(sim_wifi_last_open_ssid, sizeof(sim_wifi_last_open_ssid), "%s", ssid ? ssid : "");
    printf("[stub] net_wifi_connect_open(ssid=%s) state=%d cur=%s\n",
           ssid ? ssid : "", (int)s_st, s_cur_ssid);
    if ((s_st == NET_WIFI_CONNECTED || s_st == NET_WIFI_CONNECTING) &&
        ssid != NULL && strcmp(ssid, s_cur_ssid) != 0) {
        sim_wifi_disconnect_calls++;
    }
    s_st = NET_WIFI_CONNECTED;
    snprintf(s_cur_ssid, sizeof(s_cur_ssid), "%s", ssid ? ssid : "");
    return 0;
}

bool net_wifi_ready(void) { return true; }
