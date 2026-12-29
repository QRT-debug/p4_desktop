#include "pcmon_sprites.h"
#include "esp_log.h"
#include <string.h>

#ifdef P4_SIM
/* 模拟器：由 pcmon_sprites_set_source() 喂内存数据 */
#else
#include "esp_partition.h"
static esp_partition_mmap_handle_t s_mmap;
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

bool pcmon_sprites_init(void)
{
    if (s_init) return true;
#ifndef P4_SIM
    if (s_base == NULL) {
        const esp_partition_t *pt = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x99, "assets");
        if (pt == NULL) { ESP_LOGE(TAG, "assets partition not found"); return false; }
        const void *map = NULL;
        /* 只映射前 2MB 就够（包 1.7MB）；整 8MB 一次映射在 P4 上会失败（MMU 窗口限制） */
        size_t maplen = (pt->size > (2u << 20)) ? (2u << 20) : pt->size;
        esp_err_t merr = esp_partition_mmap(pt, 0, maplen, ESP_PARTITION_MMAP_DATA, &map, &s_mmap);
        if (merr != ESP_OK || map == NULL) {
            ESP_LOGE(TAG, "mmap assets failed: %s (%d)", esp_err_to_name(merr), (int)merr); return false;
        }
        s_base = (const uint8_t *)map; s_len = maplen;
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
