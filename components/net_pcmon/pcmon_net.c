/*
 * pcmon_net.c — PC VITALS 遥测拉取（GET http://<PC>:8765/metrics，1Hz，纯 HTTP）
 *
 * - 只在 ui_pc 页面可见时轮询（pcmon_net_set_active），退页即停
 * - 不引 cJSON：JSON 由本项目 PC 脚本生成，字段固定，用轻量 range 取值
 * - 失败/超时（> CONFIG_PCMON_OFFLINE_MS）不改快照 ⇒ UI 保留最后数值并变暗
 */
#include "pcmon_net.h"
#include "sdkconfig.h"

#include "esp_http_client.h"
#include "esp_attr.h"
#include "freertos/idf_additions.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "net_wifi.h"
#include "esp_wifi.h"
#include "lwip/sockets.h"
#include "lwip/inet.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "net_pcmon";

#define PCMON_RX_MAX 4096
#define PCMON_TIMEOUT_MS 1500
#define PCMON_BEACON_PORT 8766   /* PC 端 UDP 广播端口：{"pcmon":1,"port":8765} */

static SemaphoreHandle_t s_lock;
static pcmon_snapshot_t  s_snap;
static volatile bool     s_task_started;
static volatile bool     s_active;
static volatile bool     s_has_ok;
static int64_t           s_last_ok_us;   /* esp_timer 微秒 */
static EXT_RAM_BSS_ATTR char s_rx[PCMON_RX_MAX];
static int               s_rx_len;
static char              s_url[96];

/* ---------------------------------------------------------------- 轻量 JSON */

static const char *find_key(const char *s, const char *end, const char *key)
{
    char pat[40];
    const int n = snprintf(pat, sizeof(pat), "\"%s\":", key);
    if (n <= 0 || n >= (int)sizeof(pat)) {
        return NULL;
    }
    for (const char *p = s; p + n <= end; p++) {
        if (memcmp(p, pat, (size_t)n) == 0) {
            return p + n;
        }
    }
    return NULL;
}

/* s 指向 '{' 或 '['，返回配对括号之后的位置；跳过字符串里的括号 */
static const char *skip_span(const char *s, const char *end)
{
    if (s >= end || (*s != '{' && *s != '[')) {
        return NULL;
    }
    const char open = *s, close = (open == '{') ? '}' : ']';
    int depth = 0;
    for (const char *p = s; p < end; p++) {
        if (*p == '"') {
            p++;
            while (p < end && *p != '"') {
                if (*p == '\\' && p + 1 < end) p++;
                p++;
            }
            if (p >= end) return NULL;
        } else if (*p == open) {
            depth++;
        } else if (*p == close) {
            depth--;
            if (depth == 0) return p + 1;
        }
    }
    return NULL;
}

/* 取出 "key":{...} 的内部区间（不含大括号）；找不到返回 false */
static bool get_obj(const char *body, const char *end, const char *key,
                    const char **os, const char **oe)
{
    const char *q = find_key(body, end, key);
    if (q == NULL || q >= end || *q != '{') return false;
    const char *e = skip_span(q, end);
    if (e == NULL) return false;
    *os = q + 1;
    *oe = e - 1;
    return true;
}

static bool get_num(const char *s, const char *end, const char *key, double *out)
{
    const char *q = find_key(s, end, key);
    if (q == NULL || q >= end) return false;
    while (q < end && (*q == ' ' || *q == '\t')) q++;
    if (q >= end || (*q != '-' && !isdigit((unsigned char)*q))) return false;
    char *ep = NULL;
    const double v = strtod(q, &ep);
    if (ep == q) return false;
    *out = v;
    return true;
}

static int get_int(const char *s, const char *end, const char *key, int def)
{
    double v;
    if (!get_num(s, end, key, &v)) return def;
    return (int)(v >= 0 ? v + 0.5 : v - 0.5);
}

static float get_flt(const char *s, const char *end, const char *key, float def)
{
    double v;
    if (!get_num(s, end, key, &v)) return def;
    return (float)v;
}

/* 数字字段，null → *ok=false */
static bool get_num_or_null(const char *s, const char *end, const char *key, int *out)
{
    const char *q = find_key(s, end, key);
    if (q == NULL || q >= end) return false;
    while (q < end && (*q == ' ' || *q == '\t')) q++;
    if (q + 4 <= end && memcmp(q, "null", 4) == 0) return false;
    char *ep = NULL;
    const double v = strtod(q, &ep);
    if (ep == q) return false;
    *out = (int)(v >= 0 ? v + 0.5 : v - 0.5);
    return true;
}

