#include "platform/clock.h"
#include "platform/log.h"
#include "platform/tun.h"
#include "platform/windows/internal.h"

#include <errno.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <stdio.h>
#include <string.h>

#define RING_SIZE 0x400000

typedef void *adapter_handle;
typedef void *session_handle;

static struct {
    adapter_handle(WINAPI *create)(LPCWSTR, LPCWSTR, const GUID *);
    void(WINAPI *close)(adapter_handle);
    void(WINAPI *luid)(adapter_handle, NET_LUID *);
    session_handle(WINAPI *start)(adapter_handle, DWORD);
    void(WINAPI *end)(session_handle);
    HANDLE(WINAPI *event)(session_handle);
    BYTE *(WINAPI *receive)(session_handle, DWORD *);
    void(WINAPI *release)(session_handle, const BYTE *);
    BYTE *(WINAPI *allocate)(session_handle, DWORD);
    void(WINAPI *send)(session_handle, const BYTE *);
} wintun;

static adapter_handle adapter;
static session_handle session;
static NET_LUID luid;
static bool pending;
static uint64_t received_bytes;
static uint64_t sent_bytes;
static uint64_t reported_at;

// Only the copy next to the program is loaded, never one found on the search path.
static int load(void) {
    char path[MAX_PATH];
    if (!program_path("wintun.dll", path, sizeof path)) {
        return -ENAMETOOLONG;
    }
    HMODULE library = LoadLibraryExA(path, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (library == NULL) {
        return -ENOENT;
    }
    const struct {
        const char *name;
        void *target;
    } all[] = {{"WintunCreateAdapter", &wintun.create},
               {"WintunCloseAdapter", &wintun.close},
               {"WintunGetAdapterLUID", &wintun.luid},
               {"WintunStartSession", &wintun.start},
               {"WintunEndSession", &wintun.end},
               {"WintunGetReadWaitEvent", &wintun.event},
               {"WintunReceivePacket", &wintun.receive},
               {"WintunReleaseReceivePacket", &wintun.release},
               {"WintunAllocateSendPacket", &wintun.allocate},
               {"WintunSendPacket", &wintun.send}};
    for (size_t i = 0; i < sizeof all / sizeof *all; i++) {
        FARPROC found = GetProcAddress(library, all[i].name);
        if (found == NULL) {
            return -ENOSYS;
        }
        memcpy(all[i].target, &found, sizeof found);
    }
    return 0;
}

static int configure(struct in_addr address, uint8_t prefix, uint16_t mtu) {
    MIB_UNICASTIPADDRESS_ROW row;
    InitializeUnicastIpAddressEntry(&row);
    row.InterfaceLuid = luid;
    row.Address.Ipv4.sin_family = AF_INET;
    row.Address.Ipv4.sin_addr = address;
    row.OnLinkPrefixLength = prefix;
    row.DadState = IpDadStatePreferred;
    DWORD error = CreateUnicastIpAddressEntry(&row);
    if (error != NO_ERROR) {
        return -EPERM;
    }
    MIB_IPINTERFACE_ROW interface_row;
    InitializeIpInterfaceEntry(&interface_row);
    interface_row.Family = AF_INET;
    interface_row.InterfaceLuid = luid;
    if (GetIpInterfaceEntry(&interface_row) != NO_ERROR) {
        return -EIO;
    }
    char sharing[MAX_PATH];
    interface_row.SitePrefixLength = 0;
    interface_row.NlMtu = mtu;
    interface_row.ForwardingEnabled = program_path("sharing", sharing, sizeof sharing) &&
                                      GetFileAttributesA(sharing) != INVALID_FILE_ATTRIBUTES;
    return SetIpInterfaceEntry(&interface_row) == NO_ERROR ? 0 : -EIO;
}

int tun_open(char *name, struct in_addr address, struct in_addr peer, uint8_t prefix,
             uint16_t mtu) {
    (void)peer;
    int result = prefix > 32 ? -EINVAL : load();
    if (result != 0) {
        return result;
    }
    wchar_t wide[IF_NAMESIZE];
    if (MultiByteToWideChar(CP_UTF8, 0, name, -1, wide, IF_NAMESIZE) == 0) {
        return -EINVAL;
    }
    adapter = wintun.create(wide, L"reco", NULL);
    if (adapter == NULL) {
        return -EPERM;
    }
    wintun.luid(adapter, &luid);
    result = configure(address, prefix, mtu);
    if (result == 0) {
        session = wintun.start(adapter, RING_SIZE);
        result = session != NULL ? 0 : -EIO;
    }
    if (result != 0) {
        wintun.close(adapter);
        return result;
    }
    return 0;
}

int tun_add_route(const char *name, const struct route *route) {
    (void)name;
    if (route->prefix == 0 || route->prefix > 32) {
        return -EINVAL;
    }
    MIB_IPFORWARD_ROW2 row;
    InitializeIpForwardEntry(&row);
    row.InterfaceLuid = luid;
    row.DestinationPrefix.Prefix.Ipv4.sin_family = AF_INET;
    row.DestinationPrefix.Prefix.Ipv4.sin_addr = route->network;
    row.DestinationPrefix.PrefixLength = route->prefix;
    row.NextHop.Ipv4.sin_family = AF_INET;
    return CreateIpForwardEntry2(&row) == NO_ERROR ? 0 : -EPERM;
}

static void report(void) {
    uint64_t now = clock_now_ms();
    if (now - reported_at < 1000) {
        return;
    }
    reported_at = now;
    char text[48];
    snprintf(text, sizeof text, "%llu %llu", (unsigned long long)received_bytes,
             (unsigned long long)sent_bytes);
    log_event("traffic", text);
}

HANDLE tun_event(void) {
    return wintun.event(session);
}

bool tun_pending(void) {
    return pending;
}

ssize_t tun_read(int fd, uint8_t *packet, size_t cap) {
    (void)fd;
    DWORD size = 0;
    BYTE *data = wintun.receive(session, &size);
    pending = data != NULL;
    if (data == NULL) {
        return -1;
    }
    ssize_t result = -1;
    if (size <= cap) {
        memcpy(packet, data, size);
        result = (ssize_t)size;
        sent_bytes += size;
    }
    wintun.release(session, data);
    report();
    return result;
}

ssize_t tun_write(int fd, const uint8_t *packet, size_t len) {
    (void)fd;
    BYTE *data = wintun.allocate(session, (DWORD)len);
    if (data == NULL) {
        return -1;
    }
    memcpy(data, packet, len);
    wintun.send(session, data);
    received_bytes += len;
    report();
    return (ssize_t)len;
}

void tun_close(int fd) {
    (void)fd;
    wintun.end(session);
    wintun.close(adapter);
}

int tun_lower_privileges(void) {
    return 0;
}

int tun_drop_privileges(void) {
    return 0;
}
