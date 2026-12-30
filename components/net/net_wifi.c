/*
 * net_wifi.c — WiFi 管理实现
 *
 * 用的是标准 esp_wifi API —— 在 P4 上这些调用被 `esp_wifi_remote` 转发到
 * C6 协处理器（走 esp_hosted / SDIO），所以代码里看不到 esp_hosted 的影子。
 */

#include "net_wifi.h"
#include "esp_hosted.h"
#include <stdatomic.h>
#include <stdlib.h>

#include <stdio.h>
#include <string.h>

#include "esp_event.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "nvs_flash.h"

#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "net.wifi";

#define WIFI_MAX_RETRY   5
#define BIT_CONNECTED    BIT0
#define BIT_FAILED       BIT1

static EventGroupHandle_t s_evt;
static SemaphoreHandle_t  s_lock;
/* ★★★ 2026-12-12 17:2x：**volatile 不保证原子性**（用户指出，我之前的说法是错的）。
 *   volatile 只保证"每次都真的读内存"，C 标准不承诺单次访问不可拆分。
 *   这几个变量在多任务间共享（WiFi 任务写、LVGL 任务读），改用 C11 atomic，
 *   由编译器/运行时给出真正的原子语义。 */
static atomic_int         s_state = NET_WIFI_IDLE;
static net_wifi_info_t    s_info;
static int                s_retry;
/* ★ 2026-12-12：用户手动关掉 WiFi 时置 true。
 *   否则 WIFI_EVENT_STA_DISCONNECTED 会走自动重连，把用户刚关掉的 WiFi 又连上
 *   （用户实测："wifi 图标怎么会自动开启"）。 */
static atomic_bool        s_manual_off;
static atomic_bool        s_scan_done;
/* ★ 2026-12-12 22:0x：照微雪 WlanPage::scan_deferred —— 连接中不能扫描时先记着，
 *   等连上/断开后自动补扫。没有它 ⇒ 进页面时正好在连接 ⇒ 扫描被 ESP_ERR_WIFI_STATE
 *   拒绝且永不重试 ⇒ 用户"半天扫描不出来可用网络"。 */
static atomic_bool        s_scan_deferred;
static atomic_int         s_scan_empty_retry;   /* 全空槽重扫计数(防死循环) */
static atomic_bool        s_scan_inflight;    /* 扫描进行中（照微雪 scan->inflight） */
static atomic_bool        s_scan_pending;     /* 想要扫但被 inflight 挡下，扫完再补（照微雪 requests 队列） */

/* 凭证持久化（前置声明：wifi_event_handler 里 got ip 会调用） */
static void wifi_cred_save(const char *ssid, const char *pass);
static int cmp_rssi(const void *a, const void *b);   /* N6 排序前置声明 */
static void net_wifi_scan_retry_task(void *arg);   /* 前置声明：延迟重扫 */
/* ★★★ 2026-12-12 21:0x：扫描结果缓存。
 *   参照微雪 esp_wifi_service 的 wifi_scan_handle_done()：**在 SCAN_DONE 事件回调里
 *   当场把结果取回结构体数组**，UI tick 只读缓存、不再碰 SDIO。
 *   原因：C6/esp_hosted 上把 get_ap_num/get_ap_records 推迟到 UI 侧 500ms tick 才调，
 *   实测只拿回 7~12 个（微雪同场景 23 个，CU_zruk 就丢在这批里）；而且 SDIO 远程
 *   调用放在 LVGL 线程会卡界面。事件回调里一次取全，两个问题一起解决。 */
#define WIFI_SCAN_CACHE_MAX 32
static net_wifi_ap_t      s_ap_cache[WIFI_SCAN_CACHE_MAX];
static atomic_int         s_ap_cache_n = 0;
static bool               s_task_up;   /* wifi 初始化任务只建一次 */
static atomic_bool        s_ready;     /* esp_wifi_start() 之后置位（启动期 UI 靠它禁用操作） */
static char               s_ssid[33];
static char               s_pass[64];

/* ---------------- 状态读写（s_lock 保护） ---------------- */

static void state_set(net_wifi_state_t st)
{
    /* 写不需要锁（atomic 保证），也就不会让 UI tick 和 WiFi 任务互相等。 */
    atomic_store(&s_state, (int)st);
}

net_wifi_state_t net_wifi_state(void)
{
    /* ★★★ 2026-12-12 17:1x：**这里原来是卡顿的元凶**。
     *   每 500ms 的 UI tick 都调本函数，而它要 portMAX_DELAY 等 s_lock；
     *   WiFi 任务在跑 SDIO（esp_wifi_* 内部耗时可到百毫秒级）时持着锁，
     *   ⇒ LVGL 每半秒被卡一次 ⇒ 用户看到"滑动/键盘一直卡"。
     *   s_state 现在是 C11 atomic，读不需要锁、也不会撕裂。 */
    return (net_wifi_state_t)atomic_load(&s_state);
}

bool net_wifi_get_info(net_wifi_info_t *out)
{
    if (out == NULL) return false;
    bool ok;
    /* ★ 同样不能阻塞：拿不到锁（WiFi 任务正在 SDIO）就直接读当前快照。
     *   最坏情况是读到半个 IP 字符串，但绝不会把 LVGL 卡住。 */
    if (s_lock == NULL || xSemaphoreTake(s_lock, 0) != pdTRUE) {
        *out = s_info;
        return (net_wifi_state_t)atomic_load(&s_state) == NET_WIFI_CONNECTED;
    }
    *out = s_info;
    ok = ((net_wifi_state_t)atomic_load(&s_state) == NET_WIFI_CONNECTED);
    xSemaphoreGive(s_lock);
    return ok;
}

const char *net_wifi_state_text(net_wifi_state_t st)
{
    switch (st) {
    case NET_WIFI_CONNECTING: return "WiFi 连接中...";
    case NET_WIFI_CONNECTED:  return "WiFi 已连接";
    case NET_WIFI_FAILED:     return "WiFi 连接失败";
    case NET_WIFI_IDLE:
    default:                  return "WiFi 未配置";
    }
}

/* ---------------- 事件 ---------------- */

/* ★ 在 SCAN_DONE 事件回调里当场取回全部扫描结果（照微雪 wifi_scan_handle_done）。
 *   注意：esp_wifi_scan_get_ap_records() 会清空底层结果，所以**只能取一次**；
 *   取回后存进 s_ap_cache，UI 只读缓存。 */
