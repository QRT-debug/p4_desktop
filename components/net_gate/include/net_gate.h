/**
 * @file    net_gate.h
 * @brief   全局 HTTPS 串行闸门（一次只允许一个 TLS 连接建立）
 *
 * ★ 照 S31 netapp/net_gate.c（2026-11-21 实测）：设备上若有多个网络任务各自独立起 HTTPS，
 *   TLS 握手每次要 30KB+ 临时内存，两个叠加就 -0x3000 (ALLOC_FAILED)。
 *   P4 这边 bili 直连时 internalDMA 就已经降到 min 1KB ⇒ bili / hf 两个任务必须共用这把闸。
 *   所有 fetch 前 net_gate_take()、结束后 net_gate_give()。
 */
#pragma once

#include <stdbool.h>

void net_gate_init(void);
bool net_gate_take(int timeout_ms);
void net_gate_give(void);
