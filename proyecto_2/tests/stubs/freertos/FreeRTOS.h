#ifndef TEST_STUB_FREERTOS_H
#define TEST_STUB_FREERTOS_H
#include <stdint.h>
typedef uint32_t TickType_t;
#define pdMS_TO_TICKS(ms) ((ms) / 10u)
#define pdTICKS_TO_MS(ticks) ((ticks) * 10u)
#endif
