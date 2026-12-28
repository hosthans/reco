#define COBJMACROS

#include "platform/windows/internal.h"

#include <ws2tcpip.h>

#include <iphlpapi.h>
#include <netioapi.h>
#include <objbase.h>
#include <oleauto.h>
#include <stdio.h>
#include <string.h>
#include <wbemidl.h>

#define NAT_QUERY L"SELECT * FROM MSFT_NetNat WHERE Name='reco'"
#define NAT_PREFIX L"10.77.0.0/24"

static bool marker_path(char *out, size_t cap) {
    return program_path("sharing", out, cap);
}

static bool sharing(void) {
    char marker[MAX_PATH];
    return marker_path(marker, sizeof marker) &&
           GetFileAttributesA(marker) != INVALID_FILE_ATTRIBUTES;
}

static void forward_on_adapters(void) {
    MIB_IF_TABLE2 *table = NULL;
    if (GetIfTable2(&table) != NO_ERROR) {
        return;
    }
    for (ULONG i = 0; i < table->NumEntries; i++) {
        const MIB_IF_ROW2 *adapter = &table->Table[i];
        if (!adapter->InterfaceAndOperStatusFlags.HardwareInterface ||
            adapter->OperStatus != IfOperStatusUp) {
            continue;
        }
        MIB_IPINTERFACE_ROW row;
        InitializeIpInterfaceEntry(&row);
        row.Family = AF_INET;
        row.InterfaceLuid = adapter->InterfaceLuid;
        if (GetIpInterfaceEntry(&row) == NO_ERROR && !row.ForwardingEnabled) {
            row.SitePrefixLength = 0;
            row.ForwardingEnabled = TRUE;
            SetIpInterfaceEntry(&row);
        }
    }
    FreeMibTable(table);
}

static void WINAPI on_network_change(PVOID context, PMIB_IPINTERFACE_ROW row,
                                     MIB_NOTIFICATION_TYPE type) {
    (void)context;
    (void)row;
    (void)type;
    if (sharing()) {
        forward_on_adapters();
    }
}

void share_watch(void) {
    static HANDLE notification;
    NotifyIpInterfaceChange(AF_INET, on_network_change, NULL, TRUE, &notification);
}

static HRESULT connect_wmi(IWbemServices **services) {
    HRESULT result = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    if (FAILED(result)) {
        return result;
    }
    CoInitializeSecurity(NULL, -1, NULL, NULL, RPC_C_AUTHN_LEVEL_DEFAULT,
                         RPC_C_IMP_LEVEL_IMPERSONATE, NULL, EOAC_NONE, NULL);
    IWbemLocator *locator = NULL;
    result = CoCreateInstance(&CLSID_WbemLocator, NULL, CLSCTX_INPROC_SERVER, &IID_IWbemLocator,
                              (void **)&locator);
    if (FAILED(result)) {
        return result;
    }
    BSTR space = SysAllocString(L"ROOT\\StandardCimv2");
    result = IWbemLocator_ConnectServer(locator, space, NULL, NULL, NULL, 0, NULL, NULL, services);
    SysFreeString(space);
    IWbemLocator_Release(locator);
    if (SUCCEEDED(result)) {
        result =
            CoSetProxyBlanket((IUnknown *)*services, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, NULL,
                              RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, NULL, EOAC_NONE);
    }
    return result;
}

static HRESULT find_nat(IWbemServices *services, bool remove, ULONG *total) {
    BSTR language = SysAllocString(L"WQL");
    BSTR query = SysAllocString(NAT_QUERY);
    IEnumWbemClassObject *found = NULL;
    HRESULT result =
        IWbemServices_ExecQuery(services, language, query, WBEM_FLAG_FORWARD_ONLY, NULL, &found);
    SysFreeString(language);
    SysFreeString(query);
    *total = 0;
    while (SUCCEEDED(result)) {
        IWbemClassObject *nat = NULL;
        ULONG count = 0;
        result = IEnumWbemClassObject_Next(found, (LONG)WBEM_INFINITE, 1, &nat, &count);
        if (FAILED(result) || count == 0) {
            break;
        }
        (*total)++;
        if (remove) {
            VARIANT path;
            VariantInit(&path);
            result = IWbemClassObject_Get(nat, L"__PATH", 0, &path, NULL, NULL);
            if (SUCCEEDED(result)) {
                result = IWbemServices_DeleteInstance(services, path.bstrVal, 0, NULL, NULL);
            }
            VariantClear(&path);
        }
        IWbemClassObject_Release(nat);
    }
    if (found != NULL) {
        IEnumWbemClassObject_Release(found);
    }
    return FAILED(result) ? result : S_OK;
}

