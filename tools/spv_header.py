#!/usr/bin/env python3
"""A compiled shader's header (port/src/gpu/gpu.cmake): the SPIR-V that glslc wrote as a C word list
(<name>.spv.inc) as one array, xgSpv_<id>, in one of three ways:

    tools/spv_header.py INC ID OUT_H

  - a build of one part (the default): a static array of the file that includes the header, as before;
  - a part of an executable of several (XG_SHARED_DATA: both releases' parts, port/CMakeLists.txt
    XG_BOTH_RELEASES): only declared, with its size, so the parts share one copy instead of each holding
    its own;
  - that one copy (XG_SPV_SHARED_DEFINITIONS: port/src/shared/spv_shared.c, linked once, outside the parts).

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
            f"#ifdef XG_SPV_SHARED_DEFINITIONS\n"
            f"const uint32_t {name}[{words}] =\n#include \"{inc.name}\"\n    ;\n"
            f"#elif defined(XG_SHARED_DATA)\n"
            f"extern const uint32_t {name}[{words}];\n"
            f"#else\n"
            f"static const uint32_t {name}[{words}] =\n#include \"{inc.name}\"\n    ;\n"
            f"#endif\n")
    if not out.exists() or out.read_text(encoding="ascii") != text:
        out.write_text(text, encoding="ascii")
    return 0


if __name__ == "__main__":
    sys.exit(main())
