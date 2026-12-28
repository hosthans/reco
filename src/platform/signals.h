#ifndef RECO_PLATFORM_SIGNALS_H
#define RECO_PLATFORM_SIGNALS_H

#include <stdbool.h>

int signal_open(void);

bool signal_read(int fd);

void signal_close(int fd);

#endif
