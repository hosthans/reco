#include "platform/signals.h"
#include "platform/windows/internal.h"

static HANDLE event;

static BOOL WINAPI on_console(DWORD type) {
    (void)type;
    SetEvent(event);
    return TRUE;
}

HANDLE signal_event(void) {
    return event;
}

int signal_open(void) {
    event = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (event == NULL) {
        return -1;
    }
    SetConsoleCtrlHandler(on_console, TRUE);
    return 0;
}

bool signal_read(int fd) {
    (void)fd;
    bool set = WaitForSingleObject(event, 0) == WAIT_OBJECT_0;
    ResetEvent(event);
    return set;
}

void signal_close(int fd) {
    (void)fd;
    SetConsoleCtrlHandler(on_console, FALSE);
    CloseHandle(event);
    event = NULL;
}
