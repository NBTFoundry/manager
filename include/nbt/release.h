// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_RELEASE_H
#define NBT_RELEASE_H

#include "nbt/bridge.h"

#include <stdint.h>
#include <sys/types.h>

/* NBTRLS1: the eight fixed roles. NBTRLS2: and capture_lib. NBTRLS3: the eight
 * fixed roles, then up to eight named components. NBTRLS4: NBTRLS3 with every
 * component zstd compressed (docs/manager-release.md). */
#define NBT_RELEASE_FORMAT_MAX 4u
#define NBT_RELEASE_V1_COMPONENTS 8
#define NBT_RELEASE_V2_COMPONENTS 9
#define NBT_RELEASE_MAX_COMPONENTS 16
#define NBT_RELEASE_NAME_MAX 24
#define NBT_RELEASE_MANIFEST_MAX 4096u
#define NBT_RELEASE_PAYLOAD_MAX (128u * 1024u * 1024u)

typedef struct {
    uint64_t size;            /* decompressed */
    off_t offset;             /* where its stored bytes start in the file */
    uint64_t stored_size;     /* its bytes in the file (size when not compressed) */
    unsigned char sha256[32]; /* of the decompressed bytes */
    char name[NBT_RELEASE_NAME_MAX + 1];
} nbt_release_component;

typedef struct {
    char version[49];
    char compatibility[49];
    uint64_t sequence;
    uint8_t format_version;
    uint8_t compression; /* NBT_COMPRESSION_* (nbt/package.h) */
    uint8_t component_count;
    nbt_bridge_provider bridge;
    unsigned char sha256[32];
    nbt_release_component components[NBT_RELEASE_MAX_COMPONENTS];
} nbt_release;

/* Fixed component order is part of the format, never a destination path. The
 * index of the component named `name` in a verified release, or -1. */
int nbt_release_find(const nbt_release *release, const char *name);
/* The size of the named component, 0 when the release has none. */
static inline uint64_t nbt_release_named_size(const nbt_release *release, const char *name) {
    const int index = nbt_release_find(release, name);
    return index < 0 ? 0 : release->components[index].size;
}
/* Named components this manager knows: the input-capture shim, nbt-runner. */
#define NBT_RELEASE_CAPTURE_NAME "capture_lib"
#define NBT_RELEASE_RUNNER_NAME "runner"
#ifdef __cplusplus
extern "C"
#endif
    int nbt_release_verify(int fd, int manager_key_fd, const char *compatibility, nbt_release *out,
                           char *error, unsigned error_size);

/* Copy one previously verified component to a new, empty regular file.
 * The caller obtains the output descriptor through path policy and removes
 * the untrusted partial file after any error. The caller owns both descriptors. */
int nbt_release_copy_component(int fd, const nbt_release *verified, unsigned index, int output_fd,
                               char *error, unsigned error_size);
/* The same into `buffer`, which must hold exactly the component's size. */
int nbt_release_read_component(int fd, const nbt_release *verified, unsigned index,
                               unsigned char *buffer, uint64_t size);

#endif
