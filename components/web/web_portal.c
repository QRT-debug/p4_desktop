/*
 * web_portal.c — 板子上的小网站（esp_http_server）
 *
 * 浏览器打开 http://<IP>/ 即可看到时间/状态并控制音量、播放。
 * 电脑端零安装：浏览器就是客户端。
 */
#include "web_portal.h"

#include <string.h>
#include <stdio.h>
#include "esp_log.h"
#include "esp_http_server.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "board.h"
#include "net_wifi.h"
#include "net_time.h"

static const char *TAG = "web.portal";
static httpd_handle_t s_server = NULL;

/* ---------------- 前端页面（内嵌） ---------------- */
static const char PAGE_HTML[] =
"<!DOCTYPE html><html lang=zh><head><meta charset=utf-8>"
"<meta name=viewport content='width=device-width,initial-scale=1'>"
"<title>P4 桌面屏</title><style>"
"*{box-sizing:border-box;margin:0;padding:0}"
"body{font-family:-apple-system,'Segoe UI','Microsoft YaHei',sans-serif;"
"background:linear-gradient(160deg,#0f1420,#1a2130 60%,#131a26);color:#e6edf3;"
"min-height:100vh;display:flex;align-items:center;justify-content:center;padding:24px}"
".card{width:100%;max-width:560px;background:rgba(255,255,255,.04);"
"border:1px solid rgba(255,255,255,.08);border-radius:20px;padding:32px;"
"box-shadow:0 20px 60px rgba(0,0,0,.5);backdrop-filter:blur(8px)}"
".clock{font-size:76px;font-weight:200;letter-spacing:2px;text-align:center;"
"font-variant-numeric:tabular-nums;color:#8ecfff;text-shadow:0 0 30px rgba(92,169,255,.35)}"
".date{text-align:center;color:#8b98a8;font-size:15px;margin-top:4px;letter-spacing:1px}"
".grid{display:grid;grid-template-columns:1fr 1fr;gap:12px;margin:26px 0}"
".item{background:rgba(255,255,255,.03);border-radius:12px;padding:12px 14px;"
"border:1px solid rgba(255,255,255,.05)}"
".k{font-size:12px;color:#7d8899;letter-spacing:1px}"
".v{font-size:17px;margin-top:3px;color:#dfe8f3;word-break:break-all}"
".on{color:#4ade80}.off{color:#f87171}"
".row{display:flex;gap:10px;margin-top:8px}"
"button{flex:1;padding:14px;font-size:16px;border:none;border-radius:12px;cursor:pointer;"
"background:rgba(92,169,255,.14);color:#bfe0ff;transition:.15s;font-weight:500}"
"button:hover{background:rgba(92,169,255,.26);transform:translateY(-1px)}"
"button:active{transform:translateY(0)}"
".big{font-size:22px;padding:18px}"
".vol{display:flex;align-items:center;gap:12px;margin-top:14px}"
".bar{flex:1;height:8px;background:rgba(255,255,255,.08);border-radius:4px;overflow:hidden}"
".fill{height:100%;background:linear-gradient(90deg,#4ade80,#8ecfff);border-radius:4px;transition:.2s}"
".foot{text-align:center;color:#5a6674;font-size:12px;margin-top:18px}"
"</style></head><body><div class=card>"
"<div class=clock id=clk>--:--</div><div class=date id=dat>--</div>"
"<div class=grid>"
"<div class=item><div class=k>WiFi</div><div class=v id=wifi>-</div></div>"
"<div class=item><div class=k>IP 地址</div><div class=v id=ip>-</div></div>"
"<div class=item><div class=k>SD 卡</div><div class=v id=sd>-</div></div>"
"<div class=item><div class=k>信号</div><div class=v id=rssi>-</div></div>"
"</div>"
"<div class=vol><span style='font-size:13px;color:#8b98a8'>音量</span>"
"<div class=bar><div class=fill id=vf style='width:0'></div></div>"
"<span id=vol style='font-size:14px;width:38px;text-align:right'>0</span></div>"
"<div class=row>"
"<button onclick=\"api('/api/vol?d=-5')\">音量 −</button>"
"<button onclick=\"api('/api/vol?d=5')\">音量 ＋</button>"
"</div><div class=row>"
"<button class=big onclick=\"api('/api/play')\">播放 / 暂停</button>"
"</div>"
"<div class=foot>P4 · 桌面屏 · 局域网直连</div>"
"</div><script>"
"function api(u){fetch(u).then(r=>r.json()).then(upd)}"
"function upd(d){"
"if(!d)return;"
"clk.textContent=d.time||'--:--';dat.textContent=d.date||'';"
"wifi.textContent=d.wifi;wifi.className='v '+(d.wifi_ok?'on':'off');"
"ip.textContent=d.ip||'-';"
"sd.textContent=d.sd;sd.className='v '+(d.sd_ok?'on':'off');"
"rssi.textContent=d.rssi?d.rssi+' dBm':'-';"
"vol.textContent=d.vol;vf.style.width=d.vol+'%';"
"}"
"function tick(){fetch('/api/status').then(r=>r.json()).then(upd).catch(()=>{})}"
"tick();setInterval(tick,1000);"
"</script></body></html>";