static void wifi_scan_fetch_to_cache(void)
{
    uint16_t num = 0;
    esp_err_t e_num = esp_wifi_scan_get_ap_num(&num);
    ESP_LOGI(TAG, "SCAN_DONE: get_ap_num=%s num=%d", esp_err_to_name(e_num), (int)num);

    /* ★★★ 2026-12-12 22:2x：**num=0 直接返回，绝不调 get_ap_records**！
     *   照微雪 wifi_scan_fetch_records 的 `if (*ap_count == 0) return`。
     *   实机证据：连接中那次 num=0 却仍 get_records(32)，之后 internalDMA
     *   从 37KB 掉到 0KB 且不恢复 ⇒ esp_wifi_remote 在空结果取record时泄漏 DMA，
     *   耗尽后 sdio_rx_get_buffer / transport_drv_sta_tx 相继 assert 崩溃。
     *   （之前为"凑列表"写 fallback 取32条，实际是毒药。）
     *   num=0 时保留旧缓存即可，列表不会空。 */
    if (e_num != ESP_OK || num == 0) {
        ESP_LOGW(TAG, "SCAN_DONE: num=%d, skip get_ap_records (keep cache)", (int)num);
        return;
    }

    uint16_t cap = WIFI_SCAN_CACHE_MAX;
    uint16_t want = (num <= cap) ? num : cap;
    wifi_ap_record_t *recs = calloc(want, sizeof(wifi_ap_record_t));
    if (recs == NULL) {
        atomic_store(&s_ap_cache_n, 0);
        return;
    }
    uint16_t got = want;
    esp_err_t e = esp_wifi_scan_get_ap_records(&got, recs);
    if (got > want) { got = want; }
    ESP_LOGI(TAG, "SCAN_DONE: get_records=%s got=%d (want=%d)", esp_err_to_name(e), (int)got, (int)want);

    int n = 0;
    if (e == ESP_OK) {
        for (int i = 0; i < got && n < WIFI_SCAN_CACHE_MAX; i++) {
            if (recs[i].rssi == 0 && recs[i].ssid[0] == 0) { continue; }   /* 空槽 */
            strncpy(s_ap_cache[n].ssid, (const char *)recs[i].ssid, sizeof(s_ap_cache[n].ssid) - 1);
            s_ap_cache[n].ssid[sizeof(s_ap_cache[n].ssid) - 1] = 0;
            s_ap_cache[n].rssi = recs[i].rssi;
            s_ap_cache[n].auth = (recs[i].authmode != WIFI_AUTH_OPEN);
            /* ★ 00:4x 纯诊断：存下扫描看到的真实安全/BSSID/信道 */
            s_ap_cache[n].authmode = (int)recs[i].authmode;
            memcpy(s_ap_cache[n].bssid, recs[i].bssid, 6);
            s_ap_cache[n].channel = recs[i].primary;
            n++;
        }
    }
    free(recs);
    /* ★★★ 2026-12-12 21:4x：**空结果绝不覆盖好缓存**。
     *   实机日志：进页面已有 20 条缓存 → 用户点连接 → 连接过程中 C6 那次扫描
     *   get_ap_num=0、get_records 回 32 个空槽 → n=0 → 旧缓存被清零 → 列表空了，
     *   用户"可用网络半天扫描不出来，怎么点"。
     *   ⇒ 只有拿到真实 AP 才覆盖；num=0/全空槽时保留上一次结果。 */
    if (n > 0) {
        /* ★★★ 03:3x N6 **照微雪 applyScanRecords 的确切顺序**：
         *   ① 先按 SSID 去重（同 SSID 多 BSSID/多band 只留 rssi 最强的）
         *   ② 再按 rssi 降序排序。
         *   ★ 03:4x 修正：原写法"先排序再相邻去重"是错的 —— 同 SSID 的不同 BSSID
         *     rssi 不同，排序后不相邻（如 305 出现 -82/-86/-90 三条间距很远），去不掉。
         *     必须像微雪那样**先遍历去重(list内find)、再排序**。n<=32 用 O(n²) 无妨。*/
        int w = 0;
        for (int r = 0; r < n; r++) {
            if (s_ap_cache[r].ssid[0] == 0) { continue; }
            int found = -1;
            for (int k = 0; k < w; k++) {
                if (strcmp(s_ap_cache[k].ssid, s_ap_cache[r].ssid) == 0) { found = k; break; }
            }
            if (found < 0) {
                s_ap_cache[w++] = s_ap_cache[r];              /* 新 SSID，加入 */
            } else if (s_ap_cache[r].rssi > s_ap_cache[found].rssi) {
                s_ap_cache[found] = s_ap_cache[r];            /* 同 SSID 取更强 */
            }
        }
        n = w;
        qsort(s_ap_cache, (size_t)n, sizeof(s_ap_cache[0]), cmp_rssi);  /* 再按 rssi 降序 */
        atomic_store(&s_ap_cache_n, n);
        atomic_store(&s_scan_empty_retry, 0);   /* 拿到真实AP，清重试计数 */
    } else {
        ESP_LOGW(TAG, "SCAN_DONE: no valid AP (num=%d got=%d), keep previous cache (%d)",
                 (int)num, (int)got, (int)atomic_load(&s_ap_cache_n));
        /* ★ 02:0x 实机：系统刚启动第一次扫描，C6 返回的记录 SSID 全空(数据未同步)，
         *   第二次就正常。⇒ 全空时**延迟 1.2s 重扫**(不能在SCAN_DONE回调里直接扫：
         *   实测刚扫完驱动还在忙，直接 esp_wifi_scan_start 会失败)。
         *   用一次性小任务延迟，最多连试2次防死循环。 */
        uint16_t num16 = (uint16_t)num;
        if (num16 > 0 && atomic_load(&s_ap_cache_n) == 0 &&
            atomic_load(&s_scan_empty_retry) < 2) {
            atomic_fetch_add(&s_scan_empty_retry, 1);
            ESP_LOGW(TAG, "scan got %d but all empty (C6 not synced), schedule rescan #%d",
                     (int)num, (int)atomic_load(&s_scan_empty_retry));
            xTaskCreate(net_wifi_scan_retry_task, "scan_retry", 3072, NULL, 4, NULL);
        }
    }
    for (int i = 0; i < n; i++) {
        ESP_LOGI(TAG, "  ap[%d] %-24s rssi=%d auth=%d",
                 i, s_ap_cache[i].ssid, s_ap_cache[i].rssi, (int)s_ap_cache[i].auth);
    }
}

/* ★ 2026-12-30：断网自愈 —— 原来断线只重试 WIFI_MAX_RETRY(5) 次就进 FAILED 永久放弃，
 *   家里断网/路由器重启后网恢复了板子也不会自己连回来（用户报"有网了板子还是断的"）。
 *   失败后每 15 s 再发起一轮连接尝试，直到连上 / 用户手动关闭 / 密码为空为止。 */
static esp_timer_handle_t s_retry_tmr;

