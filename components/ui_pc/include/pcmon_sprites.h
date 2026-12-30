#pragma once
/* pcmon_sprites — Q 版爱弥斯 6 套精灵动画（200x200 RGB565，LZ4 block，PCM2 包）
 * 数据来源：assets 分区（label "assets"，@0xC20000，8MB）用 esp_partition_mmap 零拷贝读取；
 * 包由 tools/build_sprites.py 从 assets/aemeath 下的 gif 生成。
 * 组序（与 ui_pc_page.c 状态机一致）：
 *   0 DEFAULT 睁眼静看(16f) / 1 HAPPY 举手开心-告警(8f) / 2 EXCITED 兴奋举臂-满载(8f)
 *   3 BUSY 活力-高载(8f) / 4 RELAX 眯眼开心-轻松(7f) / 5 SLEEPY 张望打盹-离线(25f)
 */
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PCMON_SPRITE_W 200
#define PCMON_SPRITE_H 200
#define PCMON_SPRITE_FRAME_MS 110
/* 一帧解码后的字节数：RGB565(W*H*2) + A8 透明遮罩(W*H)，对应 LVGL RGB565A8 */
#define PCMON_SPRITE_FRAME_BYTES (PCMON_SPRITE_W * PCMON_SPRITE_H * 3)

enum {
    PCMON_SPR_DEFAULT = 0,
    PCMON_SPR_HAPPY   = 1,
    PCMON_SPR_EXCITED = 2,
    PCMON_SPR_BUSY    = 3,
    PCMON_SPR_RELAX   = 4,
    PCMON_SPR_SLEEPY  = 5,
    PCMON_SPR_GROUP_N = 6
};

/* 模拟器/外部缓冲：直接喂整包字节（板端不用，走 assets 分区 mmap） */
void pcmon_sprites_set_source(const uint8_t *data, size_t len);
/* 解析包（板端：数据须先由 pcmon_sprites_preload() 读入内存）。幂等。 */
bool pcmon_sprites_init(void);
/* 板端：启动时在 app_main 调用，把 assets 分区前 2MB 读进 PSRAM 并解析。
 * 禁止在 LVGL 任务/页面回调里做（会触发 cache_utils.c:114 断言崩溃）。模拟器不需要。 */
bool pcmon_sprites_preload(void);
bool pcmon_sprites_ready(void);
int  pcmon_sprites_group_count(void);
int  pcmon_sprites_group_frames(int group);
int  pcmon_sprites_group_ms(int group);
/* 解压某组第 idx 帧到 dst（容量 >= PCMON_SPRITE_FRAME_BYTES），返回字节数，失败 -1 */
int  pcmon_sprites_decode(int group, int idx, uint8_t *dst, int dst_cap);

#ifdef __cplusplus
}
#endif
