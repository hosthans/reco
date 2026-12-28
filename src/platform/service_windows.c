#include "platform/service_windows.h"
#include "platform/service_request.h"
#include "platform/windows/internal.h"
#include "reco/reco.h"

#include <aclapi.h>
#include <fcntl.h>
#include <io.h>
#include <sddl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wtsapi32.h>

#define SERVICE_NAME "reco"
#define PIPE_NAME "\\\\.\\pipe\\reco"
#define REGISTRY_KEY "SOFTWARE\\reco"
#define REQUEST_SIZE 2048
#define EXIT_MARK "@exit "

bool program_path(const char *file, char *out, size_t cap) {
    char self[MAX_PATH];
    DWORD len = GetModuleFileNameA(NULL, self, sizeof self);
    char *end = len > 0 && len < sizeof self ? strrchr(self, '\\') : NULL;
    if (end == NULL) {
        return false;
    }
    *end = '\0';
    int written = snprintf(out, cap, "%s\\%s", self, file);
    return written > 0 && (size_t)written < cap;
}

// The pipe is read and written at the same time, which needs overlapped input and output.
static bool transfer(HANDLE pipe, void *data, DWORD len, DWORD *done, bool write) {
    OVERLAPPED overlapped = {.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL)};
    if (overlapped.hEvent == NULL) {
        return false;
    }
    BOOL ok = write ? WriteFile(pipe, data, len, NULL, &overlapped)
                    : ReadFile(pipe, data, len, NULL, &overlapped);
    if (ok || GetLastError() == ERROR_IO_PENDING) {
        ok = GetOverlappedResult(pipe, &overlapped, done, TRUE);
    }
    CloseHandle(overlapped.hEvent);
    return ok && (write || *done > 0);
}

static bool send_all(HANDLE pipe, const char *data, DWORD len) {
    while (len > 0) {
        DWORD done = 0;
        if (!transfer(pipe, (void *)data, len, &done, true)) {
            return false;
        }
        data += done;
        len -= done;
    }
    return true;
}

static bool receive_all(HANDLE pipe, void *data, DWORD len) {
    char *out = data;
    while (len > 0) {
        DWORD done = 0;
        if (!transfer(pipe, out, len, &done, false)) {
            return false;
        }
        out += done;
        len -= done;
    }
    return true;
}

static DWORD WINAPI forward_input(LPVOID pipe) {
    HANDLE source = GetStdHandle(STD_INPUT_HANDLE);
    char buf[64];
    DWORD n = 0;
    while (ReadFile(source, buf, sizeof buf, &n, NULL) && n > 0 && send_all(pipe, buf, n)) {
    }
    return 0;
}

// The unprivileged side: hands the arguments to the service and passes input and output through.
static int run_client(const char *request, DWORD len) {
    HANDLE pipe = INVALID_HANDLE_VALUE;
    for (int attempt = 0; attempt < 20 && pipe == INVALID_HANDLE_VALUE; attempt++) {
        pipe = CreateFileA(PIPE_NAME, GENERIC_READ | FILE_WRITE_DATA, 0, NULL, OPEN_EXISTING,
                           FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION,
                           NULL);
        if (pipe == INVALID_HANDLE_VALUE) {
            Sleep(100);
        }
    }
    ULONG session = 1;
    // services run in session 0, a user cannot put a pipe of this name there
    if (pipe == INVALID_HANDLE_VALUE || !GetNamedPipeServerSessionId(pipe, &session) ||
        session != 0) {
        fputs("reco: the reco service does not answer, install reco again\n", stderr);
        puts("@event error no-network-device");
        return 1;
    }
    if (!send_all(pipe, (const char *)&len, sizeof len) || !send_all(pipe, request, len)) {
        return 1;
    }
    HANDLE thread = CreateThread(NULL, 0, forward_input, pipe, 0, NULL);
    if (thread != NULL) {
        CloseHandle(thread);
    }

    char line[1024];
    size_t used = 0;
    int code = 1;
    char buf[512];
    DWORD n = 0;
    while (transfer(pipe, buf, sizeof buf, &n, false)) {
        for (DWORD i = 0; i < n; i++) {
            line[used++] = buf[i];
            if (buf[i] != '\n' && used < sizeof line - 1) {
                continue;
            }
            line[used] = '\0';
            if (strncmp(line, EXIT_MARK, strlen(EXIT_MARK)) == 0) {
                code = atoi(line + strlen(EXIT_MARK));
            } else {
                fputs(line, stdout);
                fflush(stdout);
            }
            used = 0;
        }
    }
    return code;
}

