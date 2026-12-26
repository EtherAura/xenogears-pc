# rcheevos (vendored)

The port uses rcheevos for its achievements client (casual mode only;
port/src/system/achievements.c) and for the MD5 digest used in the disc
fingerprint (port/src/cd/verify.c).

- Source: https://github.com/RetroAchievements/rcheevos, release v12.5.0
  (commit 1433173220a7eaede6a9ed7a18e94117be1821e0;
  v12.5.0.tar.gz, SHA-512
  c9511a6ca33d3a1e3a235c027bda69970f59b312ee31d185c677a63f96d3de7b5cda9c695ad573ca53e998741b2d3ce808004c87b786320cec375b4612ef3195).
- Licence: MIT (LICENSE); src/rhash/md5.c and src/rhash/md5.h carry
  Aladdin Enterprises' zlib-style licence notice in their headers.
- Files: LICENSE, include/*.h, src/rc_client.c, src/rc_client_internal.h,
  src/rc_compat.c, src/rc_compat.h, src/rc_util.c, src/rc_version.c,
  src/rc_version.h, src/rapi/rc_api_common.c, src/rapi/rc_api_common.h,
  src/rapi/rc_api_info.c, src/rapi/rc_api_runtime.c, src/rapi/rc_api_user.c,
  src/rcheevos/* (without rc_validate.* or .natvis), and src/rhash/md5.c/.h.
  Not vendored: rc_libretro.*, rc_client_raintegration*, rc_client_external*,
  rapi/rc_api_editor.c, the rest of rhash/, tests and validator.
- Unmodified.

To update: copy the same files from a newer release tag and update the
version, commit and SHA-512 digest above.
