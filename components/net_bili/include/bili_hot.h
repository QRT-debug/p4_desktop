/**
 * @file    bili_hot.h
 * @brief   B 站热搜榜（api.bilibili.com，免 key）—— 从 S31 移植（2026-12-15）
 *
 * 数据源：https://api.bilibili.com/x/web-interface/search/square?limit=10
 *   返回 data.trending.list[]：keyword（热搜词，UTF-8 中文）/ heat_score（热度值）
 * 兜底：若 Kconfig APP_BILI_RELAY 配了 "host:port"，直连失败时改拉 PC 中转的
 *   http://<relay>/api/bili.txt（纯文本 `词|热度`，每行一条）。
 * 刷新：成功 10 分钟一次，失败 90 秒后重试；界面显示拉取时刻。
 */
#pragma once

#include <stdbool.h>

#define BILI_N 10

typedef enum
{
    BILI_INIT = 0,
    BILI_LOADING,
    BILI_OK,
    BILI_FAIL,
} bili_state_t;

typedef struct
{
    int  rank;
    char word[96];       /* 热搜词（UTF-8，可能较长） */
    long heat;           /* 热度值（失败/缺失为 0） */
} bili_item_t;

typedef struct
{
    bili_state_t state;
    int          count;
    bili_item_t  item[BILI_N];
    char         updated[20];   /* 拉取时刻 "MM-DD HH:MM" */
    unsigned     gen;           /* 数据代号：每次成功 +1 */
    int          http_code;
} bili_data_t;

void bili_start(void);
void bili_refresh_now(void);
void bili_get(bili_data_t *out);