static bool sid_of_token(HANDLE token, char *out, size_t cap) {
    BYTE info[256];
    DWORD size = 0;
    char *text = NULL;
    if (!GetTokenInformation(token, TokenUser, info, sizeof info, &size) ||
        !ConvertSidToStringSidA(((TOKEN_USER *)info)->User.Sid, &text)) {
        return false;
    }
    bool ok = (size_t)snprintf(out, cap, "%s", text) < cap;
    LocalFree(text);
    return ok;
}

static bool user_of_pipe(HANDLE pipe, char *out, size_t cap) {
    if (!ImpersonateNamedPipeClient(pipe)) {
        return false;
    }
    HANDLE token = NULL;
    bool ok = OpenThreadToken(GetCurrentThread(), TOKEN_QUERY, TRUE, &token) &&
              sid_of_token(token, out, cap);
    if (token != NULL) {
        CloseHandle(token);
    }
    RevertToSelf();
    return ok;
}

static bool worker_command(const char *request, DWORD len, const char *user, char *out,
                           size_t cap) {
    char self[MAX_PATH];
    char data[MAX_PATH];
    char directory[MAX_PATH];
    DWORD data_len = GetEnvironmentVariableA("ProgramData", data, sizeof data);
    if (GetModuleFileNameA(NULL, self, sizeof self) == 0 || data_len == 0 ||
        data_len >= sizeof data) {
        return false;
    }
    int n = snprintf(directory, sizeof directory, "%s\\reco\\%s", data, user);
    if (n < 0 || (size_t)n >= sizeof directory) {
        return false;
    }
    n = snprintf(out, cap, "\"%s\" --worker", self);
    return n > 0 && (size_t)n < cap &&
           request_worker_arguments(request, len, directory, out + n, cap - (size_t)n);
}

struct link {
    HANDLE pipe;
    HANDLE input;
    HANDLE process;
};

static DWORD WINAPI feed_worker(LPVOID context) {
    struct link *link = context;
    char buf[64];
    DWORD n = 0;
    DWORD written = 0;
    while (transfer(link->pipe, buf, sizeof buf, &n, false) &&
           WriteFile(link->input, buf, n, &written, NULL)) {
    }
    // the other side is gone: ask the worker to close the tunnel, then end it
    WriteFile(link->input, "\nstop\n", 6, &written, NULL);
    if (WaitForSingleObject(link->process, 3000) == WAIT_TIMEOUT) {
        TerminateProcess(link->process, 1);
    }
    return 0;
}

static CRITICAL_SECTION spawn_lock;

