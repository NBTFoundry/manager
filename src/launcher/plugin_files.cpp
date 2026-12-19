// SPDX-License-Identifier: MPL-2.0
#include "nbt/launcher/plugin_files.hpp"

#include "nbt/log.h"
#include "nbt/manager_settings.h"
#include "nbt/util.h"

#include <errno.h>
#include <fcntl.h>
#include <openssl/sha.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

namespace nbt {
namespace launcher {
namespace {

/* Read-only comparison of one live plugin file, before anything is made
 * writable (nbt_hmi_check refuses a read-only partition). */
bool liveFileMatches(const char *hmiRoot, unsigned index, const nbt_release_component &component) {
    char path[NBT_PATH_MAX];
    unsigned char data[8192], digest[32];
    struct stat st;
    SHA256_CTX sha;
    uint64_t used = 0;
    if (snprintf(path, sizeof(path), "%s/Plugins/NbtManager/%s", hmiRoot, nbt_hmi_name(index)) >=
        static_cast<int>(sizeof(path))) {
        return false;
    }
    struct stat link;
    if (lstat(path, &link) || !S_ISREG(link.st_mode)) { // no O_NOFOLLOW on QNX 6.5
        return false;
    }
    const int fd = open(path, O_RDONLY);
    if (fd < 0) {
        return false;
    }
    bool ok = !fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_dev == link.st_dev &&
              st.st_ino == link.st_ino && static_cast<uint64_t>(st.st_size) == component.size;
    SHA256_Init(&sha);
    while (ok && used < component.size) {
        const ssize_t n = read(fd, data, sizeof(data));
        if (n < 0 && errno == EINTR) {
            continue;
        }
        ok = n > 0;
        if (ok) {
            SHA256_Update(&sha, data, static_cast<size_t>(n));
            used += static_cast<uint64_t>(n);
        }
    }
    close(fd);
    SHA256_Final(digest, &sha);
    return ok && used == component.size && nbt_constant_equal(digest, component.sha256, 32);
}

/* NbtManager.xml with App Manager in iDrive's main menu when that is applied,
 * else the release's own (size 0). */
void mainMenuXml(nbt_fs *fs, int releaseFd, const nbt_release &release, PluginFiles &files) {
    files.xmlSize = 0;
    if (!nbt_manager_main_menu_applied(fs)) {
        return;
    }
    const uint64_t length = release.components[NBT_HMI_XML + 3].size;
    if (length > sizeof(files.release) ||
        nbt_release_read_component(releaseFd, &release, NBT_HMI_XML + 3, files.release, length)) {
        nbt_logf("main menu entry: the release's NbtManager.xml could not be read; kept as is");
        return;
    }
    files.xmlSize = model::pluginXmlMainMenu(
        reinterpret_cast<const char *>(files.release), static_cast<size_t>(length),
        reinterpret_cast<char *>(files.xml), sizeof(files.xml));
    if (!files.xmlSize) {
        nbt_logf("main menu entry: this release's NbtManager.xml has no place for it; kept as is");
    }
}

} // namespace

void pluginFilesRead(nbt_fs *fs, int releaseFd, const nbt_release &release, PluginFiles &files) {
    // The texts only once they passed their check (nbt/model/plugin_texts.hpp).
    files.textsSize = nbt_manager_shortcut_texts(fs, files.texts, sizeof(files.texts));
    mainMenuXml(fs, releaseFd, release, files);
}

bool pluginFilesCurrent(const char *hmiRoot, const nbt_release &release, const PluginFiles &files) {
    char old[NBT_PATH_MAX];
    struct stat st;
    if (snprintf(old, sizeof(old), "%s/Plugins/.NbtManager.old", hmiRoot) >=
            static_cast<int>(sizeof(old)) ||
        !lstat(old, &st) || errno != ENOENT) {
        return false;
    }
    for (unsigned i = 0; i < NBT_HMI_FILES; ++i) {
        nbt_release_component file = release.components[i + 3];
        const unsigned char *own = i == NBT_HMI_TEXTS ? files.texts
                                   : i == NBT_HMI_XML ? files.xml
                                                      : NULL;
        const size_t ownSize = i == NBT_HMI_TEXTS ? files.textsSize
                               : i == NBT_HMI_XML ? files.xmlSize
                                                  : 0;
        if (ownSize) {
            file.size = ownSize;
            SHA256(own, ownSize, file.sha256);
        }
        if (!liveFileMatches(hmiRoot, i, file)) {
            return false;
        }
    }
    return true;
}

} // namespace launcher
} // namespace nbt
