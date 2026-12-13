/*
 * board_usb_msc.c — USB Mass Storage Device（J1 USB-A / HS OTG → 电脑读写 SD 卡）
 *
 * 详见 board_usb_msc.h 顶部架构说明。基于 ESP-IDF 官方 examples/peripherals/usb/device/tusb_msc。
 */
#include "board_usb_msc.h"

#include <string.h>
#include "esp_log.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "tinyusb.h"
#include "tinyusb_default_config.h"
#include "tinyusb_msc.h"

static const char *TAG = "board.usb_msc";

/* ---------------- USB MSC 描述符（照官方 tusb_msc 例程，纯 MSC） ---------------- */
enum {
    ITF_NUM_MSC = 0,
    ITF_NUM_TOTAL
};
enum {
    EDPT_CTRL_OUT = 0x00,
    EDPT_CTRL_IN  = 0x80,
    EDPT_MSC_OUT  = 0x01,
    EDPT_MSC_IN   = 0x81,
};

#define TUSB_DESC_TOTAL_LEN (TUD_CONFIG_DESC_LEN + TUD_MSC_DESC_LEN)

static tusb_desc_device_t s_dev_desc = {
    .bLength            = sizeof(tusb_desc_device_t),
    .bDescriptorType    = TUSB_DESC_DEVICE,
    .bcdUSB             = 0x0200,
    .bDeviceClass       = TUSB_CLASS_MISC,
    .bDeviceSubClass    = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol    = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0    = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor           = 0x303A,   // Espressif VID
    .idProduct          = 0x4002,
    .bcdDevice          = 0x0100,
    .iManufacturer      = 0x01,
    .iProduct           = 0x02,
    .iSerialNumber      = 0x03,
    .bNumConfigurations = 0x01,
};

static const char *s_string_desc[] = {
    (const char[]){ 0x09, 0x04 },   // 0: language (0x0409)
    "P4-Desktop",                   // 1: manufacturer
    "SD Card U-Disk",               // 2: product
    "P4SD001",                      // 3: serial
    "USB MSC",                      // 4: interface
};

static uint8_t s_fs_cfg_desc[] = {
    TUD_CONFIG_DESCRIPTOR(1, ITF_NUM_TOTAL, 0, TUSB_DESC_TOTAL_LEN,
                          TUSB_DESC_CONFIG_ATT_REMOTE_WAKEUP, 100),
    TUD_MSC_DESCRIPTOR(ITF_NUM_MSC, 4, EDPT_MSC_OUT, EDPT_MSC_IN, 64),
};

#if (TUD_OPT_HIGH_SPEED)
static const tusb_desc_device_qualifier_t s_qualifier = {
    .bLength             = sizeof(tusb_desc_device_qualifier_t),
    .bDescriptorType     = TUSB_DESC_DEVICE_QUALIFIER,
    .bcdUSB              = 0x0200,
    .bDeviceClass        = TUSB_CLASS_MISC,
    .bDeviceSubClass     = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol     = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0     = CFG_TUD_ENDPOINT0_SIZE,
    .bNumConfigurations  = 0x01,
    .bReserved           = 0,
};
static uint8_t s_hs_cfg_desc[] = {
    TUD_CONFIG_DESCRIPTOR(1, ITF_NUM_TOTAL, 0, TUSB_DESC_TOTAL_LEN,
                          TUSB_DESC_CONFIG_ATT_REMOTE_WAKEUP, 100),
    TUD_MSC_DESCRIPTOR(ITF_NUM_MSC, 4, EDPT_MSC_OUT, EDPT_MSC_IN, 512),
};
#endif

/* ---------------- 状态 ---------------- */
static tinyusb_msc_storage_handle_t s_storage = NULL;
static sdmmc_card_t *s_card = NULL;
static volatile bool s_exposed = false;
static SemaphoreHandle_t s_mux = NULL;
static volatile bool s_driver_installed = false;

/* ★ 2026-12-13 教训：插 U 盘时不能 esp_hosted_deinit() 停 C6。
 *   它 teardown 时复用 SDMMC 控制器，把 TF 卡的 s_card->csd.sector_size 清成 0，
 *   Windows 读 LBA0 时 assert 崩溃（storage_sdmmc.c:55）。已撤销该方案。 */

static void switch_mount(bool to_usb)
{
    if (s_storage == NULL) {
        return;
    }
    tinyusb_msc_mount_point_t mp = to_usb ? TINYUSB_MSC_STORAGE_MOUNT_USB
                                          : TINYUSB_MSC_STORAGE_MOUNT_APP;
    esp_err_t e = tinyusb_msc_set_storage_mount_point(s_storage, mp);
    if (e == ESP_OK) {
        s_exposed = to_usb;
        ESP_LOGI(TAG, "SD card -> %s", to_usb ? "USB (PC)" : "APP (/sdcard)");
    } else {
        ESP_LOGE(TAG, "switch mount to %s failed: %s",
                 to_usb ? "USB" : "APP", esp_err_to_name(e));
    }
}

