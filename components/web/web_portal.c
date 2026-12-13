/*
 * web_portal.c — 板子上的小网站（esp_http_server）
 *
 * 浏览器打开 http://<IP>/ 即可看到时间/状态并控制音量、播放。
 * 电脑端零安装：浏览器就是客户端。
 */
#include "web_portal.h"

#include <string.h>
#include <stdio.h>
#include <stdbool.h>
#include <stdlib.h>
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
".sec{font-size:12px;color:#7d8899;letter-spacing:1px;margin:22px 0 8px}"
".list{max-height:220px;overflow-y:auto;border-radius:12px;"
"background:rgba(255,255,255,.02);border:1px solid rgba(255,255,255,.05)}"
".row2{display:flex;align-items:center;gap:10px;padding:11px 14px;cursor:pointer;"
"border-bottom:1px solid rgba(255,255,255,.04);transition:.12s}"
".row2:last-child{border-bottom:none}"
".row2:hover{background:rgba(92,169,255,.12)}"
".row2.cur{background:rgba(74,222,128,.12)}"
".idx{width:22px;color:#5a6674;font-size:13px;text-align:right}"
".nm{flex:1;font-size:15px;color:#dfe8f3;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}"
".row2.cur .nm{color:#4ade80}"
".prog{height:6px;background:rgba(255,255,255,.06);border-radius:3px;margin-top:14px;overflow:hidden}"
".progf{height:100%;width:0;background:#8ecfff;border-radius:3px;transition:.3s}"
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
"<div class=prog><div class=progf id=pf></div></div>"
"<div class=sec>歌单 (SD 卡)</div>"
"<div class=list id=list><div style='padding:14px;color:#5a6674;font-size:13px'>加载中…</div></div>"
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
"if(d.prog>=0){pf.style.width=d.prog+'%'}else{pf.style.width='0'}"
"}"
"function loadTracks(){fetch('/api/tracks').then(r=>r.json()).then(function(ts){"
"var L=document.getElementById('list');"
"if(!ts.length){L.innerHTML=\"<div style='padding:14px;color:#5a6674;font-size:13px'>SD 卡没有音乐</div>\";return}"
"L.innerHTML='';ts.forEach(function(t){"
"var e=document.createElement('div');e.className='row2';e.dataset.i=t.i;"
"e.innerHTML='<span class=idx>'+(t.i+1)+'</span><span class=nm></span>';"
"e.querySelector('.nm').textContent=t.n;"
"e.onclick=function(){api('/api/pick?i='+t.i);hlt(t.i)};"
"L.appendChild(e)})}).catch(function(){})}"
"function hlt(i){document.querySelectorAll('.row2').forEach(function(e){e.classList.toggle('cur',+e.dataset.i===i)})}"
"function tick(){fetch('/api/status').then(r=>r.json()).then(upd).catch(function(){})}"
"loadTracks();tick();setInterval(tick,1000);"
"</script></body></html>";

/* ---------------- 状态 JSON ---------------- */
/* JSON 转义 + UTF-8 安全截断：
 * ★ 底层歌名缓冲是定长 48B，中文名会被截在半个 UTF-8 字符上 ⇒ 产生非法字节，
 *   前端 JSON.parse 会炸。这里遇到残缺的多字节序列就停止，保证输出是合法 UTF-8。 */