static void get_str(const char *s, const char *end, const char *key, char *dst, size_t sz)
{
    if (sz == 0) return;
    dst[0] = 0;
    const char *q = find_key(s, end, key);
    if (q == NULL || q >= end || *q != '"') return;
    q++;
    size_t n = 0;
    while (q < end && *q != '"' && n + 1 < sz) {
        char c = *q++;
        if (c == '\\' && q < end) {
            c = *q++;
            if (c == 'n') c = '\n';
            else if (c == 't') c = '\t';
        }
        dst[n++] = c;
    }
    dst[n] = 0;
}

static void parse_body(const char *b, pcmon_snapshot_t *o)
{
    const char *end = b + strlen(b);
    memset(o, 0, sizeof(*o));
    o->cpu_temp_ok = false;
    o->gpu_temp_ok = false;

    {
        double v;
        if (get_num(b, end, "ts", &v)) o->ts_host = (uint32_t)v;
    }
    get_str(b, end, "host", o->host, sizeof(o->host));
    get_str(b, end, "os", o->os, sizeof(o->os));
    o->uptime_s = (uint32_t)get_int(b, end, "uptime_s", 0);

    const char *cs, *ce;
    if (get_obj(b, end, "cpu", &cs, &ce)) {
        o->cpu_pct = get_int(cs, ce, "pct", 0);
        o->cpu_temp_ok = get_num_or_null(cs, ce, "temp_c", &o->cpu_temp_c);
        get_str(cs, ce, "name", o->cpu_name, sizeof(o->cpu_name));
        o->threads = get_int(cs, ce, "threads", 0);
        o->cores = get_int(cs, ce, "cores", 0);
        o->p_cores = get_int(cs, ce, "p_cores", 0);
        o->e_cores = get_int(cs, ce, "e_cores", 0);
    }
    const char *gs, *ge;
    if (get_obj(b, end, "gpu", &gs, &ge)) {
        get_str(gs, ge, "name", o->gpu_name, sizeof(o->gpu_name));
        o->gpu_pct = get_int(gs, ge, "pct", 0);
        o->gpu_temp_ok = get_num_or_null(gs, ge, "temp_c", &o->gpu_temp_c);
        o->vram_used_gb = get_flt(gs, ge, "vram_used_gb", 0.0f);
        o->vram_total_gb = get_flt(gs, ge, "vram_total_gb", 0.0f);
    }
    const char *ms, *me;
    if (get_obj(b, end, "mem", &ms, &me)) {
        o->mem_pct = get_int(ms, me, "pct", 0);
        o->mem_used_gb = get_flt(ms, me, "used_gb", 0.0f);
        o->mem_free_gb = get_flt(ms, me, "free_gb", 0.0f);
        o->mem_total_gb = get_flt(ms, me, "total_gb", 0.0f);
        get_str(ms, me, "type", o->mem_type, sizeof(o->mem_type));
    }
    /* disks: 数组里每个 { ... } 一个卷 */
    const char *q = find_key(b, end, "disks");
    if (q != NULL && q < end && *q == '[') {
        const char *ae = skip_span(q, end);
        if (ae != NULL) {
            const char *p = q + 1;
            while (p < ae && o->disk_count < PCMON_MAX_DISKS) {
                const char *bs = memchr(p, '{', (size_t)(ae - p));
                if (bs == NULL) break;
                const char *be = skip_span(bs, ae);
                if (be == NULL) break;
                pcmon_disk_t *d = &o->disks[o->disk_count];
                get_str(bs, be, "letter", d->letter, sizeof(d->letter));
                get_str(bs, be, "label", d->label, sizeof(d->label));
                get_str(bs, be, "fs", d->fs, sizeof(d->fs));
                d->pct = get_int(bs, be, "pct", 0);
                d->used_gb = get_flt(bs, be, "used_gb", 0.0f);
                d->free_gb = get_flt(bs, be, "free_gb", 0.0f);
                d->total_gb = get_flt(bs, be, "total_gb", 0.0f);
                d->ok = d->letter[0] != 0;
                if (d->ok) o->disk_count++;
                p = be;
            }
        }
    }
}

/* ---------------------------------------------------------------- HTTP */

static esp_err_t on_http(esp_http_client_event_t *e)
{
    if (e->event_id == HTTP_EVENT_ON_DATA && e->data != NULL && e->data_len > 0) {
        int room = PCMON_RX_MAX - 1 - s_rx_len;
        int n = (e->data_len < room) ? e->data_len : room;
        if (n > 0) {
            memcpy(s_rx + s_rx_len, e->data, (size_t)n);
            s_rx_len += n;
            s_rx[s_rx_len] = 0;
        }
    }
    return ESP_OK;
}