/* ---------------- TinyUSB 设备事件：插线/拔线 ---------------- */
static void usb_event_cb(tinyusb_event_t *event, void *arg)
{
    (void)arg;
    if (event == NULL) {
        return;
    }
    switch (event->id) {
    case TINYUSB_EVENT_ATTACHED:
        ESP_LOGI(TAG, "USB attached -> expose SD to PC");
        switch_mount(true);
        break;
    case TINYUSB_EVENT_DETACHED:
        ESP_LOGI(TAG, "USB detached -> give SD back to APP");
        switch_mount(false);
        break;
    default:
        break;
    }
}

/* ---------------- MSC storage 事件 ---------------- */
static void msc_storage_cb(tinyusb_msc_storage_handle_t handle, tinyusb_msc_event_t *event, void *arg)
{
    (void)handle; (void)arg;
    if (event == NULL) {
        return;
    }
    switch (event->id) {
    case TINYUSB_MSC_EVENT_MOUNT_COMPLETE:
        ESP_LOGI(TAG, "MSC mount %s complete",
                 event->mount_point == TINYUSB_MSC_STORAGE_MOUNT_APP ? "APP" : "USB");
        break;
    case TINYUSB_MSC_EVENT_FORMAT_REQUIRED:
        ESP_LOGW(TAG, "MSC: format required (card has no FAT filesystem)");
        break;
    case TINYUSB_MSC_EVENT_MOUNT_FAILED:
    case TINYUSB_MSC_EVENT_FORMAT_FAILED:
        ESP_LOGE(TAG, "MSC mount/format failed");
        break;
    default:
        break;
    }
}

/* ★ 关键：USB device driver 必须在 storage 注册之后才安装。
 *   否则电脑一插入就发 SCSI READ_CAPACITY，此时 LUN 表为空 ⇒ Load access fault 崩溃。
 *   （实测 2026-12-13：USB 1.6s 就绪、SD 卡 8.7s 才挂好，时序错位会崩。） */
static esp_err_t install_driver_once(void)
{
    if (s_driver_installed) {
        return ESP_OK;
    }
    tinyusb_config_t tusb_cfg = TINYUSB_DEFAULT_CONFIG(usb_event_cb, NULL);
    tusb_cfg.descriptor.device = &s_dev_desc;
    tusb_cfg.descriptor.full_speed_config = s_fs_cfg_desc;
    tusb_cfg.descriptor.string = s_string_desc;
    tusb_cfg.descriptor.string_count = sizeof(s_string_desc) / sizeof(s_string_desc[0]);
#if (TUD_OPT_HIGH_SPEED)
    tusb_cfg.descriptor.high_speed_config = s_hs_cfg_desc;
    tusb_cfg.descriptor.qualifier = &s_qualifier;
#endif

    esp_err_t e = tinyusb_driver_install(&tusb_cfg);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "tinyusb_driver_install failed: %s", esp_err_to_name(e));
        return e;
    }
    s_driver_installed = true;
    ESP_LOGI(TAG, "TinyUSB MSC driver installed (HS OTG / J1 USB-A)");
    return ESP_OK;
}

esp_err_t board_usb_msc_init(void)
{
    if (s_mux == NULL) {
        s_mux = xSemaphoreCreateMutex();
    }
    /* 只建锁；driver 延迟到 on_card_ready() 里、storage 就绪后再装 */
    ESP_LOGI(TAG, "USB MSC init (driver deferred until SD card ready)");
    return ESP_OK;
}

esp_err_t board_usb_msc_on_card_ready(sdmmc_card_t *card)
{
    if (card == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (xSemaphoreTake(s_mux, pdMS_TO_TICKS(5000)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    if (s_storage != NULL && s_card == card) {
        xSemaphoreGive(s_mux);
        return ESP_OK;   /* 同一张卡，已建过 storage */
    }

    tinyusb_msc_storage_config_t cfg = {
        .medium.card = card,
        .fat_fs = {
            .base_path = "/sdcard",
            .do_not_format = true,          /* 绝不自动格式化用户的卡 */
        },
        .mount_point = TINYUSB_MSC_STORAGE_MOUNT_APP,   /* 默认给板子本地 */
    };
    esp_err_t e = tinyusb_msc_new_storage_sdmmc(&cfg, &s_storage);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "new_storage_sdmmc failed: %s", esp_err_to_name(e));
        s_storage = NULL;
        xSemaphoreGive(s_mux);
        return e;
    }
    tinyusb_msc_set_storage_callback(msc_storage_cb, NULL);
    s_card = card;
    s_exposed = false;
    ESP_LOGI(TAG, "SD storage registered to MSC, mounted at /sdcard (APP)");

    /* ★ storage 已就绪，现在才安装 USB device driver（避免电脑插入时 LUN 空崩溃） */
    e = install_driver_once();
    if (e != ESP_OK) {
        xSemaphoreGive(s_mux);
        return e;
    }

    xSemaphoreGive(s_mux);
    return ESP_OK;
}

bool board_usb_msc_is_exposed_to_usb(void)
{
    return s_exposed;
}