static void wifi_retry_timer_cb(void *arg)
{
    (void)arg;
    if (atomic_load(&s_manual_off)) return;
    if (s_pass[0] == 0) return;
    if ((net_wifi_state_t)atomic_load(&s_state) == NET_WIFI_CONNECTED) return;
    s_retry = 0;                       /* 新的一轮快速重试 */
    state_set(NET_WIFI_CONNECTING);
    ESP_LOGW(TAG, "auto-retry: connect %s", s_ssid);
    esp_wifi_connect();
}

static void wifi_retry_timer_arm(void)
{
    if (s_retry_tmr == NULL) {
        const esp_timer_create_args_t a = { .callback = wifi_retry_timer_cb, .name = "wifi_retry" };
        if (esp_timer_create(&a, &s_retry_tmr) != ESP_OK) {
            s_retry_tmr = NULL;
            return;
        }
    }
    esp_timer_stop(s_retry_tmr);
    esp_timer_start_once(s_retry_tmr, 15LL * 1000 * 1000);
}

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;

    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        if (s_ssid[0] == 0) {
            /* ★ 没有 SSID：栈已就绪但不自动连（用户从 WLAN 页选网络）。
             *   空配置下 esp_wifi_connect() 会反复失败，C6 侧 SDIO 发送缓冲异常
             *   ⇒ transport_drv_sta_tx assert 崩溃（coredump 现场）。 */
            state_set(NET_WIFI_IDLE);
            ESP_LOGI(TAG, "STA started, no SSID -> idle (pick a network in UI)");
            return;
        }
        if (s_pass[0] == 0) {
            /* ★★★ 2026-12-12 17:3x：**有 SSID、无密码**时只让配置生效、不发起连接。
             *   证据：早上配了 SSID 的 STA 能扫到 9 个 AP（含 CU_zruk），空配置的 IDLE 只 2~4 个
             *   ⇒ 扫描覆盖与"STA 是否已配置"强相关；而空密码强行 connect 会反复重试，
             *   把 C6 的 SDIO 打崩（transport_drv_sta_tx assert，今天凌晨已踩）。 */
            state_set(NET_WIFI_IDLE);
            ESP_LOGI(TAG, "SSID set but no password -> configured, NOT connecting");
            return;
        }
        ESP_LOGI(TAG, "STA started, connecting...");
        ESP_LOGI(TAG, ">>> CONNECTING set by P217_STA_START");
        state_set(NET_WIFI_CONNECTING);
        esp_wifi_connect();

    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        /* ★ 2026-12-12 22:2x：打印断连原因，定位 CU_zruk 连不上到底是密码错还是别的 */
        wifi_event_sta_disconnected_t *disc = (wifi_event_sta_disconnected_t *)data;
        ESP_LOGW(TAG, "STA DISCONNECTED reason=%d ssid='%s'",
                 disc ? disc->reason : -1, disc ? (const char *)disc->ssid : "");
        if (atomic_load(&s_manual_off)) {                 /* 用户手动关：绝不自动重连 */
            state_set(NET_WIFI_FAILED);
            ESP_LOGI(TAG, "disconnected (manual off, no retry)");
            return;
        }
        /* ★★ 02:2x **照微雪：密码为空绝不重连**（selector 里 password=="" 的 profile 不会发起 connect）。
         *   原来这里无守卫 ⇒ 密码空时底层残留配置发起连接→210→自动重试6次→一直抢射频
         *   ⇒ 首扫被打断(num=空)/DEFERRED ⇒ 用户"只扫到2-3个、等半天"。
         *   现在密码空直接回 IDLE 不重连，射频完全留给扫描。 */
        if (s_pass[0] == 0) {
            state_set(NET_WIFI_IDLE);
            ESP_LOGW(TAG, "disconnected with empty password -> idle, no retry (scan-only)");
            /* 密码空的"连接"是残留配置导致的，断开后补扫一次恢复列表 */
            if (atomic_load(&s_scan_deferred)) { net_wifi_scan_start(); }
            return;
        }
        if (s_retry < WIFI_MAX_RETRY) {
            s_retry++;
            ESP_LOGI(TAG, ">>> CONNECTING set by P243_DISC_RETRY");
            state_set(NET_WIFI_CONNECTING);
            ESP_LOGW(TAG, "disconnected, retry %d/%d", s_retry, WIFI_MAX_RETRY);
            esp_wifi_connect();
        } else {
            state_set(NET_WIFI_FAILED);
            xEventGroupSetBits(s_evt, BIT_FAILED);
            ESP_LOGE(TAG, "connect failed after %d retries -> auto-retry in 15 s", WIFI_MAX_RETRY);
            wifi_retry_timer_arm();
            /* ★ 连接最终失败也要补做推迟的扫描，否则列表一直空 */
            if (atomic_load(&s_scan_deferred)) {
                ESP_LOGI(TAG, "connect failed -> retry deferred scan");
                net_wifi_scan_start();
            }
        }

    } else if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
        ESP_LOGI(TAG, "WIFI_EVENT_SCAN_DONE");
        atomic_store(&s_scan_inflight, false);       /* ★ 本轮扫描结束（照微雪 scan->inflight=false） */
        /* ★ 当场取回结果（微雪做法）：延迟到 UI tick 会因为 C6 结果被清/滞后而只剩零星几条。
         *   这一步走 SDIO，但发生在 wifi 事件任务、每轮扫描只一次，不卡 LVGL。 */
        wifi_scan_fetch_to_cache();
        atomic_store(&s_scan_done, true);             /* 通知 UI 去缓存读新列表 */
        /* ★ 02:5x 照微雪 wifi_scan_maybe_start_pending：扫完若有 pending，接着扫 */
        if (atomic_load(&s_scan_pending)) {
            atomic_store(&s_scan_pending, false);
            ESP_LOGI(TAG, "scan done: pending exists -> start next scan");
            net_wifi_scan_start();
        }

    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = (ip_event_got_ip_t *)data;
        xSemaphoreTake(s_lock, portMAX_DELAY);
        snprintf(s_info.ip, sizeof(s_info.ip), IPSTR, IP2STR(&e->ip_info.ip));
        snprintf(s_info.ssid, sizeof(s_info.ssid), "%s", s_ssid);
        atomic_store(&s_state, (int)NET_WIFI_CONNECTED);

        /* ★★ 03:2x **照微雪：连成功即持久化凭证**（profile_mgr_add + set_last_working）。
         *   → 下次开机 wifi_cred_load 读到，自动连。这就是"断电不丢失"。*/
        wifi_cred_save(s_ssid, s_pass);
        xSemaphoreGive(s_lock);

        s_retry = 0;
        xEventGroupSetBits(s_evt, BIT_CONNECTED);
        ESP_LOGI(TAG, "got ip: " IPSTR, IP2STR(&e->ip_info.ip));

        /* ★ 01:5x：**连接完成后不要立刻补扫** —— 实测 got ip 后马上 scan_start
         *   会打断刚建立的连接(reason 8 ASSOC_LEAVE)。改为标记 deferred，
         *   由 UI tick 在 2 秒后(连接稳定)再补扫。判据：不再 reason 8。
         *   （下面 RSSI 读取也不该在扫描中做） */
        /* 不再这里立即 net_wifi_scan_start()，让 UI tick 延迟补扫 */

        /* RSSI 只在连接后有意义 */
        wifi_ap_record_t ap;
        if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
            xSemaphoreTake(s_lock, portMAX_DELAY);
            s_info.rssi = ap.rssi;
            xSemaphoreGive(s_lock);
            ESP_LOGI(TAG, "ap rssi = %d dBm", ap.rssi);
        }
    }
}

