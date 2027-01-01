// SPDX-License-Identifier: MPL-2.0
/* The menu's own files (names and icons of the applications, settings, the order of the
 * list), read and written on a thread of their own. On the UI's thread a disk that took
 * seconds to answer stopped everything with it: the heartbeat, the controller, and on the
 * NBT the menu's way out of a camera's picture (crash-intake #79; simulator, 1 Jan 2027).
 *
 * The UI thread posts a job, waits for it a moment (a disk that answers is done long
 * before), and otherwise goes on and looks again: fileDone(). One thread, in order. Only the
 * UI thread calls these. */
#ifndef NBT_GUI_FILE_WORK_HPP
#define NBT_GUI_FILE_WORK_HPP

#include <memory>

namespace nbt {
namespace gui {

class FileJob {
public:
    virtual ~FileJob() {
    }
    /* On the file thread; touches nothing but the job's own members. */
    virtual void run() = 0;

private:
    friend class FileWork;
    friend void filePostApart(const std::shared_ptr<FileJob> &job);
    bool done_ = false; // the UI thread's
    bool apart_ = false;
};

typedef std::shared_ptr<FileJob> FileJobRef;

/* In the queue; without a thread or memory for it, done here at once. */
void filePost(const FileJobRef &job);
/* On a second thread, for what others act on meanwhile: never behind a slow icon or setting. */
void filePostApart(const FileJobRef &job);
/* Done: the job's members are the UI thread's. False for none. Never waits. */
bool fileDone(const FileJobRef &job);
/* As fileDone(), after waiting for it. All waits together take at most 200 ms of each
 * second, so that a slow disk slows the menu and no more. */
bool fileWait(const FileJobRef &job);
/* At the end: what was posted, for up to `ms`. False: some of it is not done. */
bool fileFinish(unsigned ms);
#ifdef NBT_TESTING
/* The 200 ms above; 20 s in test builds, unless NBT_TEST_SLOW_FILES_MS was there at the start. */
void fileWaitBudget(unsigned ms);
#endif

} // namespace gui
} // namespace nbt

#endif
