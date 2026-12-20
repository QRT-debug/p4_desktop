/**
 * @file    ai_rank.c
 * @brief   国内 AI 产品榜（AICPB）抓取 + 解析 —— 从 S31 components/netapp/src/ai_rank.c 移植
 *          （2026-12-21；解析逻辑原样，接口换成 P4 的 net_wifi / net_gate / NVS blob）
 *
 * 数据源（2026-12-21 实测）：
 *   https://www.aicpb.com/ai-rankings/products/china-ai-rankings
 *   - 可直连（200 / 1.37s），服务器支持 gzip（27,308 B → 解压 121,722 B / 0.47s 量级）
 *   - 完整榜单只在 SSR HTML 的 <script type="application/ld+json"> 里（JSON-LD ItemList）
 *   - JSON-LD 只含「排位 + 中文产品名」，**没有访问量数值**
 *   - Edition "Jun 2026"，站点文案现写 updated monthly ⇒ 刷新周期 24h 足够
 *
 * 解析策略（不引 JSON 库，纯字符串搜索，同 S31）：
 *   1) 定位 application/ld+json 块（到 </script>）
 *   2) 用 "by Website Visits" / "by App" 分别定位两份 ItemList（纯 ASCII 锚点）
 *   3) 各自循环取 "position":N 与 "name":"..."（顺序固定：position 在前）
 *   4) 中文名存 cn；另走内置映射表产出英文名 name（未映射 → "AI PRODUCT #N"）
 *
 * 与 S31 的差异（P4）：
 *   - wifi_sta_connected() → net_wifi_state()==NET_WIFI_CONNECTED
 *   - 抓取前过 net_gate（与 bili / hf 共用 TLS 串行闸）
 *   - 首拉等 15s（排 bili 5s、hf 10s 之后）
 *   - data_cache → NVS blob（namespace "ai"）
 *   - month：S31 取全文首个 dateModified（那是数据集的 2026-07-08）；
 *            这里在 website 分节内找 → "Jun 2026"
 */
#include "ai_rank.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>

#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "miniz.h"          /* esp_rom 自带（tinfl） */
#include "nvs.h"
#include "net_wifi.h"
#include "net_gate.h"

static const char *TAG = "ai_rank";

#define AR_URL           "https://www.aicpb.com/ai-rankings/products/china-ai-rankings"
#define AR_RAW_MAX       (32 * 1024)                 /* gzip 压缩后实测 27KB */
#define AR_PLAIN_MAX     (160 * 1024)                /* 未压缩实测 121KB */
#define AR_OK_PERIOD_MS  (24 * 60 * 60 * 1000)       /* 站点月度更新，一天一次足够 */
#define AR_FAIL_PERIOD_MS (30 * 60 * 1000)
#define AR_TIMEOUT_MS    20000
#define AR_FIRST_WAIT_MS 15000                       /* 排 bili(5s) / hf(10s) 之后 */

#define AR_NVS_NS        "ai"
#define AR_NVS_KEY       "snap"

static SemaphoreHandle_t s_lock;
static EXT_RAM_BSS_ATTR ai_rank_data_t s_snap;
static uint8_t          *s_rx;        /* 原始响应（PSRAM） */
static uint8_t          *s_txt;       /* 解压后文本（PSRAM） */
static int               s_rx_len;
static volatile bool     s_force;
static bool              s_use_gzip = true;
static bool              s_task_started;

/* ---------------- NVS 缓存 ---------------- */

static void ai_cache_save(const ai_rank_data_t *d)
{
    nvs_handle_t h;
    if (nvs_open(AR_NVS_NS, NVS_READWRITE, &h) != ESP_OK)
    {
        return;
    }
    if (nvs_set_blob(h, AR_NVS_KEY, d, sizeof(*d)) == ESP_OK)
    {
        nvs_commit(h);
    }
    nvs_close(h);
}

