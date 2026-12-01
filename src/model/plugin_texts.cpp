// SPDX-License-Identifier: MPL-2.0
#include "nbt/model/plugin_texts.hpp"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace nbt {
namespace model {
namespace {

struct Language {
    const char *file, *name, *shortcut; // "App shortcut", as Settings names it (gui text)
};

const Language kLanguages[] = {
    {"de", "Deutsch", "App-Kurzbefehl"},
    {"en-UK", "English (UK)", "App shortcut"},
    {"en-US", "English (US)", "App shortcut"},
    {"es-ES", "Espanol", "Acceso directo"},
    {"es-US", "Espanol (US)", "Acceso directo"},
    {"fr-FR", "Francais", "Raccourci appli"},
    {"fr-CA", "Francais (CA)", "Raccourci appli"},
    {"it", "Italiano", "Scorciatoia app"},
    {"pt", "Portugues", "Atalho de app"},
    {"ru", "Russian", "App shortcut"}, // as NBT-AAD's Russian entries
};

uint32_t crc32(const unsigned char *data, size_t size) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
}

class Writer {
public:
    Writer(unsigned char *out, size_t size) : out_(out), size_(size), used_(0), ok_(true) {
    }
    void u16(unsigned value) {
        byte(value & 0xFF);
        byte((value >> 8) & 0xFF);
    }
    void u32(uint32_t value) {
        u16(value & 0xFFFF);
        u16(value >> 16);
    }
    void bytes(const void *data, size_t size) {
        for (size_t i = 0; i < size; ++i) {
            byte(static_cast<const unsigned char *>(data)[i]);
        }
    }
    size_t used() const {
        return used_;
    }
    bool ok() const {
        return ok_;
    }

private:
    void byte(unsigned value) {
        if (used_ < size_) {
            out_[used_++] = static_cast<unsigned char>(value);
        } else {
            ok_ = false;
        }
    }
    unsigned char *out_;
    size_t size_, used_;
    bool ok_;
};

// The fields both headers share: version 2.0, no flags, stored, 1980-01-01.
void common(Writer &w, uint32_t crc, size_t size, size_t nameSize) {
    w.u16(20);
    w.u16(0);
    w.u16(0);
    w.u16(0);      // 00:00:00
    w.u16(0x0021); // 1980-01-01
    w.u32(crc);
    w.u32(static_cast<uint32_t>(size));
    w.u32(static_cast<uint32_t>(size));
    w.u16(static_cast<unsigned>(nameSize));
    w.u16(0);
}

} // namespace

void pluginTextsName(const char *app, char *out, size_t size) {
    size_t n = 0;
    bool start = true;
    for (const char *c = app; *c && n + 1 < size; ++c) {
        if (*c == '-' || *c == '_' || *c == '.') {
            out[n++] = ' ';
            start = true;
            continue;
        }
        out[n++] = start && *c >= 'a' && *c <= 'z' ? static_cast<char>(*c - 'a' + 'A') : *c;
        start = false;
    }
    if (size) {
        out[n] = 0;
    }
}

size_t pluginTexts(const char apps[NBT_SHORTCUTS][NBT_ID_MAX + 1], unsigned char *out,
                   size_t size) {
    const size_t count = sizeof(kLanguages) / sizeof(kLanguages[0]);
    uint32_t crcs[count], offsets[count];
    size_t sizes[count];
    Writer w(out, size);
    for (size_t i = 0; i < count; ++i) {
        const Language &l = kLanguages[i];
        char text[512], name[NBT_ID_MAX + 1];
        int n = snprintf(text, sizeof(text), "100000=%s\n1=App Manager\n", l.name);
        for (unsigned s = 0; s < NBT_SHORTCUTS && n > 0; ++s) {
            pluginTextsName(apps[s], name, sizeof(name));
            const size_t at = static_cast<size_t>(n);
            n += name[0] ? snprintf(text + at, sizeof(text) - at, "%u=%s\n", s + 2, name)
                         : snprintf(text + at, sizeof(text) - at, "%u=%s %u\n", s + 2, l.shortcut,
                                    s + 1);
        }
        if (n <= 0 || static_cast<size_t>(n) >= sizeof(text)) {
            return 0;
        }
        char file[16];
        const int fileSize = snprintf(file, sizeof(file), "%s.txt", l.file);
        sizes[i] = static_cast<size_t>(n);
        crcs[i] = crc32(reinterpret_cast<const unsigned char *>(text), sizes[i]);
        offsets[i] = static_cast<uint32_t>(w.used());
        w.u32(0x04034B50u);
        common(w, crcs[i], sizes[i], static_cast<size_t>(fileSize));
        w.bytes(file, static_cast<size_t>(fileSize));
        w.bytes(text, sizes[i]);
    }
    const uint32_t directory = static_cast<uint32_t>(w.used());
    for (size_t i = 0; i < count; ++i) {
        char file[16];
        const int fileSize = snprintf(file, sizeof(file), "%s.txt", kLanguages[i].file);
        w.u32(0x02014B50u);
        w.u16(0x0314); // made by: Unix, 2.0
        common(w, crcs[i], sizes[i], static_cast<size_t>(fileSize));
        w.u16(0);                                    // comment
        w.u16(0);                                    // disk
        w.u16(0);                                    // internal attributes
        w.u32(static_cast<uint32_t>(0100644) << 16); // a regular file, rw-r--r--
        w.u32(offsets[i]);
        w.bytes(file, static_cast<size_t>(fileSize));
    }
    const uint32_t end = static_cast<uint32_t>(w.used());
    w.u32(0x06054B50u);
    w.u16(0);
    w.u16(0);
    w.u16(static_cast<unsigned>(count));
    w.u16(static_cast<unsigned>(count));
    w.u32(end - directory);
    w.u32(directory);
    w.u16(0);
    return w.ok() ? w.used() : 0;
}

} // namespace model
} // namespace nbt
