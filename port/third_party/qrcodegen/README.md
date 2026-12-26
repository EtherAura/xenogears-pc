# QR Code generator library (vendored)

"Report a problem" (F1 > System) shows the report form's address as a QR code,
so that a phone can open the filled-in form where this computer has no browser
(xg-06zbk; port/src/ui/report.cpp draws the squares).

- Source: https://github.com/nayuki/QR-Code-generator by Project Nayuki, its
  folder c/ at commit 9a217d443937f60cc56c1458c39a211d7f2d3af5 (after release
  v1.8.0): qrcodegen.c with SHA-256
  6a2b9cc65176f2345dde260c74b6d352627e8a0a6385d086ae0e9c5d0913c70c, qrcodegen.h
  with 9eb73b8ba0037c86a25979385fd6d21fbfbb89e56853d05ccdcb2d2bb8e00da3.
- Licence: MIT. LICENSE.txt is the notice in both files' headers; F1 > System >
  About shows it.
- Files: qrcodegen.c and qrcodegen.h. Nothing else.
- Unmodified.

To update: copy the same files from a newer commit and change the commit and
digests above.