static bool fetch_once(pcmon_snapshot_t *out)
{
    if (net_wifi_state() != NET_WIFI_CONNECTED) {
        return false;
    }
    s_rx_len = 0;
    s_rx[0] = 0;

    esp_http_client_config_t cfg = {
        .url               = s_url,
        .event_handler     = on_http,
        .timeout_ms        = PCMON_TIMEOUT_MS,
        .buffer_size       = 512,
        .buffer_size_tx    = 512,
        /* keep-alive：省掉每秒一次的 TCP 握手（握手期碰上 WiFi 延迟更容易超时） */
        .keep_alive_enable = true,
        .keep_alive_idle   = 10,
        .keep_alive_interval = 2,
        .keep_alive_count  = 3,
        .disable_auto_redirect = true,
    };
    esp_http_client_handle_t cli = esp_http_client_init(&cfg);
    if (cli == NULL) {
        return false;
    }
    const esp_err_t err = esp_http_client_perform(cli);
    const int code = esp_http_client_get_status_code(cli);
    esp_http_client_cleanup(cli);

    if (err != ESP_OK || code != 200 || s_rx_len < 40 || s_rx[0] != '{') {
        ESP_LOGD(TAG, "fetch fail: %s code=%d rx=%d", esp_err_to_name(err), code, s_rx_len);
        return false;
    }
    parse_body(s_rx, out);
    if (out->host[0] == 0 && out->cpu_pct == 0 && out->mem_total_gb == 0.0f) {
        ESP_LOGW(TAG, "parse gave empty snapshot (len %d)", s_rx_len);
        return false;
    }
    return true;
}

/* ---------------------------------------------------------------- PC 发现（UDP 广播）

 * PC 的 LAN IP 会被 DHCP 改动（重启后实测 192.168.1.2 → .12），写死 IP 会连不上。
 * PC 脚本每 2s 向子网广播发 {"pcmon":1,"port":8765}；这里收到后把 s_url 换成广播源地址。 */
