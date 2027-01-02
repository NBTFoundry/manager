# SPDX-License-Identifier: MPL-2.0
"""A test's temporary folder, deleted once the programs the test ended have let go of it."""
import errno
import tempfile
import time


class Folder(tempfile.TemporaryDirectory):
    """tempfile.TemporaryDirectory for a test that starts the manager.

    A manager killed at the end leaves behind what it was running, LayerManagerControl or a worker,
    for some milliseconds: a file written then, while the folder is being deleted, is no failure.
    One that goes on writing for five seconds is."""

    def cleanup(self):
        deadline = time.monotonic() + 5
        while True:
            try:
                return super().cleanup()
            except OSError as error:
                if error.errno != errno.ENOTEMPTY or time.monotonic() > deadline:
                    raise
            time.sleep(0.05)
