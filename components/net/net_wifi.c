/*
 * net_wifi.c — WiFi 管理实现
 *
 * 用的是标准 esp_wifi API —— 在 P4 上这些调用被 `esp_wifi_remote` 转发到
 * C6 协处理器（走 esp_hosted / SDIO），所以代码里看不到 esp_hosted 的影子。
 */

#include "net_wifi.h"
#include "esp_hosted.h"
#include <stdatomic.h>

#include <stdio.h>
#include <string.h>

#include "esp_event.h"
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
        state_set(NET_WIFI_CONNECTING);
        esp_wifi_connect();

    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        if (atomic_load(&s_manual_off)) {                 /* 用户手动关：绝不自动重连 */
            state_set(NET_WIFI_FAILED);
            ESP_LOGI(TAG, "disconnected (manual off, no retry)");
            return;
        }
        if (s_retry < WIFI_MAX_RETRY) {
            s_retry++;
            state_set(NET_WIFI_CONNECTING);
            ESP_LOGW(TAG, "disconnected, retry %d/%d", s_retry, WIFI_MAX_RETRY);
            esp_wifi_connect();
        } else {
            state_set(NET_WIFI_FAILED);
            xEventGroupSetBits(s_evt, BIT_FAILED);
            ESP_LOGE(TAG, "connect failed after %d retries", WIFI_MAX_RETRY);
        }

    } else if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
        atomic_store(&s_scan_done, true);             /* 只置标志，取结果交给 UI 侧（避免在 wifi 任务里做 SDIO 回读） */
        ESP_LOGI(TAG, "WIFI_EVENT_SCAN_DONE");

    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = (ip_event_got_ip_t *)data;
        xSemaphoreTake(s_lock, portMAX_DELAY);
        snprintf(s_info.ip, sizeof(s_info.ip), IPSTR, IP2STR(&e->ip_info.ip));
        snprintf(s_info.ssid, sizeof(s_info.ssid), "%s", s_ssid);
        atomic_store(&s_state, (int)NET_WIFI_CONNECTED);
        xSemaphoreGive(s_lock);

        s_retry = 0;
        xEventGroupSetBits(s_evt, BIT_CONNECTED);
        ESP_LOGI(TAG, "got ip: " IPSTR, IP2STR(&e->ip_info.ip));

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

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t init_cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init_cfg));

    /* ★★★ 2026-12-12 17:2x：**必须设国家码**。
     *   ESP-IDF 默认 "01"（世界通用）= 只扫 2.4G 的 1~11 信道；
     *   而中国 2.4G 是 1~13。用户的路由器 CU_zruk 在 12/13 信道 ⇒
     *   电脑能看到（92% 信号）、板子完全扫不到。设成 CN（1~13）即可。 */
    {
        wifi_country_t cc = {
            .cc           = "CN",
            .schan        = 1,
            .nchan        = 13,
            .max_tx_power = 20,
            /* ★ 2026-12-12 18:0x：ESP-IDF 官方 station 示例用的是 AUTO（跟随 AP 的 country IE），
             *   MANUAL 下扫描行为可能被钳制。先跟官方一致。 */
            .policy       = WIFI_COUNTRY_POLICY_AUTO,
        };
        esp_err_t ce = esp_wifi_set_country(&cc);
        wifi_country_t rb = { 0 };
        esp_err_t ge = esp_wifi_get_country(&rb);
        ESP_LOGI(TAG, "set country CN -> %s ; readback %s: cc=%c%c schan=%d nchan=%d",
                 esp_err_to_name(ce), esp_err_to_name(ge),
                 rb.cc[0] ? rb.cc[0] : '?', rb.cc[1] ? rb.cc[1] : '?', rb.schan, rb.nchan);
    }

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
    if (s_ssid[0] != 0) {
        ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &cfg));
    } else {
        ESP_LOGW(TAG, "no SSID configured -> init only, connect from UI");
    }
    ESP_ERROR_CHECK(esp_wifi_start());

    atomic_store(&s_ready, true);                 /* ★ 栈真正就绪（esp_wifi_start 之后） */
    /* ★ 2026-12-12 18:4x：C6 固件版本查询**必须放在 esp_wifi_start 之后**。
     *   放在 nvs_flash_init 之前会把整个 wifi 初始化卡死（链路还没起来，RPC 永远不返回）。 */
    {
        esp_hosted_coprocessor_fwver_t ver = { 0 };
        if (esp_hosted_get_coprocessor_fwversion(&ver) == ESP_OK) {
            ESP_LOGI(TAG, "C6 co-processor fw = %lu.%lu.%lu",
                     (unsigned long)ver.major1, (unsigned long)ver.minor1, (unsigned long)ver.patch1);
        } else {
            ESP_LOGW(TAG, "read C6 fw version failed");
        }
    }
    ESP_LOGI(TAG, "wifi init done (ssid=%s)", s_ssid);
    vTaskDelete(NULL);
}