static bool ai_cache_load(ai_rank_data_t *d)
{
    nvs_handle_t h;
    size_t sz = sizeof(*d);
    if (nvs_open(AR_NVS_NS, NVS_READONLY, &h) != ESP_OK)
    {
        return false;
    }
    esp_err_t e = nvs_get_blob(h, AR_NVS_KEY, d, &sz);
    nvs_close(h);
    return (e == ESP_OK) && (sz == sizeof(*d));
}

/* ---------------- 中文名 → 英文展示名（照 S31 映射表） ---------------- */

typedef struct
{
    const char *cn;
    const char *en;
} ar_map_t;

static const ar_map_t s_map[] = {
    { "DeepSeek",                          "DeepSeek" },
    { "纳米AI搜索",                         "Nano AI Search" },
    { "豆包｜抖音",                         "Doubao" },
    { "纳米AI",                             "Nano AI" },
    { "AI 搜索｜百度",                      "Baidu AI Search" },
    { "千问 qianwen.com｜阿里",             "Qwen (Alibaba)" },
    { "Kimi｜月之暗面",                     "Kimi" },
    { "Qwen.ai｜阿里",                      "Qwen.ai" },
    { "百度文库",                           "Baidu Wenku" },
    { "腾讯元宝",                           "Tencent Yuanbao" },
    { "豆包 - 字节跳动旗下 AI 助手",         "Doubao" },
    { "千问 - 阿里最强模型官方AI助手",       "Qwen" },
    { "夸克-阿里AI旗舰应用",                 "Quark" },
    { "DeepSeek - AI 智能助手",             "DeepSeek" },
    { "腾讯元宝-「DeepSeek+」智能新体验",    "Tencent Yuanbao" },
    { "百度网盘",                           "Baidu Netdisk" },
    { "即梦AI - 抖音旗下AI图片和视频工具",   "Jimeng AI" },
    { "可灵AI - AI图片&视频创作工具",        "Kling AI" },
    { "纳米AI - 首创多智能体蜂群",           "Nano AI" },
    { "Kimi",                              "Kimi" },
};

static const char *map_name(const char *cn, int rank, char *buf, size_t bsz)
{
    for (size_t i = 0; i < sizeof(s_map) / sizeof(s_map[0]); i++)
    {
        if (strcmp(cn, s_map[i].cn) == 0)
        {
            return s_map[i].en;
        }
    }
    snprintf(buf, bsz, "AI PRODUCT #%d", rank);
    return buf;
}

/* ---------------- HTTP ---------------- */

static esp_err_t on_http(esp_http_client_event_t *e)
{
    if (e->event_id == HTTP_EVENT_ON_DATA)
    {
        int room = AR_RAW_MAX - s_rx_len;
        if (room > 0 && s_rx != NULL)
        {
            int n = e->data_len < room ? e->data_len : room;
            memcpy(s_rx + s_rx_len, e->data, (size_t)n);
            s_rx_len += n;
        }
    }
    return ESP_OK;
}

/* 跳过 gzip 头，返回 deflate 数据指针并更新 len（已去掉尾部 8 字节 CRC/ISIZE） */
static const uint8_t *gz_payload(const uint8_t *p, size_t *len)
{
    if (*len < 18 || p[0] != 0x1f || p[1] != 0x8b || p[2] != 8)
    {
        return NULL;
    }
    size_t off = 10;
    uint8_t flg = p[3];
    if (flg & 0x04)   /* FEXTRA */
    {
        if (off + 2 > *len) { return NULL; }
        off += 2 + (size_t)(p[off] | (p[off + 1] << 8));
    }
    if (flg & 0x08)   /* FNAME */
    {
        while (off < *len && p[off] != 0) { off++; }
        off++;
    }
    if (flg & 0x10)   /* FCOMMENT */
    {
        while (off < *len && p[off] != 0) { off++; }
        off++;
    }
    if (flg & 0x02) { off += 2; }   /* FHCRC */
    if (off + 8 >= *len) { return NULL; }
    *len = *len - off - 8;
    return p + off;
}

/* ---------------- JSON-LD 解析 ---------------- */

