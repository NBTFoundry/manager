/* SPDX-License-Identifier: MPL-2.0 */
/* The ARM QNX 6.5 VM only (make vm-manager-test): its QEMU "virt" startup
 * describes no CPU caches, so libcam's cache_init() fails ("xpt_configure:
 * Unable to initialize cache") and no devb-* driver starts, devb-ram for the
 * test's qnx6 RAM disk included. Preloaded into devb-ram there: no cache
 * operations (QEMU's memory is coherent). The x86 VM and the unit never take it. */
#include <string.h>
#include <sys/cache.h>

int cache_init(int flags, struct cache_ctrl *cinfo, const char *dllname) {
    (void)flags;
    (void)dllname;
    memset(cinfo, 0, sizeof(*cinfo));
    cinfo->cache_line_size = 64;
    cinfo->flags = __CACHE_FLUSH_NOP | __CACHE_INVAL_NOP;
    cinfo->fd = -1;
    return 0;
}

int cache_fini(struct cache_ctrl *cinfo) {
    (void)cinfo;
    return 0;
}
