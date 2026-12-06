/*
 * board_sd.c — TF 卡（SD1 卡座，4-bit SDMMC）
 *
 * 引脚来自原理图核对（2026-12-07）：
 *   CLK=43 / CMD=44 / D0=39 / D1=40 / D2=41 / D3=42
 * ★ 与 ESP32-C6 的 SDIO（CLK18 / CMD19 / D0-D3 14-17 / CHIP_PU54）**完全不共用**，
 *   所以存储与网络互不耦合，初始化顺序无约束。
 *
 * 卡座第 9 脚是插卡检测（CD），原理图里 GPIO 号未确认 ⇒ 不做热插拔检测，
 * 只在启动时挂载一次。要热插拔再补那个脚。
 */
#include "board.h"
#include "esp_log.h"
#include "esp_check.h"

#include <stdio.h>
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"
#include "driver/sdmmc_host.h"

static const char *TAG = "board.sd";

static sdmmc_card_t *s_card = NULL;

esp_err_t board_sd_mount(void)
{
    if (s_card != NULL) {
        return ESP_OK;                      /* 幂等 */
    }

    esp_vfs_fat_sdmmc_mount_config_t mcfg = {
        .format_if_mount_failed = false,    /* ★ 绝不自动格式化用户的卡 */
        .max_files              = 8,
        .allocation_unit_size   = 16 * 1024,
    };

    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.max_freq_khz = SDMMC_FREQ_HIGHSPEED;   /* 40 MHz；不达标驱动会自动降频 */
    /* ★★ 必须显式指定 slot 0（2026-12-07 踩过）：
     *   `SDMMC_HOST_DEFAULT()` 里写死 `.slot = SDMMC_HOST_SLOT_1`，
     *   而 **esp_hosted 用 SDIO 接 C6 时占的正是 slot 1**（H_SDMMC_HOST_SLOT）。
     *   不指定就会看到：
     *     SDMMC host controller already created, returning existing handle
     *     sd_host_sdmmc_controller_add_slot(): slot is not available
     *     vfs_fat_sdmmc: slot init failed (0x103)
     *   ⇒ 引脚虽独立，但**主控实例的 slot 会撞**。TF 卡走 slot 0。 */
    host.slot = SDMMC_HOST_SLOT_0;

    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 4;
    slot.clk   = (gpio_num_t)BOARD_SD_CLK_GPIO;
    slot.cmd   = (gpio_num_t)BOARD_SD_CMD_GPIO;
    slot.d0    = (gpio_num_t)BOARD_SD_D0_GPIO;
    slot.d1    = (gpio_num_t)BOARD_SD_D1_GPIO;
    slot.d2    = (gpio_num_t)BOARD_SD_D2_GPIO;
    slot.d3    = (gpio_num_t)BOARD_SD_D3_GPIO;
    slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;

    esp_err_t ret = esp_vfs_fat_sdmmc_mount(BOARD_SD_MOUNT_POINT, &host, &slot, &mcfg, &s_card);
    if (ret != ESP_OK) {
        s_card = NULL;
        ESP_LOGE(TAG, "挂载失败 (%s) —— 检查是否插卡 / 卡是否为 FAT32", esp_err_to_name(ret));
        return ret;
    }

    sdmmc_card_print_info(stdout, s_card);
    ESP_LOGI(TAG, "mounted at %s", BOARD_SD_MOUNT_POINT);
    return ESP_OK;
}

bool board_sd_mounted(void)
{
    return s_card != NULL;
}