static bool spawn(char *command, HANDLE *input, HANDLE *output, HANDLE *process) {
    SECURITY_ATTRIBUTES inherit = {.nLength = sizeof inherit, .bInheritHandle = TRUE};
    HANDLE in_read = NULL;
    HANDLE out_write = NULL;
    EnterCriticalSection(&spawn_lock);
    bool ok = CreatePipe(&in_read, input, &inherit, 0) &&
              CreatePipe(output, &out_write, &inherit, 0) &&
              SetHandleInformation(*input, HANDLE_FLAG_INHERIT, 0) &&
              SetHandleInformation(*output, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOA startup = {.cb = sizeof startup,
                            .dwFlags = STARTF_USESTDHANDLES,
                            .hStdInput = in_read,
                            .hStdOutput = out_write,
                            .hStdError = out_write};
    PROCESS_INFORMATION info = {0};
    ok = ok && CreateProcessA(NULL, command, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL,
                              &startup, &info);
    CloseHandle(in_read);
    CloseHandle(out_write);
    LeaveCriticalSection(&spawn_lock);
    if (ok) {
        CloseHandle(info.hThread);
        *process = info.hProcess;
    }
    return ok;
}

static DWORD WINAPI serve(LPVOID context) {
    HANDLE pipe = context;
    char request[REQUEST_SIZE];
    char command[REQUEST_SIZE * 2];
    char user[200];
    DWORD len = 0;
    DWORD code = 2;
    struct link link = {.pipe = pipe};
    HANDLE output = NULL;
    bool received = receive_all(pipe, &len, sizeof len) && len <= sizeof request &&
                    receive_all(pipe, request, len) && user_of_pipe(pipe, user, sizeof user);
    bool allowed = received && worker_command(request, len, user, command, sizeof command);
    if (received && !allowed) {
        static const char refused[] = "reco: the service does not allow these arguments\n";
        send_all(pipe, refused, sizeof refused - 1);
        FlushFileBuffers(pipe);
    }
    if (allowed && spawn(command, &link.input, &output, &link.process)) {
        HANDLE feeder = CreateThread(NULL, 0, feed_worker, &link, 0, NULL);
        char buf[512];
        DWORD n = 0;
        bool open = true;
        while (ReadFile(output, buf, sizeof buf, &n, NULL) && n > 0) {
            open = open && send_all(pipe, buf, n);
        }
        WaitForSingleObject(link.process, INFINITE);
        GetExitCodeProcess(link.process, &code);
        char mark[32];
        int size = snprintf(mark, sizeof mark, "\n" EXIT_MARK "%lu\n", code);
        send_all(pipe, mark, (DWORD)size);
        FlushFileBuffers(pipe);
        DisconnectNamedPipe(pipe);
        if (feeder != NULL) {
            CancelIoEx(pipe, NULL);
            WaitForSingleObject(feeder, 5000);
            CloseHandle(feeder);
        }
        CloseHandle(output);
        CloseHandle(link.input);
        CloseHandle(link.process);
    }
    CloseHandle(pipe);
    return 0;
}

static bool descriptor(const char *text, SECURITY_ATTRIBUTES *out) {
    *out = (SECURITY_ATTRIBUTES){.nLength = sizeof *out};
    return ConvertStringSecurityDescriptorToSecurityDescriptorA(text, SDDL_REVISION_1,
                                                                &out->lpSecurityDescriptor, NULL);
}

// Keys of all users lie here. A directory that somebody else created before is refused.
static bool protect_data(void) {
    char data[MAX_PATH];
    char path[MAX_PATH];
    SECURITY_ATTRIBUTES access;
    if (GetEnvironmentVariableA("ProgramData", data, sizeof data) == 0 ||
        snprintf(path, sizeof path, "%s\\reco", data) >= (int)sizeof path ||
        !descriptor("O:BAD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)", &access)) {
        return false;
    }
    bool ok = CreateDirectoryA(path, &access) != 0;
    if (!ok && GetLastError() == ERROR_ALREADY_EXISTS) {
        PSID owner = NULL;
        PSECURITY_DESCRIPTOR found = NULL;
        DWORD attributes = GetFileAttributesA(path);
        ok = (attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0 &&
             GetNamedSecurityInfoA(path, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION, &owner, NULL,
                                   NULL, NULL, &found) == ERROR_SUCCESS &&
             (IsWellKnownSid(owner, WinBuiltinAdministratorsSid) ||
              IsWellKnownSid(owner, WinLocalSystemSid));
        LocalFree(found);
    }
    LocalFree(access.lpSecurityDescriptor);
    return ok;
}

static SERVICE_STATUS_HANDLE status_handle;
static HANDLE stopped;

static void report_status(DWORD state) {
    SERVICE_STATUS status = {.dwServiceType = SERVICE_WIN32_OWN_PROCESS,
                             .dwCurrentState = state,
                             .dwControlsAccepted =
                                 state == SERVICE_RUNNING ? SERVICE_ACCEPT_STOP : 0};
    SetServiceStatus(status_handle, &status);
}

static void WINAPI on_control(DWORD control) {
    if (control == SERVICE_CONTROL_STOP) {
        report_status(SERVICE_STOP_PENDING);
        SetEvent(stopped);
    }
}

// Who installed reco may use it, besides administrators.
static DWORD WINAPI accept_clients(LPVOID unused) {
    (void)unused;
    char user[200] = "";
    DWORD size = sizeof user;
    char text[400];
    SECURITY_ATTRIBUTES access;
    if (RegGetValueA(HKEY_LOCAL_MACHINE, REGISTRY_KEY, "User", RRF_RT_REG_SZ, NULL, user, &size) !=
            ERROR_SUCCESS ||
        snprintf(text, sizeof text, "D:P(A;;FA;;;SY)(A;;FA;;;BA)(A;;0x12019b;;;%s)", user) >=
            (int)sizeof text ||
        !descriptor(text, &access)) {
        SetEvent(stopped);
        return 1;
    }
    DWORD first = FILE_FLAG_FIRST_PIPE_INSTANCE;
    for (;;) {
        HANDLE pipe = CreateNamedPipeA(PIPE_NAME, PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | first,
                                       PIPE_TYPE_BYTE | PIPE_REJECT_REMOTE_CLIENTS,
                                       PIPE_UNLIMITED_INSTANCES, 4096, 4096, 0, &access);
        if (pipe == INVALID_HANDLE_VALUE) {
            SetEvent(stopped);
            return 1;
        }
        first = 0;
        OVERLAPPED overlapped = {.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL)};
        DWORD ignored = 0;
        bool connected = ConnectNamedPipe(pipe, &overlapped) != 0 ||
                         GetLastError() == ERROR_PIPE_CONNECTED ||
                         (GetLastError() == ERROR_IO_PENDING &&
                          GetOverlappedResult(pipe, &overlapped, &ignored, TRUE));
        CloseHandle(overlapped.hEvent);
        HANDLE thread = connected ? CreateThread(NULL, 0, serve, pipe, 0, NULL) : NULL;
        if (thread != NULL) {
            CloseHandle(thread);
        } else {
            CloseHandle(pipe);
        }
    }
}

static void WINAPI service_main(DWORD argc, LPSTR *argv) {
    (void)argc;
    (void)argv;
    status_handle = RegisterServiceCtrlHandlerA(SERVICE_NAME, on_control);
    stopped = CreateEventW(NULL, TRUE, FALSE, NULL);
    report_status(SERVICE_START_PENDING);
    InitializeCriticalSection(&spawn_lock);
    // the workers end with the service
    HANDLE job = CreateJobObjectW(NULL, NULL);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {.BasicLimitInformation.LimitFlags =
                                                       JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE};
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof limits);
    AssignProcessToJobObject(job, GetCurrentProcess());
    if (reco_init() == RECO_OK && protect_data()) {
        HANDLE thread = CreateThread(NULL, 0, accept_clients, NULL, 0, NULL);
        if (thread != NULL) {
            share_watch();
            report_status(SERVICE_RUNNING);
            WaitForSingleObject(stopped, INFINITE);
        }
    }
    report_status(SERVICE_STOPPED);
}

