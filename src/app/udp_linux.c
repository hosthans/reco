#include "udp.h"

#include <errno.h>

int udp_open(uint16_t port) {
    /*
     * TODO step 1
     *   socket()  AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC
     *   bind()    INADDR_ANY and htons(port)
     * Close the socket again if bind() fails.
     * Read: man 7 udp, man 7 ip
     */
    (void)port;
    return -ENOSYS;
}
