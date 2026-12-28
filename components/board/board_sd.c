/*
 * board_sd.c — TF 卡（SD1 卡座，4-bit SDMMC）
 *
 * 引脚来自原理图核对：
 *   CLK=43 / CMD=44 / D0=39 / D1=40 / D2=41 / D3=42
 *   VDD 由 Q1(AO3401 P-MOS) 开关，栅极 GPIO45（低=通电）
 * ★ 与 ESP32-C6 的 SDIO（CLK18 / CMD19 / D0-D3 14-17 / CHIP_PU54）**完全不共用**，
 *   所以存储与网络互不耦合，初始化顺序无约束。
 *
 * ★★★ 2026-12-09（用户补了 MicroSD Card 原理图页，之前的疑问解决）：
 *   卡座的插卡检测有两个名字很像的脚，别再搞混：
 *     · **第 2 脚 `CD/D3` → GPIO42**：这是 SD 的 D3 与卡检测复用脚，
 *       外接 51K 上拉（R5~R10 那排），**插卡时被卡座短到地** ⇒ 真正的 CD。
 *       但我们跑 4-bit，GPIO42 必须当 D3 用，**没法同时当 CD**。
 *     · **第 9 脚 `CD`（卡座右侧单独一脚）→ 直接接 GND**（网络名 SD1，与屏蔽共地）
 *       ⇒ 恒为低电平，**根本没有检测能力**，谁拿它做 CD 都会"永远插着卡"。
 *   ⇒ 结论：4-bit 模式下没有可用的硬件卡检测。热插拔只能用**软件轮询**：
 *     已挂载就发 CMD13 探活，失败即卸载；未挂载就重试挂载。
 *     （真要硬件级检测，得把 slot.width 降到 1、把 GPIO42 配成 slot.cd，
 *       带宽从 ~10MB/s 掉到 ~2.5MB/s；音频只需 0.2MB/s，以后要也可以换。）
 */
#include "board.h"
#include "board_usb_msc.h"
#include "esp_log.h"
#include "esp_check.h"

#include <stdio.h>
#include "esp_vfs_fat.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "sdmmc_cmd.h"
#include "driver/sdmmc_host.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

static const char *TAG = "board.sd";

/* ★★★ 2026-12-13：官方 workaround（esp_hosted 例程 host_sdcard_with_hosted / IDF issue 16233）
 *   IDF>=6.0 时 SDMMC host 控制器只能 init 一次；esp_hosted(SDIO 接 C6) 已经 init 了它，
 *   TF 卡这边**绝不能**再 init/deinit（否则 host 状态错乱 ⇒ 读卡 0x107、USB 读 MBR 超时、
 *   deinit esp_hosted 时把卡 csd 清零崩溃）。把 host.init/deinit 换成空函数即可。 */
/* 3.1.0 的配置项名是 HOST_TRANSPORT_BUS_SDIO（2.9.3 叫 SDIO_HOST_INTERFACE） */
#if defined(CONFIG_ESP_HOSTED_HOST_TRANSPORT_BUS_SDIO) || defined(CONFIG_ESP_HOSTED_SDIO_HOST_INTERFACE)
static esp_err_t sdmmc_host_init_dummy(void)   { return ESP_OK; }
static esp_err_t sdmmc_host_deinit_dummy(void) { return ESP_OK; }
#define SD_HOST_INIT_DUMMY   sdmmc_host_init_dummy
#define SD_HOST_DEINIT_DUMMY sdmmc_host_deinit_dummy
#else
#define SD_HOST_INIT_DUMMY   NULL   /* 用默认，下面不替换 */
#define SD_HOST_DEINIT_DUMMY NULL
#endif

static sdmmc_card_t *s_card = NULL;
static sdmmc_host_t  s_host_cfg;              /* 挂载时用的 host 配置，重握手要用 */
/* ★★ 2026-12-09：热插拔**不卸载**。原因见 board_sd_unmount 的注释：
 *   esp_vfs_fat_sdcard_unmount 会把整个 SDMMC 控制器 deinit，而 C6 的 SDIO 在同一个
 *   控制器的 slot1 上；deinit 之后 slot0 重新 init 会处在半残状态 ⇒ 实测每次重挂都
 *   ESP_ERR_TIMEOUT（连报 7 次）。改成"卡掉了只打标记，插回来重新 CMD0/ACMD41 握手"，
 *   host/slot 一直活着，完全不碰 C6 那条路。 */
