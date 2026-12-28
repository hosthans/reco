#include "platform/service_windows.h"
#include "platform/windows/internal.h"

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
#define MAX_ARGUMENTS 48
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
static int run_client(int argc, char **argv) {
    char request[REQUEST_SIZE];
    DWORD len = 0;
    for (int i = 1; i < argc; i++) {
        size_t size = strlen(argv[i]) + 1;
        if (size > sizeof request - len) {
            fputs("reco: arguments are too long\n", stderr);
            return 2;
        }
        memcpy(request + len, argv[i], size);
        len += (DWORD)size;
    }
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

static bool append(char *line, size_t cap, const char *argument) {
    size_t used = strlen(line);
    int n = snprintf(line + used, cap - used, " \"%s\"", argument);
    return n > 0 && (size_t)n < cap - used;
}

static bool one_of(const char *word, const char *const *list, size_t count) {
    for (size_t i = 0; i < count; i++) {
        if (strcmp(word, list[i]) == 0) {
            return true;
        }
    }
    return false;
}

// The request comes from an unprivileged program. Only known commands and options pass, and the
// directory for the keys is chosen here: of the given one only the role at its end counts.
static bool worker_command(char *request, DWORD len, const char *user, char *out, size_t cap) {
    static const char *const commands[] = {"join", "host", "connect", "unpair", "status"};
    static const char *const flags[] = {"--events", "--test"};
    static const char *const valued[] = {"--listen", "--route", "--address", "--peer-address",
                                         "--mtu"};
    if (len == 0 || request[len - 1] != '\0') {
        return false;
    }
    char self[MAX_PATH];
    char data[MAX_PATH];
    DWORD data_len = GetEnvironmentVariableA("ProgramData", data, sizeof data);
    if (GetModuleFileNameA(NULL, self, sizeof self) == 0 || data_len == 0 ||
        data_len >= sizeof data) {
        return false;
    }
    int n = snprintf(out, cap, "\"%s\" --worker", self);
    if (n < 0 || (size_t)n >= cap) {
        return false;
    }
    const char *role = "default";
    int count = 0;
    for (const char *word = request; word < request + len; word += strlen(word) + 1) {
        if (++count > MAX_ARGUMENTS) {
            return false;
        }
        const char *next = word + strlen(word) + 1;
        if (strcmp(word, "--state") == 0 && next < request + len) {
            const char *end = strrchr(next, '\\');
            end = end != NULL ? end + 1 : next;
            role = strcmp(end, "host") == 0     ? "host"
                   : strcmp(end, "client") == 0 ? "client"
                                                : "default";
            word = next;
            continue;
        }
        bool value_follows = one_of(word, valued, sizeof valued / sizeof *valued);
        if (value_follows) {
            if (next >= request + len || strpbrk(next, "\"\\ \t\r\n") != NULL ||
                !append(out, cap, word) || !append(out, cap, next)) {
                return false;
            }
            word = next;
            continue;
        }
        bool plain = word[0] != '-' && strpbrk(word, "\"\\ \t\r\n") == NULL;
        if ((!plain && !one_of(word, flags, sizeof flags / sizeof *flags)) ||
            (count == 1 && !one_of(word, commands, sizeof commands / sizeof *commands)) ||
            !append(out, cap, word)) {
            return false;
        }
    }
    char state[MAX_PATH];
    n = snprintf(state, sizeof state, "%s\\reco\\%s\\%s", data, user, role);
    return n > 0 && (size_t)n < sizeof state && append(out, cap, "--state") &&
           append(out, cap, state);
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
    if (receive_all(pipe, &len, sizeof len) && len <= sizeof request &&
        receive_all(pipe, request, len) && user_of_pipe(pipe, user, sizeof user) &&
        worker_command(request, len, user, command, sizeof command) &&
        spawn(command, &link.input, &output, &link.process)) {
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
    if (protect_data()) {
        HANDLE thread = CreateThread(NULL, 0, accept_clients, NULL, 0, NULL);
        if (thread != NULL) {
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
        for (int i = 1; i < *argc; i++) {
            argv[i] = argv[i + 1];
        }
        --*argc;
        return false;
    }
    if (strcmp(first, "service") == 0) {
        SERVICE_TABLE_ENTRYA table[] = {{(LPSTR)SERVICE_NAME, service_main}, {NULL, NULL}};
        *code = StartServiceCtrlDispatcherA(table) ? 0 : 1;
        return true;
    }
    if (strcmp(first, "service-install") == 0 || strcmp(first, "service-remove") == 0) {
        *code = strcmp(first, "service-install") == 0 ? service_install() : service_remove();
        return true;
    }
    if (strcmp(first, "join") != 0 && strcmp(first, "host") != 0 && strcmp(first, "connect") != 0 &&
        strcmp(first, "unpair") != 0 && strcmp(first, "status") != 0) {
        return false;
    }
    *code = run_client(*argc, argv);
    return true;
}
