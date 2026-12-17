// SPDX-License-Identifier: MPL-2.0
/* Compact stack-only FIPS 180-4 SHA-256 for verifying libhmiplugin.so inside
 * plugin/ without OpenSSL or heap allocation. */
#include "nbt/gui/speedlock_bypass.hpp"

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <sys/stat.h>
#include <unistd.h>

namespace nbt {
namespace gui {
namespace {

struct Sha256 {
    uint32_t h[8];
    uint64_t total;
    uint8_t buf[64];
    size_t len;
};

inline uint32_t rotr32(uint32_t x, unsigned n) {
    return (x >> n) | (x << (32u - n));
}

void sha256Block(Sha256 &ctx, const uint8_t block[64]) {
    static const uint32_t k[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u,
        0xab1c5ed5u, 0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu,
        0x9bdc06a7u, 0xc19bf174u, 0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu,
        0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau, 0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
        0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u, 0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu,
        0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u, 0xa2bfe8a1u, 0xa81a664bu,
        0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u, 0x19a4c116u,
        0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u,
        0xc67178f2u,
    };
    uint32_t w[64];
    for (size_t i = 0; i < 16; ++i) {
        w[i] = (static_cast<uint32_t>(block[i * 4]) << 24) |
               (static_cast<uint32_t>(block[i * 4 + 1]) << 16) |
               (static_cast<uint32_t>(block[i * 4 + 2]) << 8) |
               static_cast<uint32_t>(block[i * 4 + 3]);
    }
    for (size_t i = 16; i < 64; ++i) {
        const uint32_t s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
        const uint32_t s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = ctx.h[0], b = ctx.h[1], c = ctx.h[2], d = ctx.h[3];
    uint32_t e = ctx.h[4], f = ctx.h[5], g = ctx.h[6], h = ctx.h[7];
    for (size_t i = 0; i < 64; ++i) {
        const uint32_t s1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
        const uint32_t ch = (e & f) ^ ((~e) & g);
        const uint32_t t1 = h + s1 + ch + k[i] + w[i];
        const uint32_t s0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
        const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        const uint32_t t2 = s0 + maj;
        h = g;
        g = f;
        f = e;
        e = d + t1;
        d = c;
        c = b;
        b = a;
        a = t1 + t2;
    }
    ctx.h[0] += a;
    ctx.h[1] += b;
    ctx.h[2] += c;
    ctx.h[3] += d;
    ctx.h[4] += e;
    ctx.h[5] += f;
    ctx.h[6] += g;
    ctx.h[7] += h;
}

void sha256Init(Sha256 &ctx) {
    ctx.h[0] = 0x6a09e667u;
    ctx.h[1] = 0xbb67ae85u;
    ctx.h[2] = 0x3c6ef372u;
    ctx.h[3] = 0xa54ff53au;
    ctx.h[4] = 0x510e527fu;
    ctx.h[5] = 0x9b05688cu;
    ctx.h[6] = 0x1f83d9abu;
    ctx.h[7] = 0x5be0cd19u;
    ctx.total = 0;
    ctx.len = 0;
}

void sha256Update(Sha256 &ctx, const uint8_t *data, size_t n) {
    ctx.total += n;
    size_t i = 0;
    if (ctx.len) {
        while (i < n && ctx.len < 64) {
            ctx.buf[ctx.len++] = data[i++];
        }
        if (ctx.len == 64) {
            sha256Block(ctx, ctx.buf);
            ctx.len = 0;
        }
    }
    while (i + 64 <= n) {
        sha256Block(ctx, data + i);
        i += 64;
    }
    while (i < n) {
        ctx.buf[ctx.len++] = data[i++];
    }
}

void sha256FinalHex(Sha256 &ctx, char hex[65]) {
    const uint64_t bits = ctx.total * 8u;
    ctx.buf[ctx.len++] = 0x80u;
    if (ctx.len > 56) {
        while (ctx.len < 64) {
            ctx.buf[ctx.len++] = 0;
        }
        sha256Block(ctx, ctx.buf);
        ctx.len = 0;
    }
    while (ctx.len < 56) {
        ctx.buf[ctx.len++] = 0;
    }
    for (int i = 7; i >= 0; --i) {
        ctx.buf[ctx.len++] = static_cast<uint8_t>((bits >> (i * 8)) & 0xffu);
    }
    sha256Block(ctx, ctx.buf);
    static const char kHex[] = "0123456789abcdef";
    for (size_t i = 0; i < 8; ++i) {
        for (int j = 7; j >= 0; --j) {
            hex[i * 8 + static_cast<size_t>(7 - j)] = kHex[(ctx.h[i] >> (j * 4)) & 0xfu];
        }
    }
    hex[64] = 0;
}

} // namespace

bool speedlockFileSha256(const char *path, char hexDigest[65], size_t maxBytes,
                         uint64_t *fileSizeOut) {
    if (!path || !hexDigest) {
        return false;
    }
    const int fd = open(path, O_RDONLY);
    if (fd < 0) {
        return false;
    }
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0) {
        close(fd);
        return false;
    }
    if (fileSizeOut) {
        *fileSizeOut = static_cast<uint64_t>(st.st_size);
    }
    Sha256 ctx;
    sha256Init(ctx);
    uint8_t buf[1024];
    size_t remaining = maxBytes;
    for (;;) {
        size_t want = sizeof(buf);
        if (maxBytes != 0) {
            if (remaining == 0) {
                break;
            }
            if (want > remaining) {
                want = remaining;
            }
        }
        const ssize_t n = read(fd, buf, want);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n < 0) {
            close(fd);
            return false;
        }
        if (n == 0) {
            break;
        }
        sha256Update(ctx, buf, static_cast<size_t>(n));
        if (maxBytes != 0) {
            remaining -= static_cast<size_t>(n);
        }
    }
    if (close(fd) != 0) {
        return false;
    }
    sha256FinalHex(ctx, hexDigest);
    return true;
}

} // namespace gui
} // namespace nbt