/* ---------------- 初始化（跑在独立任务里，不阻塞调用者） ---------------- */

/* ================= 凭证持久化（照微雪 profile_mgr 精神：ssid+pass+last_working，用原生NVS）================= */
#define WIFI_CRED_NVS_NS      "wifi_cred"
#define WIFI_CRED_KEY_SSID    "ssid"
#define WIFI_CRED_KEY_PASS    "pass"
#define WIFI_CRED_KEY_ENABLED "en"

/* 读已存凭证到 ssid_out/pass_out；成功返回 true（en=1 且 ssid 非空） */
static bool wifi_cred_load(char *ssid_out, size_t ssid_sz, char *pass_out, size_t pass_sz)
{
    nvs_handle_t h;
    if (nvs_open(WIFI_CRED_NVS_NS, NVS_READONLY, &h) != ESP_OK) { return false; }
    uint8_t en = 0;
    size_t sl = ssid_sz, pl = pass_sz;
    bool ok = false;
    if (nvs_get_u8(h, WIFI_CRED_KEY_ENABLED, &en) == ESP_OK && en == 1 &&
        nvs_get_str(h, WIFI_CRED_KEY_SSID, ssid_out, &sl) == ESP_OK && ssid_out[0] != 0) {
        if (nvs_get_str(h, WIFI_CRED_KEY_PASS, pass_out, &pl) != ESP_OK) { pass_out[0] = 0; }
        ok = true;
    }
    nvs_close(h);
    return ok;
}