esp_err_t net_wifi_start(const char *ssid, const char *pass)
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
        wifi_config_t cfg = { 0 };
        memcpy(cfg.sta.ssid, s_ssid, strnlen(s_ssid, sizeof(cfg.sta.ssid)));
        memcpy(cfg.sta.password, s_pass, strnlen(s_pass, sizeof(cfg.sta.password)));
        esp_err_t e = esp_wifi_set_config(WIFI_IF_STA, &cfg);
        if (e != ESP_OK) {
            ESP_LOGE(TAG, "set_config(%s) failed: %s", s_ssid, esp_err_to_name(e));
            return e;
        }
        state_set(NET_WIFI_CONNECTING);
        s_retry = 0;
        atomic_store(&s_manual_off, false);
        ESP_LOGI(TAG, "reconfig -> %s, connecting", s_ssid);
        return esp_wifi_connect();
    }

    BaseType_t ok = xTaskCreate(net_wifi_task, "net_wifi", 4096, NULL, 5, NULL);
    if (ok != pdPASS) return ESP_ERR_NO_MEM;
    s_task_up = true;

    /* 任务还没跑到 STA_START，先把状态置为"连接中"，
     * 避免 UI 上短暂闪一下"未配置" */
    state_set(NET_WIFI_CONNECTING);
    return ESP_OK;
}

