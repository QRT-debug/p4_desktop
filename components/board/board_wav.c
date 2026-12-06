/*
 * board_wav.c — 极简 WAV 头解析（PCM）
 *
 * 只做一件事：把 RIFF 里 fmt / data 两个 chunk 的偏移和参数读出来。
 * 不处理压缩 WAV（ADPCM 等），不支持 32bit float —— 本工程只放 PCM。
 *
 * 为什么单独成一个文件：试播（board_diag.c）和临时播放器（board_diag_player.c）
 * 都要解析同一个头，复制一份迟早两边不一致。
 */
#include "board.h"

#include <stdio.h>
#include <string.h>

bool board_wav_read_info(FILE *f, board_wav_info_t *w)
{
    if (f == NULL || w == NULL) {
        return false;
    }

    uint8_t hdr[12];
    if (fread(hdr, 1, sizeof(hdr), f) != sizeof(hdr) ||
        memcmp(hdr, "RIFF", 4) != 0 || memcmp(hdr + 8, "WAVE", 4) != 0) {
        return false;
    }

    bool have_fmt = false;
    for (;;) {
        uint8_t ck[8];
        if (fread(ck, 1, sizeof(ck), f) != sizeof(ck)) {
            return false;
        }
        const uint32_t sz = (uint32_t)ck[4] | ((uint32_t)ck[5] << 8) |
                            ((uint32_t)ck[6] << 16) | ((uint32_t)ck[7] << 24);

        if (memcmp(ck, "fmt ", 4) == 0) {
            uint8_t b[16];
            if (sz < 16 || fread(b, 1, sizeof(b), f) != sizeof(b)) {
                return false;
            }
            w->ch   = (uint16_t)(b[2] | (b[3] << 8));
            w->rate = (uint32_t)b[4] | ((uint32_t)b[5] << 8) |
                      ((uint32_t)b[6] << 16) | ((uint32_t)b[7] << 24);
            w->bits = (uint16_t)(b[14] | (b[15] << 8));
            if (sz > 16) {
                fseek(f, (long)(sz - 16), SEEK_CUR);
            }
            have_fmt = true;
        } else if (memcmp(ck, "data", 4) == 0) {
            w->data_off = ftell(f);
            w->data_len = sz;
            return have_fmt;
        } else {
            fseek(f, (long)(sz + (sz & 1)), SEEK_CUR);   /* chunk 2 字节对齐 */
        }
    }
}
