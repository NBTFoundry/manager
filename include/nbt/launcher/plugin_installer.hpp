// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_LAUNCHER_PLUGIN_INSTALLER_HPP
#define NBT_LAUNCHER_PLUGIN_INSTALLER_HPP

#include "nbt/core/status.hpp"
#include "nbt/fs.h"
#include "nbt/release.h"

#include <stddef.h>

namespace nbt {
namespace launcher {

class ReleaseVerifier {
public:
    virtual ~ReleaseVerifier() {
    }
    virtual core::Status verify(int releaseFd, int keyFd, const char *compat, nbt_release &release,
                                char *error, unsigned errorSize) = 0;
};

class RealReleaseVerifier : public ReleaseVerifier {
public:
    core::Status verify(int releaseFd, int keyFd, const char *compat, nbt_release &release,
                        char *error, unsigned errorSize) override;
};

class PluginInstaller {
public:
    explicit PluginInstaller(ReleaseVerifier &verifier)
        : verifier_(verifier), texts_(NULL), xml_(NULL) {
    }
    /* The text database to keep and install instead of the release's
     * (NBT_HMI_TEXTS: the App shortcut entries' names); the release's when
     * not set. `data` must outlive the installer's calls. */
    void setTexts(const unsigned char *data, size_t size);
    /* The same for NbtManager.xml (NBT_HMI_XML: App Manager in the main menu,
     * nbt/model/main_menu.hpp). */
    void setXml(const unsigned char *data, size_t size);

    core::Status preflight(nbt_hmi_fs &hmi, int releaseFd, int keyFd, const char *compat,
                           const unsigned char digest[32], char *error, unsigned errorSize);
    core::Status install(nbt_hmi_fs &hmi, int releaseFd, int keyFd, const char *compat,
                         const unsigned char digest[32], char *error, unsigned errorSize);
    /* Brings the live plugin to this release: nothing when it matches, a
     * folder swap when it differs, a first registration when it is missing. */
    core::Status refresh(nbt_hmi_fs &hmi, int releaseFd, int keyFd, const char *compat,
                         const unsigned char digest[32], bool &changed, char *error,
                         unsigned errorSize);

private:
    core::Status writeTemporary(nbt_hmi_fs &hmi, int releaseFd, const nbt_release &release,
                                char *error, unsigned errorSize);
    /* What each live file must be: the release's components, the texts set. */
    void expected(const nbt_release &release, nbt_release_component files[NBT_HMI_FILES]) const;

    ReleaseVerifier &verifier_;
    const unsigned char *texts_;
    size_t textsSize_;
    unsigned char textsSha_[32];
    const unsigned char *xml_;
    size_t xmlSize_;
    unsigned char xmlSha_[32];
};

} // namespace launcher
} // namespace nbt

#endif