/* 在 [p, lim) 内抓 10 条：position + name，写入 items */
static int parse_list(const char *p, const char *lim, ai_rank_item_t *items, int max_n)
{
    int n = 0;
    char fb[24];
    while (n < max_n)
    {
        const char *pp = strstr(p, "\"position\":");
        if (pp == NULL || pp >= lim) { break; }
        int rank = atoi(pp + 11);

        const char *np = strstr(pp, "\"name\":\"");
        if (np == NULL || np >= lim) { break; }
        np += 8;
        const char *ne = strchr(np, '"');
        if (ne == NULL || ne >= lim) { break; }

        char cn[96];
        size_t cl = (size_t)(ne - np);
        if (cl >= sizeof(cn)) { cl = sizeof(cn) - 1; }
        memcpy(cn, np, cl);
        cn[cl] = 0;

        items[n].rank = rank;
        snprintf(items[n].name, sizeof(items[n].name), "%s", map_name(cn, rank, fb, sizeof(fb)));
        snprintf(items[n].cn, sizeof(items[n].cn), "%s", cn);   /* 中文原名（UTF-8 原样保存） */
        n++;
        p = ne;
    }
    return n;
}

static bool parse_page(ai_rank_data_t *out, const char *txt)
{
    const char *ld = strstr(txt, "application/ld+json");
    if (ld == NULL) { return false; }
    const char *ld_end = strstr(ld, "</script>");
    if (ld_end == NULL) { ld_end = txt + strlen(txt); }

    /* 两份 ItemList：Website 靠 "by Website Visits"，App 靠 "by App"（2026-12-21 实测各 1 次） */
    const char *wseg = strstr(ld, "by Website Visits");
    const char *aseg = strstr(ld, "by App");
    if (wseg == NULL || aseg == NULL || wseg > ld_end || aseg > ld_end)
    {
        ESP_LOGW(TAG, "ld segments not found");
        return false;
    }

    /* Website 段：从锚点到 App 段（若 App 在 Website 之后） */
    const char *wlim = (aseg > wseg) ? aseg : ld_end;
    int nw = parse_list(wseg, wlim, out->web, AI_RANK_N);

    const char *alim = ld_end;
    int na = parse_list(aseg, alim, out->app, AI_RANK_N);

    if (nw < 3 && na < 3)
    {
        ESP_LOGW(TAG, "parse too few items (web %d / app %d)", nw, na);
        return false;
    }

    /* 站点数据版本（ItemList 的 "dateModified":"Jun 2026"）—— 在 website 分节内找 */
    {
        const char *dm = strstr(wseg, "\"dateModified\":\"");
        if (dm == NULL || dm >= wlim)
        {
            dm = strstr(ld, "\"dateModified\":\"");   /* 兜底：全文首个（数据集日期） */
        }
        if (dm != NULL && dm < ld_end)
        {
            dm += 16;
            const char *de = strchr(dm, '"');
            if (de != NULL && (size_t)(de - dm) < sizeof(out->month))
            {
                memcpy(out->month, dm, (size_t)(de - dm));
                out->month[de - dm] = 0;
            }
        }
    }
    out->web_count = nw;
    out->app_count = na;
    ESP_LOGI(TAG, "parsed web=%d app=%d, #1 %s / %s (edition %s)", nw, na,
             nw > 0 ? out->web[0].name : "-", na > 0 ? out->app[0].name : "-",
             out->month[0] ? out->month : "?");
    return true;
}

/* ---------------- 解压（tinfl 状态放 PSRAM，不占栈） ---------------- */

/* ★ 2026-12-21：tinfl_decompress_mem_to_mem() 把 tinfl_decompressor(~10KB) 放调用者栈上
 *   —— S31 就是为此给 ai_rank 12288 栈（hf 10240 / bili 8192）。P4 内部 RAM 紧（三任务栈 +
 *   三任务 TLS 共用 DMA 堆），给不起 12KB。改成直接调底层 tinfl_decompress()（同 ROM 实现），
 *   把状态结构放 PSRAM BSS（s_infl），栈只多几行。 */
