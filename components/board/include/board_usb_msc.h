/*
 * board_usb_msc.h — USB Mass Storage：J1(USB-A, HS OTG) 当 U 盘，让电脑读写板子 SD 卡
 *
 * 架构（2026-12-13 定案）：
 *   - SD 卡的底层初始化（host/slot/card init、冷启动等待、power cycle、热插拔重握手）
 *     仍由 board_sd.c 负责；它拿到 s_card 后调 board_usb_msc_on_card_ready()。
 *   - FATFS 挂载交给 tinyusb_msc 统一管理（base_path = "/sdcard"，和播放器一致）：
 *       MOUNT_APP -> 播放器/本地可读 /sdcard/music
 *       MOUNT_USB -> 卡交给电脑，本地不可访问
 *   - 插拔检测用 TinyUSB 设备事件 TINYUSB_EVENT_ATTACHED/DETACHED（不依赖 VBUS，
 *     因为 DIO7003 的 VBUS_OUT 常驻 5V，测不出插拔）。
 *   - USB  PHY：P4 上 esp_tinyusb 默认走 HIGH_SPEED 端口 = J1(pin49/50)，480Mbps。
 */
#pragma once

#include <stdbool.h>
#include "esp_err.h"
#include "sdmmc_cmd.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 启动 USB MSC（安装 TinyUSB 驱动 + 描述符 + 事件回调）。
 *        在 NVS 之后、SD 卡挂载之前调用；本身不阻塞。
 */
esp_err_t board_usb_msc_init(void);

/**
 * @brief board_sd.c 在成功拿到 sdmmc_card_t 后调用：把卡交给 MSC 建 storage，
 *        并以 MOUNT_APP 挂到 /sdcard（播放器立即可用）。
 * @param card  board_sd.c 已初始化好的 card 句柄（借用，不接管释放）
 */
esp_err_t board_usb_msc_on_card_ready(sdmmc_card_t *card);

/** @brief 当前 SD 卡是否正暴露给电脑（MOUNT_USB） */
bool board_usb_msc_is_exposed_to_usb(void);

#ifdef __cplusplus
}
#endif
