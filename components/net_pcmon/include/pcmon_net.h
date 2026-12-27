#pragma once
/* net_pcmon — PC VITALS 遥测快照（PC 端 tools/pcmon/pc_monitor.py 的 /metrics JSON） */
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PCMON_MAX_DISKS 4
#define PCMON_POLL_MS_DEFAULT 1000
#define PCMON_OFFLINE_MS_DEFAULT 3000

typedef struct {
    int  pct;
    bool ok;
    float used_gb;
    float free_gb;
    float total_gb;
    char letter[4];
    char label[24];
    char fs[8];
} pcmon_disk_t;

typedef struct {
    uint32_t seq;          /* 每次成功拉取 +1 */
    uint32_t ts_host;      /* PC 端采样时间（unix 秒） */
    char     host[32];
    char     os[24];
    uint32_t uptime_s;

    int  cpu_pct;
    int  cpu_temp_c;       /* 无效时 ok=false */
    bool cpu_temp_ok;
    char cpu_name[24];
    int  threads, cores, p_cores, e_cores;

    int  gpu_pct;
    int  gpu_temp_c;
    bool gpu_temp_ok;
    char gpu_name[32];
    float vram_used_gb;
    float vram_total_gb;

    int  mem_pct;
    float mem_used_gb;
    float mem_free_gb;
    float mem_total_gb;
    char mem_type[8];      /* "DDR4" / "DDR5" ...（PC 侧 SMBIOSMemoryType；拿不到为空） */

    int          disk_count;
    pcmon_disk_t disks[PCMON_MAX_DISKS];
} pcmon_snapshot_t;

/* 启动后台任务（幂等；内部等 WiFi 连上才拉） */
void pcmon_net_start(void);

/* 页面可见时才轮询（ui_pc 进页置 true、退页置 false） */
void pcmon_net_set_active(bool active);

/* 取快照拷贝；*age_ms = 距上次成功拉取的毫秒数（无成功记录时 ≥ offline 阈值） */
bool pcmon_net_get(pcmon_snapshot_t *out, uint32_t *age_ms);

/* 给 UI 判离线用：age_ms > PCMON_OFFLINE_MS_DEFAULT 即离线 */
bool pcmon_net_online(uint32_t age_ms);

#ifdef __cplusplus
}
#endif