// The user of this desktop session: the installer may run with the password of another account.
// Without a desktop, as in an automated setup, it is the account that runs the installer.
static bool user_of_session(char *out, size_t cap) {
    char *name = NULL;
    char *domain = NULL;
    DWORD size = 0;
    char account[512];
    BYTE sid[SECURITY_MAX_SID_SIZE];
    DWORD sid_size = sizeof sid;
    char found_domain[256];
    DWORD domain_size = sizeof found_domain;
    SID_NAME_USE use;
    char *text = NULL;
    bool ok = WTSQuerySessionInformationA(WTS_CURRENT_SERVER_HANDLE, WTS_CURRENT_SESSION,
                                          WTSUserName, &name, &size) &&
              WTSQuerySessionInformationA(WTS_CURRENT_SERVER_HANDLE, WTS_CURRENT_SESSION,
                                          WTSDomainName, &domain, &size) &&
              name[0] != '\0' &&
              snprintf(account, sizeof account, "%s\\%s", domain, name) < (int)sizeof account &&
              LookupAccountNameA(NULL, account, sid, &sid_size, found_domain, &domain_size, &use) &&
              ConvertSidToStringSidA(sid, &text) && (size_t)snprintf(out, cap, "%s", text) < cap;
    LocalFree(text);
    WTSFreeMemory(name);
    WTSFreeMemory(domain);
    return ok;
}

