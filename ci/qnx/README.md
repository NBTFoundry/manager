# QNX build image

The workflows build the head-unit binaries in a private container image,
`ghcr.io/nbtfoundry/qnx65-build`, pinned by digest: this repository's
`build-qnx.yml` for the manager (every push to `main`, and releases), and
`app-release.yml`, which application repositories call, for their packages. It holds:

- the files of the QNX 6.5 SP1 toolchain (`qcc`, GCC 4.8.3, binutils, headers,
  target libraries, its `env.sh`), ARMv7 and x86, that the manager's and the
  applications' builds open, the SDK's `nbt-runner` included (the executable of
  applications released as a module or guest bundle), listed in `files.txt`;
- four NBT EVO libraries the links need: `libscreen.so` and `libcrypto.so`
  (`QNX_SCREEN_LIBDIR`), `libAppFramework.A.so` and `libCoreFramework.A.so`
  (`RHMI_LIBDIR`);
- the NBT's libraries its x86 build links and checks against
  (`docs/original-nbt.md`), listed in `car-x86.txt`: `screen/` in
  `QNX_SCREEN_LIBDIR_X86`, `rhmi/` in `RHMI_LIBDIR_X86` (the image's variables
  for a `QNX_CPU=x86` build's `QNX_SCREEN_LIBDIR` and `RHMI_LIBDIR`);
- Ubuntu 24.04 with i386 libc and zlib for the 32-bit QNX host tools, and
  `g++`, `libssl-dev` and `zlib1g-dev` for the host verifier.

None of these files is in this repository. The image is unlinked from any repository
and private; its package settings grant read access under "Manage Actions access" to
this repository and to each application repository that releases with
`app-release.yml`, which is how the workflows' `GITHUB_TOKEN` pulls it.

The binaries built in the image are byte-identical to a local build with the same
toolchain and libraries.

## Rebuilding it

When the build needs a toolchain file the image lacks (a new QNX header or library),
`main`'s `qnx` run fails with a missing file. Then, on a machine with the toolchain:

```sh
export QNX_SCREEN_LIBDIR=/path/to/head-unit/screen/lib RHMI_LIBDIR=/path/to/framework/lib
export QNX_SCREEN_LIBDIR_X86=/path/to/original-nbt/syslib RHMI_LIBDIR_X86=/path/to/original-nbt/lib
ci/qnx/trace.sh [APP_DIR...]    # rewrites files.txt and car-x86.txt from strace'd clean builds
ci/qnx/build-image.sh --push    # needs `gh auth refresh -s write:packages` and docker login ghcr.io
```

`build-image.sh` prints the new digest; put it in `build-qnx.yml` and
`app-release.yml` and commit it with `files.txt` and `car-x86.txt`. `QNX65_TOOLS` selects the toolchain (default
`~/src/tools/qnx-6.5sp1-tools`).
