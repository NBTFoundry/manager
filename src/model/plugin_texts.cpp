// SPDX-License-Identifier: MPL-2.0
#include "nbt/model/plugin_texts.hpp"

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <zlib.h>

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

const size_t kTextMax = 512; // one language's file

uint32_t checksum(const void *data, size_t size) {
    return static_cast<uint32_t>(
        crc32(0, static_cast<const Bytef *>(data), static_cast<uInt>(size)));
}

/* Raw deflate as Python's zipfile writes it (the release's file): default
 * level, a 32 KiB window, no header. The size, or 0. */
size_t pack(const char *text, size_t size, unsigned char *out, size_t room) {
    z_stream z;
    memset(&z, 0, sizeof(z));
    if (deflateInit2(&z, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) != Z_OK) {
        return 0;
    }
    z.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(text));
    z.avail_in = static_cast<uInt>(size);
    z.next_out = out;
    z.avail_out = static_cast<uInt>(room);
    const int result = deflate(&z, Z_FINISH);
    const size_t used = room - z.avail_out;
    deflateEnd(&z);
    return result == Z_STREAM_END ? used : 0;
}

/* Inflates one entry into `out`; its size, or 0. */
size_t unpack(const unsigned char *data, size_t size, char *out, size_t room) {
    z_stream z;
    memset(&z, 0, sizeof(z));
    if (inflateInit2(&z, -15) != Z_OK) {
        return 0;
    }
    z.next_in = const_cast<Bytef *>(data);
    z.avail_in = static_cast<uInt>(size);
    z.next_out = reinterpret_cast<Bytef *>(out);
    z.avail_out = static_cast<uInt>(room);
    const int result = inflate(&z, Z_FINISH);
    const size_t used = room - z.avail_out;
    inflateEnd(&z);
    return result == Z_STREAM_END && z.avail_in == 0 ? used : 0;
}

unsigned get16(const unsigned char *p) {
    return static_cast<unsigned>(p[0] | (p[1] << 8));
}

uint32_t get32(const unsigned char *p) {
    return static_cast<uint32_t>(get16(p)) | (static_cast<uint32_t>(get16(p + 2)) << 16);
}

/* "<digits>=<printable or UTF-8>\n" lines only. */
bool linesValid(const char *text, size_t size) {
    size_t at = 0;
    while (at < size) {
        size_t digits = 0;
        while (at < size && text[at] >= '0' && text[at] <= '9') {
            ++at;
            ++digits;
        }
        if (!digits || at >= size || text[at++] != '=') {
            return false;
        }
        const size_t start = at;
        while (at < size && text[at] != '\n') {
            if (static_cast<unsigned char>(text[at]) < 0x20) {
                return false;
            }
            ++at;
        }
        if (at == start || at >= size) {
            return false;
        }
        ++at;
    }
    return size != 0;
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

// The fields both headers share: version 2.0, no flags, deflated, 1980-01-01.
void common(Writer &w, uint32_t crc, size_t packed, size_t size, size_t nameSize) {
    w.u16(20);
    w.u16(0);
    w.u16(8);
    w.u16(0);      // 00:00:00
    w.u16(0x0021); // 1980-01-01
    w.u32(crc);
    w.u32(static_cast<uint32_t>(packed));
    w.u32(static_cast<uint32_t>(size));
    w.u16(static_cast<unsigned>(nameSize));
    w.u16(0);
}

} // namespace

size_t pluginTexts(const char apps[NBT_SHORTCUTS][NBT_ID_MAX + 1], unsigned char *out,
                   size_t size) {
    const size_t count = sizeof(kLanguages) / sizeof(kLanguages[0]);
    uint32_t crcs[count], offsets[count];
    size_t sizes[count], packedSizes[count];
    Writer w(out, size);
    for (size_t i = 0; i < count; ++i) {
        const Language &l = kLanguages[i];
        char text[kTextMax], name[NBT_ID_MAX + 1];
        unsigned char packed[kTextMax + 64];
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
        packedSizes[i] = pack(text, sizes[i], packed, sizeof(packed));
        if (!packedSizes[i]) {
            return 0;
        }
        crcs[i] = checksum(text, sizes[i]);
        offsets[i] = static_cast<uint32_t>(w.used());
        w.u32(0x04034B50u);
        common(w, crcs[i], packedSizes[i], sizes[i], static_cast<size_t>(fileSize));
        w.bytes(file, static_cast<size_t>(fileSize));
        w.bytes(packed, packedSizes[i]);
    }
    const uint32_t directory = static_cast<uint32_t>(w.used());
    for (size_t i = 0; i < count; ++i) {
        char file[16];
        const int fileSize = snprintf(file, sizeof(file), "%s.txt", kLanguages[i].file);
        w.u32(0x02014B50u);
        w.u16(0x0314); // made by: Unix, 2.0
        common(w, crcs[i], packedSizes[i], sizes[i], static_cast<size_t>(fileSize));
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

bool pluginTextsValid(const unsigned char *data, size_t size) {
    const size_t count = sizeof(kLanguages) / sizeof(kLanguages[0]);
    if (size < 22 || size > kPluginTextsMax) {
        return false;
    }
    const unsigned char *end = data + size - 22; // no comment: the record ends the file
    if (get32(end) != 0x06054B50u || get16(end + 4) || get16(end + 6) || get16(end + 8) != count ||
        get16(end + 10) != count || get16(end + 20)) {
        return false;
    }
    size_t at = get32(end + 16);
    const size_t directoryEnd = at + get32(end + 12);
    if (directoryEnd != size - 22) {
        return false;
    }
    for (size_t i = 0; i < count; ++i) {
        char file[16], text[kTextMax];
        const int fileSize = snprintf(file, sizeof(file), "%s.txt", kLanguages[i].file);
        if (at + 46 + static_cast<size_t>(fileSize) > directoryEnd) {
            return false;
        }
        const unsigned char *c = data + at;
        const size_t nameSize = get16(c + 28), local = get32(c + 42);
        if (get32(c) != 0x02014B50u || get16(c + 10) != 8 ||
            nameSize != static_cast<size_t>(fileSize) || get16(c + 30) || get16(c + 32) ||
            memcmp(c + 46, file, nameSize) || local + 30 + nameSize > size) {
            return false;
        }
        const unsigned char *l = data + local;
        const size_t packed = get32(l + 18), plain = get32(l + 22);
        if (get32(l) != 0x04034B50u || get16(l + 6) || get16(l + 8) != 8 ||
            get32(l + 14) != get32(c + 16) || packed != get32(c + 20) || plain != get32(c + 24) ||
            get16(l + 26) != nameSize || get16(l + 28) || memcmp(l + 30, file, nameSize) ||
            local + 30 + nameSize + packed > size || plain > sizeof(text)) {
            return false;
        }
        const size_t used = unpack(l + 30 + nameSize, packed, text, sizeof(text));
        if (used != plain || checksum(text, used) != get32(l + 14) || !linesValid(text, used)) {
            return false;
        }
        at += 46 + nameSize;
    }
    return at == directoryEnd;
}

} // namespace model
} // namespace nbt
