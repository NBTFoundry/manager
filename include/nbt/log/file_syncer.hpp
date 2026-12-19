// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_LOG_FILE_SYNCER_HPP
#define NBT_LOG_FILE_SYNCER_HPP

/* Commits files to disk on a thread of its own. On the head unit an fsync
 * commits the whole file system and can take seconds: an application's host
 * that waited for it in its loop stopped watching the application meanwhile
 * (car, 0.40.4 to 0.44.0: applications stopped as silent while their host was
 * the one held up). The thread starts with the first file. A full queue, or no
 * thread, leaves the file with the caller, who syncs it itself. */

#include <pthread.h>

namespace nbt {
namespace log {

class FileSyncer {
public:
    FileSyncer();
    ~FileSyncer(); // once everything submitted is synced
    FileSyncer(const FileSyncer &) = delete;
    FileSyncer &operator=(const FileSyncer &) = delete;

    /* Takes `fd`: synced, then closed, on the thread. False when not taken
     * (the queue is full or no thread could start): `fd` is still the
     * caller's. */
    bool submit(int fd);
    /* Nothing submitted waits or is being synced. */
    bool idle();
    /* Waits until idle. */
    void drain();
    /* The errno of a sync that failed since the last call, else 0. */
    int takeError();

private:
    static void *main(void *self);
    void run();
    bool start();

    enum { kQueue = 4 };
    pthread_mutex_t lock_;
    pthread_cond_t wake_; // work or the end, for the thread
    pthread_cond_t done_; // idle, for drain()
    pthread_t thread_;
    bool started_, failed_, stopping_, busy_;
    int queue_[kQueue];
    unsigned count_;
    int error_;
};

} // namespace log
} // namespace nbt

#endif
