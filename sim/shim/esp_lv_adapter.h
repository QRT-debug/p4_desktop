#pragma once
#include "sim_board_stub.h"
#define esp_lv_adapter_lock(ms)   sim_lv_lock(ms)
#define esp_lv_adapter_unlock()   sim_lv_unlock()
#define ESP_OK 0
