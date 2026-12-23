// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_WORKER_IPTABLES_HPP
#define NBT_WORKER_IPTABLES_HPP

#include <stddef.h>
#include <stdint.h>

namespace nbt {
namespace worker {
namespace iptables {

/* nbt/firewall.h's rules on EntryNav2, whose packet filter is iptables
 * (docs/entrynav2.md). iDrive drops what no rule accepts and accepts every
 * established connection, both ways, so one INPUT rule opens a port. The unit's
 * kernel has no rule comments: a label is a chain of ours that INPUT jumps to. */

enum { kChainMax = 28 }; // iptables' longest chain name

/* The chain of a label: the label itself, or its start and a hash when longer. */
void chainOf(const char *label, char (&out)[kChainMax + 1]);

struct Rule {
    const char *interface;
    uint32_t address; // network byte order; 0: any address of the interface
    uint16_t port;    // TCP
};

/* The changes as input for `iptables-restore --noflush`, from what `iptables
 * -S` printed. Each returns the text's length, 0 when nothing is to change
 * (`out` is then empty) and -1 when it does not fit. */
/* The label's chain holds this rule alone. */
int replaceRule(const char *listing, const char *label, const Rule &rule, char *out, size_t size);
/* The label's chain holds this rule too. */
int addRule(const char *listing, const char *label, const Rule &rule, char *out, size_t size);
/* No chain whose name is `chain`, or with `prefix` starts with it; `removed`:
 * how many rules they held. */
int removeRules(const char *listing, const char *chain, bool prefix, char *out, size_t size,
                unsigned *removed);
/* The rule's place among the `count` ones of its label: 1 found, 0 not there. */
int findRule(const char *listing, const char *label, const Rule &rule, unsigned *index,
             unsigned *count);

} // namespace iptables
} // namespace worker
} // namespace nbt

#endif