static void json_escape_append(char *out, size_t cap, const char *s)
{
    size_t n = strlen(out);
    const unsigned char *p = (const unsigned char *)s;
    while (*p && n + 8 < cap) {
        unsigned char c = *p;
        if (c == '"' || c == '\\') {
            out[n++] = '\\'; out[n++] = (char)c; p++;
        } else if (c == '\n') {
            out[n++] = '\\'; out[n++] = 'n'; p++;
        } else if (c < 0x20) {
            out[n++] = ' '; p++;
        } else if (c < 0x80) {
            out[n++] = (char)c; p++;
        } else {
            int len = 0;
            if ((c & 0xE0) == 0xC0)      len = 2;
            else if ((c & 0xF0) == 0xE0) len = 3;
            else if ((c & 0xF8) == 0xF0) len = 4;
            else { p++; continue; }              /* 非法 lead 字节，跳过 */
            bool ok = true;
            for (int k = 1; k < len; k++) {      /* 后续字节必须都是 10xxxxxx */
                if ((p[k] & 0xC0) != 0x80) { ok = false; break; }
            }
            if (!ok) break;                      /* 残缺尾巴（被截断）：到此为止 */
            if (n + (size_t)len + 8 >= cap) break;
            memcpy(&out[n], p, (size_t)len);
            n += (size_t)len;
            p += len;
        }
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

    /* 播放进度百分比；未载入曲目返回 -1（前端据此隐藏进度） */
    int prog = -1;
    uint32_t cur_ms = 0, tot_ms = 0;
    if (board_diag_player_progress(&cur_ms, &tot_ms) && tot_ms > 0) {
        prog = (int)((uint64_t)cur_ms * 100 / tot_ms);
        if (prog > 100) prog = 100;
    }

    snprintf(buf, sizeof(buf),
        "{\"time\":\"%s\",\"date\":\"%s\",\"wifi\":\"%s\",\"wifi_ok\":%s,"
        "\"ip\":\"%s\",\"sd\":\"%s\",\"sd_ok\":%s,\"rssi\":%d,\"vol\":%u,\"prog\":%d}",
        hhmm, date, s_ssid,
        (st == NET_WIFI_CONNECTED) ? "true" : "false",
        s_ip,
        board_sd_mounted() ? "已挂载" : "无卡",
        board_sd_mounted() ? "true" : "false",
        has ? info.rssi : 0,
        (unsigned)board_audio_get_volume(),
        prog);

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

/* 歌单：/api/tracks -> [{"i":0,"n":"songname"},...] */
static esp_err_t h_tracks(httpd_req_t *req)
{
    int n = board_diag_player_track_count();
    char name[64];
    char out[224];
    /* 边发边拼：先发 '['，逐条拼 json 片段 */
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_sendstr_chunk(req, "[");
    for (int i = 0; i < n; i++) {
        if (!board_diag_player_track_name(i, name, sizeof(name))) {
            continue;
        }
        char esc[160] = {0};    /* ★ 必须清零：json_escape_append 从 strlen 往后追加 */
        json_escape_append(esc, sizeof(esc), name);
        snprintf(out, sizeof(out), "%s{\"i\":%d,\"n\":\"%s\"}",
                 i ? "," : "", i, esc);
        httpd_resp_sendstr_chunk(req, out);
    }
    httpd_resp_sendstr_chunk(req, "]");
    return httpd_resp_sendstr_chunk(req, NULL);
}

/* 点播：/api/pick?i=3 */
static esp_err_t h_pick(httpd_req_t *req)
{
    char qs[32] = {0};
    if (httpd_req_get_url_query_str(req, qs, sizeof(qs)) == ESP_OK) {
        char v[12] = {0};
        if (httpd_query_key_value(qs, "i", v, sizeof(v)) == ESP_OK) {
            int i = atoi(v);
            board_diag_player_play(i);
        }
    }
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
    httpd_uri_t u_trk  = { .uri = "/api/tracks", .method = HTTP_GET, .handler = h_tracks };
    httpd_uri_t u_pick = { .uri = "/api/pick",   .method = HTTP_GET, .handler = h_pick   };
    httpd_register_uri_handler(s_server, &u_root);
    httpd_register_uri_handler(s_server, &u_stat);
    httpd_register_uri_handler(s_server, &u_vol);
    httpd_register_uri_handler(s_server, &u_play);
    httpd_register_uri_handler(s_server, &u_trk);
    httpd_register_uri_handler(s_server, &u_pick);

    ESP_LOGI(TAG, "web portal up: http://%s/", "192.168.1.x");
    return ESP_OK;
}

bool web_portal_running(void)
{
    return s_server != NULL;
}
