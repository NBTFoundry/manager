// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_LOG_INTERNAL_HPP
#define NBT_LOG_INTERNAL_HPP

/* Between log.cpp (formatting, size limit, plain path) and log_rotation.cpp
 * (opening and rotation through the manager path policy). */

#include <stddef.h>

/* Called when the file in use is full or no longer at the log path. Returns a
 * descriptor for the current log file, or -1. `fd` is the descriptor in use,
 * which the caller closes afterwards. */
typedef int (*nbt_log_rotate_fn)(int fd);

/* Installs an open, checked append descriptor for the file at `path`. Takes
 * ownership of `fd`. */
int nbt_log_attach(const char *component, const char *path, int fd, nbt_log_rotate_fn rotate);
/* One line of this process's log, as in the file: its length, -1 when it cannot be made. */
#if defined(__GNUC__)
__attribute__((format(printf, 3, 4)))
#endif
int nbt_log_line(char *line, size_t room, const char *format, ...);
/* Writes it to the file, here. */
void nbt_log_write(const char *line, size_t length);
/* Who gets the lines of nbt_logf() in place of nbt_log_write() (log_background.cpp). */
typedef void (*nbt_log_writer_fn)(const char *line, size_t length);
void nbt_log_set_writer(nbt_log_writer_fn writer);
/* 0 for a usable log file: regular, one link, not writable by group or others. */
int nbt_log_checked(int fd);

#endif
