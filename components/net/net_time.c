/*
 * net_time.c — SNTP 校时实现
 *
 * 时区用 POSIX TZ 字符串 "CST-8"（UTC+8）：
 *   POSIX 语义与直觉相反 —— "CST-8" 表示"本地时间 = UTC + 8"。
 *   写 "CST+8" 会变成 UTC-8（美洲），是常见错误。
 */

#include "net_time.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

#include "esp_log.h"
#include "esp_sntp.h"

static const char *TAG = "net.time";

static volatile bool s_synced = false;

static void on_time_sync(struct timeval *tv)
{
    s_synced = true;

    time_t sec = tv->tv_sec;
    struct tm t;
    localtime_r(&sec, &t);
    ESP_LOGI(TAG, "SNTP synced: %04d-%02d-%02d %02d:%02d:%02d",
             t.tm_year + 1900, t.tm_mon + 1, t.tm_mday,
             t.tm_hour, t.tm_min, t.tm_sec);
}

esp_err_t net_time_start(void)
{
    setenv("TZ", "CST-8", 1);
    tzset();

    esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, "ntp.aliyun.com");
    esp_sntp_setservername(1, "cn.pool.ntp.org");
    esp_sntp_set_time_sync_notification_cb(on_time_sync);
    esp_sntp_init();

    ESP_LOGI(TAG, "SNTP started (ntp.aliyun.com / cn.pool.ntp.org)");
    return ESP_OK;
}

bool net_time_is_synced(void)
{
    return s_synced;
}

/* 未同步时系统时间还在 1970 年 —— 用年份判断比 s_synced 更可靠（s_synced 只在回调里置位） */
static bool get_local_tm(struct tm *out)
{
    time_t now = time(NULL);
    localtime_r(&now, out);
    return (out->tm_year + 1900) >= 2024;
}

bool net_time_get_hhmm(char *buf, size_t len)
{
    if (buf == NULL || len == 0) return false;

    struct tm t;
    if (!get_local_tm(&t)) {
        buf[0] = '\0';
        return false;
    }
    snprintf(buf, len, "%02d:%02d", t.tm_hour, t.tm_min);
    return true;
}

bool net_time_get_full(char *buf, size_t len)
{
    if (buf == NULL || len == 0) return false;

    struct tm t;
    if (!get_local_tm(&t)) {
        buf[0] = '\0';
        return false;
    }
    snprintf(buf, len, "%04d-%02d-%02d %02d:%02d:%02d",
             t.tm_year + 1900, t.tm_mon + 1, t.tm_mday,
             t.tm_hour, t.tm_min, t.tm_sec);
    return true;
}
