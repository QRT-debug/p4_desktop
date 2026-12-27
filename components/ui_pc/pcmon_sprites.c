#include "pcmon_sprites.h"
#include "esp_log.h"
#include <string.h>

static const char *TAG = "pcmon_sprites";

extern const uint8_t sprites_bin_start[] asm("_binary_sprites_bin_start");
extern const uint8_t sprites_bin_end[]   asm("_binary_sprites_bin_end");

static bool s_init;
static int s_idle_n, s_busy_n, s_total;
static const uint8_t *s_frame_ptr[32];
static uint32_t s_frame_clen[32];
static uint32_t s_frame_raw[32];

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }

bool pcmon_sprites_init(void)
{
    if (s_init) return true;
    const uint8_t *p = sprites_bin_start;
    const uint8_t *end = sprites_bin_end;
    if (end - p < 12 || memcmp(p, "PCM1", 4) != 0) {
        ESP_LOGE(TAG, "bad sprites.bin (size %d)", (int)(end - p));
        return false;
    }
    s_idle_n = rd16(p + 4);
    s_busy_n = rd16(p + 6);
    s_total = s_idle_n + s_busy_n;
    if (s_total <= 0 || s_total > 32) {
        ESP_LOGE(TAG, "bad frame count %d", s_total);
        return false;
    }
    p += 12;
    for (int i = 0; i < s_total; i++) {
        if (end - p < 8) { ESP_LOGE(TAG, "truncated header @%d", i); return false; }
        const uint32_t clen = rd32(p);
        const uint32_t raw = rd32(p + 4);
        p += 8;
        if (raw != PCMON_SPRITE_W * PCMON_SPRITE_H * 2 || (uint32_t)(end - p) < clen) {
            ESP_LOGE(TAG, "bad frame %d (clen %u raw %u)", i, (unsigned)clen, (unsigned)raw);
            return false;
        }
        s_frame_ptr[i] = p;
        s_frame_clen[i] = clen;
        s_frame_raw[i] = raw;
        p += clen;
    }
    s_init = true;
    ESP_LOGI(TAG, "sprites ok: idle %d + busy %d, %d bytes", s_idle_n, s_busy_n, (int)(end - sprites_bin_start));
    return true;
}

int pcmon_sprites_idle_count(void) { return s_idle_n; }
int pcmon_sprites_busy_count(void) { return s_busy_n; }

static int lz4_block_dec(const uint8_t *src, int slen, uint8_t *dst, int dcap)
{
    int sp = 0, dp = 0;
    while (sp < slen) {
        const uint8_t token = src[sp++];
        int lit = token >> 4;
        if (lit == 15) {
            uint8_t b;
            do {
                if (sp >= slen) return -1;
                b = src[sp++];
                lit += b;
            } while (b == 255);
        }
        if (sp + lit > slen || dp + lit > dcap) return -1;
        memcpy(dst + dp, src + sp, (size_t)lit);
        sp += lit;
        dp += lit;
        if (sp >= slen) break;
        if (sp + 2 > slen) return -1;
        const int off = src[sp] | (src[sp + 1] << 8);
        sp += 2;
        if (off <= 0 || off > dp) return -1;
        int ml = token & 15;
        if (ml == 15) {
            uint8_t b;
            do {
                if (sp >= slen) return -1;
                b = src[sp++];
                ml += b;
            } while (b == 255);
        }
        ml += 4;
        if (dp + ml > dcap) return -1;
        for (int i = 0; i < ml; i++) {
            dst[dp] = dst[dp - off];
            dp++;
        }
    }
    return dp;
}

int pcmon_sprites_decode(int idx, uint8_t *dst, int dst_cap)
{
    if (!s_init && !pcmon_sprites_init()) return -1;
    if (idx < 0 || idx >= s_total || dst == NULL) return -1;
    if (dst_cap < (int)s_frame_raw[idx]) return -1;
    return lz4_block_dec(s_frame_ptr[idx], (int)s_frame_clen[idx], dst, dst_cap);
}
