#pragma once
/* pcmon_sprites — 爱弥斯像素小人动图帧（200x200 RGB565，LZ4 block 压缩，内嵌 sprites.bin）
 * 帧序：idle[0..idle_n-1] + busy[0..busy_n-1]；每帧 110ms
 */
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PCMON_SPRITE_W 200
#define PCMON_SPRITE_H 200
#define PCMON_SPRITE_FRAME_MS 110

/* 解析 sprites.bin 头并建帧索引（幂等） */
bool pcmon_sprites_init(void);
int  pcmon_sprites_idle_count(void);
int  pcmon_sprites_busy_count(void);
/* 解压第 idx 帧（0..total-1）到 dst（容量 >= 200*200*2），返回字节数，失败 -1 */
int  pcmon_sprites_decode(int idx, uint8_t *dst, int dst_cap);

#ifdef __cplusplus
}
#endif
