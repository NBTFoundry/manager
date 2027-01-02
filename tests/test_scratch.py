# SPDX-License-Identifier: MPL-2.0
"""A test's folder goes although a program of the test still writes there (tests/scratch.py)."""
import errno
from pathlib import Path
import tempfile
import unittest
from unittest import mock

import scratch


class FolderTests(unittest.TestCase):
    def leave(self, folder, times):
        """Each time the folder has been emptied, a late program writes one more file, `times` times."""
        rmdir, left = tempfile._shutil.os.rmdir, [times]

        def late(path, **where):
            if Path(path).name == Path(folder.name).name and left[0]:
                left[0] -= 1
                (Path(folder.name) / "late.log").write_text("get screen 0\n")
            return rmdir(path, **where)
        return mock.patch.object(tempfile._shutil.os, "rmdir", late)

    def test_a_program_that_writes_while_the_folder_goes(self):
        # 2 Jan: the fake LayerManagerControl's log, in a release's dry run.
        plain = tempfile.TemporaryDirectory()
        with self.leave(plain, 1), self.assertRaises(OSError) as raised:
            plain.cleanup()
        self.assertEqual(raised.exception.errno, errno.ENOTEMPTY)
        plain.cleanup()
        folder = scratch.Folder()
        with self.leave(folder, 3):
            folder.cleanup()
        self.assertFalse(Path(folder.name).exists())

    def test_one_that_never_stops_is_a_failure(self):
        folder = scratch.Folder()
        with self.leave(folder, 10 ** 6), mock.patch.object(scratch.time, "monotonic", side_effect=[0, 1, 6]), \
                self.assertRaises(OSError):
            folder.cleanup()
        folder.cleanup()


if __name__ == "__main__":
    unittest.main()