static bool store_user(void) {
    char user[200];
    bool ok = user_of_session(user, sizeof user);
    HANDLE token = NULL;
    if (!ok && OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        ok = sid_of_token(token, user, sizeof user);
        CloseHandle(token);
    }
    return ok && RegSetKeyValueA(HKEY_LOCAL_MACHINE, REGISTRY_KEY, "User", REG_SZ, user,
                                 (DWORD)strlen(user) + 1) == ERROR_SUCCESS;
}

static int service_remove(void) {
    SC_HANDLE manager = OpenSCManagerA(NULL, NULL, SC_MANAGER_CONNECT);
    SC_HANDLE service = manager != NULL ? OpenServiceA(manager, SERVICE_NAME,
                                                       SERVICE_STOP | SERVICE_QUERY_STATUS | DELETE)
                                        : NULL;
    if (service == NULL) {
        return 0;
    }
    SERVICE_STATUS status = {0};
    ControlService(service, SERVICE_CONTROL_STOP, &status);
    for (int i = 0; i < 100 && QueryServiceStatus(service, &status) &&
                    status.dwCurrentState != SERVICE_STOPPED;
         i++) {
        Sleep(100);
    }
    int result = DeleteService(service) ? 0 : 1;
    CloseServiceHandle(service);
    CloseServiceHandle(manager);
    return result;
}

static int service_install(void) {
    char self[MAX_PATH];
    char command[MAX_PATH + 16];
    if (GetModuleFileNameA(NULL, self, sizeof self) == 0 || !store_user() || !protect_data()) {
        fputs("reco: cannot prepare the service, run as administrator\n", stderr);
        return 1;
    }
    service_remove();
    snprintf(command, sizeof command, "\"%s\" service", self);
    SC_HANDLE manager = OpenSCManagerA(NULL, NULL, SC_MANAGER_CREATE_SERVICE);
    SC_HANDLE service = manager != NULL ? CreateServiceA(manager, SERVICE_NAME, "reco tunnel",
                                                         SERVICE_START, SERVICE_WIN32_OWN_PROCESS,
                                                         SERVICE_AUTO_START, SERVICE_ERROR_NORMAL,
                                                         command, NULL, NULL, NULL, NULL, NULL)
                                        : NULL;
    bool ok = service != NULL && StartServiceA(service, 0, NULL);
    CloseServiceHandle(service);
    CloseServiceHandle(manager);
    if (!ok) {
        fputs("reco: cannot start the service\n", stderr);
    }
    return ok ? 0 : 1;
}

#define ENVIRONMENT_KEY L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Environment"