static volatile bool s_lost = false;           /* 卡掉了（VFS 还挂着，但不可用） */
static volatile bool s_hotplug_on  = false;   /* 热插拔任务已接管重试 */
static volatile bool s_retry_running = false; /* sd_retry 任务在跑 */

/* ★★★ 2026-12-10 15:5x：**互斥锁**。
 *   通读全部调用点后确认有 5 个任务会碰 s_card（sd_task / hotplug / retry / player / net_status），
 *   其中前四个都会进 board_sd_mount()，且 sd_task(800ms 起) 与 hotplug(1200ms 起) 在开机
 *   那一两秒内会重叠——现在靠 1.2s 失败冷却"碰巧"错开，边界上（第 2/3 次尝试 vs hotplug 第二轮）
 *   仍可能真的并发：两次 power-cycle + 两次 sdmmc_card_init 同一控制器。
 *   ⇒ 一把 mutex 保护 mount / unmount / probe（rehandshake 只在 mount 内调用，不单独加锁）。
 *   ★ take 用 **600ms 超时**而不是 0：mount 内含 100+200ms 延时，持锁约 400ms；
 *     超时返回 ESP_ERR_TIMEOUT，调用方（hotplug / retry / player）本来就会重试。
 *   ★ 锁在两个入口里初始化，它们都在 main 的同一个任务里**串行**调用，不会自己打起来。 */
static SemaphoreHandle_t s_lock = NULL;

static void sd_lock_init_once(void)
{
    if (s_lock == NULL) {
        s_lock = xSemaphoreCreateMutex();
        if (s_lock == NULL) {
            ESP_LOGE(TAG, "mutex create FAILED");
        }
    }
}

/* 后台重试：卡座触点偶发接触不良时，靠重试把卡救回来（见 board_sd_mount 里的说明） */
static void sd_retry_task(void *arg)
{
    (void)arg;
    for (int i = 1; i <= 10; i++) {
        vTaskDelay(pdMS_TO_TICKS(2000));
        if (s_card != NULL) {
            break;                                  /* 别的地方已经挂上了 */
        }
        if (board_sd_mount() == ESP_OK) {
            ESP_LOGI(TAG, "retry %d/10: mounted", i);
            break;
        }
        ESP_LOGW(TAG, "retry %d/10 failed", i);
    }
    s_retry_running = false;
    vTaskDelete(NULL);
}

