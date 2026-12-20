/**
 * @file    bili_hot.c
 * @brief   B 站热搜抓取（P4 版；逻辑照 S31 components/netapp/src/bili_hot.c）
 *
 * 两档数据源：
 *   ① 直连 https://api.bilibili.com/x/web-interface/search/square?limit=10（走证书包）
 *   ② 兜底：CONFIG_APP_BILI_RELAY = "host:port" ⇒ http://host:port/api/bili.txt
 *      （S31 实录：设备直连 B 站 TLS 可能 select() timeout，PC 中转已验证可用）
 *   直连一旦失败一次，之后优先走中转（不在每次刷新都白等 12 秒 TLS 超时）。
 */
#include "bili_hot.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>

#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_attr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "sdkconfig.h"
#include "net_wifi.h"
#include "net_gate.h"

#ifndef CONFIG_APP_BILI_RELAY
#define CONFIG_APP_BILI_RELAY ""
#endif

static const char *TAG = "bili_hot";

#define BILI_DIRECT_URL "https://api.bilibili.com/x/web-interface/search/square?limit=10"
#define BILI_RX_MAX     (24 * 1024)
#define BILI_PERIOD_MS  (10 * 60 * 1000)
#define BILI_FAIL_MS    (90 * 1000)
#define BILI_TIMEOUT    12000

static SemaphoreHandle_t s_lock;
static EXT_RAM_BSS_ATTR bili_data_t s_snap;   /* PSRAM BSS：内部 RAM 留给 TLS/DMA */
static char             *s_rx;
static int               s_rx_len;
static volatile bool     s_force;
static bool              s_direct_dead;   /* 直连实测失败过 ⇒ 之后先试中转 */

static esp_err_t on_http(esp_http_client_event_t *e)
{
    if (e->event_id == HTTP_EVENT_ON_DATA && s_rx != NULL)
    {
        int room = BILI_RX_MAX - 1 - s_rx_len;
        if (room > 0)
        {
            int n = e->data_len < room ? e->data_len : room;
            memcpy(s_rx + s_rx_len, e->data, (size_t)n);
            s_rx_len += n;
            s_rx[s_rx_len] = 0;
        }
    }
    return ESP_OK;
}

/* ---------------- 解析：JSON（直连） ---------------- */

/* 把 JSON 字符串里的一段拷出来（处理 \" \\ \/ \uXXXX），结果截到 osz-1 */
static void json_copy_str(const char *p, const char *end, char *out, size_t osz)
{
    size_t o = 0;
    while (p < end && *p != '"' && o + 5 < osz)
    {
        if (*p == '\\' && p + 1 < end)
        {
            char c = p[1];
            if (c == 'u' && p + 5 < end)
            {
                unsigned cp = 0;
                for (int i = 2; i < 6; i++)
                {
                    char h = p[i];
                    cp <<= 4;
                    if (h >= '0' && h <= '9') cp |= (unsigned)(h - '0');
                    else if (h >= 'a' && h <= 'f') cp |= (unsigned)(h - 'a' + 10);
                    else if (h >= 'A' && h <= 'F') cp |= (unsigned)(h - 'A' + 10);
                }
                if (cp < 0x80)
                {
                    out[o++] = (char)cp;
                }
                else if (cp < 0x800)
                {
                    out[o++] = (char)(0xC0 | (cp >> 6));
                    out[o++] = (char)(0x80 | (cp & 0x3F));
                }
                else
                {
                    out[o++] = (char)(0xE0 | (cp >> 12));
                    out[o++] = (char)(0x80 | ((cp >> 6) & 0x3F));
                    out[o++] = (char)(0x80 | (cp & 0x3F));
                }
                p += 6;
                continue;
            }
            out[o++] = c;
            p += 2;
            continue;
        }
        out[o++] = *p++;
    }
    out[o] = 0;
}

