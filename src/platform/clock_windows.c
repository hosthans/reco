#include "platform/clock.h"

#include <windows.h>

uint64_t clock_now_ms(void) {
    return GetTickCount64();
}

uint64_t clock_wall_ms(void) {
    FILETIME time;
    GetSystemTimeAsFileTime(&time);
    uint64_t ticks = (uint64_t)time.dwHighDateTime << 32 | time.dwLowDateTime;
    return ticks / 10000 - 11644473600000ULL;
}