static HRESULT put_text(IWbemClassObject *object, const wchar_t *name, const wchar_t *text) {
    VARIANT value;
    VariantInit(&value);
    value.vt = VT_BSTR;
    value.bstrVal = SysAllocString(text);
    HRESULT result = IWbemClassObject_Put(object, name, 0, &value, 0);
    VariantClear(&value);
    return result;
}

static HRESULT set_values(IWbemClassObject *object) {
    HRESULT result = put_text(object, L"Name", L"reco");
    return FAILED(result) ? result
                          : put_text(object, L"InternalIPInterfaceAddressPrefix", NAT_PREFIX);
}

static HRESULT create_nat(IWbemServices *services) {
    BSTR name = SysAllocString(L"MSFT_NetNat");
    BSTR method = SysAllocString(L"Create");
    IWbemClassObject *class = NULL;
    IWbemClassObject *signature = NULL;
    IWbemClassObject *object = NULL;
    HRESULT result = IWbemServices_GetObject(services, name, 0, NULL, &class, NULL);
    bool has_method = SUCCEEDED(result) &&
                      SUCCEEDED(IWbemClassObject_GetMethod(class, method, 0, &signature, NULL)) &&
                      signature != NULL;
    if (SUCCEEDED(result)) {
        result = IWbemClassObject_SpawnInstance(has_method ? signature : class, 0, &object);
    }
    if (SUCCEEDED(result)) {
        result = set_values(object);
    }
    if (SUCCEEDED(result)) {
        result =
            has_method
                ? IWbemServices_ExecMethod(services, name, method, 0, NULL, object, NULL, NULL)
                : IWbemServices_PutInstance(services, object, WBEM_FLAG_CREATE_ONLY, NULL, NULL);
    }
    if (object != NULL) {
        IWbemClassObject_Release(object);
    }
    if (signature != NULL) {
        IWbemClassObject_Release(signature);
    }
    if (class != NULL) {
        IWbemClassObject_Release(class);
    }
    SysFreeString(name);
    SysFreeString(method);
    return result;
}

static bool is_administrator(void) {
    BYTE sid[SECURITY_MAX_SID_SIZE];
    DWORD size = sizeof sid;
    BOOL member = FALSE;
    return CreateWellKnownSid(WinBuiltinAdministratorsSid, NULL, sid, &size) &&
           CheckTokenMembership(NULL, sid, &member) && member;
}

static int turn_on(const char *marker) {
    IWbemServices *services = NULL;
    ULONG count = 0;
    HRESULT result = connect_wmi(&services);
    if (SUCCEEDED(result)) {
        result = find_nat(services, true, &count);
    }
    if (SUCCEEDED(result)) {
        result = create_nat(services);
    }
    if (SUCCEEDED(result)) {
        result = find_nat(services, false, &count);
    }
    if (SUCCEEDED(result) && count == 0) {
        result = E_FAIL;
    }
    if (FAILED(result)) {
        DeleteFileA(marker);
        fprintf(stderr, "reco: cannot set up Windows NAT (error 0x%08lx)\n", (unsigned long)result);
        return 1;
    }
    HANDLE file =
        CreateFileA(marker, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        fputs("reco: cannot store that sharing is on\n", stderr);
        return 1;
    }
    CloseHandle(file);
    forward_on_adapters();
    puts("sharing is on, open the connection again");
    return 0;
}

static int turn_off(const char *marker) {
    bool was_on = sharing();
    IWbemServices *services = NULL;
    ULONG count = 0;
    HRESULT result = connect_wmi(&services);
    if (SUCCEEDED(result)) {
        result = find_nat(services, true, &count);
    }
    DeleteFileA(marker);
    if (FAILED(result) && was_on) {
        fprintf(stderr, "reco: cannot remove Windows NAT (error 0x%08lx)\n", (unsigned long)result);
        return 1;
    }
    puts("sharing is off (IP forwarding is left as it is)");
    return 0;
}

int share_command(int argc, char **argv) {
    const char *word = argc == 3 ? argv[2] : "";
    char marker[MAX_PATH];
    if (!marker_path(marker, sizeof marker)) {
        return 1;
    }
    if (strcmp(word, "status") == 0) {
        puts(sharing() ? "on" : "off");
        return 0;
    }
    if (strcmp(word, "on") != 0 && strcmp(word, "off") != 0) {
        fputs("Usage: reco share on|off|status  (as administrator)\n", stderr);
        return 1;
    }
    if (!is_administrator()) {
        fputs("reco: run this as administrator\n", stderr);
        return 1;
    }
    return strcmp(word, "on") == 0 ? turn_on(marker) : turn_off(marker);
}