/* 断电→上电→重新握手（不碰 host/slot，所以不会影响 C6 的 SDIO） */
static esp_err_t sd_rehandshake(void)
{
    if (s_card == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    gpio_config_t pwr = {
        .pin_bit_mask = (1ULL << BOARD_SD_POWER_GPIO),
        .mode         = GPIO_MODE_OUTPUT,
        .pull_up_en   = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    gpio_config(&pwr);
    /* ★★★ 2026-12-10 00:07：先**不断电**直接握手。卡被插回时本来就自己上电了，
     *   而热插拔是 1.5 秒一个周期才发现 → 那时卡已稳定，直接 CMD0/ACMD41 就该成。
     *   上一版先断电 100ms、只等 200ms，等于把卡重新扔回"刚上电"状态 ⇒ 必然 TIMEOUT
     *   （自检实测：`re-handshake failed (ESP_ERR_TIMEOUT)`）。 */
    esp_err_t e = sdmmc_card_init(&s_host_cfg, s_card);
    if (e == ESP_OK) {
        return e;
    }
    /* 直接握手失败才做一次彻底断电复位；上电等待从 200ms 拉到 600ms
     * （断得越久浪涌/充电越慢，200ms 不够——400ms 断电那次的教训）。 */
    ESP_LOGW(TAG, "re-handshake: direct try failed (%s), power-cycling", esp_err_to_name(e));
    gpio_set_level((gpio_num_t)BOARD_SD_POWER_GPIO, 1);
    vTaskDelay(pdMS_TO_TICKS(200));
    gpio_set_level((gpio_num_t)BOARD_SD_POWER_GPIO, 0);
    vTaskDelay(pdMS_TO_TICKS(600));
    return sdmmc_card_init(&s_host_cfg, s_card);
}

static esp_err_t sd_mount_impl(bool power_cycle);

esp_err_t board_sd_mount(void)
{
    return sd_mount_impl(true);
}

/* ★★★ 2026-12-10 16:2x：**首次挂载专用**，不做 power cycle。
 *   冷启动实测：卡跟着板子一起上电、正在做自己的上电自检，我们 0.8 秒就断电 100ms，
 *   等于把它的自检打断重来 ⇒ 之后 4.68 秒都等不到响应（0x107），直到第 7 秒才就绪。
 *   热复位快（2.7 秒）的原因是 RTS 复位不影响卡的供电，卡一直是就绪的。
 *   ⇒ 首次直接握手；失败才退回 power cycle 路径（12-08 那条经验仍然有效）。 */
esp_err_t board_sd_mount_quick(void)
{
    return sd_mount_impl(false);
}

static esp_err_t sd_mount_impl(bool power_cycle)
{
    esp_err_t out = ESP_OK;
    if (s_lock == NULL) {
        sd_lock_init_once();                /* 兜底：正常在两个入口已建好 */
    }
    if (s_lock == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    /* ★ 2026-12-12 02:2x：锁等待 600ms → **8000ms**。
     *   一次挂载最长要 command_timeout(5s) × 若干命令；600ms 必然误判 busy，
     *   冷启动日志里那条 "mount busy, skip this round" 就是这么来的。 */
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(8000)) != pdTRUE) {
        ESP_LOGW(TAG, "mount busy, skip this round");   /* 别的任务正在挂/卸 */
        return ESP_ERR_TIMEOUT;
    }

    /* ★★★ 2026-12-12 02:4x：**冷启动等卡醒**（放在最底层、持锁执行，覆盖所有调用路径）。
     *   实测：卡从上电到响应 ≈7 秒；2.5s 就握手的话，ACMD41 轮询 3.06s 后报 0x107
     *   （该上限在 sdmmc 的轮询循环里，host.command_timeout_ms 管不到）。
     *   ★ 之前只加在 hotplug 分支 —— 被 board_diag / 播放器的早期 mount 抢先，
     *     等到 hotplug 时 noc_tries 已非 0，等待被跳过 ⇒ 4 次尝试全失败。
     *   static 标志保证**只等一次**（启动 10 秒内的第一次挂载）。 */
    {
        static bool s_boot_wait_done = false;
        if (!s_boot_wait_done) {
            s_boot_wait_done = true;
            if (esp_timer_get_time() < 10 * 1000 * 1000) {
                ESP_LOGI(TAG, "cold boot: wait 6s for card self-init");
                vTaskDelay(pdMS_TO_TICKS(6000));
            }
        }
    }

    if (s_card != NULL) {
        if (!s_lost) {
            out = ESP_OK;                   /* 幂等 */
            goto done;
        }
        /* 卡掉过，插回来：只重新握手，不重新挂 VFS */
        esp_err_t e = sd_rehandshake();
        if (e == ESP_OK) {
            s_lost = false;
            ESP_LOGI(TAG, "re-handshake ok (card back)");
        } else {
            ESP_LOGW(TAG, "re-handshake failed (%s)", esp_err_to_name(e));
        }
        out = e;
        goto done;
    }

    /* ★★★ 2026-12-09：失败冷却。播放器（wavui）每 200ms 就会调一次本函数，
     *   而一次失败的挂载要等 sdmmc 超时（几百 ms）⇒ 主任务被反复卡住，
     *   表现为"屏幕像死了一样"。失败后 5 秒内直接返回，不再重试。 */
    static int64_t s_fail_at_us = 0;
    const int64_t now_us = esp_timer_get_time();
    /* ★ 2026-12-09：冷却从 5s 缩到 1.2s。热插拔场景下用户把卡插回去，
     *   等 5 秒才重试显然"像没反应"（实测用户反馈"插了不回来"）。 */
    if (s_fail_at_us != 0 && (now_us - s_fail_at_us) < 1200 * 1000) {
        out = ESP_ERR_NOT_FOUND;
        goto done;
    }

    /* ★★★ 2026-12-08（原理图核对后修，第二版）：**先给卡做一次完整的断电→上电，再握手**。
     *   卡座 VDD 由 Q1(AO3401, P-MOS) 开关：源极 ESP_3V3、漏极 SD1_VDD、栅极 GPIO45 + R29 10K 下拉。
     *   P-MOS 栅极低电平才导通 ⇒ GPIO45 必须显式控制。
     *
     *   ★ 为什么不能只"拉低 + 等 200ms"：实测冷启动 3 次里失败 1 次。
     *     上电时 3.3V 是缓慢上升的，卡可能在上电沿中间就启动了，处于**半初始化**状态；
     *     这时再等 200ms 也没用，它不会自己重来。用户手动插拔"几次就好"，
     *     本质就是给卡做了一次断电复位。
     *   ⇒ 固件主动 power cycle：先拉高（P-MOS 关断）等 100ms 让卡彻底掉电，
     *     再拉低上电、等 200ms 完成上电复位。这样每次都是确定的冷启动。 */
    if (power_cycle) {
    gpio_config_t pwr = {
        .pin_bit_mask = (1ULL << BOARD_SD_POWER_GPIO),
        .mode         = GPIO_MODE_OUTPUT,
        .pull_up_en   = GPIO_PULLUP_DISABLE,   /* 开着会被拉到半导通，必须关 */
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    gpio_config(&pwr);
    gpio_set_level((gpio_num_t)BOARD_SD_POWER_GPIO, 1);    /* 断电：P-MOS 关断 */
    /* ★ 2026-12-09 实测：断电 100ms 是调过的值。我先试过 400ms（想给卡更彻底复位），
     *   结果**开机都挂不上了** —— 断电越久，上电后的浪涌/充电过程越长，200ms 等不够。
     *   ⇒ 回滚 100ms。热插拔的问题不在断电时长，见下面的"不卸载、只重握手"方案。 */
    vTaskDelay(pdMS_TO_TICKS(100));
    gpio_set_level((gpio_num_t)BOARD_SD_POWER_GPIO, 0);    /* 上电：P-MOS 导通 */
    /* ★★★ 2026-12-10 23:4x：**200 → 600 ms**。
     *   长时间冷启动（每天开机）时 3.3V 上升更慢，卡完成内部上电复位要更久；
     *   200ms 时 sdmmc_init_ocr 直接吃 0x107（卡完全不响应）。
     *   只加"上电后等待"，**不动断电时长**（12-08 教训：断电 400ms 反而开不了机）。 */
    vTaskDelay(pdMS_TO_TICKS(600));
    } else {
        ESP_LOGI(TAG, "skip power-cycle (first attempt after cold boot)");
    }

    /* FATFS 挂载参数现已移到 board_usb_msc.c（do_not_format=true，同样绝不格式化用户的卡） */

    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    /* ★★★ 2026-12-08：诊断结束，从 400kHz/1 线 调回可用值。
     *   400kHz 只有 ~50KB/s，wav 播放必然卡顿（用户实测"能播放但是很卡"）。
     *   先取 20MHz（4 线带宽约 10MB/s，音频实测只需 0.2MB/s），稳了再考虑上 40MHz。 */
    host.max_freq_khz = SDMMC_FREQ_DEFAULT;     /* 20 MHz */
    /* ★★ 必须显式指定 slot 0（2026-12-07 踩过）：
     *   `SDMMC_HOST_DEFAULT()` 里写死 `.slot = SDMMC_HOST_SLOT_1`，
     *   而 **esp_hosted 用 SDIO 接 C6 时占的正是 slot 1**（H_SDMMC_HOST_SLOT）。
     *   不指定就会看到：
     *     SDMMC host controller already created, returning existing handle
     *     sd_host_sdmmc_controller_add_slot(): slot is not available
     *     vfs_fat_sdmmc: slot init failed (0x103)
     *   ⇒ 引脚虽独立，但**主控实例的 slot 会撞**。TF 卡走 slot 0。 */
    host.slot = SDMMC_HOST_SLOT_0;
    /* ★★★ 2026-12-11 15:5x：**命令超时 3000ms**（默认 0 ⇒ 用 SDMMC_DEFAULT_CMD_TIMEOUT_MS=1000）。
     *   用户报"冷启动 SD 一直挂不上"：卡上电自检要 6~7 秒才响应，
     *   而默认 1 秒/条命令 ⇒ `sdmmc_init_ocr: send_op_cond returned 0x107` 提前放弃。
     *   加大超时后 ACMD41 会一直轮询到卡就绪，**一次挂载就能成功**，不必靠反复重试。 */
    /* ★★★ 2026-12-12 02:2x：3000 → **5000**。
     *   隔 2 小时的冷启动实测：卡从上电到响应要 **≈7.1 秒**（attempt 3 在 7.18s 成功，只用 6ms）。
     *   3 秒超时 ⇒ 2.56s 开始的第一次挂载必然失败（ESP_ERR_TIMEOUT），白等到 5.62s。 */
    host.command_timeout_ms = 5000;

    /* ★★★ 官方 workaround：host 控制器已由 esp_hosted init，TF 卡不能再 init/deinit */
#if defined(CONFIG_ESP_HOSTED_HOST_TRANSPORT_BUS_SDIO) || defined(CONFIG_ESP_HOSTED_SDIO_HOST_INTERFACE)
    host.init   = &SD_HOST_INIT_DUMMY;
    host.deinit = &SD_HOST_DEINIT_DUMMY;
    ESP_LOGI(TAG, "SDMMC host init/deinit -> dummy (esp_hosted owns the controller)");
#endif

    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 4;
    slot.clk   = (gpio_num_t)BOARD_SD_CLK_GPIO;
    slot.cmd   = (gpio_num_t)BOARD_SD_CMD_GPIO;
    slot.d0    = (gpio_num_t)BOARD_SD_D0_GPIO;
    slot.d1    = (gpio_num_t)BOARD_SD_D1_GPIO;
    slot.d2    = (gpio_num_t)BOARD_SD_D2_GPIO;
    slot.d3    = (gpio_num_t)BOARD_SD_D3_GPIO;
    slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;

    /* ★★★ 2026-12-29：常驻 4KB 内部 DMA 中转缓冲（dma_aligned_buffer）。
     *   背景：FATFS 读卡走 sdmmc_read_sectors 时，dst 不满足 DMA 对齐 ⇒ 驱动每次读都要
     *   `heap_caps_malloc(MALLOC_CAP_DMA)` 临时申请（最小 512B）。内部 DMA RAM 一度被挤到
     *   min=0 ⇒ 报 "sdmmc_cmd: allocate_dma_buf: not enough mem" → 播放到一半 fread 失败整首停。
     *   预置一块常驻缓冲后读卡不再动态申请，彻底不依赖那一刻的 DMA 余量。 */
    static void *s_dma_bounce = NULL;
    if (s_dma_bounce == NULL) {
        s_dma_bounce = heap_caps_malloc(4096, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
        if (s_dma_bounce == NULL) {
            s_dma_bounce = heap_caps_malloc(1024, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
        }
        ESP_LOGI(TAG, "sd dma bounce buffer %s", s_dma_bounce ? "ready" : "MISSING (will alloc per read)");
    }
    if (s_dma_bounce != NULL) {
        host.dma_aligned_buffer = s_dma_bounce;
    }

    s_host_cfg = host;                          /* 重握手要用同一份配置 */

    /* ★★★ 2026-12-13：SD 卡的 FATFS 挂载改由 USB MSC 统一管理（让 J1 USB-A 能当 U 盘）。
     *   这里只做底层 host/slot/card init（参数与 esp_vfs_fat_sdmmc_mount 内部完全一致），
     *   随后把 card 交给 board_usb_msc_on_card_ready()，由它挂 FATFS 到 /sdcard（MOUNT_APP）。
     *   ★ 冷启动等待 / power cycle / 失败冷却 / 热插拔重握手等实测逻辑全部保留不动。 */
    esp_err_t ret;
    /* ★ 2026-12-28：host.deinit 是 dummy（esp_hosted 占着控制器），slot0 只要 add 过一次就不能再 add
     *   （再调 sdmmc_host_init_slot 会报 "slot is not available"）。
     *   原来第一次挂载若在 board_usb_msc_on_card_ready 失败（比如内部 DMA 临时不够 → ESP_ERR_NO_MEM），
     *   后续重试就会卡死在 slot is not available；热插拔重挂同理。
     *   改成 slot 只 init 一次，后续只重新 card_init + 挂载。 */
    static bool s_slot_ready = false;
    if (s_card == NULL) {
        s_card = (sdmmc_card_t *)malloc(sizeof(sdmmc_card_t));
    }
    if (s_card == NULL) {
        ret = ESP_ERR_NO_MEM;
    } else {
        ret = ESP_OK;
        if (!s_slot_ready) {
            ret = (*host.init)();
            if (ret == ESP_OK) {
                ret = sdmmc_host_init_slot(host.slot, (const sdmmc_slot_config_t *)&slot);
            }
            if (ret == ESP_OK) {
                s_slot_ready = true;
            }
        }
        if (ret == ESP_OK) {
            ret = sdmmc_card_init(&host, s_card);
        }
        if (ret == ESP_OK) {
            /* 底层 OK：把 card 交给 MSC 挂 FATFS 到 /sdcard（MOUNT_APP，播放器立即可读） */
            ret = board_usb_msc_on_card_ready(s_card);
        }
    }
    if (ret != ESP_OK) {
        s_card = NULL;
        s_fail_at_us = esp_timer_get_time();   /* ★ 记下失败时刻，1.2 秒内不再重试 */
        ESP_LOGE(TAG, "挂载失败 (%s) —— 检查是否插卡 / 卡是否为 FAT32", esp_err_to_name(ret));
        /* ★★★ 2026-12-08：卡座触点接触不良（用户实测"放着再开就认不到，要插拔几次"）。
         *   这里不再一次失败就放弃，改为后台每 2 秒重试一次，最多 10 次（约 20 秒）。
         *   触点轻微回弹时，第二次握手多半就过了 ⇒ 用户不用拆机插拔，只是晚两秒。 */
        /* ★ 2026-12-09：hotplug 任务接管重试后，这里不再另起一路
         *   （两路同时 power-cycle + mount 会互相打架），见 s_hotplug_on。 */
        if (!s_hotplug_on && !s_retry_running) {
            s_retry_running = true;
            xTaskCreate(sd_retry_task, "sd_retry", 3072, NULL, 3, NULL);
        }
        out = ret;
        goto done;
    }

    sdmmc_card_print_info(stdout, s_card);
    s_lost = false;                     /* ★ 2026-12-10 00:10：挂上了就把丢失标记清掉。
                                         *   漏了这行 ⇒ 热插拔会每 1.5 秒"重挂一次"（实测死循环）。 */
    ESP_LOGI(TAG, "mounted at %s", BOARD_SD_MOUNT_POINT);
    out = ESP_OK;

done:
    xSemaphoreGive(s_lock);
    return out;
}

bool board_sd_mounted(void)
{
    return (s_card != NULL) && !s_lost;
}

/* ★★★ 2026-12-09：异步挂载。SD 冷启动（隔夜、电容全放空）时第一次握手常常失败，
 *   但失败一次之后电容已充上，紧接着重试几乎必成。所以：
 *     ① 不阻塞启动（board_init_all 里只起任务就返回，界面立刻出来）
 *     ② 后台等 800ms 让 3.3V 稳定，然后连续试 3 次（间隔 150ms）
 *   实测：同步挂载会让开机多等 349ms，且冷启动失败率高。 */
static void sd_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(800));          /* 等 Q1 导通后的浪涌过去、电压稳住 */

    /* ★★★ 2026-12-10 16:1x 冷启动实测（拔 USB 10 秒，3 次样本）：
     *   0.8s 起连试 3 次，**间隔只有 150ms** ⇒ 全部失败（0x107 TIMEOUT）。
     *   而一次完整的 power cycle 本身就是 100ms 断电 + 200ms 上电 + 握手 ≈ 400~500ms，
     *   150ms 等于"卡刚上电就判死"，三次尝试形同虚设，最后 7.1 秒靠 hotplug 兜底才挂上。
     *   ⇒ 间隔改成 **800ms**（≥ 一次完整周期），次数 3 → **4**（覆盖到 ~6 秒）。
     *   判据：改完冷启动应在 3 秒内出现 `mounted on attempt 2`。 */
    for (int i = 1; i <= 4; i++) {
        /* 第 1 次跳过 power cycle：冷启动时卡正在自检，断电等于打断它（16:2x 实测） */
        esp_err_t e = (i == 1) ? board_sd_mount_quick() : board_sd_mount();
        if (e == ESP_OK) {
            ESP_LOGI(TAG, "mounted on attempt %d", i);
            vTaskDelete(NULL);
            return;
        }
        ESP_LOGW(TAG, "attempt %d/4 failed", i);
        vTaskDelay(pdMS_TO_TICKS(800));      /* ★ 150 → 800：给卡一次完整的 power cycle 时间 */
    }
    ESP_LOGE(TAG, "giving up after 4 attempts (card missing or faulty)");
    vTaskDelete(NULL);
}

esp_err_t board_sd_mount_async(void)
{
    sd_lock_init_once();                /* ★ 锁在这里建（main 主任务串行调用） */
    if (xTaskCreate(sd_task, "sd", 4096, NULL, 3, NULL) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;                            /* 立即返回，不阻塞 LVGL 启动 */
}

/* ---------------- 热插拔（软件轮询） ----------------
 * 原理图第 2 脚 CD/D3→GPIO42 在 4-bit 模式下被 D3 占用，第 9 脚 CD 直接接地，
 * 所以没有可用的硬件卡检测 ⇒ 只能轮询。
 * 探活用 CMD13（sdmmc_get_status）；**连发两次都失败**才判定拔卡，
 * 避免播放中数据读忙时的偶发失败把卡误判成拔掉。
 */
static bool sd_probe_alive(void)
{
    if (s_card == NULL) {
        return false;
    }
    /* ★ 探活也要在锁内：否则可能在 unmount 把 s_card 置 NULL 的瞬间读到悬空指针。
     *   用 take(0) 不等待——探测每 1.5s 一次，抢不到就沿用"上次已知"的保守判断。 */
    if (s_lock == NULL || xSemaphoreTake(s_lock, 0) != pdTRUE) {
        return (s_card != NULL) && !s_lost;
    }
    bool alive = false;
    if (s_card != NULL) {
        alive = (sdmmc_get_status(s_card) == ESP_OK);
        if (!alive) {
            vTaskDelay(pdMS_TO_TICKS(50));
            alive = (s_card != NULL) && (sdmmc_get_status(s_card) == ESP_OK);
        }
    }
    xSemaphoreGive(s_lock);
    return alive;
}

esp_err_t board_sd_unmount(void)
{
    if (s_card == NULL) {
        return ESP_OK;
    }
    /* ★ 与 mount 共用同一把锁：卸载会释放 s_card，必须防止别人同时在挂载/探活 */
    if (s_lock != NULL && xSemaphoreTake(s_lock, pdMS_TO_TICKS(600)) != pdTRUE) {
        ESP_LOGW(TAG, "unmount busy, skip");
        return ESP_ERR_TIMEOUT;
    }
    /* ★ 注意：esp_vfs_fat_sdcard_unmount 内部会 sdmmc_host_deinit()（关整个控制器），
     *   而 esp_hosted 的 C6 走同一个控制器的 slot1 ⇒ 卸载那一刻 WiFi 可能抖一下。
     *   实测有事再改成"只标记不卸载"。 */
    esp_err_t err = esp_vfs_fat_sdcard_unmount(BOARD_SD_MOUNT_POINT, s_card);
    if (err == ESP_OK) {
        s_card = NULL;
    }
    if (s_lock != NULL) {
        xSemaphoreGive(s_lock);
    }
    return err;
}

static void sd_hotplug_task(void *arg)
{
    (void)arg;
    bool last = false;
    int  retry_wait = 0;
    int  ticks = 0;

    vTaskDelay(pdMS_TO_TICKS(1200));          /* 让开机那次挂载先跑完 */

    for (;;) {
        bool alive = sd_probe_alive();

        if (alive != last) {
            ESP_LOGI(TAG, "hotplug: card %s", alive ? "present" : "removed");
            last = alive;
        }

        /* ★★★ 2026-12-10 00:23 真拔卡实测：卡拔掉后 **CMD13 永远失败**（控制器跟卡失联），
         *   而原来的恢复分支要求"探到 alive 才重挂" ⇒ 探活既然一直 false，就永远等不到，
         *   形成死锁（日志：`card=yes lost=1` 连续 3 次、80 秒都不恢复，只能复位）。
         *   自检能过是因为断电是固件自己做的、控制器状态干净，掩盖了这个死锁。
         *   ⇒ 改法：**不看探活结果**，只要 s_lost 就周期性强制"卸载 + 完整重挂"。
         *     重挂内部会 power-cycle 卡并重新 init slot，这才是能让控制器复活的路径。 */
        if (s_lost && retry_wait <= 0) {
            ESP_LOGW(TAG, "card lost -> forced remount attempt");
            if (s_card != NULL) {
                board_sd_unmount();
                vTaskDelay(pdMS_TO_TICKS(300));
            }
            if (board_sd_mount() == ESP_OK) {
                ESP_LOGI(TAG, "card back -> remount ok");
                s_lost = false;
                last = true;
            } else {
                retry_wait = 2;           /* 3 秒后再来一次 */
            }
        } else if (!alive && s_card != NULL && !s_lost) {
            /* 只在"第一次发现没卡"时打标记 */
            s_lost = true;
            ESP_LOGW(TAG, "card removed -> marked lost (VFS kept)");
            retry_wait = 0;               /* 让下面的强制重挂马上开始 */
        } else if (!s_lost && s_card == NULL && retry_wait <= 0) {
            /* ★★★ 2026-12-11 15:5x：**第一次完整挂载，之后只握手、不再断电**。
             *   原实现每次都调 board_sd_mount()（含 power cycle：断电 100ms+上电 600ms）
             *   ⇒ 卡上电自检要 6~7 秒，每 3 秒断一次电，自检永远走不完
             *   ⇒ 用户看到"SD 图标一直灰的，等多久都不行"（已实测）。
             *   现在：首次给一次干净的 power cycle，失败后让卡持续通电，只反复握手。 */
            static int noc_tries = 0;
            /* ★★★ 2026-12-12 02:4x：**冷启动先等 6 秒，别在卡自检期间去敲它**。
             *   实测（断电 11 分钟的真冷启动）：
             *     2.55s 发起第一次 mount → 5.61s 报 ESP_ERR_TIMEOUT（3.06s 后放弃）
             *     7.17s 第三次才成功（只用 6ms）⇒ **卡从上电到就绪 ≈7 秒**。
             *   而那个 3.06 秒是 ACMD41 轮询循环的内部上限（见 sdmmc_init.c），
             *   改 host.command_timeout_ms 管不到它（那个只作用于单条命令）。
             *   ⇒ 唯一有效的做法：冷启动时**先等 6 秒**，等卡自己醒过来再挂，一次成功。
             *   （热启动/插拔不走这条等待，不会变慢。） */
            esp_err_t e = (noc_tries++ == 0) ? board_sd_mount() : board_sd_mount_quick();
            if (e == ESP_OK) {
                noc_tries = 0;
                ESP_LOGI(TAG, "card inserted -> mounted");
                last = true;
            } else {
                retry_wait = 1;
            }
        }

        if (retry_wait > 0) {
            retry_wait--;
        }
        if (++ticks % 20 == 0) {          /* 约 30 秒一条心跳，确认任务还没死 */
            ESP_LOGI(TAG, "hotplug alive: card=%s lost=%d",
                     s_card ? "yes" : "no", (int)s_lost);
        }
        vTaskDelay(pdMS_TO_TICKS(1500));
    }
}

/* ---------------- 一次性自检（2026-12-10 00:0x 加） ----------------
 * 为什么要它：真拔卡要用户配合，而我这边读日志很容易错过窗口。
 * 卡座 VDD 是 GPIO45 控制的 P-MOS ⇒ **直接断电在电气上等价于把卡拔了**，
 * 于是两条路径都能自动验证：
 *   ① 断电 4 秒 → hotplug 应该检测到并标记 lost（图标变灰）
 *   ② 上电 → hotplug 探测到卡回来 → 走 sdmmc_card_init 重握手（图标变绿）
 * 只在"没在播放"时跑，避免打断音乐。
 */
#ifndef BOARD_SD_SELFTEST
#define BOARD_SD_SELFTEST 0   /* 1 = 开机 25 秒后自动断电模拟拔插（自检用）；量产必须 0 */
#endif

#if BOARD_SD_SELFTEST
static void sd_selftest_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(25000));
    if (board_diag_player_is_playing()) {
        ESP_LOGW(TAG, "SELFTEST: skipped (audio playing)");
        vTaskDelete(NULL);
        return;
    }
    if (s_card == NULL) {
        ESP_LOGW(TAG, "SELFTEST: skipped (card not mounted)");
        vTaskDelete(NULL);
        return;
    }
    ESP_LOGW(TAG, "SELFTEST 1/3: cut card power (simulate removal)");
    gpio_set_level((gpio_num_t)BOARD_SD_POWER_GPIO, 1);
    vTaskDelay(pdMS_TO_TICKS(4000));          /* 让 1.5s 周期的探活有机会发现 */
    ESP_LOGW(TAG, "SELFTEST 2/3: restore power (simulate insert)");
    gpio_set_level((gpio_num_t)BOARD_SD_POWER_GPIO, 0);
    vTaskDelay(pdMS_TO_TICKS(4000));          /* 等 hotplug 探到并重握手 */
    ESP_LOGW(TAG, "SELFTEST 3/3: done  mounted=%d lost=%d",
             board_sd_mounted() ? 1 : 0, (int)s_lost);
    vTaskDelete(NULL);
}
#endif  /* BOARD_SD_SELFTEST */

esp_err_t board_sd_hotplug_start(void)
{
    sd_lock_init_once();               /* ★ 兜底：若 mount_async 没被调过也不至于没锁 */
    s_hotplug_on = true;               /* 重试由本任务统一负责 */
    if (xTaskCreate(sd_hotplug_task, "sd_hot", 4096, NULL, 2, NULL) != pdPASS) {
        s_hotplug_on = false;
        ESP_LOGE(TAG, "hotplug task create FAILED");
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "hotplug task started (poll 1.5s, card=%s)",
             board_sd_mounted() ? "mounted" : "none");
#if BOARD_SD_SELFTEST
    xTaskCreate(sd_selftest_task, "sd_test", 3072, NULL, 2, NULL);   /* 一次性自检 */
#endif
    return ESP_OK;
}
