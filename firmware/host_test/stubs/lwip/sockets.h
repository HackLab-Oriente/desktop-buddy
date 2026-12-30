#pragma once
#include "esp_http_client.h"
#define SHUT_RDWR 2
inline int shutdown(int, int) { g_server.shut = true; return 0; }