/* ---------------- 状态 JSON ---------------- */
static void json_escape_append(char *out, size_t cap, const char *s)
{
    size_t n = strlen(out);
    for (; *s && n + 6 < cap; s++) {
        char c = *s;
        if (c == '"' || c == '\\') { out[n++] = '\\'; out[n++] = c; }
        else if (c == '\n') { out[n++] = '\\'; out[n++] = 'n'; }
        else if ((unsigned char)c < 0x20) { out[n++] = ' '; }
        else { out[n++] = c; }
    }
    out[n] = 0;
}

static esp_err_t h_status(httpd_req_t *req)
{
    char buf[768];
    char hhmm[8] = "--:--", date[32] = "";
    net_time_get_hhmm(hhmm, sizeof(hhmm));
    net_wifi_info_t info = {0};
    bool has = net_wifi_get_info(&info);
    int st = (int)net_wifi_state();

    char s_ssid[96] = "", s_ip[48] = "";
    json_escape_append(s_ssid, sizeof(s_ssid), has && info.ssid[0] ? info.ssid : "未连接");
    snprintf(s_ip, sizeof(s_ip), "%s", has && info.ip[0] ? info.ip : "-");

    snprintf(buf, sizeof(buf),
        "{\"time\":\"%s\",\"date\":\"%s\",\"wifi\":\"%s\",\"wifi_ok\":%s,"
        "\"ip\":\"%s\",\"sd\":\"%s\",\"sd_ok\":%s,\"rssi\":%d,\"vol\":%u}",
        hhmm, date, s_ssid,
        (st == NET_WIFI_CONNECTED) ? "true" : "false",
        s_ip,
        board_sd_mounted() ? "已挂载" : "无卡",
        board_sd_mounted() ? "true" : "false",
        has ? info.rssi : 0,
        (unsigned)board_audio_get_volume());

    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, buf);
}

static esp_err_t h_root(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, PAGE_HTML, sizeof(PAGE_HTML) - 1);
}

/* 音量调节：/api/vol?d=5 或 d=-5 */
static esp_err_t h_vol(httpd_req_t *req)
{
    char qs[32] = {0};
    if (httpd_req_get_url_query_str(req, qs, sizeof(qs)) == ESP_OK) {
        char v[12] = {0};
        if (httpd_query_key_value(qs, "d", v, sizeof(v)) == ESP_OK) {
            int d = atoi(v);
            int cur = (int)board_audio_get_volume() + d;
            if (cur < 0) cur = 0;
            if (cur > 100) cur = 100;
            board_audio_set_volume((uint8_t)cur);
        }
    }
    return h_status(req);
}

static esp_err_t h_play(httpd_req_t *req)
{
    board_diag_player_toggle();
    return h_status(req);
}

esp_err_t web_portal_start(void)
{
    if (s_server != NULL) {
        return ESP_OK;
    }
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.server_port = 80;
    cfg.stack_size = 8192;
    cfg.lru_purge_enable = true;
    cfg.max_uri_handlers = 8;

    esp_err_t e = httpd_start(&s_server, &cfg);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "httpd_start failed: %s", esp_err_to_name(e));
        s_server = NULL;
        return e;
    }
    httpd_uri_t u_root = { .uri = "/",           .method = HTTP_GET, .handler = h_root   };
    httpd_uri_t u_stat = { .uri = "/api/status", .method = HTTP_GET, .handler = h_status };
    httpd_uri_t u_vol  = { .uri = "/api/vol",    .method = HTTP_GET, .handler = h_vol    };
    httpd_uri_t u_play = { .uri = "/api/play",   .method = HTTP_GET, .handler = h_play   };
    httpd_register_uri_handler(s_server, &u_root);
    httpd_register_uri_handler(s_server, &u_stat);
    httpd_register_uri_handler(s_server, &u_vol);
    httpd_register_uri_handler(s_server, &u_play);

    ESP_LOGI(TAG, "web portal up: http://%s/", "192.168.1.x");
    return ESP_OK;
}

bool web_portal_running(void)
{
    return s_server != NULL;
}