/* 保存凭证（got ip 后调用）。照微雪 profile_mgr_add+set_last_working 的效果 */
static void wifi_cred_save(const char *ssid, const char *pass)
{
    if (ssid == NULL || ssid[0] == 0) { return; }
    const char *pwd = pass ? pass : "";
    /* ★ 04:0x **开放网络(空密码)不持久化**：避免覆盖已存的家用WPA2凭证。
     *   否则连一次开放网络→NVS被覆盖成开放网络→下次开机读到空密码→不连→家里自动连丢失。
     *   开放网络下次要连就手动连（本也不该自动连不安全的开放网络）。 */
    if (pwd[0] == 0) {
        ESP_LOGI(TAG, "cred save skipped: open network (empty password) not persisted");
        return;
    }

    nvs_handle_t h;
    if (nvs_open(WIFI_CRED_NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        ESP_LOGW(TAG, "cred save: nvs_open failed"); return;
    }

    /* ★ 03:3x **和已有值相同就不写**，减少 NVS 擦写（got ip 每次都会调本函数）。
     *   读现有 ssid/pass/en 逐字段比较；完全一致 → 直接返回不 commit。 */
    char cur_ssid[64] = {0}, cur_pass[96] = {0};
    size_t sl = sizeof(cur_ssid), pl = sizeof(cur_pass);
    uint8_t en = 0;
    bool have_en = (nvs_get_u8(h, WIFI_CRED_KEY_ENABLED, &en) == ESP_OK && en == 1);
    bool have_ssid = (nvs_get_str(h, WIFI_CRED_KEY_SSID, cur_ssid, &sl) == ESP_OK);
    bool have_pass = (nvs_get_str(h, WIFI_CRED_KEY_PASS, cur_pass, &pl) == ESP_OK);
    if (have_en && have_ssid && have_pass &&
        strcmp(cur_ssid, ssid) == 0 && strcmp(cur_pass, pwd) == 0) {
        nvs_close(h);
        return;   /* 完全一致，不写 flash */
    }

    nvs_set_str(h, WIFI_CRED_KEY_SSID, ssid);
    nvs_set_str(h, WIFI_CRED_KEY_PASS, pwd);
    nvs_set_u8(h, WIFI_CRED_KEY_ENABLED, 1);
    esp_err_t e = nvs_commit(h);
    nvs_close(h);
    if (e == ESP_OK) { ESP_LOGI(TAG, "cred saved: ssid='%s' (pass_len=%u)", ssid, (unsigned)strlen(pwd)); }
    else { ESP_LOGW(TAG, "cred save commit failed: %s", esp_err_to_name(e)); }
}

static void net_wifi_task(void *arg)
{
    (void)arg;

    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "nvs needs erase (%s), erasing", esp_err_to_name(ret));
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    /* ★★ 03:2x **照微雪：开机读取已存凭证（断电不丢失）**。
     *   编译期 SSID 有但密码空时，尝试从 NVS 读上次连成功存的 ssid+pass；
     *   读到非空密码 ⇒ 填入 s_ssid/s_pass ⇒ 后续走正常自动连（等于微雪 has_enabled_profile→自动连）。
     *   没存过 ⇒ 保持空密码 ⇒ scan-only，用户手动连（首次开机就是这个状态）。*/
    if (s_pass[0] == 0) {
        char cs[64] = {0}, cp[96] = {0};
        if (wifi_cred_load(cs, sizeof(cs), cp, sizeof(cp))) {
            snprintf(s_ssid, sizeof(s_ssid), "%s", cs);
            snprintf(s_pass, sizeof(s_pass), "%s", cp);
            ESP_LOGI(TAG, "boot: loaded saved cred ssid='%s' pass_len=%u -> auto-connect",
                     s_ssid, (unsigned)strlen(s_pass));
        } else {
            ESP_LOGI(TAG, "boot: no saved cred -> scan-only (connect via UI)");
        }
    }

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t init_cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init_cfg));

    /* ★★ 02:2x **照微雪 wifi_service_init_wifi_default：凭证只存 RAM，不落 NVS**。
     *   esp_wifi_set_storage(WIFI_STORAGE_RAM);
     *   铁证(冷启动日志)：密码空、已不 set_config，但 esp_wifi_start() 后仍 reason=210 ×6
     *   ⇒ 底层拿 NVS 里**残留的旧 SSID 配置**自动连 WPA2 ⇒ 抢射频 ⇒ 首扫 DEFERRED/全空。
     *   微雪用 RAM storage 就是不让配置落 NVS，避免残留旧配置在 start 时自动连。
     *   （之前试过 RAM storage 无效，是当时还有别的bug混着；现在其余都清了，这是缺的一块。）*/
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));

    /* ★ 01:2x 诊断：打开 wifi 驱动 debug 日志，抓连接底层过程
     *   （确认是否 IDFGH-13776：first chan / AKM mismatch）。只调日志级别，不改行为。 */
    esp_log_level_set("wifi", ESP_LOG_DEBUG);

    /* ★ 02:1x 试过去掉 country=CN：实测无效（首扫仍全空、仍出 num=1），已回退。
     *   真正的根因是 net_wifi_start 无条件设 CONNECTING（见该函数），不是 country。 */

    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                                        &wifi_event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                                        &wifi_event_handler, NULL, NULL));

    /*
     * wifi_config_t 的 ssid 是 uint8_t[32]、password 是 uint8_t[64]，**不含 NUL**。
     * 用 memcpy 而不是 strlcpy/strncpy —— 后者会触发 format-truncation /
     * stringop-truncation（本项目 -Werror）。
     * 长度限制留 1 字节给 NUL，方便后续当字符串用。
     */
    wifi_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));

    size_t sl = strnlen(s_ssid, sizeof(s_ssid));
    if (sl > 31) sl = 31;
    memcpy(cfg.sta.ssid, s_ssid, sl);

    size_t pl = strnlen(s_pass, sizeof(s_pass));
    if (pl > 63) pl = 63;
    memcpy(cfg.sta.password, s_pass, pl);

    cfg.sta.threshold.authmode = (pl > 0) ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    /* ★★ 02:2x **照微雪 selector 规则**（wifi_selector_profile_ap_compatible）：
     *   `if (profile->password[0]=='\0') return ap_auth==WIFI_AUTH_OPEN;`
     *   —— 密码空的配置，绝不拿去连 WPA2/WPA3，只连 OPEN。
     *   原来我们 SSID 有就 set_config，即使密码空也 set ⇒ esp_wifi_start() 后底层
     *   拿这个空密码配置去自动连 WPA2 的 CU_zruk ⇒ 连不上(reason210)死磕 ⇒ 抢射频
     *   ⇒ 进页面首扫 0.49s 就被打断，返回 num=11 全空 ⇒ 用户"只扫到2-3个、等半天"。
     *   现在：密码空 ⇒ 不 set_config，栈保持空配置启动，射频完全空闲留给扫描。
     *   （对应微雪：密码空 profile 不连；要连通必须走 UI 输密码 → 那时才 set 真密码）*/
    if (s_ssid[0] != 0 && s_pass[0] != 0) {
        ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &cfg));
    } else if (s_ssid[0] != 0 && s_pass[0] == 0) {
        /* ★★ 02:3x **关键：密码空时显式 set 空 SSID 配置，清掉 NVS/C6 残留**。
         *   读 board_wifi.c 全文发现：微雪注释"Earlier firmware stored credentials through
         *   esp_wifi(WIFI_STORAGE_FLASH)"——旧固件把 CU_zruk 存进了 esp_wifi 配置。
         *   残留配置在 esp_wifi_start() 时会被底层自动拿去连 WPA2 ⇒ reason 210 死循环 ⇒ 抢射频。
         *   RAM storage 只影响后续读写，清不掉已存在的残留。正确解法是 set 空配置覆盖它。*/
        ESP_LOGW(TAG, "SSID '%s' has no password -> clearing residual cfg (scan-only)", s_ssid);
        wifi_config_t empty = { 0 };
        esp_err_t ce = esp_wifi_set_config(WIFI_IF_STA, &empty);   /* 空SSID=无配置，start不会连 */
        if (ce != ESP_OK) { ESP_LOGW(TAG, "clear residual cfg failed: %s", esp_err_to_name(ce)); }
    } else {
        ESP_LOGW(TAG, "no SSID configured -> init only, connect from UI");
        wifi_config_t empty = { 0 };
        (void)esp_wifi_set_config(WIFI_IF_STA, &empty);   /* 同样清残留 */
    }
    ESP_ERROR_CHECK(esp_wifi_start());

    /* ★ 诊断：start 后读回配置，确认残留已清（ssid 应为空） */
    {
        wifi_config_t rb = { 0 };
        if (esp_wifi_get_config(WIFI_IF_STA, &rb) == ESP_OK) {
            ESP_LOGI(TAG, "post-start STA cfg ssid='%s' (empty=good)", (char *)rb.sta.ssid);
        }
    }

    atomic_store(&s_ready, true);                 /* ★ 栈真正就绪（esp_wifi_start 之后） */
    /* ★★ 03:4x **去掉 C6 固件版本查询（纯诊断 RPC）**。
     *   实机证据(2次)：
     *     ① coredump：崩溃时 net_wifi 卡在 esp_hosted_get_coprocessor_fwversion 等响应
     *     ② 实测：重启后该 RPC "Timeout waiting for Resp for Req[0x15e]"
     *   它是 esp_wifi_start 之后**第一个主动 RPC**，与"自动连+开机扫描"一起压 SDIO，
     *   在 esp_hosted sdio rx 上制造 double-free 竞态。只用于打印版本号，去掉不影响功能。
     *   以后若要看 C6 版本，单独在"UI 空闲时"查，别和开机连接/扫描抢。 */
    ESP_LOGI(TAG, "wifi init done (ssid=%s)", s_ssid);
    /* ★★ 03:0x **恢复开机扫描，照微雪 selector_start 的做法**（读 selector.c 得出）：
     *   selector_start 时 if(has_enabled_profile) 立即 wifi_selector_request_reeval → 扫一次，
     *   且失败/找不到按 {1000,5000,10000,...}ms 退避重扫，直到扫到。
     *   ⇒ 微雪"开机就在后台扫好了"，用户打开 WiFi 页直接读缓存，"立刻"看到列表。
     *   我们之前删了预热 ⇒ 进页面才第一次扫 ⇒ 撞 C6 冷启动 ⇒ 明显慢。
     *   现在恢复：开机等 C6 就绪(~2s)后扫一次，UI 侧已有"结果少/空自动重扫"兜底。 */
    vTaskDelay(pdMS_TO_TICKS(2000));   /* 等 C6 射频就绪(微雪靠 selector 起来后扫,这里给2s) */
    if (atomic_load(&s_ready)) {
        ESP_LOGI(TAG, "startup scan (warm cache so WLAN page opens fast)");
        net_wifi_scan_start();
    }
    vTaskDelete(NULL);
}

/* 内部实现：allow_open=true 表示"用户明确要连开放网络"，密码空也允许连。
 *   → 编译期自动连(net_wifi_start)=false（密码空不连，scan-only）
 *   → UI 连开放网络(net_wifi_connect_open)=true（密码空也连 OPEN）
 *   用参数而非全局标志：无共享状态、无残留、无优先级问题。 */
