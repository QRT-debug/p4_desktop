#pragma once
#include "sim_board_stub.h"
#define NVS_READONLY  0
#define NVS_READWRITE 1
#define nvs_handle_t  int
#define nvs_open(ns,mode,out) sim_nvs_open((ns),(mode),(out))
#define nvs_set_u8(h,k,v)     sim_nvs_set_u8((h),(k),(v))
#define nvs_get_u8(h,k,v)     sim_nvs_get_u8((h),(k),(v))
#define nvs_commit(h)         sim_nvs_commit((h))
#define nvs_close(h)          sim_nvs_close((h))
