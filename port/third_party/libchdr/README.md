# libchdr (vendored)

The port reads a .chd disc image (MAME's compressed format, the file `chdman
createcd` writes from a cue sheet) with libchdr: port/src/cd/container.c opens
it, reads its track metadata and decompresses the hunks the drive asks for.

- Source: https://github.com/rtissera/libchdr, commit
  72db197125ab29f1ef3bec4066884ec0e10851c8 (zstd 1.6.0), with the
  dependencies it carries in deps/ at that commit.
- Licences: libchdr BSD-3-Clause (LICENSE.txt); Zstandard 1.6.0 BSD-3-Clause
  or GPL-2.0 (deps/zstd-1.6.0/LICENSE, added from meta/zstd's v1.6.0 tag:
  libchdr's copy leaves it out); miniz 3.1.2 MIT (its notice in miniz.c); the
  LZMA SDK 26.02 public domain (deps/lzma-26.02/LICENSE); dr_flac public domain
  or MIT-0 (the end of dr_flac.h). LICENSES.txt has them all, as each package
  of the port carries them (LICENSE-libchdr.txt).
- Files: LICENSE.txt, include/libchdr/*.h, include/dr_libs/dr_flac.h, src/*.c
  and src/*.h but for libchdr_flac_microflac.cpp (the C++ FLAC backend, off by
  default), and of deps/ the decoders alone: lzma-26.02 (LzmaDec, its include/
  and src/ wrappers and real/), miniz-3.1.2 (miniz.c, miniz.h) and zstd-1.6.0
  (zstddeclib.c, zstd.h, zstd_errors.h). Not the assembly LZMA decoder, the
  tests, contrib/ or the build files: port/CMakeLists.txt (XG_CHDR_SOURCES) builds them
  with libchdr's defaults (raw data sectors, subcode and each hunk's CRC
  checked) and miniz without its archive, deflate, stdio and time parts.
- Unmodified.

To update: copy the same files from a newer commit and change the commit and the
dependencies' versions above (and their folder names in port/CMakeLists.txt).
