#include "pcmon_sprites.h"
#include "esp_log.h"
#include <string.h>

#ifdef P4_SIM
/* 模拟器：由 pcmon_sprites_set_source() 喂内存数据 */
#else
#include "esp_partition.h"
#include "esp_heap_caps.h"
#endif

static const char *TAG = "pcmon_sprites";

static const uint8_t *s_base;
static size_t s_len;
static bool s_init;
static int s_ng, s_total;
static uint16_t s_g_ms[8], s_g_n[8], s_g_base[8];
static const uint8_t *s_fp[128];
static uint32_t s_fclen[128];

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }

void pcmon_sprites_set_source(const uint8_t *data, size_t len)
{
    s_base = data; s_len = len; s_init = false;
}

#ifndef P4_SIM
/* ★ 2026-12-30 修崩溃：原来 pcmon_sprites_init() 在 page_build（LVGL 任务、触摸事件回调）里
 *   直接 esp_partition_mmap()。mmap 内部要 spi_flash_disable_interrupts_caches_and_other_cpu()，
 *   在 LVGL 任务栈上触发 cache_utils.c:114 断言 → 一点开监控页就 panic 重启。
 *   改为启动时（app_main 主任务）一次性把资源包读进 PSRAM，之后页面只读内存。 */
bool pcmon_sprites_preload(void)
{
    if (s_base != NULL) return pcmon_sprites_init();
    const esp_partition_t *pt = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x99, "assets");
    if (pt == NULL) { ESP_LOGE(TAG, "assets partition not found"); return false; }
    /* 只读前 2MB（包 1.7MB）；整 8MB 没必要，PSRAM 也省 */
    size_t rdlen = (pt->size > (2u << 20)) ? (2u << 20) : pt->size;
    uint8_t *buf = (uint8_t *)heap_caps_malloc(rdlen, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (buf == NULL) { ESP_LOGE(TAG, "psram alloc %u failed", (unsigned)rdlen); return false; }
    esp_err_t rerr = esp_partition_read(pt, 0, buf, rdlen);
    if (rerr != ESP_OK) {
        ESP_LOGE(TAG, "assets read failed: %s (%d)", esp_err_to_name(rerr), (int)rerr);
        heap_caps_free(buf);
        return false;
    }
    s_base = buf; s_len = rdlen; s_init = false;
    return pcmon_sprites_init();
}
#endif

bool pcmon_sprites_init(void)
{
    if (s_init) return true;
#ifndef P4_SIM
    if (s_base == NULL) {
        /* 预加载没跑（或失败）：这里不能碰 flash（LVGL 任务里 mmap/读 flash 会崩溃），只报错 */
        ESP_LOGE(TAG, "sprites not preloaded (call pcmon_sprites_preload in app_main)");
        return false;
    }
#endif
    if (s_base == NULL || s_len < 8 || memcmp(s_base, "PCM2", 4) != 0) {
        ESP_LOGE(TAG, "bad assets header");
        return false;
    }
    const uint8_t *p = s_base + 4, *end = s_base + s_len;
    s_ng = rd16(p); s_total = rd16(p + 2); p += 4;
    if (s_ng <= 0 || s_ng > 8 || s_total <= 0 || s_total > 128 || (size_t)(end - p) < (size_t)s_ng * 4) {
        ESP_LOGE(TAG, "bad counts ng=%d total=%d", s_ng, s_total);
        return false;
    }
    int acc = 0;
    for (int g = 0; g < s_ng; g++) {
        s_g_ms[g] = rd16(p); s_g_n[g] = rd16(p + 2); p += 4;
        s_g_base[g] = (uint16_t)acc;
        acc += s_g_n[g];
    }
    if (acc != s_total) { ESP_LOGE(TAG, "group sum %d != total %d", acc, s_total); return false; }
    for (int i = 0; i < s_total; i++) {
        if ((size_t)(end - p) < 8) { ESP_LOGE(TAG, "truncated frame %d", i); return false; }
        const uint32_t clen = rd32(p), raw = rd32(p + 4); p += 8;
        if (raw != PCMON_SPRITE_W * PCMON_SPRITE_H * 2 || (size_t)(end - p) < clen) {
            ESP_LOGE(TAG, "bad frame %d clen=%u raw=%u", i, (unsigned)clen, (unsigned)raw);
            return false;
        }
        s_fp[i] = p; s_fclen[i] = clen; p += clen;
    }
    s_init = true;
    ESP_LOGI(TAG, "sprites ok: %d groups, %d frames", s_ng, s_total);
    return true;
}

bool pcmon_sprites_ready(void) { return s_init; }
int pcmon_sprites_group_count(void) { return s_init ? s_ng : 0; }
int pcmon_sprites_group_frames(int group)
{
    if (!s_init || group < 0 || group >= s_ng) return 0;
    return s_g_n[group];
}
int pcmon_sprites_group_ms(int group)
{
    if (!s_init || group < 0 || group >= s_ng) return PCMON_SPRITE_FRAME_MS;
    return s_g_ms[group];
}

static int lz4_block_dec(const uint8_t *src, int slen, uint8_t *dst, int dcap)
{
    int sp = 0, dp = 0;
    while (sp < slen) {
        const int token = src[sp++];
        int lit = token >> 4;
        if (lit == 15) { int b; do { b = src[sp++]; lit += b; } while (b == 255); }
        if (sp + lit > slen || dp + lit > dcap) return -1;
        memcpy(dst + dp, src + sp, lit); sp += lit; dp += lit;
        if (sp >= slen) break;
        if (sp + 2 > slen) return -1;
        const int off = src[sp] | (src[sp + 1] << 8); sp += 2;
        int ml = token & 15;
        if (ml == 15) { int b; do { b = src[sp++]; ml += b; } while (b == 255); }
        ml += 4;
        if (off == 0 || off > dp || dp + ml > dcap) return -1;
        for (int i = 0; i < ml; i++) { dst[dp] = dst[dp - off]; dp++; }
    }
    return dp;
}

int pcmon_sprites_decode(int group, int idx, uint8_t *dst, int dst_cap)
{
    if (!s_init && !pcmon_sprites_init()) return -1;
    if (group < 0 || group >= s_ng) return -1;
    if (idx < 0 || idx >= s_g_n[group]) return -1;
    const int fi = s_g_base[group] + idx;
    const int raw = PCMON_SPRITE_W * PCMON_SPRITE_H * 2;
    if (dst_cap < raw) return -1;
    const int n = lz4_block_dec(s_fp[fi], (int)s_fclen[fi], dst, dst_cap);
    return (n == raw) ? n : -1;
}