static int udp_beacon_open(void)
{
    int fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (fd < 0) return -1;
    struct sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(PCMON_BEACON_PORT);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(fd, (struct sockaddr *)&a, sizeof(a)) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static void udp_beacon_poll(int fd)
{
    char buf[128];
    for (;;) {
        struct sockaddr_in from;
        socklen_t fl = sizeof(from);
        const int n = recvfrom(fd, buf, sizeof(buf) - 1, MSG_DONTWAIT, (struct sockaddr *)&from, &fl);
        if (n <= 0) break;
        buf[n] = 0;
        if (strstr(buf, "\"pcmon\"") == NULL) continue;
        int port = CONFIG_PCMON_PORT;
        const char *pp = strstr(buf, "\"port\"");
        if (pp != NULL) {
            const char *c = strchr(pp, ':');
            if (c != NULL) port = atoi(c + 1);
        }
        if (port <= 0 || port > 65535) continue;
        char ip[24];
        const struct in_addr ia = from.sin_addr;
        strncpy(ip, inet_ntoa(ia), sizeof(ip) - 1);
        ip[sizeof(ip) - 1] = 0;
        if (ip[0] == 0 || strncmp(ip, "0.", 2) == 0) continue;
        char nu[96];
        snprintf(nu, sizeof(nu), "http://%s:%d/metrics", ip, port);
        if (strcmp(nu, s_url) != 0) {
            strncpy(s_url, nu, sizeof(s_url) - 1);
            s_url[sizeof(s_url) - 1] = 0;
            ESP_LOGI(TAG, "beacon: PC at %s:%d -> %s", ip, port, s_url);
        }
    }
}

/* ---------------------------------------------------------------- task */

static void pcmon_task(void *arg)
{
    (void)arg;
    static EXT_RAM_BSS_ATTR pcmon_snapshot_t tmp;   /* 单任务用；放 PSRAM，省内部 RAM */

    while (net_wifi_state() != NET_WIFI_CONNECTED) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }

    const int udp = udp_beacon_open();
    if (udp < 0) {
        ESP_LOGW(TAG, "beacon socket open failed (port %d); fallback to %s", PCMON_BEACON_PORT, s_url);
    }
    bool last_online = false;
    while (1) {
        if (udp >= 0) {
            udp_beacon_poll(udp);
        }
        if (!s_active) {
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        const int64_t t_loop = esp_timer_get_time();
        if (fetch_once(&tmp)) {
            xSemaphoreTake(s_lock, portMAX_DELAY);
            const uint32_t seq = s_snap.seq + 1;
            tmp.seq = seq;
            s_snap = tmp;
            s_last_ok_us = esp_timer_get_time();
            s_has_ok = true;
            xSemaphoreGive(s_lock);
            if (!last_online) {
                ESP_LOGI(TAG, "online: host=%s cpu=%d%%/%dC gpu=%d%%/%dC mem=%d%% disks=%d",
                         tmp.host, tmp.cpu_pct, tmp.cpu_temp_ok ? tmp.cpu_temp_c : -1,
                         tmp.gpu_pct, tmp.gpu_temp_ok ? tmp.gpu_temp_c : -1,
                         tmp.mem_pct, tmp.disk_count);
            }
            last_online = true;
#if CONFIG_PCMON_DEBUG_LOG
            ESP_LOGI(TAG, "cpu %d%% %dC | gpu %d%% %dC vram %.1f/%.1f | mem %d%% | disk %d",
                     tmp.cpu_pct, tmp.cpu_temp_c, tmp.gpu_pct, tmp.gpu_temp_c,
                     tmp.vram_used_gb, tmp.vram_total_gb, tmp.mem_pct, tmp.disk_count);
#endif
        } else if (last_online) {
            const int64_t age_ms = s_has_ok ? (esp_timer_get_time() - s_last_ok_us) / 1000 : 999999;
            if (age_ms > CONFIG_PCMON_OFFLINE_MS) {
                ESP_LOGW(TAG, "offline (age %lld ms)", (long long)age_ms);
                last_online = false;
            }
        }
        /* 固定 1s 节拍：把本次抓取的耗时从等待里扣掉（原来 fetch 超时会拖成 1s+超时，连续两次失败更容易顶到 3s 离线阈值） */
        const int el_ms = (int)((esp_timer_get_time() - t_loop) / 1000);
        int wait_ms = CONFIG_PCMON_POLL_MS - el_ms;
        if (wait_ms < 50) wait_ms = 50;
        vTaskDelay(pdMS_TO_TICKS(wait_ms));
    }
}

/* ---------------------------------------------------------------- API */

void pcmon_net_start(void)
{
    if (s_task_started) {
        return;
    }
    if (s_lock == NULL) {
        s_lock = xSemaphoreCreateMutex();
        configASSERT(s_lock != NULL);
    }
    snprintf(s_url, sizeof(s_url), "http://%s:%d/metrics", CONFIG_PCMON_HOST, CONFIG_PCMON_PORT);
    memset(&s_snap, 0, sizeof(s_snap));
    /* ★ 栈放 PSRAM：内部 DMA RAM 很紧（TinyUSB MSC 挂 SD 要 ~17KB 连续 DMA 块） */
    if (xTaskCreateWithCaps(pcmon_task, "pcmon_net", 5120, NULL, 3, NULL,
                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS) {
        s_task_started = true;
        ESP_LOGI(TAG, "task started -> %s (poll %d ms, offline %d ms)",
                 s_url, CONFIG_PCMON_POLL_MS, CONFIG_PCMON_OFFLINE_MS);
    } else {
        ESP_LOGE(TAG, "task create failed");
    }
}

/* WiFi 省电模式：默认 MIN_MODEM 会让收包按 DTIM 睡眠唤醒，偶发几百 ms 延迟 ⇒ HTTP 700ms 超时误判离线。
 * 页面可见期间临时关掉省电（WIFI_PS_NONE），退页恢复原来的模式。 */
static wifi_ps_type_t s_saved_ps = WIFI_PS_MIN_MODEM;
static bool s_ps_saved = false;

void pcmon_net_set_active(bool active)
{
    s_active = active;
    if (net_wifi_state() != NET_WIFI_CONNECTED) {
        return;
    }
    if (active) {
        if (!s_ps_saved) {
            wifi_ps_type_t cur = WIFI_PS_MIN_MODEM;
            if (esp_wifi_get_ps(&cur) == ESP_OK) {
                s_saved_ps = cur;
                s_ps_saved = true;
            }
            esp_wifi_set_ps(WIFI_PS_NONE);
        }
    } else if (s_ps_saved) {
        esp_wifi_set_ps(s_saved_ps);
        s_ps_saved = false;
    }
}

bool pcmon_net_get(pcmon_snapshot_t *out, uint32_t *age_ms)
{
    if (s_lock == NULL) {
        if (out) memset(out, 0, sizeof(*out));
        if (age_ms) *age_ms = 0xFFFFFFFFu;
        return false;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (out) *out = s_snap;
    const bool has = s_has_ok;
    const int64_t last = s_last_ok_us;
    xSemaphoreGive(s_lock);
    if (age_ms) {
        if (has) {
            int64_t age = (esp_timer_get_time() - last) / 1000;
            *age_ms = (age < 0) ? 0 : (age > 0xFFFFFFF0LL ? 0xFFFFFFF0u : (uint32_t)age);
        } else {
            *age_ms = 0xFFFFFFFFu;
        }
    }
    return has;
}

bool pcmon_net_online(uint32_t age_ms)
{
    return age_ms <= (uint32_t)CONFIG_PCMON_OFFLINE_MS;
}
