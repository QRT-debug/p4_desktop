#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef enum { NET_WIFI_IDLE=0, NET_WIFI_CONNECTING, NET_WIFI_CONNECTED, NET_WIFI_FAILED } net_wifi_state_t;
typedef struct { char ip[16]; char ssid[33]; int rssi; } net_wifi_info_t;
typedef struct { char ssid[33]; int8_t rssi; bool auth; } net_wifi_ap_t;
typedef int esp_err_t_sim2;
net_wifi_state_t net_wifi_state(void);
bool net_wifi_get_info(net_wifi_info_t *out);
const char *net_wifi_state_text(net_wifi_state_t st);
esp_err_t_sim2 net_wifi_scan_start(void);
esp_err_t_sim2 net_wifi_start(const char *ssid, const char *pass);
esp_err_t_sim2 net_wifi_disconnect(void);
esp_err_t_sim2 net_wifi_reconnect(void);
int net_wifi_scan_get(net_wifi_ap_t *out, int max);
bool net_wifi_scan_done_take(void);
bool net_wifi_scan_is_deferred(void);
bool net_wifi_ready(void);
/* 用户明确连开放网络(无密码)：密码空也允许连 OPEN */
esp_err_t_sim2 net_wifi_connect_open(const char *ssid);