/* 以 "keyword":" 为锚点逐条取；每条后面 600 字节内找 "heat_score": */
static int parse_json(bili_data_t *out, const char *txt)
{
    int n = 0;
    const char *p = txt;
    while (n < BILI_N)
    {
        const char *k = strstr(p, "\"keyword\":\"");
        if (k == NULL)
        {
            break;
        }
        k += 11;
        const char *q = k;
        while (*q && *q != '"')
        {
            q += (*q == '\\' && q[1]) ? 2 : 1;
        }
        json_copy_str(k, q, out->item[n].word, sizeof(out->item[n].word));
        long heat = 0;
        const char *h = strstr(q, "\"heat_score\":");
        if (h != NULL && h < q + 600)
        {
            heat = atol(h + 13);
        }
        out->item[n].heat = heat;
        out->item[n].rank = n + 1;
        n++;
        p = q + 1;
    }
    return n;
}

/* ---------------- 解析：纯文本 `词|热度`（PC 中转） ---------------- */
static int parse_list(bili_data_t *out, const char *txt, int len)
{
    int n = 0;
    const char *p = txt;
    const char *lim = txt + len;
    while (n < BILI_N && p < lim)
    {
        const char *e = p;
        while (e < lim && *e != '\n' && *e != '\r')
        {
            e++;
        }
        if (e > p + 1)
        {
            const char *bar = p;
            while (bar < e && *bar != '|')
            {
                bar++;
            }
            size_t wl = (size_t)(bar - p);
            if (wl >= sizeof(out->item[n].word))
            {
                wl = sizeof(out->item[n].word) - 1;
            }
            memcpy(out->item[n].word, p, wl);
            out->item[n].word[wl] = 0;
            out->item[n].heat = (bar < e) ? atol(bar + 1) : 0;
            out->item[n].rank = n + 1;
            n++;
        }
        p = e;
        while (p < lim && (*p == '\n' || *p == '\r'))
        {
            p++;
        }
    }
    return n;
}

/* ---------------- 抓取 ---------------- */

static bool rx_ensure(void)
{
    if (s_rx == NULL)
    {
        s_rx = heap_caps_malloc(BILI_RX_MAX, MALLOC_CAP_SPIRAM);
        if (s_rx == NULL)
        {
            s_rx = heap_caps_malloc(BILI_RX_MAX, MALLOC_CAP_DEFAULT);
        }
    }
    return s_rx != NULL;
}

static int http_get(const char *url, bool tls, int *out_code)
{
    s_rx_len = 0;
    s_rx[0] = 0;

    esp_http_client_config_t cfg = {
        .url               = url,
        .event_handler     = on_http,
        .timeout_ms        = BILI_TIMEOUT,
        .user_agent        = "p4-desktop",
        .keep_alive_enable = false,
    };
    if (tls)
    {
        cfg.crt_bundle_attach = esp_crt_bundle_attach;
    }
    esp_http_client_handle_t cli = esp_http_client_init(&cfg);
    if (cli == NULL)
    {
        *out_code = -1;
        return ESP_FAIL;
    }
    esp_err_t err = esp_http_client_perform(cli);
    *out_code = esp_http_client_get_status_code(cli);
    esp_http_client_cleanup(cli);
    return (int)err;
}

static bool fetch_direct(bili_data_t *out)
{
    int code = 0;
    int err = http_get(BILI_DIRECT_URL, true, &code);
    out->http_code = code;
    if (err != 0 || code != 200 || s_rx_len < 100)
    {
        ESP_LOGW(TAG, "direct fail: %s http %d rx %d",
                 esp_err_to_name((esp_err_t)err), code, s_rx_len);
        return false;
    }
    int n = parse_json(out, s_rx);
    out->count = n;
    if (n < 3)
    {
        ESP_LOGW(TAG, "direct parse too few (%d)", n);
        return false;
    }
    ESP_LOGI(TAG, "direct OK %d items, #1 %s (heat %ld)", n, out->item[0].word, out->item[0].heat);
    return true;
}