static esp_err_t net_wifi_start_internal(const char *ssid, const char *pass, bool allow_open)
{
    atomic_store(&s_manual_off, false);   /* 主动发起连接：允许自动重连 */
    /* ★★★ 2026-12-12 05:0x：**SSID 为空也要把栈初始化好**（只是不自动连）。
     *   原来这里直接 return ⇒ 锁没建 → net_wifi_state assert（已崩过一次）；
     *   而且用户想在设置里手动选网络时，栈没起来就什么都做不了。 */
    if (ssid == NULL) { ssid = ""; }

    if (s_lock == NULL) {
        s_lock = xSemaphoreCreateMutex();
        s_evt  = xEventGroupCreate();
        if (s_lock == NULL || s_evt == NULL) return ESP_ERR_NO_MEM;
    }

    snprintf(s_ssid, sizeof(s_ssid), "%s", ssid);
    /* 无条件覆盖：开放网络传 "" 时必须把旧密码清掉，否则会拿上个网络���密码去连 */
    snprintf(s_pass, sizeof(s_pass), "%s", pass ? pass : "");

    /* ★★★ 2026-12-12 04:3x：**已启动时不能只"不建任务"就算完** ——
     *   任务里的 esp_wifi_set_config 不会重跑，esp_wifi_connect() 用的还是**上一次**的 SSID，
     *   于是"从列表里选任何网络都连不上/连回原来那个"（用户实测"连接失败"）。
     *   已启动就**直接改配置再连**。 */
    if (s_task_up) {
        /* ★ 01:3x **完整移植微雪 selector apply_direct_connect() 的连接流程**（一次写完，不拆段试）：
         *   微雪连接前会：
         *     ① scan_cancel_all  — 取消所有扫描
         *     ② esp_wifi_sta_get_ap_info 探测当前是否已连接
         *     ③ 若已连接 → 先 esp_wifi_disconnect() 清干净残留连接态
         *     ④ set_config
         *     ⑤ esp_wifi_connect()
         *   我们原来缺 ①②③ 直接 ④⑤ ⇒ 带着上次失败残留的状态 connect → reason 210。
         *   判据：连 CU_zruk 后 got ip / reason 不再是 210。无效回退。 */
        wifi_ap_record_t cur = {0};
        const bool connected = (esp_wifi_sta_get_ap_info(&cur) == ESP_OK);

        (void)esp_wifi_scan_stop();                 /* ① 取消进行中的扫描 */

        /* ★ 2026-12-26：UI 不再"点一下就先断开旧连接" ⇒ 用户确认新网络时旧网络可能：
         *   已连接（connected=true）→ 走下面 ②③ 的断开流程；
         *   还在连（CONNECTING、未连上）→ esp_wifi_set_config 在 "still connecting" 时
         *   返回 ESP_ERR_WIFI_STATE（esp_wifi.h 注释）⇒ 先停掉旧尝试再写新配置。
         *   停旧时置 manual_off，避免事件回调把这次"主动停"当掉线立刻自动重试。 */
        const net_wifi_state_t st0 = (net_wifi_state_t)atomic_load(&s_state);
        if (!connected && st0 == NET_WIFI_CONNECTING) {
            ESP_LOGI(TAG, "connect: stop old attempt (was CONNECTING) before set_config");
            atomic_store(&s_manual_off, true);
            (void)esp_wifi_disconnect();
            vTaskDelay(pdMS_TO_TICKS(150));
            atomic_store(&s_manual_off, false);
        }

        wifi_config_t cfg = { 0 };
        memcpy(cfg.sta.ssid, s_ssid, strnlen(s_ssid, sizeof(cfg.sta.ssid)));
        memcpy(cfg.sta.password, s_pass, strnlen(s_pass, sizeof(cfg.sta.password)));
        esp_err_t e = esp_wifi_set_config(WIFI_IF_STA, &cfg);   /* ④ */
        if (e != ESP_OK) {
            ESP_LOGE(TAG, "set_config(%s) failed: %s", s_ssid, esp_err_to_name(e));
            return e;
        }

        /* ★★ 02:4x **守卫：密码空就绝不 connect**（和末尾 else 分支一致）。
         *   第二次调用时进本分支，原代码无条件 set_config+connect，密码空也去连 WPA2→210
         *   → DEFERRED(connecting) → 首扫被打断全空。
         *   照微雪：password=="" 的 profile 不发起 connect。 */
        if (s_pass[0] == 0 && !allow_open) {
            ESP_LOGW(TAG, "start(taskup): empty password & not-open-request -> clear cfg & idle, no connect");
            wifi_config_t empty = { 0 };
            (void)esp_wifi_set_config(WIFI_IF_STA, &empty);
            state_set(NET_WIFI_IDLE);
            s_retry = 0;
            atomic_store(&s_manual_off, false);
            return ESP_OK;
        }
        ESP_LOGI(TAG, ">>> CONNECTING set by P478_START_TASKUP");
        state_set(NET_WIFI_CONNECTING);
        s_retry = 0;
        atomic_store(&s_manual_off, false);

        if (connected) {                            /* ②③ 先断干净 */
            ESP_LOGI(TAG, "connect: was connected to '%s', disconnect first", (char *)cur.ssid);
            esp_err_t de = esp_wifi_disconnect();
            if (de != ESP_OK && de != ESP_ERR_WIFI_NOT_CONNECT) {
                ESP_LOGW(TAG, "pre-connect disconnect failed: %s", esp_err_to_name(de));
            }
            vTaskDelay(pdMS_TO_TICKS(150));         /* 让断开事件走完，状态落定 */
            ESP_LOGI(TAG, ">>> CONNECTING set by P489_START_PREDISC");
            state_set(NET_WIFI_CONNECTING);
            s_retry = 0;
        } else {
            ESP_LOGI(TAG, "connect: not connected, connect directly");
        }

        ESP_LOGI(TAG, "reconfig -> %s, connecting (connected=%d)", s_ssid, (int)connected);
        net_wifi_ap_debug_dump(s_ssid);
        return esp_wifi_connect();                  /* ⑤ */
    }

    BaseType_t ok = xTaskCreate(net_wifi_task, "net_wifi", 4096, NULL, 5, NULL);
    if (ok != pdPASS) return ESP_ERR_NO_MEM;
    s_task_up = true;

    /* ★★ 02:1x **真根因修复**：只有"真要连接"（密码非空）才设 CONNECTING。
     *   原来这里无条件设 CONNECTING，即使密码为空(SSID配了但不连)也进了"连接中"状态：
     *    ① 这个"假连接"立刻抢射频 ⇒ 进页面首扫 0.49s 就被中断，返回 num=11 全空
     *    ② 之后所有扫描被 DEFERRED(connecting) 挡住
     *    ③ 要等 UI 20秒连接超时才 disconnect 回 IDLE ⇒ 用户"等半天才扫到家里网络"
     *   微雪没有这个假连接。密码空 ⇒ IDLE(已配置但不连)，射频空闲可正常扫。 */
    if (s_pass[0] != 0) {
        ESP_LOGI(TAG, ">>> CONNECTING set by P511_START_AFTERDISC");
        state_set(NET_WIFI_CONNECTING);
    } else {
        state_set(NET_WIFI_IDLE);   /* 有SSID无密码：配置好但不连，射频留给扫描 */
    }
    return ESP_OK;
}

