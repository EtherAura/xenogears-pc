#!/usr/bin/env python3
"""A compiled shader's header (port/src/gpu/gpu.cmake): the SPIR-V that glslc wrote as a C word list
(<name>.spv.inc) as one array, xgSpv_<id>, in one of two ways:

    tools/spv_header.py INC ID OUT_H

  - an executable of one engine (the default): a static array of the file that includes the header;
  - a program that keeps the shaders once (XG_SHARED_DATA: an executable with both engines, with both
    releases all four; an Android app's game libraries; port/CMakeLists.txt): its member of xgSpvWords,
    which holds them as they are or is where the program unpacks them at its start (XG_PACK_SHADERS,
    tools/spv_pack.py, port/src/gpu/spv_pack.c).

The header is written only when its text changes.
"""

import sys
from pathlib import Path


def main() -> int:
    if len(sys.argv) != 4:
        print(__doc__, file=sys.stderr)
        return 2
    inc, ident, out = Path(sys.argv[1]), sys.argv[2], Path(sys.argv[3])
    words = inc.read_text(encoding="ascii").count("0x")
    name = f"xgSpv_{ident}"
    text = (f"/* {inc.name} as {name} (tools/spv_header.py; generated). */\n"
            f"#ifdef XG_SHARED_DATA\n"
            f"#include \"xg_spv_words.h\"\n#define {name} xgSpvWords.{ident}\n"
            f"#else\n"
            f"static const uint32_t {name}[{words}] =\n#include \"{inc.name}\"\n    ;\n"
            f"#endif\n")
    if not out.exists() or out.read_text(encoding="ascii") != text:
        out.write_text(text, encoding="ascii")
    return 0


if __name__ == "__main__":
    sys.exit(main())