/* ================= 扫描 ================= */
esp_err_t net_wifi_scan_start(void)
{
    if (!atomic_load(&s_ready)) {                      /* ★ 启动未完成：明确拒绝，不让 UI 以为"扫着不动" */
        ESP_LOGW(TAG, "scan_start REJECTED: not ready (state=%d)", (int)atomic_load(&s_state));
        return ESP_ERR_INVALID_STATE;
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
    cfg.scan_type = WIFI_SCAN_TYPE_ACTIVE;
    cfg.scan_time.active.min = 100;
    cfg.scan_time.active.max = 200;
    /* 异步：esp_wifi_scan_start(block=false) 返回后，底层几秒内扫完，
     * 之后 net_wifi_scan_get() 取结果（esp_wifi_scan_get_ap_records 会阻塞到有结果）。 */
    esp_err_t e = esp_wifi_scan_start(&cfg, false);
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

bool net_wifi_scan_done_take(void)
{
    const bool v = atomic_load(&s_scan_done);
    atomic_store(&s_scan_done, false);
    return v;
}

int net_wifi_scan_get(net_wifi_ap_t *out, int max)
{
    /* ★★★ 2026-12-12 17:1x：**这里曾经卡死整个扫描功能**。
     *   原来条件是 `s_state == NET_WIFI_IDLE` —— 而"未配置 SSID / 还没连上"时
     *   状态就一直是 IDLE，于是：扫描启动成功 → SCAN_DONE 到了 → **取结果时被这句丢掉**，
     *   列表永远空（真机日志：scan_start OK、SCAN_DONE 有、get_ap_num 一次都没打印过）。
     *   扫描只依赖"栈是否就绪"，跟"连没连上"无关 ⇒ 改用 s_ready。 */
    if (out == NULL || max <= 0 || !atomic_load(&s_ready)) {
        ESP_LOGW(TAG, "scan_get: not ready (out=%p max=%d ready=%d)", (void *)out, max, (int)atomic_load(&s_ready));
        return 0;
    }
    /* ★ 先用非阻塞的 get_ap_num 探一下；但 **esp_hosted(C6) 上这个调用实测返回 0**
     *   （真机日志：SCAN_DONE 已到、ready=1，num 却是 0，列表永远空）。
     *   ⇒ num=0 时退回直接取 records（扫描已完成，get_ap_records 不会再阻塞）。 */
    uint16_t num = 0;
    esp_err_t e_num = esp_wifi_scan_get_ap_num(&num);
    if (e_num != ESP_OK || num == 0) {
        ESP_LOGW(TAG, "get_ap_num: err=%s num=%d -> fallback to get_records",
                 esp_err_to_name(e_num), (int)num);
        uint16_t want = (uint16_t)((max < 32) ? max : 32);
        wifi_ap_record_t *recs = calloc(want, sizeof(wifi_ap_record_t));
        if (recs == NULL) { return 0; }
        uint16_t got = want;
        esp_err_t e2 = esp_wifi_scan_get_ap_records(&got, recs);
        ESP_LOGI(TAG, "get_records fallback: err=%s got=%d", esp_err_to_name(e2), (int)got);
        int n = 0;
        if (e2 == ESP_OK) {
            for (int i = 0; i < got; i++) {
                if (recs[i].rssi == 0 && recs[i].ssid[0] == 0) { continue; }   /* 空槽（C6 不报实际条数） */
                strncpy(out[n].ssid, (const char *)recs[i].ssid, sizeof(out[n].ssid) - 1);
                out[n].ssid[sizeof(out[n].ssid) - 1] = 0;
                out[n].rssi = recs[i].rssi;
                out[n].auth = (recs[i].authmode != WIFI_AUTH_OPEN);
                n++;
            }
            qsort(out, n, sizeof(out[0]), cmp_rssi);
            for (int i = 0; i < n; i++) {
                ESP_LOGI(TAG, "  ap[%d] %-24s rssi=%d auth=%d", i, out[i].ssid, out[i].rssi, (int)out[i].auth);
            }
        }
        free(recs);
        return n;
    }
    /* ★★★ 2026-12-12 17:2x：**这里之前把所有 AP 都截断了**。
     *   esp_wifi_scan_get_ap_records() 的 number 是「入参=要多少 / 出参=实际」，
     *   原来我填的是 get_ap_num() 报的 num —— 而 C6 上 num 偏小/滞后（实测 2），
     *   于是每次都只取回 num 个，其余全丢：用户的 CU_zruk（92% 信号）永远扫不到，
     *   列表数量还忽多忽少（2 / 2 / 7）。改用**缓冲区容量**去取。 */
    uint16_t cap = (uint16_t)((max < 32) ? max : 32);
    wifi_ap_record_t *recs = calloc(cap, sizeof(wifi_ap_record_t));
    if (recs == NULL) {
        return 0;
    }
    uint16_t got = cap;                 /* 入参 = 容量，不是 num */
    esp_err_t e = esp_wifi_scan_get_ap_records(&got, recs);
    if (got > cap) { got = cap; }
    int n = 0;
    if (e == ESP_OK) {
        for (int i = 0; i < got; i++) {
            /* ★★★ 2026-12-12 17:2x：**C6 不更新"实际条数"** —— 传容量 24 它就回 24，
             *   但只填了最后几条，前面是 calloc 的 0（ssid 空 + rssi 0）。
             *   不过滤的话：降序排序把 rssi=0 顶到最前 ⇒ 界面全是"(隐藏网络)"，
             *   行数虚增到 24 ⇒ 又慢又乱。空槽丢掉，真正的隐藏 AP（rssi 有效）保留。 */
            if (recs[i].rssi == 0 && recs[i].ssid[0] == 0) {
                continue;
            }
            strncpy(out[n].ssid, (const char *)recs[i].ssid, sizeof(out[n].ssid) - 1);
            out[n].ssid[sizeof(out[n].ssid) - 1] = 0;
            out[n].rssi = recs[i].rssi;
            out[n].auth = (recs[i].authmode != WIFI_AUTH_OPEN);
            n++;
        }
        qsort(out, n, sizeof(out[0]), cmp_rssi);
        for (int i = 0; i < n; i++) {
            ESP_LOGI(TAG, "  ap[%d] %-24s rssi=%d auth=%d", i, out[i].ssid, out[i].rssi, (int)out[i].auth);
        }
    }
    free(recs);
    return n;
}

/* ================= 断开 / 重连（设置页开关用） ================= */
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
    state_set(NET_WIFI_CONNECTING);
    ESP_LOGI(TAG, "reconnect to %s", s_ssid);
    return esp_wifi_connect();
}