static void update_path(bool add) {
    wchar_t own[MAX_PATH];
    DWORD own_len = GetModuleFileNameW(NULL, own, MAX_PATH);
    wchar_t *end = own_len > 0 && own_len < MAX_PATH ? wcsrchr(own, L'\\') : NULL;
    DWORD size = 0;
    DWORD flags = RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND;
    if (end == NULL || RegGetValueW(HKEY_LOCAL_MACHINE, ENVIRONMENT_KEY, L"Path", flags, NULL, NULL,
                                    &size) != ERROR_SUCCESS) {
        return;
    }
    *end = L'\0';
    size_t cap = size / sizeof(wchar_t) + MAX_PATH + 2;
    wchar_t *old = calloc(cap, sizeof *old);
    wchar_t *new = calloc(cap, sizeof *new);
    if (old != NULL && new != NULL &&
        RegGetValueW(HKEY_LOCAL_MACHINE, ENVIRONMENT_KEY, L"Path", flags, NULL, old, &size) ==
            ERROR_SUCCESS) {
        size_t used = 0;
        for (const wchar_t *part = old; *part != L'\0';) {
            size_t len = wcscspn(part, L";");
            if (len > 0 && (len != wcslen(own) || _wcsnicmp(part, own, len) != 0)) {
                used += (size_t)swprintf(new + used, cap - used, L"%ls%.*ls", used > 0 ? L";" : L"",
                                         (int)len, part);
            }
            part += len + (part[len] == L';' ? 1 : 0);
        }
        if (add) {
            used += (size_t)swprintf(new + used, cap - used, L"%ls%ls", used > 0 ? L";" : L"", own);
        }
        RegSetKeyValueW(HKEY_LOCAL_MACHINE, ENVIRONMENT_KEY, L"Path", REG_EXPAND_SZ, new,
                        (DWORD)((used + 1) * sizeof *new));
        SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, (LPARAM)L"Environment",
                            SMTO_ABORTIFHUNG, 5000, NULL);
    }
    free(old);
    free(new);
}

static bool full_path(const char *path, char *out, size_t cap) {
    DWORD len = GetFullPathNameA(path, (DWORD)cap, out, NULL);
    if (len == 0 || len >= cap) {
        return false;
    }
    while (len > 3 && out[len - 1] == '\\') {
        out[--len] = '\0';
    }
    CharLowerBuffA(out, len);
    return true;
}

bool windows_dispatch(int *argc, char **argv, int *code) {
    // lines end in "\n" only, other programs read them
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stderr), _O_BINARY);
    WSADATA data;
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) {
        *code = 1;
        return true;
    }
    const char *first = *argc > 1 ? argv[1] : "";
    if (strcmp(first, "--worker") == 0) {
        int skipped = 1;
        if (*argc > 2 && strcmp(argv[2], "--debug-log") == 0) {
            _putenv_s("RECO_LOG", "debug");
            skipped = 2;
        }
        for (int i = 1; i + skipped <= *argc; i++) {
            argv[i] = argv[i + skipped];
        }
        *argc -= skipped;
        return false;
    }
    if (strcmp(first, "service") == 0) {
        SERVICE_TABLE_ENTRYA table[] = {{(LPSTR)SERVICE_NAME, service_main}, {NULL, NULL}};
        *code = StartServiceCtrlDispatcherA(table) ? 0 : 1;
        return true;
    }
    if (strcmp(first, "service-install") == 0 || strcmp(first, "service-remove") == 0) {
        bool install = strcmp(first, "service-install") == 0;
        *code = install ? service_install() : service_remove();
        if (*code == 0) {
            update_path(install);
        }
        return true;
    }
    if (strcmp(first, "share") == 0) {
        *code = share_command(*argc, argv);
        return true;
    }
    char request[REQUEST_SIZE];
    size_t len = 0;
    const char *level = getenv("RECO_LOG");
    switch (request_pack(*argc, argv, level != NULL && strcmp(level, "debug") == 0, full_path,
                         request, sizeof request, &len)) {
    case REQUEST_LOCAL:
        return false;
    case REQUEST_TOO_LONG:
        fputs("reco: arguments are too long\n", stderr);
        *code = 2;
        return true;
    case REQUEST_SERVICE:
        break;
    }
    *code = run_client(request, (DWORD)len);
    return true;
}
