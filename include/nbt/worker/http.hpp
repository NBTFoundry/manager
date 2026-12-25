// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_WORKER_HTTP_HPP
#define NBT_WORKER_HTTP_HPP
#include "nbt/core/span.hpp"
#include <stdint.h>
namespace nbt {
namespace worker {
namespace http {
static const size_t kHeaderMax = 8192;
static const uint64_t kBodyMax = UINT64_C(64) * 1024 * 1024 + 4096;
// A file for an application's folder (`/v1/files/data`): up to 1 GiB.
static const uint64_t kFilesBodyMax = UINT64_C(1024) * 1024 * 1024 + 4096;
enum Method { Get, Post };
enum Route {
    Nonce,
    Apps,
    SettingsRead,
    SettingsSet,
    Wake,
    Pair,
    Upload,
    Remove,
    Status,
    LogsApp,
    LogsSystem,
    LogsClear,
    LogsManager,
    FilesList,
    FilesPut,
    FilesData,
    FilesRemove,
    Autostart,
    Manager,
    CrashesList,
    CrashesRead,
    CrashesClear,
    Keys,
    KeysAdd,
    KeysRemove,
    Companion,
    CompanionEvent,
    SelfTest, // GET /v1/selftest: the last self test's report (docs/self-test.md)
    AppIcon,  // POST /v1/apps/icon: installed app icon at an exact sequence
    Theme,    // GET /v1/theme: the theme the car shows (nbt/model/theme.hpp)
    Reader    // POST /v1/reader: a paired phone's key for one page (phone_reader.cpp)
};
inline uint64_t bodyMax(Route route) {
    return route == FilesData ? kFilesBodyMax : kBodyMax;
}
/* Routes whose body is streamed to a file rather than read into memory. */
inline bool streamed(Route route) {
    return route == Upload || route == FilesData;
}
enum ParseResult { Invalid = -1, Incomplete = 0, Complete = 1 };
struct Request {
    Request() {
        clear();
    }
    void clear();
    Method method;
    Route route;
    char host[128];
    char keyId[65];
    char nonce[65];
    char signature[145];
    char contentType[96];
    uint64_t contentLength;
    size_t headerSize;
    bool hasLength;
};
const char *path(Route route);
bool routeForPath(const char *value, Route &route);
bool authValue(const char *name, const unsigned char *value, size_t size, Request &request,
               unsigned &bit);
ParseResult parseRequest(core::Span<const uint8_t> data, Request *request);
} // namespace http
} // namespace worker
} // namespace nbt
#endif
