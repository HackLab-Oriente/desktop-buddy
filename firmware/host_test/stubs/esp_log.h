#pragma once
#include <cstdio>
// Compiled so that the format is still checked, never printed.
#define BUDDY_NO_LOG(tag, ...) do { (void)(tag); if (false) printf(__VA_ARGS__); } while (0)
#define ESP_LOGI BUDDY_NO_LOG
#define ESP_LOGW BUDDY_NO_LOG
#define ESP_LOGE BUDDY_NO_LOG
#define ESP_EARLY_LOGE BUDDY_NO_LOG