/* 对外入口 1：普通连接（编译期自动连 / 用户输密码连 WPA2）。
 *   密码空 ⇒ 不连（scan-only）。语义与改造前完全一致。 */
esp_err_t net_wifi_start(const char *ssid, const char *pass)
{
    return net_wifi_start_internal(ssid, pass, false);
}

/* 对外入口 2：用户明确连【开放网络】（无密码）。密码空也允许 connect（微雪: password=="" 只连 OPEN）。 */
esp_err_t net_wifi_connect_open(const char *ssid)
{
    return net_wifi_start_internal(ssid, "", true);
}

/* ================= 扫描 ================= */
/* ★ 02:0x 延迟重扫（全空槽后补扫一次，等驱动空闲） */
static void net_wifi_scan_retry_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(1200));
    if (!atomic_load(&s_ready)) { vTaskDelete(NULL); return; }
    if ((net_wifi_state_t)atomic_load(&s_state) == NET_WIFI_CONNECTING) {
        atomic_store(&s_scan_deferred, true);   /* 连接中不扫，标记延后 */
        vTaskDelete(NULL); return;
    }
    ESP_LOGI(TAG, "empty-scan retry: scanning now");
    wifi_scan_config_t cfg = { 0 };
    cfg.show_hidden = false;
    cfg.scan_type = WIFI_SCAN_TYPE_ACTIVE;
    cfg.scan_time.active.min = 0;      /* 驱动默认（照微雪） */
    cfg.scan_time.active.max = 120;    /* 驱动默认 */
    esp_err_t e = esp_wifi_scan_start(&cfg, false);
    if (e != ESP_OK) { ESP_LOGW(TAG, "retry scan start failed: %s", esp_err_to_name(e)); }
    vTaskDelete(NULL);
}

esp_err_t net_wifi_scan_start(void)
{
    if (!atomic_load(&s_ready)) {                      /* ★ 启动未完成：明确拒绝，不让 UI 以为"扫着不动" */
        ESP_LOGW(TAG, "scan_start REJECTED: not ready (state=%d)", (int)atomic_load(&s_state));
        return ESP_ERR_INVALID_STATE;
    }
    /* ★★★ 照微雪 requestScan()：连接中不硬扫，标记 deferred 等连接完成后补扫。
     *   以前直接把 ESP_ERR_WIFI_STATE 丢给 UI，没人重试 ⇒ 列表一直空。 */
    if ((net_wifi_state_t)atomic_load(&s_state) == NET_WIFI_CONNECTING) {
        atomic_store(&s_scan_deferred, true);
        ESP_LOGI(TAG, "scan_start DEFERRED (connecting); will rescan when link settles");
        return ESP_OK;   /* 告诉 UI "请求已受理"，避免它报错/卡在失败态 */
    }
    /* ★★ 02:5x **照微雪 scan agent：已有扫描在跑就不打断，只标记 pending**。
     *   铁证：偶发 num=1 —— UI tick / 延迟重扫 / 页面扫描互相打断进行中的扫描，
     *   底层只扫了当前信道就返回 ⇒ num=1。微雪 should_start=!inflight ⇒ 排队不打断。
     *   这里 inflight 时标记 pending，SCAN_DONE 后自动接着扫一次。 */
    if (atomic_load(&s_scan_inflight)) {
        atomic_store(&s_scan_pending, true);
        /* ★★ 03:3x **必须清 deferred**：请求已转为 pending，deferred 语义已完成。
         *   原来不清 ⇒ UI tick 每 500ms 看到 deferred 就再调 scan_start ⇒ inflight→pending
         *   → SCAN_DONE 后扫 → 又 inflight …⇒ **无限扫描循环** ⇒ 大量 rx ⇒ 触发 esp_hosted
         *   sdio double-free(sdio_drv.c:982 tlsf_free block already free)。*/
        atomic_store(&s_scan_deferred, false);
        ESP_LOGI(TAG, "scan_start: inflight, mark pending (no interrupt)");
        return ESP_OK;
    }
    wifi_scan_config_t cfg = { 0 };
    /* ★★★ 2026-12-12 17:1x：用户报"扫不到自己的 CU_zruk"。
     *   原因可能有三类：① 名字隐藏（原 show_hidden=false 直接过滤）；
     *   ② 每信道只扫 120ms（默认），弱信号/远路由器漏掉；③ 主动扫描 3 次探测发得太快。
     *   ⇒ 打开隐藏、把每信道时间拉到 300ms、主动扫描参数放松。 */
    /* ★ 2026-12-12 17:2x：**show_hidden=true 在 C6 上会让所有 SSID 变空**
     *   （用户实测"怎么全是隐藏网络"）。CU_zruk 不是隐藏网络，不需要它。 */
    cfg.show_hidden = false;
    /* ★★★ 2026-12-12 17:4x：**回到主动扫描** —— 之前改成 PASSIVE 是我改坏的。
     *   证据：凌晨用户"键盘输入能连上"时，扫描列表里**有 CU_zruk**，那时就是 ACTIVE + 默认 120ms；
     *   改成 PASSIVE 后反而漏了它 —— CU_zruk 上挂着 3 个客户端，beacon 会被推迟，
     *   300ms 的被动停留正好错过。主动扫描发 probe request，AP 会立刻回应。
     *   保留后来修好的两处：不截断（用容量取）、过滤空槽。 */
    /* ★★★ 03:1x **照微雪用驱动默认扫描参数**（官方 esp_wifi.h:541-542 明证）：
     *   传 NULL/全零 = scan_type:active, active.min:0, active.max:120ms, passive:360ms。
     *   我们原来 min=100/max=200 ⇒ 每信道多等 80~100ms × 13 信道 ≈ 慢 1 秒多
     *   ⇒ 用户"微雪界面很快就扫出来，我们明显慢"。改回默认 0/120。
     *   （scan_type 保持 ACTIVE，与默认一致；show_hidden=false 与默认一致。）*/
    cfg.scan_type = WIFI_SCAN_TYPE_ACTIVE;
    cfg.scan_time.active.min = 0;      /* 驱动默认 */
    cfg.scan_time.active.max = 120;    /* 驱动默认（esp_wifi.h 明载） */
    /* 异步：esp_wifi_scan_start(block=false) 返回后，底层几秒内扫完，
     * 之后 net_wifi_scan_get() 取结果（esp_wifi_scan_get_ap_records 会阻塞到有结果）。 */
    esp_err_t e = esp_wifi_scan_start(&cfg, false);
    if (e == ESP_OK) {
        atomic_store(&s_scan_deferred, false);
        atomic_store(&s_scan_inflight, true);        /* ★ 标记扫描进行中 */
    } else if (e == ESP_ERR_WIFI_STATE) {
        atomic_store(&s_scan_inflight, true);        /* 底层已在扫，同样算 inflight */
    }
    /* ★ 诊断日志（2026-12-12 晚）：把扫描全参数 + 当前信道打出来。
     *   排查"某些 AP 扫不到"时，这四行能直接区分是参数、信道、还是固件层：
     *     - type/min/max: 扫描方式与每信道停留
     *     - chan: 当前工作信道（IDLE 时可能是 0）
     *     - state: 0=IDLE 1=CONNECTING 2=CONNECTED 3=FAILED
     *     - country: 实际生效的国家码与信道范围 */
    uint8_t ch = 0;
    wifi_second_chan_t sch = WIFI_SECOND_CHAN_NONE;
    esp_wifi_get_channel(&ch, &sch);
    wifi_country_t cc_rb = { 0 };
    esp_wifi_get_country(&cc_rb);
    ESP_LOGI(TAG, "scan_start: %s | type=%d active=%d-%dms passive=%dms hidden=%d",
             esp_err_to_name(e),
             (int)cfg.scan_type, (int)cfg.scan_time.active.min, (int)cfg.scan_time.active.max,
             (int)cfg.scan_time.passive, (int)cfg.show_hidden);
    ESP_LOGI(TAG, "scan_ctx: state=%d chan=%d ready=%d country=%c%c ch%d-%d",
             (int)atomic_load(&s_state), (int)ch, (int)atomic_load(&s_ready),
             cc_rb.cc[0] ? cc_rb.cc[0] : '?', cc_rb.cc[1] ? cc_rb.cc[1] : '?',
             cc_rb.schan, cc_rb.nchan);
    return e;
}