static EXT_RAM_BSS_ATTR tinfl_decompressor s_infl;

static size_t inflate_raw(const uint8_t *in, size_t in_len, uint8_t *out, size_t out_max)
{
    tinfl_init(&s_infl);
    size_t in_ofs = 0;
    size_t out_ofs = 0;
    for (;;)
    {
        size_t in_n = in_len - in_ofs;
        size_t out_n = out_max - out_ofs;
        tinfl_status st = tinfl_decompress(&s_infl, in + in_ofs, &in_n,
                                           out, out + out_ofs, &out_n,
                                           (mz_uint32)TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
        in_ofs += in_n;
        out_ofs += out_n;
        if (st == TINFL_STATUS_DONE)
        {
            return out_ofs;
        }
        if (st < 0)
        {
            return 0;
        }
        if (st == TINFL_STATUS_NEEDS_MORE_INPUT && in_n == 0)
        {
            return 0;
        }
        if (st == TINFL_STATUS_HAS_MORE_OUTPUT && out_n == 0)
        {
            return 0;
        }
    }
}

/* ---------------- 一次抓取 ---------------- */

static bool fetch_once(ai_rank_data_t *out)
{
    if (s_rx == NULL)
    {
        s_rx = heap_caps_malloc(AR_RAW_MAX, MALLOC_CAP_SPIRAM);
    }
    if (s_txt == NULL)
    {
        s_txt = heap_caps_malloc(AR_PLAIN_MAX, MALLOC_CAP_SPIRAM);
    }
    if (s_rx == NULL || s_txt == NULL)
    {
        ESP_LOGE(TAG, "no psram buffer");
        return false;
    }

    s_rx_len = 0;

    esp_http_client_config_t cfg = {
        .url               = AR_URL,
        .event_handler     = on_http,
        .timeout_ms        = AR_TIMEOUT_MS,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .user_agent        = "Mozilla/5.0 (p4-desktop)",
        .keep_alive_enable = false,
    };
    esp_http_client_handle_t cli = esp_http_client_init(&cfg);
    if (cli == NULL) { return false; }
    if (s_use_gzip)
    {
        esp_http_client_set_header(cli, "Accept-Encoding", "gzip");
    }

    esp_err_t err  = esp_http_client_perform(cli);
    int       code = esp_http_client_get_status_code(cli);
    esp_http_client_cleanup(cli);

    out->http_code = code;
    if (err != ESP_OK || code != 200 || s_rx_len < 64)
    {
        ESP_LOGW(TAG, "fetch fail: %s http %d rx %d", esp_err_to_name(err), code, s_rx_len);
        return false;
    }

    const char *txt = (const char *)s_rx;
    int         tlen = s_rx_len;

    if (s_rx[0] == 0x1f && s_rx[1] == 0x8b)
    {
        size_t plen = (size_t)s_rx_len;
        const uint8_t *payload = gz_payload(s_rx, &plen);
        if (payload == NULL)
        {
            ESP_LOGW(TAG, "gzip header bad, fallback plain");
            s_use_gzip = false;
            return false;
        }
        size_t u = inflate_raw(payload, plen, s_txt, AR_PLAIN_MAX - 1);
        if (u == 0)
        {
            ESP_LOGW(TAG, "inflate failed, fallback plain");
            s_use_gzip = false;
            return false;
        }
        s_txt[u] = 0;
        txt  = (const char *)s_txt;
        tlen = (int)u;
        ESP_LOGI(TAG, "gzip %d -> %d bytes", s_rx_len, tlen);
    }
    else
    {
        s_rx[s_rx_len < AR_RAW_MAX ? s_rx_len : AR_RAW_MAX - 1] = 0;
        tlen = s_rx_len;
        ESP_LOGI(TAG, "plain %d bytes", tlen);
    }

    return parse_page(out, txt);
}

/* ---------------- 刷新任务 ---------------- */

static EXT_RAM_BSS_ATTR ai_rank_data_t s_tmp;   /* 单任务用：不放任务栈（P4 内部 RAM 紧，栈 8192 即可） */

static void ai_task(void *arg)
{
    (void)arg;

    while (net_wifi_state() != NET_WIFI_CONNECTED)
    {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
    vTaskDelay(pdMS_TO_TICKS(AR_FIRST_WAIT_MS));   /* 排在 bili / hf 之后 */

    for (;;)
    {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_snap.state = AI_RANK_LOADING;
        xSemaphoreGive(s_lock);

        memset(&s_tmp, 0, sizeof(s_tmp));
        bool gate_ok = net_gate_take(120000);   /* ★ 与 net_bili / net_hf 共用 TLS 串行闸 */
        bool ok = fetch_once(&s_tmp);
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
            strftime(s_tmp.updated, sizeof(s_tmp.updated), "%m-%d %H:%M", &tm_now);
            s_tmp.state = AI_RANK_OK;
            s_tmp.gen = s_snap.gen + 1;          /* ★ 代号自增：顺序变化也能被 UI 感知 */
            s_snap = s_tmp;
        }
        else
        {
            s_snap.state = AI_RANK_FAIL;         /* 保留旧榜单与旧缓存，只标失败 */
            s_snap.http_code = s_tmp.http_code;
        }
        xSemaphoreGive(s_lock);

        int wait_ms = ok ? AR_OK_PERIOD_MS : AR_FAIL_PERIOD_MS;
        /* ★ 锁外写缓存：写 flash 会禁 i-cache，此刻画面静止 */
        if (ok)
        {
            ai_cache_save(&s_tmp);
        }
        s_force = false;
        for (int w = 0; w < wait_ms; w += 1000)
        {
            if (s_force) { break; }
            if ((w % 30000) == 0 && net_wifi_state() != NET_WIFI_CONNECTED) { break; }
            vTaskDelay(pdMS_TO_TICKS(1000));
        }
    }
}

/* ---------------- 对外 ---------------- */

void ai_rank_start(void)
{
    if (s_lock != NULL)
    {
        return;
    }
    s_lock = xSemaphoreCreateMutex();
    configASSERT(s_lock != NULL);
    memset(&s_snap, 0, sizeof(s_snap));
    s_snap.state = AI_RANK_INIT;

    /* ★ 先读上次缓存：站点月度更新，缓存比实时更有用 */
    if (ai_cache_load(&s_snap) && (s_snap.web_count > 0 || s_snap.app_count > 0))
    {
        s_snap.state = AI_RANK_OK;
        ESP_LOGI(TAG, "cache hit: web=%d app=%d (%s, updated %s)",
                 s_snap.web_count, s_snap.app_count,
                 s_snap.month[0] ? s_snap.month : "?", s_snap.updated);
    }
    else
    {
        memset(&s_snap, 0, sizeof(s_snap));
        s_snap.state = AI_RANK_INIT;
    }

    if (!s_task_started && xTaskCreate(ai_task, "ai_rank", 5120, NULL, 3, NULL) == pdPASS)
    {
        s_task_started = true;
        ESP_LOGI(TAG, "ai_rank task started (aicpb.com, 24h)");
    }
    else
    {
        ESP_LOGE(TAG, "task create failed");
    }
}

void ai_rank_refresh_now(void)
{
    s_force = true;
}

void ai_rank_poll_meta(int *web_count, int *app_count, int *state, unsigned *gen)
{
    if (s_lock == NULL)
    {
        *web_count = 0;
        *app_count = 0;
        *state = (int)AI_RANK_INIT;
        *gen = 0;
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *web_count = s_snap.web_count;
    *app_count = s_snap.app_count;
    *state = (int)s_snap.state;
    *gen = s_snap.gen;
    xSemaphoreGive(s_lock);
}

void ai_rank_get(ai_rank_data_t *out)
{
    if (s_lock == NULL)
    {
        memset(out, 0, sizeof(*out));
        out->state = AI_RANK_INIT;
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *out = s_snap;
    xSemaphoreGive(s_lock);
}
