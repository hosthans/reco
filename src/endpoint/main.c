#include "endpoint/config.h"
#include "endpoint/tunnel.h"
#include "platform/tun.h"
#include "reco/reco.h"
#ifdef _WIN32
#include "platform/service_windows.h"
#endif

#include <stdio.h>
#include <string.h>

int main(int argc, char **argv) {
#ifdef _WIN32
    int code = 0;
    if (windows_dispatch(&argc, argv, &code)) {
        return code;
    }
#endif

    int lowered = tun_lower_privileges();
    if (lowered != 0) {
        fprintf(stderr, "reco: cannot lower privileges: %s\n", strerror(-lowered));
        return 1;
    }

    if (argc == 2 && strcmp(argv[1], "--version") == 0) {
        printf("reco %s\n", reco_version());
        return 0;
    }

    reco_status status = reco_init();
    if (status != RECO_OK) {
        fprintf(stderr, "reco: %s\n", reco_status_text(status));
        return 1;
    }

    struct tunnel_config config;
    switch (config_parse(argc, argv, &config)) {
    case CONFIG_OK:
        break;
    case CONFIG_HELP:
        config_usage();
        return 0;
    case CONFIG_ERROR:
        return 2;
    }

    return tunnel_run(&config) < 0 ? 1 : 0;
}