static int cmp_rssi(const void *a, const void *b)
{
    const net_wifi_ap_t *x = (const net_wifi_ap_t *)a;
    const net_wifi_ap_t *y = (const net_wifi_ap_t *)b;
    return (int)y->rssi - (int)x->rssi;      /* 强的在前 */
}

bool net_wifi_ready(void)
{
    return atomic_load(&s_ready);
}

/* ★ 2026-12-12 22:0x：是否有被推迟的扫描（UI timer 用它决定补扫，照微雪 processPendingEvents） */
bool net_wifi_scan_is_deferred(void)
{
    return atomic_load(&s_scan_deferred);
}

bool net_wifi_scan_done_take(void)
{
    const bool v = atomic_load(&s_scan_done);
    atomic_store(&s_scan_done, false);
    return v;
}

int net_wifi_scan_get(net_wifi_ap_t *out, int max)
{
    /* ★★★ 2026-12-12 21:0x：**改成只读缓存，不再调 esp_wifi_scan_get_ap_records()。
     *   结果已在 SCAN_DONE 事件回调里一次取全存进 s_ap_cache；这里若再次调用
     *   get_ap_records 会拿到"已被清空的底层"，正是之前只剩 7~12 个 AP 的原因。
     *   UI 读缓存：零 SDIO、不卡、不丢结果。 */
    if (out == NULL || max <= 0) { return 0; }
    int cached = atomic_load(&s_ap_cache_n);
    int n = (cached < max) ? cached : max;
    if (n > WIFI_SCAN_CACHE_MAX) { n = WIFI_SCAN_CACHE_MAX; }
    memcpy(out, s_ap_cache, (size_t)n * sizeof(net_wifi_ap_t));
    ESP_LOGI(TAG, "scan_get: from cache n=%d (cached=%d)", n, cached);
    return n;
}

/* ================= 断开 / 重连（设置页开关用） ================= */
/* ★ 00:4x 纯诊断：打印指定 SSID 在扫描缓存里的真实安全配置（只读，不改行为） */
void net_wifi_ap_debug_dump(const char *ssid)
{
    const int n = atomic_load(&s_ap_cache_n);
    for (int i = 0; i < n; i++) {
        if (ssid == NULL || strcmp(s_ap_cache[i].ssid, ssid) == 0) {
            const uint8_t *b = s_ap_cache[i].bssid;
            ESP_LOGW(TAG, "AP-DUMP '%s' authmode=%d bssid=%02x:%02x:%02x:%02x:%02x:%02x ch=%u rssi=%d",
                     s_ap_cache[i].ssid, s_ap_cache[i].authmode,
                     b[0],b[1],b[2],b[3],b[4],b[5],
                     (unsigned)s_ap_cache[i].channel, (int)s_ap_cache[i].rssi);
        }
    }
}

esp_err_t net_wifi_disconnect(void)
{
    if (!atomic_load(&s_ready) || (net_wifi_state_t)atomic_load(&s_state) == NET_WIFI_IDLE) {
        return ESP_ERR_INVALID_STATE;
    }
    atomic_store(&s_manual_off, true);
    esp_wifi_disconnect();
    atomic_store(&s_state, (int)NET_WIFI_FAILED);          /* 不再自动重连，等用户手动开 */
    s_retry = 0;
    memset(&s_info, 0, sizeof(s_info));
    return ESP_OK;
}

esp_err_t net_wifi_reconnect(void)
{
    atomic_store(&s_manual_off, false);  /* 用户主动开：允许连 */
    s_retry = 0;
    if (s_ssid[0] == 0) {
        return ESP_ERR_INVALID_STATE;   /* 还没配过 SSID */
    }
    /* ★★★ 2026-12-12 03:4x：**绝不能调 net_wifi_start()**！
     *   它每次都 xTaskCreate 一个新任务，任务里 esp_wifi_init/start 是 ESP_ERROR_CHECK，
     *   第二次初始化直接 abort（用户实测"点 wifi 开启又崩溃"）。
     *   这里只用当前配置重新 connect —— wifi 栈和配置都已经在。 */
    if (s_state == NET_WIFI_IDLE) {
        return net_wifi_start(s_ssid, s_pass);   /* 真没启动过才走完整流程 */
    }
    ESP_LOGI(TAG, ">>> CONNECTING set by P692_RECONNECT");
    state_set(NET_WIFI_CONNECTING);
    ESP_LOGI(TAG, "reconnect to %s", s_ssid);
    return esp_wifi_connect();
}