static bool fetch_relay(bili_data_t *out)
{
    char url[160];
    snprintf(url, sizeof(url), "http://%s/api/bili.txt", CONFIG_APP_BILI_RELAY);
    int code = 0;
    int err = http_get(url, false, &code);
    out->http_code = code;
    if (err != 0 || code != 200 || s_rx_len < 20)
    {
        ESP_LOGW(TAG, "relay fail: %s http %d rx %d",
                 esp_err_to_name((esp_err_t)err), code, s_rx_len);
        return false;
    }
    int n = parse_list(out, s_rx, s_rx_len);
    out->count = n;
    if (n < 3)
    {
        ESP_LOGW(TAG, "relay parse too few (%d)", n);
        return false;
    }
    ESP_LOGI(TAG, "relay OK %d items, #1 %s (heat %ld)", n, out->item[0].word, out->item[0].heat);
    return true;
}

static bool fetch_auto(bili_data_t *out)
{
    if (!rx_ensure())
    {
        return false;
    }
    const bool have_relay = (CONFIG_APP_BILI_RELAY[0] != '\0');
    if (!s_direct_dead)
    {
        if (fetch_direct(out))
        {
            return true;
        }
        if (have_relay)
        {
            s_direct_dead = true;
            ESP_LOGW(TAG, "direct dead -> relay from now on");
        }
    }
    if (have_relay)
    {
        return fetch_relay(out);
    }
    return false;
}

static void bili_task(void *arg)
{
    (void)arg;

    while (net_wifi_state() != NET_WIFI_CONNECTED)
    {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
    vTaskDelay(pdMS_TO_TICKS(5000));    /* 等 SNTP / 邻居任务先跑 */

    for (;;)
    {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_snap.state = BILI_LOADING;
        xSemaphoreGive(s_lock);

        bili_data_t tmp;
        memset(&tmp, 0, sizeof(tmp));
        /* ★ 2026-12-21：与 net_hf 共用 TLS 串行闸（一次只允许一个 HTTPS 握手） */
        bool gate_ok = net_gate_take(120000);
        bool ok = fetch_auto(&tmp);
        net_gate_give();
        if (!gate_ok)
        {
            ESP_LOGW(TAG, "net gate timeout (proceeded)");
        }

        xSemaphoreTake(s_lock, portMAX_DELAY);
        if (ok)
        {
            time_t now = 0;
            struct tm tm_now;
            time(&now);
            localtime_r(&now, &tm_now);
            strftime(tmp.updated, sizeof(tmp.updated), "%m-%d %H:%M", &tm_now);
            tmp.gen = s_snap.gen + 1;
            tmp.state = BILI_OK;
            s_snap = tmp;
        }
        else
        {
            s_snap.state = BILI_FAIL;
        }
        xSemaphoreGive(s_lock);

        int wait_ms = ok ? BILI_PERIOD_MS : BILI_FAIL_MS;
        s_force = false;
        for (int w = 0; w < wait_ms; w += 1000)
        {
            if (s_force)
            {
                break;
            }
            if ((w % 10000) == 0 && net_wifi_state() != NET_WIFI_CONNECTED)
            {
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(1000));
        }
    }
}

void bili_start(void)
{
    if (s_lock != NULL)
    {
        return;
    }
    s_lock = xSemaphoreCreateMutex();
    configASSERT(s_lock != NULL);
    memset(&s_snap, 0, sizeof(s_snap));
    s_snap.state = BILI_INIT;
    if (xTaskCreate(bili_task, "bili_hot", 6144, NULL, 3, NULL) == pdPASS)
    {
        ESP_LOGI(TAG, "bili_hot task started");
    }
    else
    {
        ESP_LOGE(TAG, "task create failed");
    }
}

void bili_refresh_now(void)
{
    s_force = true;
}

void bili_get(bili_data_t *out)
{
    if (s_lock == NULL)
    {
        memset(out, 0, sizeof(*out));
        out->state = BILI_INIT;
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *out = s_snap;
    xSemaphoreGive(s_lock);
}
