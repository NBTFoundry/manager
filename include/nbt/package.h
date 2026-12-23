// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PACKAGE_H
#define NBT_PACKAGE_H

#include "nbt/bridge.h"
#include "nbt/settings.h"

#include <stdint.h>
#include <sys/types.h>

#define NBT_MANIFEST_MAX 2048u
#define NBT_PAYLOAD_MAX (64u * 1024u * 1024u)
#define NBT_SIGNATURE_SIZE 384u
#define NBT_ID_MAX 48u
#define NBT_VERSION_MAX 48u
/* Information for people, shown before an install (PROTOCOL.md, "Package
 * information"): "property=<label>|<value>" lines, then "text=<line>" lines. */
#define NBT_PACKAGE_PROPERTIES_MAX 8u
#define NBT_PACKAGE_PROPERTY_LABEL_MAX 24u
#define NBT_PACKAGE_PROPERTY_VALUE_MAX 64u
#define NBT_PACKAGE_TEXT_LINES_MAX 20u
#define NBT_PACKAGE_TEXT_LINE_MAX 120u
/* How a payload is stored in its file: NBTMGR1 and NBTRLS1-3 as is, NBTMGR2
 * and NBTRLS4 as one zstd frame each (PROTOCOL.md "Compressed packages"), its
 * window at most 2^NBT_ZSTD_WINDOW_LOG_MAX bytes. A file whose format number
 * is above these needs a newer NBT Manager. */
#define NBT_COMPRESSION_NONE 0u
#define NBT_COMPRESSION_ZSTD 1u
#define NBT_ZSTD_WINDOW_LOG_MAX 23
#define NBT_PACKAGE_FORMAT_MAX 2u
#define NBT_NEWER_MANAGER "needs a newer NBT Manager"
/* A package of a unit this one runs nothing of. */
#define NBT_OTHER_UNIT "is for another head unit"
/* Asset files (NBTMGR2 only; PROTOCOL.md "Assets"): a POSIX ustar archive, one
 * zstd frame after the executable's, extracted next to it in
 * apps/<app>/assets. At most NBT_ASSETS_MAX entries and NBT_ASSETS_SIZE_MAX
 * bytes of archive; a path has at most NBT_ASSET_DEPTH_MAX names of 1-64
 * characters [A-Za-z0-9._+-], none starting with a dot. */
#define NBT_ASSETS_MAX 4096u
#define NBT_ASSETS_SIZE_MAX (256u * 1024u * 1024u)
#define NBT_ASSET_PATH_MAX 160u
#define NBT_ASSET_NAME_MAX 64u
#define NBT_ASSET_DEPTH_MAX 8u

typedef struct {
    char app[NBT_ID_MAX + 1];
    char package_id[33];
    char version[NBT_VERSION_MAX + 1];
    char compatibility[NBT_ID_MAX + 1];
    uint64_t sequence;
    /* The executable: its size and SHA-256 once decompressed. */
    uint64_t payload_size;
    unsigned char payload_hash[32];
    unsigned char package_hash[32];
    /* Where the payload starts in the file, how many bytes it takes there and
     * how they are stored (NBT_COMPRESSION_*; NONE: stored_size ==
     * payload_size). stored_hash is the SHA-256 of those bytes. */
    off_t payload_offset;
    uint64_t stored_size;
    unsigned char stored_hash[32];
    uint8_t format; /* 1 or 2: NBTMGR1, NBTMGR2 */
    uint8_t compression;
    /* The executable's bytes at the start of the payload: stored_size, or less
     * when the asset archive follows it, assets_size bytes once decompressed
     * (0: no assets), its SHA-256 assets_hash. */
    uint64_t executable_stored;
    uint64_t assets_size;
    unsigned char assets_hash[32];
    /* Optional "setting=" lines after sha256 (see nbt/settings.h). */
    nbt_settings settings;
    nbt_bridge_requirement bridge;
    /* How many "property=" and "text=" lines follow the settings (checked,
     * not kept: the car shows none of them). */
    unsigned properties;
    unsigned text_lines;
} nbt_package;

/* Reads the application id a package declares, without checking its
 * signature: only to choose which provisioned application (profile and keys)
 * to verify it against with nbt_package_verify. The header, lengths and the
 * whole manifest must be well formed. Returns 0 or -1. */
int nbt_package_peek_app(int fd, char app[NBT_ID_MAX + 1]);
/* The same for a package whose file is still being written: the application
 * and version its manifest declares, once the header and the manifest's first
 * lines are there. An NBT Manager release gives "manager" and no version.
 * Only to name what arrives: nothing is checked against a signature or the
 * file's length. Returns 0, or -1 (not there yet, or no package). */
int nbt_package_peek_arriving(int fd, char app[NBT_ID_MAX + 1], char version[NBT_VERSION_MAX + 1]);
/* fd must be a seekable, regular file. The caller retains ownership of fd. */
int nbt_package_verify(int fd, int public_key_fd, const char *app_id, const char *compatibility,
                       nbt_package *out, char *error, unsigned error_size);
/* Writes the executable of a package verified with nbt_package_verify to
 * output_fd (decompressed), checking its size and digest again. `progress`,
 * when set, is told the stored bytes read so far. 0 or -1. */
int nbt_package_copy_payload(int fd, const nbt_package *verified, int output_fd,
                             void (*progress)(void *context, uint64_t stored_done), void *context);
/* Extracts the asset archive of a package verified with nbt_package_verify
 * into `dir`, a new folder (mode 0700) whose parent exists: regular files 0600
 * (0700 when the archive marks them executable) and folders 0700, nothing
 * else; the archive's digest checked again. `progress` as for
 * nbt_package_copy_payload, told the stored bytes of the whole payload read so
 * far. 0 (also for a package without assets: nothing created) or -1; what was
 * created then stays for the caller to remove. */
int nbt_package_copy_assets(int fd, const nbt_package *verified, const char *dir,
                            void (*progress)(void *context, uint64_t stored_done), void *context);
#endif
