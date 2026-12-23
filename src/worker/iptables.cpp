// SPDX-License-Identifier: MPL-2.0
#include "nbt/worker/iptables.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>

namespace nbt {
namespace worker {
namespace iptables {
namespace {

const char kNewChain[] = "-N ", kAppend[] = "-A ";

/* The text being written; full: more than `size` was needed. */
struct Text {
    char *out;
    size_t size, used;
    bool full;

    Text(char *to, size_t capacity) : out(to), size(capacity), used(0), full(!capacity) {
        if (size) {
            out[0] = 0;
        }
    }
    void add(const char *format, ...) __attribute__((format(printf, 2, 3))) {
        va_list args;
        va_start(args, format);
        const int n = full ? -1 : vsnprintf(out + used, size - used, format, args);
        va_end(args);
        full = n < 0 || static_cast<size_t>(n) >= size - used;
        used += full ? 0 : static_cast<size_t>(n);
    }
    int length() const {
        return full ? -1 : static_cast<int>(used);
    }
};

/* The next line of `at`, without its end; false after the last. */
bool nextLine(const char *&at, const char *&line, size_t &length) {
    if (!at || !*at) {
        return false;
    }
    line = at;
    const char *end = strchr(at, '\n');
    length = end ? static_cast<size_t>(end - at) : strlen(at);
    at = end ? end + 1 : at + length;
    return true;
}

bool same(const char *line, size_t length, const char *text) {
    return strlen(text) == length && !memcmp(line, text, length);
}

void ruleText(const char *chain, const Rule &rule, char *out, size_t size) {
    char to[32] = "";
    if (rule.address) {
        struct in_addr address;
        char text[INET_ADDRSTRLEN];
        address.s_addr = rule.address;
        inet_ntop(AF_INET, &address, text, sizeof(text));
        snprintf(to, sizeof(to), " -d %s/32", text);
    }
    // As `iptables -S` prints it.
    snprintf(out, size, "-A %s%s -i %s -p tcp -m tcp --dport %u -j ACCEPT", chain, to,
             rule.interface, static_cast<unsigned>(rule.port));
}

struct Chain {
    bool there, jumped;
    unsigned rules;
    unsigned place; // of the rule asked for, from 1; 0: not there
};

Chain look(const char *listing, const char *chain, const char *rule) {
    Chain found = {false, false, 0, 0};
    char created[kChainMax + 8], jump[kChainMax + 24], own[kChainMax + 8];
    snprintf(created, sizeof(created), "%s%s", kNewChain, chain);
    snprintf(jump, sizeof(jump), "-A INPUT -j %s", chain);
    snprintf(own, sizeof(own), "%s%s ", kAppend, chain);
    const char *at = listing, *line = NULL;
    size_t length = 0;
    while (nextLine(at, line, length)) {
        found.there = found.there || same(line, length, created);
        found.jumped = found.jumped || same(line, length, jump);
        if (length > strlen(own) && !memcmp(line, own, strlen(own))) {
            ++found.rules;
            if (!found.place && same(line, length, rule)) {
                found.place = found.rules;
            }
        }
    }
    return found;
}

int put(const char *listing, const char *label, const Rule &rule, bool alone, char *out,
        size_t size) {
    char chain[kChainMax + 1], wanted[160];
    chainOf(label, chain);
    ruleText(chain, rule, wanted, sizeof(wanted));
    const Chain now = look(listing, chain, wanted);
    Text text(out, size);
    const bool holds = now.place && (!alone || now.rules == 1);
    if (holds && now.jumped) {
        return text.length();
    }
    text.add("*filter\n");
    if (!holds && (alone || !now.there)) {
        text.add(":%s - [0:0]\n", chain); // creates or empties it
    }
    if (!holds) {
        text.add("%s\n", wanted);
    }
    if (!now.jumped) {
        text.add("-I INPUT 1 -j %s\n", chain);
    }
    text.add("COMMIT\n");
    return text.length();
}

} // namespace

void chainOf(const char *label, char (&out)[kChainMax + 1]) {
    const size_t length = strlen(label);
    if (length <= kChainMax) {
        memcpy(out, label, length + 1);
        return;
    }
    uint32_t hash = 2166136261u; // FNV-1a
    for (const char *c = label; *c; ++c) {
        hash = (hash ^ static_cast<unsigned char>(*c)) * 16777619u;
    }
    snprintf(out, sizeof(out), "%.19s-%08x", label, static_cast<unsigned>(hash));
}

int replaceRule(const char *listing, const char *label, const Rule &rule, char *out, size_t size) {
    return put(listing, label, rule, true, out, size);
}

int addRule(const char *listing, const char *label, const Rule &rule, char *out, size_t size) {
    return put(listing, label, rule, false, out, size);
}

int removeRules(const char *listing, const char *chain, bool prefix, char *out, size_t size,
                unsigned *removed) {
    Text text(out, size);
    *removed = 0;
    const char *at = listing, *line = NULL;
    size_t length = 0;
    const size_t head = sizeof(kNewChain) - 1, asked = strlen(chain);
    while (nextLine(at, line, length)) {
        char name[kChainMax + 1];
        const size_t named = length > head ? length - head : 0;
        if (!named || named > kChainMax || memcmp(line, kNewChain, head) || named < asked ||
            memcmp(line + head, chain, asked) || (!prefix && named != asked)) {
            continue;
        }
        memcpy(name, line + head, named);
        name[named] = 0;
        const Chain now = look(listing, name, "");
        *removed += now.rules;
        if (!text.used) {
            text.add("*filter\n");
        }
        if (now.jumped) {
            text.add("-D INPUT -j %s\n", name);
        }
        text.add("-F %s\n-X %s\n", name, name);
    }
    if (text.used) {
        text.add("COMMIT\n");
    }
    return text.length();
}

int findRule(const char *listing, const char *label, const Rule &rule, unsigned *index,
             unsigned *count) {
    char chain[kChainMax + 1], wanted[160];
    chainOf(label, chain);
    ruleText(chain, rule, wanted, sizeof(wanted));
    const Chain now = look(listing, chain, wanted);
    *count = now.rules;
    *index = now.place ? now.place - 1 : 0;
    return now.place && now.jumped ? 1 : 0;
}

} // namespace iptables
} // namespace worker
} // namespace nbt
