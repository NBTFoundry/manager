// SPDX-License-Identifier: MPL-2.0
// nbt_firewall_app_find (nbt/firewall.h): an application's rule read back, for diagnostics.
#include "nbt/firewall.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

#if defined(NBT_ENTRYNAV2)
/* firewall_linux.cpp */
#elif defined(__QNX__)
#include <fcntl.h>
#include <net/if.h>
#include <net/pfvar.h>
#include <netinet/in.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

static int find_rule(int fd, const char *label, const char *interface_name, uint16_t port,
                     unsigned *index, unsigned *count) {
    struct pfioc_rule pr;
    memset(&pr, 0, sizeof(pr));
    pr.rule.action = PF_PASS; /* the main filter ruleset */
    if (ioctl(fd, DIOCGETRULES, &pr)) {
        return -1;
    }
    const uint32_t ticket = pr.ticket;
    *count = pr.nr;
    for (uint32_t i = 0; i < *count; ++i) {
        memset(&pr, 0, sizeof(pr));
        pr.rule.action = PF_PASS;
        pr.ticket = ticket;
        pr.nr = i;
        if (ioctl(fd, DIOCGETRULE, &pr)) {
            return -1;
        }
        if (!strncmp(pr.rule.label, label, sizeof(pr.rule.label)) &&
            !strncmp(pr.rule.ifname, interface_name, sizeof(pr.rule.ifname)) &&
            pr.rule.dst.port_op == PF_OP_EQ && pr.rule.dst.port[0] == htons(port)) {
            *index = i;
            return 1;
        }
    }
    return 0;
}

int nbt_firewall_app_find(const char *app, const char *interface_name, uint16_t port,
                          unsigned *index, unsigned *count, int *running) {
    char label[PF_RULE_LABEL_SIZE];
    const int n = app ? snprintf(label, sizeof(label), "nbt-app-%s", app) : -1;
    if (!app || !*app || n < 0 || (size_t)n >= sizeof(label) || !interface_name ||
        !*interface_name || !port || !index || !count || !running) {
        errno = EINVAL;
        return -1;
    }
    *index = *count = 0;
    *running = -1;
    const int fd = open("/dev/pf", O_RDONLY);
    if (fd < 0) {
        return -1;
    }
    struct pf_status status;
    memset(&status, 0, sizeof(status));
    if (!ioctl(fd, DIOCGETSTATUS, &status)) {
        *running = status.running ? 1 : 0;
    }
    const int result = find_rule(fd, label, interface_name, port, index, count);
    const int saved = errno;
    close(fd);
    errno = saved;
    return result;
}

#else

int nbt_firewall_app_find(const char *app, const char *interface_name, uint16_t port,
                          unsigned *index, unsigned *count, int *running) {
    if (!app || !*app || !interface_name || !*interface_name || !port || !index || !count ||
        !running) {
        errno = EINVAL;
        return -1;
    }
#ifdef NBT_TESTING
    *index = 0;
    *count = 1;
    *running = 1;
    return 1;
#else
    *index = *count = 0;
    *running = -1;
    errno = ENOSYS;
    return -1;
#endif
}

#endif
