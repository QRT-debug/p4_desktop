/**
 * @file    ai_rank.h
 * @brief   国内 AI 产品榜（AICPB）数据接口 —— 从 S31 移植（2026-12-21）
 *
 * 数据源：https://www.aicpb.com/ai-rankings/products/china-ai-rankings
 *   - 可直连（2026-12-21 实测 200 / gzip 27,308 B → 解压 121,722 B / 1.37 s）
 *   - 完整榜只在 SSR HTML 的 JSON-LD 里：两份 ItemList（by Website Visits / by App）
 *   - 每条只有「排位 + 中文产品名」，**没有访问量数值**
 *   - 当前版本 Jun 2026 Edition，站点正文写 updated monthly（S31 当时记的是季度）
 *   - 产品名：cn = 中文原名（P4 有 cn18 全量中文字库 ⇒ 主行直接显示）；
 *            name = 英文映射名（副行；未命中映射表 = "AI PRODUCT #N"）
 * 刷新：WiFi 就绪后等 15s 首拉（排 bili 5s / hf 10s 之后）；成功 24h / 失败 30min
 * 缓存：NVS blob（namespace "ai"，~2.7KB，成功时写；开机先读，断网也能立刻出旧榜）
 */
#pragma once

#include <stdbool.h>

#define AI_RANK_N 10

typedef enum
{
    AI_RANK_INIT = 0,
    AI_RANK_LOADING,
    AI_RANK_OK,
    AI_RANK_FAIL,
} ai_rank_state_t;

typedef struct
{
    int  rank;
    char name[32];     /* 英文展示名（映射表产出；未映射 = "AI PRODUCT #N"） */
    char cn[96];       /* 中文原名（UTF-8，主行显示；可能含 ASCII 混排） */
} ai_rank_item_t;

typedef struct
{
    ai_rank_state_t state;
    char            month[16];     /* 榜单数据版本，如 "Jun 2026" */
    char            updated[16];   /* 本机拉取时刻 "MM-DD HH:MM" */
    int             web_count;
    int             app_count;
    unsigned        gen;           /* 数据代号：每次成功刷新 +1（排名互换时触发重绘） */
    int             http_code;
    ai_rank_item_t  web[AI_RANK_N];
    ai_rank_item_t  app[AI_RANK_N];
} ai_rank_data_t;

void ai_rank_start(void);          /* 启动任务（幂等）：先读缓存，WiFi 就绪后首拉 */
void ai_rank_refresh_now(void);    /* 手动刷新 */
void ai_rank_get(ai_rank_data_t *out);  /* 拷贝快照（加锁） */
/* 轻量元数据（给 UI 500ms 轮询用：不拷 2.7KB 整表，避免浪费栈/时间） */
void ai_rank_poll_meta(int *web_count, int *app_count, int *state, unsigned *gen);
