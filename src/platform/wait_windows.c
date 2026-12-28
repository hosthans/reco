#include "platform/wait.h"
#include "platform/windows/internal.h"

#include <errno.h>
#include <string.h>

#define INPUT_SIZE 512

static SOCKET udp_socket;
static WSAEVENT udp_event;
static bool with_tun;
static bool watching;

static CRITICAL_SECTION lock;
static HANDLE input_ready;
static char input[INPUT_SIZE];
static size_t input_len;
static bool input_ended;
static bool reader_started;

static DWORD WINAPI read_input(LPVOID unused) {
    (void)unused;
    HANDLE source = GetStdHandle(STD_INPUT_HANDLE);
    char buf[64];
    DWORD n = 0;
    while (ReadFile(source, buf, sizeof buf, &n, NULL) && n > 0) {
        EnterCriticalSection(&lock);
        size_t take = n < INPUT_SIZE - input_len ? n : INPUT_SIZE - input_len;
        memcpy(input + input_len, buf, take);
        input_len += take;
        SetEvent(input_ready);
        LeaveCriticalSection(&lock);
    }
    EnterCriticalSection(&lock);
    input_ended = true;
    SetEvent(input_ready);
    LeaveCriticalSection(&lock);
    return 0;
}

int wait_open(int udp, int sig, int tun) {
    (void)sig;
    udp_socket = (SOCKET)udp;
    with_tun = tun >= 0;
    udp_event = WSACreateEvent();
    input_ready = CreateEventW(NULL, TRUE, FALSE, NULL);
    InitializeCriticalSection(&lock);
    if (udp_event == WSA_INVALID_EVENT || input_ready == NULL ||
        WSAEventSelect(udp_socket, udp_event, FD_READ) != 0) {
        return -EIO;
    }
    return 0;
}

void wait_watch_input(bool watch) {
    watching = watch;
    if (watch && !reader_started) {
        HANDLE thread = CreateThread(NULL, 0, read_input, NULL, 0, NULL);
        reader_started = thread != NULL;
        if (thread != NULL) {
            CloseHandle(thread);
        }
    }
}

static bool is_set(HANDLE handle) {
    return WaitForSingleObject(handle, 0) == WAIT_OBJECT_0;
}

int wait_for(int timeout_ms) {
    HANDLE handles[4] = {udp_event, signal_event()};
    DWORD count = 2;
    if (with_tun) {
        handles[count++] = tun_event();
    }
    if (watching) {
        handles[count++] = input_ready;
    }
    DWORD timeout = timeout_ms < 0 ? INFINITE : (DWORD)timeout_ms;
    if (with_tun && tun_pending()) {
        timeout = 0;
    }
    if (WaitForMultipleObjects(count, handles, FALSE, timeout) == WAIT_FAILED) {
        return -EIO;
    }
    int ready = 0;
    if (is_set(udp_event)) {
        WSANETWORKEVENTS events;
        WSAEnumNetworkEvents(udp_socket, udp_event, &events);
        ready |= WAIT_UDP;
    }
    if (is_set(signal_event())) {
        ready |= WAIT_SIGNAL;
    }
    if (with_tun) {
        ready |= WAIT_TUN;
    }
    if (watching && is_set(input_ready)) {
        ready |= WAIT_INPUT;
    }
    return ready;
}

ssize_t wait_read_input(char *out, size_t cap) {
    EnterCriticalSection(&lock);
    size_t take = input_len < cap ? input_len : cap;
    memcpy(out, input, take);
    memmove(input, input + take, input_len - take);
    input_len -= take;
    bool ended = input_ended;
    if (input_len == 0 && !ended) {
        ResetEvent(input_ready);
    }
    LeaveCriticalSection(&lock);
    if (take > 0) {
        return (ssize_t)take;
    }
    return ended ? 0 : -EAGAIN;
}
