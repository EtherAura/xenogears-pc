# Xenogears PC port (docs/PORT_PLAN.md).
#
#   python tools/pc_sources.py                 # or tools/configure.py: writes build/pc/sources.cmake
#   cmake -S port -B build/pc/cmake -G Ninja
#   cmake --build build/pc/cmake
#
# The game C in src/ is compiled exactly as the matching build has it, with
# PLATFORM_PC defined; the platform layer in port/src stands in for the PsyQ SDK
# and the PS1 hardware. Nothing from the disc is part of the source tree.

cmake_minimum_required(VERSION 3.25)
project(xenogears_pc C)

# The port's own C is GNU C17, required, on every compiler, not the
# compiler's default (GNU C23 from GCC 15, GNU C17 in Clang and the NDK): it
# uses C11 (_Static_assert, _Alignas, _Atomic and <stdatomic.h>), and C17 is
# C11 with its defects fixed. GNU extensions stay on. Set before any target,
# so every C target has it; the game C's own -std=gnu89 (XG_GAME_OPTIONS)
# comes after it on the command line and still wins. #embed (gpu/wide.c) is
# taken before C23 by GCC and Clang alike. C++ (the menu) keeps cxx_std_17.
set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)

# Floating point rounds as written, on every target and CPU: no FMA
# contraction, also where the baseline has FMA (aarch64) or XG_MARCH enables
# it. The enhanced rasteriser's CPU tests compare its batched evaluation
# with the original order byte for byte (gp0.c hiSeal, test/seamreusetest.c),
# and replayed pictures must equal live ones. (Not for windres: C/C++ only.)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX>:-ffp-contract=off>")
endif()
# Plain char is signed in the port's own C and C++ on every target, as on
# x86-64, where it was written; aarch64 (Linux, Android) makes it unsigned.
# The game C keeps the PS1's unsigned char (XG_GAME_OPTIONS' -funsigned-char
# comes after this). xg-mrj.3.2.
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang" AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|ARM64|arm)")
    add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX>:-fsigned-char>")
endif()

set(XG_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/..")

# XG_DIST (xg-4oq.9): a build to hand out (release packages, the Android APK).
# It names no folder of the machine that built it. The repository's folder is
# not compiled in (XG_ROOT in the platform layer: the default disc image in
# bin/ and the other engine's build folder are a developer's conveniences, and
# without them a start with no disc goes to the setup screen), and the file
# names in the code (__FILE__) and its debug information are relative to the
# repository. tools/payloadcheck.py checks such a build's executable for those
# folders. Off (the default) keeps a development build as it was.
option(XG_DIST "a build to hand out: no path of the build machine in it" OFF)
# A package with a release's version (cmake/deb.cmake: -DXG_PACKAGE_VERSION=<the
# tag>, not the development default) is handed out by definition, whatever the
# build folder was configured as before.
if(DEFINED XG_PACKAGE_VERSION AND NOT XG_PACKAGE_VERSION MATCHES "^(0~dev)?$" AND NOT XG_DIST)
    set(XG_DIST ON CACHE BOOL "a build to hand out: no path of the build machine in it" FORCE)
endif()
if(XG_DIST)
    get_filename_component(XG_ROOT_ABS "${XG_ROOT}" ABSOLUTE)
    get_filename_component(XG_ROOT_REAL "${XG_ROOT}" REALPATH)
    # The builder's home too: the toolchain's own headers often live there (an NDK, an
    # SDK) and their folders reach the debug information. The most general map first:
    # where several match, GCC and Clang 17+ take the last one given and older Clang the
    # longest, so the repository and the build folder win either way. A home shorter than
    # /home/x is left alone, as tools/payloadcheck.py leaves it.
    set(XG_DIST_MAPS "")
    string(LENGTH "$ENV{HOME}" XG_HOME_LENGTH)
    if(XG_HOME_LENGTH GREATER 6)
        list(APPEND XG_DIST_MAPS "-ffile-prefix-map=$ENV{HOME}/=")
    endif()
    if(NOT XG_ROOT_REAL STREQUAL XG_ROOT_ABS)
        list(APPEND XG_DIST_MAPS "-ffile-prefix-map=${XG_ROOT_REAL}/=")
    endif()
    # (XG_DIST_BUILD_NAME: what the build folder is called there. The Enhanced engine's build inside an
    # XG_ENGINE=both build is build/enhanced, set by that build: the state schema tells the two engines'
    # compile units apart by the folder they were compiled in, tools/state_schema.py --part.)
    set(XG_DIST_BUILD_NAME "build" CACHE STRING "XG_DIST: the build folder's name in the debug information")
    mark_as_advanced(XG_DIST_BUILD_NAME)
    list(APPEND XG_DIST_MAPS "-ffile-prefix-map=${XG_ROOT_ABS}/=" "-ffile-prefix-map=${CMAKE_BINARY_DIR}/=${XG_DIST_BUILD_NAME}/")
    # The build folder itself too, with no separator after it: the compiler's working folder,
    # the compilation folder of the debug information (XG_STATE_SCHEMA's -g), which the maps
    # above only reach inside the repository or the home. As spelled and resolved (a build
    # folder reached through a symbolic link: the working folder is the resolved one).
    get_filename_component(XG_BINARY_REAL "${CMAKE_BINARY_DIR}" REALPATH)
    list(APPEND XG_DIST_MAPS "-ffile-prefix-map=${CMAKE_BINARY_DIR}=${XG_DIST_BUILD_NAME}")
    if(NOT XG_BINARY_REAL STREQUAL CMAKE_BINARY_DIR)
        list(APPEND XG_DIST_MAPS "-ffile-prefix-map=${XG_BINARY_REAL}=${XG_DIST_BUILD_NAME}")
    endif()
    foreach(map IN LISTS XG_DIST_MAPS)
        add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX>:${map}>")
        # and at GCC's link: its link-time optimisation compiles again there, and that debug
        # information names the link's folder (the build folder) otherwise
        if(CMAKE_C_COMPILER_ID STREQUAL "GNU")
            add_link_options("${map}")
        endif()
    endforeach()
endif()

# XG_SHARED_OBJECTS: for a development build through a compile cache that several checkouts share
# (ccache with a base_dir: it gives the compiler the sources' names from the build folder). The
# build folder is the one absolute name left in an object's debug information, and an object from
# another checkout would name that one's: the state schema tells an executable's two engines apart
# by it. So it is named from the repository, the same in every checkout, and ccache counts it so.
# At GCC's link too, as above. OFF, the cache must tell the folders apart (ccache's hash_dir).
#
# One checkout's builds share them too: half of the port's files read the same after the preprocessor in a US and a
# Japanese build and with either engine, whatever the -D options say, and there ccache can take one build's object for
# the next. So every build calls its folder by one name, "shared" beside it (build/pc/shared for build/pc/gates-jp), and
# a part built inside another build by that build's name and its own folder's (build/pc/shared/enhanced), which still
# tells the parts apart. (GCC's preprocessor writes the folder's own name into its output too: the cache's launcher
# keeps it out of what the cache compares, with -fno-working-directory. Not here: a distributed compiler that is given
# the preprocessed file has the folder from that line.)
option(XG_SHARED_OBJECTS "the debug information names the build folder from the repository (a compile cache shared by checkouts)" OFF)
set(XG_SHARED_BUILD_NAME "" CACHE STRING
    "XG_SHARED_OBJECTS: the build folder's name in the debug information (empty: \"shared\" beside it; a part's is set by the build around it)")
mark_as_advanced(XG_SHARED_BUILD_NAME)
set(XG_COMPILED_IN "${CMAKE_BINARY_DIR}")
if(XG_SHARED_OBJECTS AND NOT XG_DIST)
    get_filename_component(xg_shared_root "${XG_ROOT}" REALPATH)
    get_filename_component(xg_shared_build "${CMAKE_BINARY_DIR}" REALPATH)
    file(RELATIVE_PATH XG_COMPILED_IN "${xg_shared_root}" "${xg_shared_build}")
    if(XG_SHARED_BUILD_NAME)
        set(XG_COMPILED_IN "${XG_SHARED_BUILD_NAME}")
    else()
        cmake_path(REPLACE_FILENAME XG_COMPILED_IN "shared")
    endif()
    if(NOT XG_COMPILED_IN MATCHES "^\\.\\./")
        # (It exists, empty: a debugger finds build/pc/shared/../../../port/src/main.c through it.)
        file(MAKE_DIRECTORY "${xg_shared_root}/${XG_COMPILED_IN}")
    endif()
    # As spelled and resolved (a checkout reached through a symbolic link), and both where they are the same: the cache
    # counts the options, and SHELL: keeps CMake from leaving a second one out.
    add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX>:-fdebug-prefix-map=${CMAKE_BINARY_DIR}=${XG_COMPILED_IN}>"
        "$<$<COMPILE_LANGUAGE:C,CXX>:SHELL:'-fdebug-prefix-map=${xg_shared_build}=${XG_COMPILED_IN}'>")
    foreach(folder IN ITEMS "${CMAKE_BINARY_DIR}" "${xg_shared_build}")
        if(CMAKE_C_COMPILER_ID STREQUAL "GNU")
            add_link_options("-fdebug-prefix-map=${folder}=${XG_COMPILED_IN}")
        endif()
    endforeach()
endif()

# XG_LOCAL_JOBS: for a build whose compiles run on other machines (a distributed compiler), where Ninja gets far more
# jobs than this machine has CPUs. At most this many of the steps that stay here, links, shaders and modules, run at
# once.
set(XG_LOCAL_JOBS "" CACHE STRING "Ninja: how many steps other than compiles run at once (empty: as many as its jobs)")
set(XG_LOCAL_STEP) # what add_custom_command takes for such a step
if(XG_LOCAL_JOBS)
    set_property(GLOBAL APPEND PROPERTY JOB_POOLS "local_steps=${XG_LOCAL_JOBS}")
    set(CMAKE_JOB_POOL_LINK local_steps)
    set(XG_LOCAL_STEP JOB_POOL local_steps)
endif()

# XG_TEST_HOOKS: the test hooks, the environment switches only the tests ask for (class test in
# port/src/system/env_switches.txt: faults and fixtures). Read through env.h's envTest accessors,
# which a build without them reads as unset without looking: the code behind them goes. Never in
# a build to hand out (XG_DIST); OFF leaves them out of a development build too.
option(XG_TEST_HOOKS "the test hooks' environment switches (never with XG_DIST)" ON)
if(XG_DIST OR NOT XG_TEST_HOOKS)
    add_compile_definitions(XG_TEST_HOOKS=0)
endif()

# XG_STATE_SCHEMA: the image's state schema (tools/state_schema.py,
# port/src/system/stateportable.h), with which a slot this build saves loads
# in another build of the port and another build's slot loads here. It is read
# from the image's debug information, so every configuration compiles and
# links with -g (GCC and Clang generate the same code with it; what ships is
# stripped: cmake --install --strip, CPack, the Android packaging), and each
# link writes the image's schema beside it: state_schema.json (and .gz, for
# tools/statecanon.py) and <image>.xgschema, packed, with no path of this
# machine, which the install rules ship (XG_STATE_SCHEMA_FILE below). About
# 10 seconds per link of the game, nothing when it is not relinked. Needs
# llvm-dwarfdump (LLVM, or the Android NDK's): without it a development build
# writes no schema (its slots then load in it alone) and a build to hand out
# stops. A clang build (Android) also needs the host's GCC (below). Off on
# macOS (the schema tool reads ELF and PE images).
if(APPLE)
    set(xg_state_schema_default OFF)
else()
    set(xg_state_schema_default ON)
endif()
option(XG_STATE_SCHEMA "compile with debug information and write the state schema beside the image"
    ${xg_state_schema_default})
if(XG_STATE_SCHEMA)
    # llvm-dwarfdump: beside the compiler (the NDK's clang), on PATH, or a distribution's versioned LLVM.
    get_filename_component(xg_compiler_bin "${CMAKE_C_COMPILER}" DIRECTORY)
    file(GLOB xg_llvm_bins LIST_DIRECTORIES true "/usr/lib/llvm-*/bin" "/usr/lib/llvm/*/bin")
    list(SORT xg_llvm_bins COMPARE NATURAL ORDER DESCENDING)
    find_program(XG_DWARFDUMP NAMES llvm-dwarfdump HINTS "${xg_compiler_bin}" PATHS ${xg_llvm_bins}
        NO_CMAKE_FIND_ROOT_PATH DOC "llvm-dwarfdump, which tools/state_schema.py reads the image's DWARF with")
    if(NOT XG_DWARFDUMP)
        if(XG_DIST)
            message(FATAL_ERROR "XG_STATE_SCHEMA: no llvm-dwarfdump. A build to hand out ships its state schema: "
                "install LLVM (llvm-dwarfdump).")
        endif()
        message(WARNING "XG_STATE_SCHEMA: no llvm-dwarfdump (LLVM): this build writes no state schema, so the "
            "slots it saves load in it alone. Install LLVM, or -DXG_STATE_SCHEMA=OFF to silence this.")
        set(XG_STATE_SCHEMA OFF)
    else()
        add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX>:-g>")
        add_link_options(-g)
        if(CMAKE_C_COMPILER_ID MATCHES "Clang")
            # Clang writes no debug information for extern declarations, which the generated
            # data's types come from (gen/: u8 arrays): the schema tool reads the game C's with the
            # host's GCC, by the build's compile commands, and finds each type by its name in the
            # image's own debug information (tools/state_schema.py clang_declared;
            # cmake/game-modules.cmake keeps every type the game C defines there). Without GCC
            # the schema says its states cannot convert, and the slots load in this build alone.
            set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
            # Clang stores a static that only ever holds two values as which of the two, in one byte, and takes an
            # array or a struct apart where it can. Such a variable is not whole at one address, and a state comes
            # without it. This keeps every variable as it is declared (Clang 17 and later).
            include(CheckCCompilerFlag)
            check_c_compiler_flag(-fkeep-persistent-storage-variables XG_HAS_WHOLE_VARIABLES)
            if(XG_HAS_WHOLE_VARIABLES)
                add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX>:-fkeep-persistent-storage-variables>")
            elseif(XG_DIST)
                message(FATAL_ERROR "XG_STATE_SCHEMA: this Clang has no -fkeep-persistent-storage-variables. A clang "
                    "build to hand out needs it for its state schema: Clang 17 or later.")
            endif()
            find_program(XG_SCHEMA_GCC NAMES gcc NO_CMAKE_FIND_ROOT_PATH
                DOC "the host's GCC, with which tools/state_schema.py reads a clang build's declarations")
            if(NOT XG_SCHEMA_GCC)
                if(XG_DIST)
                    message(FATAL_ERROR "XG_STATE_SCHEMA: no gcc. A clang build to hand out reads its game C's "
                        "declarations with the host's GCC for its state schema: install GCC.")
                endif()
                message(WARNING "XG_STATE_SCHEMA: no gcc: this clang build's state schema cannot read the game "
                    "C's declarations. Install GCC for portable save slots.")
            endif()
        endif()
    endif()
endif()

# Which game C the executable runs (docs/ENGINE_PLAN.md). "original" compiles
# src/, the matched C, as xenogears: the bit-validated game. "enhanced"
# compiles engine/, the Enhanced engine's fork of it (tools/fork_engine.py),
# as xenogears-enhanced. Everything below reaches the game C and its headers
# through XG_GAME_ROOT; the platform layer, the UI and the tools are shared.
#
# "both" is the executable that is handed out: one xenogears with the two
# engines in it, the one the player's setting names started at each run
# (port/src/launcher/engines.c, port/src/system/engine.c). The platform layer
# and the menu are compiled against one engine's headers, so nothing of the two
# is shared: each engine is linked from its own objects into one relocatable
# object, its part (engine-<name>.o: the same objects as its own executable's,
# every name local but its entry, tools/engine_part.py), and the executable is
# the two parts and a main that picks. This build tree compiles the Original
# (XG_ENGINE_OWN) as an "original" build does; the Enhanced's part comes from a
# build of its own inside this one (<build>/enhanced: this file configured with
# XG_ENGINE=enhanced and XG_ENGINE_PART=ON, further down).
set(XG_ENGINE "original" CACHE STRING "Game engine: original (src/), enhanced (engine/) or both (one executable)")
set_property(CACHE XG_ENGINE PROPERTY STRINGS original enhanced both)
option(XG_ENGINE_PART "make this engine's part of an executable with both engines (set by an XG_ENGINE=both build)" OFF)
set(XG_ENGINE_OWN "${XG_ENGINE}")
if(XG_ENGINE STREQUAL "both")
    set(XG_ENGINE_OWN original)
    set(XG_ENGINE_PART ON)
endif()
if(XG_ENGINE_OWN STREQUAL "enhanced")
    set(XG_GAME_ROOT "${XG_ROOT}/engine")
    if(NOT EXISTS "${XG_GAME_ROOT}/src")
        message(FATAL_ERROR "${XG_GAME_ROOT}/src missing: run python tools/fork_engine.py")
    endif()
elseif(XG_ENGINE_OWN STREQUAL "original")
    set(XG_GAME_ROOT "${XG_ROOT}")
else()
    message(FATAL_ERROR "XG_ENGINE must be original, enhanced or both, not ${XG_ENGINE}")
endif()
if(XG_ENGINE_OWN STREQUAL "enhanced")
    set(XG_ENGINE_ENHANCED 1)
    set(XG_BUILD_TYPE_SUFFIX " enhanced")
    set(XG_ENGINE_ENTRY xenogearsEnhancedMain)
    set(XG_ENGINE_TAG e)
else()
    set(XG_ENGINE_ENHANCED 0)
    set(XG_BUILD_TYPE_SUFFIX "")
    set(XG_ENGINE_ENTRY xenogearsOriginalMain)
    set(XG_ENGINE_TAG o)
endif()
set(XG_VERSION "US" CACHE STRING "Game version: US or JP")
set_property(CACHE XG_VERSION PROPERTY STRINGS US JP)
# XG_BOTH_RELEASES (xg-nt07): the one executable plays the US and the Japanese discs. The game C is
# compiled for one release (VERSION_JP), so as with the engines the executable is parts: this US build's
# two engines and, from two more builds inside this one (<build>/jp and <build>/jp-enhanced, XG_VERSION=JP),
# the Japanese release's two, whose entries and section tags say so (xenogearsOriginalJpMain, xgjodata_).
# Its main (src/launcher/engines.c) starts the starting disc's release, then the setting's engine.
option(XG_BOTH_RELEASES "one executable with both releases' parts (US and JP; with XG_ENGINE=both)" OFF)
if(XG_BOTH_RELEASES AND NOT XG_ENGINE_PART)
    message(FATAL_ERROR "XG_BOTH_RELEASES: with XG_ENGINE=both (the executable of parts)")
endif()
if(XG_BOTH_RELEASES AND XG_VERSION STREQUAL "JP")
    string(REPLACE "Main" "JpMain" XG_ENGINE_ENTRY "${XG_ENGINE_ENTRY}")
    set(XG_ENGINE_TAG "j${XG_ENGINE_TAG}")
endif()
if(XG_BOTH_RELEASES AND XG_ENGINE STREQUAL "both" AND NOT XG_VERSION STREQUAL "US")
    message(FATAL_ERROR "XG_BOTH_RELEASES: the build around the parts is the US one (XG_VERSION=US)")
endif()

# XG_PIE (xg-mrj.3.3): every object position-independent (-fPIC, without
# semantic interposition: nothing replaces the program's own functions) and
# the executable linked as a PIE, the layout an Android app's shared library
# has; off (the default of a development build) keeps the fixed non-PIE
# executable. A PIE runs at a new address at every start (address space
# randomisation, xg-89ft.12): a save state from an earlier run converts, one
# without a safe point holds for its run only (main.c; XG_FIXED_ADDRESSES=1
# keeps every run at the same addresses). On in every Linux build to hand out
# (XG_DIST below). On Windows, where MinGW's x86-64 code is position-
# independent whatever the options (no base relocation falls in code; -fPIC
# moves a few inlining choices of the link-time-optimised platform layer,
# frames, logs and sound unchanged), it links the executable relocatable at a
# high-entropy random base (the Windows link below).
option(XG_PIE "position-independent code, a PIE executable (the Android layout)" OFF)
# XG_SHARED: the game as a shared library (libxenogears.so, -Bsymbolic)
# and a small launcher executable that calls it
# (port/src/launcher), the shape of an Android app's native code; implies
# XG_PIE. Linux only.
option(XG_SHARED "the game as libxenogears.so plus a launcher (the Android app's shape)" OFF)
if(XG_SHARED AND WIN32)
    message(FATAL_ERROR "XG_SHARED: Linux (ELF) only")
endif()
if(XG_ENGINE_PART AND (XG_SHARED OR ANDROID OR APPLE))
    message(FATAL_ERROR "XG_ENGINE=both: an executable (Linux, Windows). An Android app carries both engines as "
        "libraries (tools/build_android.sh).")
endif()
if(XG_SHARED OR APPLE)
    set(XG_PIE ON)
endif()
# Linux releases (the tarball, the .deb, Arch, Gentoo: each sets XG_DIST, by
# XG_PACKAGE_VERSION or outright) are position-independent and randomised
# (xg-89ft.12: the state gates pass at random addresses), and so is the
# Windows release (the zip and the setup: a high-entropy random base; under
# Wine, moved above 4 GB, a field, a battle, Battling and the world map
# converted their slots between two addresses and loaded them raw at their
# own, frames and logs equal). So is the FreeBSD package (xg-htn.60.20.9):
# at its former fixed place, from 0x200000 on, some of the game's numbers were
# addresses of its texts, and a state read them as such.
if(XG_DIST AND (CMAKE_SYSTEM_NAME MATCHES "^(Linux|FreeBSD)$" OR WIN32) AND NOT ANDROID)
    set(XG_PIE ON)
endif()
if(XG_PIE)
    set(XG_PIC_OPTIONS -fPIC -fno-semantic-interposition)
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
else()
    set(XG_PIC_OPTIONS -fno-pie)
endif()

set(XG_SOURCES_CMAKE "${XG_ROOT}/build/pc/sources.cmake")
if(NOT EXISTS "${XG_SOURCES_CMAKE}")
    message(FATAL_ERROR "${XG_SOURCES_CMAKE} missing: run python tools/pc_sources.py")
endif()

include("${XG_SOURCES_CMAKE}")
set(XG_MODULES ${XG_MODULES_${XG_VERSION}})
foreach(module IN LISTS XG_MODULES)
    set(XG_SOURCES_${module} ${XG_SOURCES_${XG_VERSION}_${module}})
endforeach()

# Match the NDK's format-security diagnostic on desktop port sources.
function(xg_desktop_format_security)
    if(ANDROID)
        return()
    endif()

    set(targets platform ui ${XG_GAME_TARGET} xenogears xg_shared_data)
    foreach(module IN LISTS XG_MODULES)
        list(APPEND targets game_${module})
    endforeach()
    list(REMOVE_DUPLICATES targets)

    set(port_src "${CMAKE_CURRENT_SOURCE_DIR}/src")
    set(source_extensions ${CMAKE_C_SOURCE_FILE_EXTENSIONS} ${CMAKE_CXX_SOURCE_FILE_EXTENSIONS})
    set(port_sources)
    foreach(target IN LISTS targets)
        if(NOT TARGET ${target})
            continue()
        endif()
        get_target_property(sources ${target} SOURCES)
        foreach(source IN LISTS sources)
            if(source MATCHES "\\$<")
                continue()
            endif()
            cmake_path(ABSOLUTE_PATH source NORMALIZE OUTPUT_VARIABLE absolute_source)
            cmake_path(IS_PREFIX port_src "${absolute_source}" NORMALIZE in_port)
            if(in_port)
                get_source_file_property(generated "${source}" GENERATED)
                cmake_path(GET source EXTENSION LAST_ONLY extension)
                string(REGEX REPLACE "^\\." "" extension "${extension}")
                if(NOT generated AND extension IN_LIST source_extensions)
                    cmake_path(RELATIVE_PATH absolute_source OUTPUT_VARIABLE port_source)
                    list(APPEND port_sources "${port_source}")
                endif()
            endif()
        endforeach()
    endforeach()
    if(port_sources)
        list(REMOVE_DUPLICATES port_sources)
        set_property(SOURCE ${port_sources} APPEND PROPERTY COMPILE_OPTIONS
            "$<$<COMPILE_LANG_AND_ID:C,GNU,Clang,AppleClang>:-Wformat;-Werror=format-security>"
            "$<$<COMPILE_LANG_AND_ID:CXX,GNU,Clang,AppleClang>:-Wformat;-Werror=format-security>")
    endif()
endfunction()

# Inspect the final source lists, including additions from target_sources().
cmake_language(DEFER CALL xg_desktop_format_security)

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/game-modules.cmake")
option(XG_DARWIN_MODULE_CHECK "Link the US Original field and battle modules without the presentation layer" OFF)
if(XG_DARWIN_MODULE_CHECK)
    include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/darwin-module-check.cmake")
    return()
endif()

find_package(SDL3 REQUIRED CONFIG)

# The disc images in a container (port/src/cd/container.c, xg-6cb5): a .chd read with libchdr and the decoders it
# carries (port/third_party/libchdr: its README says which files and why), a PSP .pbp with puff. Vendored as they
# are: GCC's warnings there are for upstream. miniz without the parts libchdr does not call. libchdr's objects are
# not link-time optimised: its decoders' length tables, runs of consecutive numbers a game table also holds, keep
# their own file's name for tools/payloadcheck.py (an LTO partition gave them another file's).
set(XG_CHDR_DIR third_party/libchdr)
set(XG_CHDR_SOURCES
    ${XG_CHDR_DIR}/src/libchdr_bitstream.c ${XG_CHDR_DIR}/src/libchdr_cdrom.c ${XG_CHDR_DIR}/src/libchdr_chd.c
    ${XG_CHDR_DIR}/src/libchdr_codec_avhuff.c ${XG_CHDR_DIR}/src/libchdr_codec_cdfl.c
    ${XG_CHDR_DIR}/src/libchdr_codec_cdlz.c ${XG_CHDR_DIR}/src/libchdr_codec_cdzl.c
    ${XG_CHDR_DIR}/src/libchdr_codec_cdzs.c ${XG_CHDR_DIR}/src/libchdr_codec_flac.c
    ${XG_CHDR_DIR}/src/libchdr_codec_huff.c ${XG_CHDR_DIR}/src/libchdr_codec_lzma.c
    ${XG_CHDR_DIR}/src/libchdr_codec_zlib.c ${XG_CHDR_DIR}/src/libchdr_codec_zstd.c
    ${XG_CHDR_DIR}/src/libchdr_flac.c ${XG_CHDR_DIR}/src/libchdr_huffman.c
    ${XG_CHDR_DIR}/deps/lzma-26.02/src/LzmaDec.c ${XG_CHDR_DIR}/deps/miniz-3.1.2/miniz.c
    ${XG_CHDR_DIR}/deps/zstd-1.6.0/zstddeclib.c)
set_source_files_properties(third_party/puff/puff.c PROPERTIES COMPILE_OPTIONS "-w")
set_source_files_properties(third_party/qrcodegen/qrcodegen.c PROPERTIES COMPILE_OPTIONS "-w")
set_source_files_properties(${XG_CHDR_SOURCES} PROPERTIES COMPILE_OPTIONS "-w;-fno-lto")
set_source_files_properties(${XG_CHDR_SOURCES} PROPERTIES COMPILE_DEFINITIONS
    "MINIZ_NO_ARCHIVE_APIS;MINIZ_NO_DEFLATE_APIS;MINIZ_NO_STDIO;MINIZ_NO_TIME")
# Achievements runtime (port/src/system/achievements.c, casual mode only) and MD5 for the disc fingerprint
# (port/src/cd/verify.c): rcheevos (port/third_party/rcheevos), unmodified. Warnings are for upstream, and
# -fno-lto keeps its objects' read-only tables attributed to their own files in tools/payloadcheck.py.
set(XG_RCHEEVOS_DIR third_party/rcheevos)
set(XG_RCHEEVOS_MD5 ${XG_RCHEEVOS_DIR}/src/rhash/md5.c)
set(XG_RCHEEVOS_SOURCES
    ${XG_RCHEEVOS_DIR}/src/rc_client.c ${XG_RCHEEVOS_DIR}/src/rc_compat.c ${XG_RCHEEVOS_DIR}/src/rc_util.c
    ${XG_RCHEEVOS_DIR}/src/rc_version.c ${XG_RCHEEVOS_DIR}/src/rapi/rc_api_common.c
    ${XG_RCHEEVOS_DIR}/src/rapi/rc_api_info.c ${XG_RCHEEVOS_DIR}/src/rapi/rc_api_runtime.c
    ${XG_RCHEEVOS_DIR}/src/rapi/rc_api_user.c ${XG_RCHEEVOS_DIR}/src/rcheevos/alloc.c
    ${XG_RCHEEVOS_DIR}/src/rcheevos/condition.c ${XG_RCHEEVOS_DIR}/src/rcheevos/condset.c
    ${XG_RCHEEVOS_DIR}/src/rcheevos/consoleinfo.c ${XG_RCHEEVOS_DIR}/src/rcheevos/format.c
    ${XG_RCHEEVOS_DIR}/src/rcheevos/lboard.c ${XG_RCHEEVOS_DIR}/src/rcheevos/memref.c
    ${XG_RCHEEVOS_DIR}/src/rcheevos/operand.c ${XG_RCHEEVOS_DIR}/src/rcheevos/richpresence.c
    ${XG_RCHEEVOS_DIR}/src/rcheevos/runtime.c ${XG_RCHEEVOS_DIR}/src/rcheevos/runtime_progress.c
    ${XG_RCHEEVOS_DIR}/src/rcheevos/trigger.c ${XG_RCHEEVOS_DIR}/src/rcheevos/value.c
    ${XG_RCHEEVOS_MD5})
set_source_files_properties(${XG_RCHEEVOS_SOURCES} PROPERTIES COMPILE_OPTIONS "-w;-fno-lto")
# What a test that opens images links with disc.c (PORT ${XG_DISC_PORT}).
set(XG_DISC_PORT src/cd/disc.c src/cd/container.c third_party/puff/puff.c ${XG_CHDR_SOURCES} ${XG_RCHEEVOS_MD5})

# ---- The port's unit tests ------------------------------------------------------------------------------------
# Every test is an executable of xg_port_test. To add one, add files only (xg-msqgs): the test's source, and
# port/tests.d/<target>.cmake, which holds
#   - the line "# test: plain" (or another of the words port/tests.txt explains: how tools/port_tests.py runs it);
#   - for a test that takes arguments, a line "# run: <name> [arguments...]" for each of its runs, as
#     "# run: cardtest {scratch}" (port/tests.txt explains it too);
#   - the target's xg_port_test call, or the gameplay tests' xg_gameplay_test (below), files named from port/.
# The end of this file reads that folder, and tools/port_tests.py reads the same files. The older tests are
# declared here, in src/gpu/gpu.cmake and in src/extras/extras.cmake, and each of those is a line of
# port/tests.txt. The end of this file stops the configuration when a test target is in neither, or a name in
# either is no target (xg-89ft.54).
#
#   xg_port_test(<name> <sources...> [PORT <files...>] [LIBS <libraries...>] [INCLUDES <folders...>]
#                [DEFINES <definitions...>] [OPTIONS <options...>] [LINK_OPTIONS <options...>]
#                [VERSION US|JP] [GC] [CXX])
#
# A test compiles as the platform layer does: port/src and the game's headers, PLATFORM_PC and
# VERSION_<XG_VERSION> (VERSION: another region's, for a test of that region's code in every build),
# -fno-strict-aliasing and the Windows bitfield layout. It is not built by default. PORT: the platform layer's
# files it links (port/src but game/, ui/ and launcher/, and port/third_party), each compiled once for all the
# tests, in the object library port_test_code, with those options and none of the build's own choices (its
# folder, its engine, the updater): a test links the objects it names. Its sources: the test, and what it
# compiles itself with its own options: a file it includes whole, the game's C, a file built for one region,
# C++, and the files of the tests that a tool builds again from their commands with one line changed
# (tools/test_story_battle_speed.py, tools/test_field_speed.py); or an object library's objects (the GPU layer
# whole: gpu_test_code, src/gpu/gpu.cmake). GC: each function and datum in a section of its
# own, and the link drops what the checks never reach, callees that are missing too (on ELF hosts: GNU ld for
# PE resolves every input section). CXX: C++17. Options and libraries that hold a list in a generator
# expression go on the target after the call.
add_library(port_test_code OBJECT EXCLUDE_FROM_ALL)
target_include_directories(port_test_code PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src" "${XG_GAME_ROOT}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/monocypher" "${CMAKE_CURRENT_SOURCE_DIR}/third_party/puff"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/rcheevos/include" "${CMAKE_CURRENT_SOURCE_DIR}/third_party/rcheevos/src")
target_compile_definitions(port_test_code PRIVATE PLATFORM_PC VERSION_${XG_VERSION})
# (each function in its own section too, for the tests that link with GC)
target_compile_options(port_test_code PRIVATE -fno-strict-aliasing ${XG_WIN32_LAYOUT_OPTIONS}
    -ffunction-sections -fdata-sections)
target_link_libraries(port_test_code PRIVATE SDL3::SDL3)
set_property(GLOBAL PROPERTY XG_PORT_TEST_CODE "")

function(xg_port_test name)
    cmake_parse_arguments(T "GC;CXX" "VERSION" "PORT;LIBS;INCLUDES;DEFINES;OPTIONS;LINK_OPTIONS" ${ARGN})
    if(NOT T_VERSION)
        set(T_VERSION ${XG_VERSION})
    endif()
    get_property(compiled GLOBAL PROPERTY XG_PORT_TEST_CODE)
    set(objects)
    if(T_PORT)
        list(REMOVE_DUPLICATES T_PORT)
    endif()
    foreach(file IN LISTS T_PORT)
        if(NOT file MATCHES "^(src|third_party)/.*\\.c$" OR file MATCHES "^src/(game|ui|launcher)/")
            message(FATAL_ERROR "xg_port_test(${name}): PORT ${file} is not a C file of the platform layer "
                "(port/src but game/, ui/ and launcher/, or port/third_party), named from port/")
        endif()
        if(NOT file IN_LIST compiled)
            target_sources(port_test_code PRIVATE "${file}")
            set_property(GLOBAL APPEND PROPERTY XG_PORT_TEST_CODE "${file}")
            list(APPEND compiled "${file}")
        endif()
        # Its object alone: CMake names it after the file (.../port_test_code.dir/[./]<file>.o, .obj on Windows).
        string(REGEX REPLACE "([][+.*()^$?|\\\\])" "\\\\\\1" pattern "${file}")
        list(APPEND objects "$<FILTER:$<TARGET_OBJECTS:port_test_code>,INCLUDE,/port_test_code\\.dir/(\\./)?${pattern}\\.(o|obj)$>")
    endforeach()
    add_executable(${name} EXCLUDE_FROM_ALL ${T_UNPARSED_ARGUMENTS} ${objects})
    target_include_directories(${name} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src" "${XG_GAME_ROOT}/include" ${T_INCLUDES})
    target_compile_definitions(${name} PRIVATE PLATFORM_PC VERSION_${T_VERSION} ${T_DEFINES})
    target_compile_options(${name} PRIVATE -fno-strict-aliasing ${XG_WIN32_LAYOUT_OPTIONS} ${T_OPTIONS})
    if(T_GC)
        target_compile_options(${name} PRIVATE -ffunction-sections -fdata-sections)
        target_link_options(${name} PRIVATE -Wl,--gc-sections)
    endif()
    if(T_LINK_OPTIONS)
        target_link_options(${name} PRIVATE ${T_LINK_OPTIONS})
    endif()
    if(T_CXX)
        target_compile_features(${name} PRIVATE cxx_std_17)
    endif()
    if(T_LIBS)
        target_link_libraries(${name} PRIVATE ${T_LIBS})
    endif()
endfunction()

# Synthetic raw images: identity, file-table bounds, pairing and rejected swaps.
xg_port_test(disc_verifytest src/cd/test/verifytest.c
    PORT src/cd/verify.c ${XG_DISC_PORT} src/cd/swap.c src/system/settings.c LIBS SDL3::SDL3)

# The game's data from a modified disc (system/gamedata.c, xg-mrj.4.9) on synthetic images: what loads, what is
# reported, what is refused.
xg_port_test(gamedatatest src/system/test/gamedatatest.c PORT src/system/gamedata.c src/cd/verify.c ${XG_DISC_PORT}
    src/system/settings.c src/system/perfectworks.c src/system/pwsig.c LIBS SDL3::SDL3)

# The startup notice on synthetic modules, with the test's disc identities and part markers.
xg_port_test(gamedata_noticetest src/system/test/gamedata_noticetest.c PORT src/system/gamedata.c ${XG_DISC_PORT}
    src/system/settings.c src/system/perfectworks.c LIBS SDL3::SDL3)

# The setup screen's discovery (images and BIOS in folders) on synthetic images.
xg_port_test(disc_setuptest src/cd/test/setuptest.c
    PORT src/cd/setup.c src/cd/verify.c ${XG_DISC_PORT} src/system/settings.c LIBS SDL3::SDL3)

# Regional voice bundles and XA routing, using the player's original discs (regional.c's US build in every
# build).
xg_port_test(regional_audiotest src/cd/test/regionaltest.c src/cd/regional.c VERSION US
    PORT ${XG_DISC_PORT} src/cd/verify.c src/cd/xa.c src/cd/swapbytes.c src/system/settings.c LIBS SDL3::SDL3 m)

# The movies' video from another image (xg-ga3x.1), using the player's discs
# and a translation's patched copies: movievideotest <running> <source>.
xg_port_test(movievideotest src/cd/test/movievideotest.c VERSION US
    PORT src/cd/movievideo.c ${XG_DISC_PORT} src/cd/verify.c src/cd/swapbytes.c src/system/settings.c
    LIBS SDL3::SDL3)
# Its STR frame search, fallback, seek and resume, disc-free (xg-skstn): movievideo.c included whole, the
# running and source movies' sectors built in memory and served by stubs of the disc reads.
xg_port_test(cd_moviestrtest src/cd/test/moviestrtest.c VERSION US PORT src/cd/swapbytes.c src/system/settings.c
    LIBS SDL3::SDL3)
# Its movie directory's bounds in the file table and a source's last frame number of 0x7FFFFFFF, disc-free
# (xg-jxba5): synthetic tables and sectors, signed overflow trapped where the sanitizer is available.
if(NOT WIN32 AND CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    set(XG_MOVIEDIR_UBSAN -fsanitize=signed-integer-overflow -fno-sanitize-recover=signed-integer-overflow)
endif()
xg_port_test(cd_moviedirtest src/cd/test/moviedirtest.c VERSION US PORT src/cd/swapbytes.c src/system/settings.c
    LIBS SDL3::SDL3 OPTIONS ${XG_MOVIEDIR_UBSAN} LINK_OPTIONS ${XG_MOVIEDIR_UBSAN})
# Japanese cutscene audio's movie directories (cd/regional.c, xg-1cj4g), disc-free: the running and source
# directories' bounds in their file tables and an INT32_MIN header size, on synthetic tables (the same sanitizer).
xg_port_test(cd_regionalboundstest src/cd/test/regionalboundstest.c VERSION US PORT src/cd/swapbytes.c
    src/system/settings.c
    LIBS SDL3::SDL3 OPTIONS ${XG_MOVIEDIR_UBSAN} LINK_OPTIONS ${XG_MOVIEDIR_UBSAN})
# Its XA routing (regionalMovieBegin, regionalMovieSector; xg-g8rm7), disc-free: the clip search, the Japanese
# payload of each 8-sector group, silence, Disc 2's clips 6 and 8-11, on synthetic directories and sectors.
xg_port_test(cd_regionalroutetest src/cd/test/regionalroutetest.c VERSION US PORT src/cd/swapbytes.c
    src/system/settings.c
    LIBS SDL3::SDL3)
# Its battle-voice bundles (pcRegionalFile; xg-b3tnx), disc-free: merge, refusals, cache, netplay fallback.
xg_port_test(cd_regionalbanktest src/cd/test/regionalbanktest.c VERSION US PORT src/cd/swapbytes.c
    src/system/settings.c LIBS SDL3::SDL3)
# Its batch loads (pcRegionalBatch; xg-ewd7k), disc-free: no regional file, a mixed batch's copies, the 1024 cap,
# a failed read, on synthetic tables and sectors.
xg_port_test(cd_regionalbatchload src/cd/test/regionalbatchload.c VERSION US PORT src/cd/swapbytes.c
    src/system/settings.c
    LIBS SDL3::SDL3)
# Its captions (regionalSubtitle; xg-9t2ts), disc-free: the text pack's reader, clipOwnPictures and pwSubsMovie
# suppression, the subtitle settings' migration, on a synthetic movie directory and sectors.
xg_port_test(cd_regionalcaptiontest src/cd/test/regionalcaptiontest.c VERSION US PORT src/cd/swapbytes.c
    src/system/settings.c
    LIBS SDL3::SDL3)
# A translation patch's movie subtitles (cd/pwsubs.c, xg-jti2c), disc-free: the pair list, descriptor and event
# bounds, the file's reads and the picture's decode, on synthetic tables and sectors.
xg_port_test(cd_pwsubstest src/cd/test/pwsubstest.c VERSION US PORT src/cd/pwsubs.c)

# The .chd and .pbp readers (cd/container.c, xg-6cb5) on synthetic images and chdman's fixtures of one
# (src/cd/test/fixtures/README.md); with an image and a reference cue sheet, every sector of the image.
xg_port_test(disc_containertest src/cd/test/containertest.c PORT ${XG_DISC_PORT} LIBS SDL3::SDL3
    DEFINES "XG_CD_FIXTURES=\"${CMAKE_CURRENT_SOURCE_DIR}/src/cd/test/fixtures\"")

# Booting from another disc (cd/boot.c): the disc number and the file tables, on synthetic sectors.
xg_port_test(cd_boottest src/cd/test/boottest.c PORT src/cd/boot.c)

# The CD drive's timing model on a synthetic disc and a stepped clock.
xg_port_test(cd_drivetest src/cd/test/drivetest.c
    PORT src/cd/drive.c src/cd/swapbytes.c ${XG_DISC_PORT} src/system/settings.c src/system/speedup.c LIBS m SDL3::SDL3)

# The XA decoder's fill of the sound groups a cooked image lacks, and a world's own decoder history, on
# synthetic sectors.
xg_port_test(cd_xatest src/cd/test/xatest.c PORT src/cd/xa.c src/cd/swapbytes.c LIBS m)

# The movie stream's ring (cd/stream.c): frames in order, dropped, wrapped and lost, and sectors that would write
# past the ring, on synthetic sectors.
xg_port_test(cd_streamtest src/cd/test/streamtest.c PORT src/cd/stream.c src/cd/swapbytes.c)
# The stream in a world of its own (cd/stream.c streamPartInit/streamPartSwap) and its save-state statics
# (streamStateIo), saved mid-frame and put back.
xg_port_test(cd_streamworldtest src/cd/test/streamworldtest.c PORT src/cd/stream.c src/cd/swapbytes.c)
# A world of its own (cd/world.c: cdWorldCreate, cdWorldSwap, cdWorldDestroy) on stubbed parts: the order of
# create, swap and destroy, a disc that fails to open, a part that fails to allocate.
xg_port_test(cd_cdworldparts src/cd/test/cdworldparts.c PORT src/cd/world.c src/cd/swapbytes.c)
# The stream's filters (cd/stream.c): start and end frames, the type, the end-of-ring marker and StClearRing.
xg_port_test(cd_streamfiltertest src/cd/test/streamfiltertest.c PORT src/cd/stream.c src/cd/swapbytes.c)
# Header-ful stream sectors (cd/stream.c, CdRead2 0x120): the sector's position into the frame's header, and
# StGetBackloc's frame and next position (LIBCD C_004), -1 with 800h-byte sectors.
xg_port_test(cd_streambackloctest src/cd/test/streambackloctest.c PORT src/cd/stream.c src/cd/swapbytes.c)
# LIBCD's BCD positions (cd/libcd.c: CdIntToPos, CdPosToInt, CdLastPos), on a stubbed drive.
xg_port_test(cd_libcdpostest src/cd/test/libcdpostest.c PORT src/cd/libcd.c src/cd/swapbytes.c)
# LIBCD's command protocol (cd/libcd.c: retries, Setloc first, the open-shell Nop, the sync callback,
# CdSync), on a stubbed drive that answers each command with INT3 and queues the INT2 of the commands
# that have one.
xg_port_test(cd_libcdcommandtest src/cd/test/libcdcommandtest.c PORT src/cd/libcd.c src/cd/swapbytes.c)
# LIBCD's ready side (cd/libcd.c: cdInterrupt's DataReady/DataEnd/DiskError, CdReady, CdGetSector's
# deferred data callback inside and outside the handler, the slowdown count and a world's swap),
# interrupts delivered by calling cdInterrupt on a stubbed drive and event queue.
xg_port_test(cd_libcdreadytest src/cd/test/libcdreadytest.c PORT src/cd/libcd.c src/cd/swapbytes.c)

# Disposable files and SDL virtual devices; no game data or GPU needed.
xg_port_test(card_historytest src/card/test/historytest.c PORT src/card/fs.c src/card/image.c src/system/settings.c
    LIBS SDL3::SDL3)
xg_port_test(card_biostest src/card/test/biostest.c
    PORT src/card/bu.c src/card/fs.c src/card/image.c src/system/settings.c src/system/speedup.c LIBS SDL3::SDL3)
xg_port_test(card_speeduptest src/card/test/speeduptest.c
    PORT src/card/bu.c src/card/fs.c src/card/image.c src/system/settings.c src/system/speedup.c LIBS SDL3::SDL3)
# The save reader and the party record (card/saves.c, party.c, xg-htn.35.143) on synthetic saves.
xg_port_test(card_savestest src/card/test/savestest.c PORT src/card/saves.c src/card/party.c src/card/fs.c
    src/card/mcs.c src/card/image.c src/card/savecheck.c src/system/settings.c src/system/gameid.c LIBS SDL3::SDL3)
# The whole-save range check (card/savecheck.c, xg-89ft.8) on a synthetic save, and the imports it refuses.
xg_port_test(card_savechecktest src/card/test/savechecktest.c PORT src/card/savecheck.c src/card/saves.c
    src/card/fs.c src/card/mcs.c src/card/image.c src/system/settings.c
    OPTIONS -Wall -Wextra -Wno-unused-parameter LIBS SDL3::SDL3)
xg_port_test(pad_profiletest src/system/test/padtest.c ${XG_MENU_SHORTCUT} PORT src/system/pad.c src/system/mouse.c
    src/system/mouse_camera.c src/system/touch.c src/system/rumble.c src/system/settings.c src/system/selectchord.c
    src/system/photo_mode.c src/system/gamestack.c LIBS SDL3::SDL3)
xg_port_test(mousemenutest src/system/test/mousemenutest.c PORT src/system/mouse_menu.c)
# A described key's comment across unset and set: one copy in the file, a user's own comment kept (xg-qxfak).
xg_port_test(settingstest src/system/test/settingstest.c PORT src/system/settings.c LIBS SDL3::SDL3)
# The BIOS kanji font (system/krom.c whole, xg-5bv5a): the glyph lookup before and after a load, the blank
# glyph, kromLoad's one buffer, "none" and the files it refuses, and the default search beside the disc (cd/setup.c's
# cdSetupFindBios, xg-48kad), on synthetic images it writes (no BIOS data).
xg_port_test(kromtest src/system/test/kromtest.c
    PORT src/cd/setup.c src/cd/verify.c ${XG_DISC_PORT} src/system/settings.c LIBS SDL3::SDL3)
xg_port_test(touchtest src/system/test/touchtest.c PORT src/system/touch.c src/system/settings.c src/system/photo_mode.c
    LIBS SDL3::SDL3 m)
# Touch pad settings survive an INI save and restart (xg-ccfjy).
xg_port_test(touchsettings_test src/system/test/touchsettings_test.c PORT src/system/touch.c src/system/settings.c
    LIBS SDL3::SDL3 m)
xg_port_test(rumbletest src/system/test/rumbletest.c PORT src/system/rumble.c src/system/settings.c LIBS SDL3::SDL3)
# Quitting (system/quit.c): the shutdown's order, quitShutdown without the GPU, the start-after handoff and a
# quitNow made during the shutdown; its hooks recorded, no thread (quitInit is never called).
xg_port_test(quittest src/system/test/quittest.c PORT src/system/quit.c LIBS SDL3::SDL3)
# The soft reset (system/reset.c) clears main's BSS offline and restores data and BSS online.
# Check hook order and event reuse across resets with libapi.c included and hw calls stubbed, that a draw
# left open does not keep the exact vertex positions (gte/precision.c) from ageing, and that a reset inside a
# field frame switches the sprites' extra precision off.
xg_port_test(resettest src/system/test/resettest.c PORT src/system/reset.c src/gte/precision.c)
# The free camera's test switches (system/freecam.c whole, xg-xil4q): wrap() always returns, non-finite and
# out-of-range XG_FREECAM/XG_WORLDCAM fields refused or held to the ranges, bad XG_FREECAM_SWEEP refused.
xg_port_test(freecamtest src/system/test/freecamtest.c PORT src/system/settings.c LIBS SDL3::SDL3 m)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # Include the clock and state dispatcher, dropping the unused game and device code.
    xg_port_test(spu_outputtest src/spu/test/outputtest.c GC DEFINES XG_STATE_SERVE_TEST
        PORT src/system/settings.c LIBS SDL3::SDL3 m)
else()
    xg_port_test(spu_outputtest src/spu/test/outputtest.c PORT src/system/settings.c LIBS SDL3::SDL3)
endif()
# The settings menu's sounds (spu/menusfx.c) on a synthetic bank: a note, loops and their breaks, a loop broken
# before its first end, a track that ends with the bank.
xg_port_test(spu_menusfxtest src/spu/test/menusfxtest.c PORT src/spu/menusfx.c src/spu/core.c src/spu/voice.c
    src/spu/reverb.c src/spu/tables.c src/spu/binaural.c LIBS m)
# The arena's match rules for custom teams (system/arena_rules.c): the disc's catalog, each side's
# cap, the teams a review needs, confirming on one machine and the online lobby's outcome.
xg_port_test(arenarulestest src/system/test/arenarulestest.c PORT src/system/arena_rules.c LIBS SDL3::SDL3)
# The arena's loadout codes and roster packets (system/arena_roster.c).
xg_port_test(arenaloadouttest src/system/test/arenaloadouttest.c PORT src/system/arena_roster.c LIBS SDL3::SDL3)
xg_port_test(arena_introtest src/system/test/arena_introtest.c GC PORT src/system/arena.c src/system/matchwait.c
    src/system/minigame.c LIBS SDL3::SDL3)
# Minigame matches (system/minigame.c): each minigame's terms, its canonical start, the harness's end.
xg_port_test(minigametest src/system/test/minigametest.c PORT src/system/minigame.c)
# A two-player minigame match keeps each controller on its pad (system/arena.c pcArenaPad2Playing).
xg_port_test(arena_pad2test src/system/test/arena_pad2test.c GC PORT src/system/arena.c src/system/minigame.c
    LIBS SDL3::SDL3)
# An online session's minigame (system/arena.c pcArenaSessionMinigame): seen only while the session is on. And the
# session's Battling rematch: its entry bytes come through the soft reset.
xg_port_test(arena_sessiontest src/system/test/arena_sessiontest.c GC PORT src/system/arena.c src/system/minigame.c
    LIBS SDL3::SDL3)
# Which runs ask for the player's priority (cores.h; the decision alone: no thread is touched).
xg_port_test(corestest src/system/test/corestest.c LIBS SDL3::SDL3)
# The save states' captures copied by several threads at once (parcopy.c).
xg_port_test(parcopytest src/system/test/parcopytest.c PORT src/system/parcopy.c LIBS SDL3::SDL3)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_options(parcopytest PRIVATE -Wl,--wrap=sched_getaffinity -Wl,--wrap=SDL_GetNumLogicalCPUCores)
endif()
# An XG_* int switch's long brought into an int's range (env.h's envIntClamp).
xg_port_test(envparsetest src/system/test/envparsetest.c)
# Boot mode parsing and the field fallback (system/options.c).
xg_port_test(options_bootmodetest src/system/test/options_bootmodetest.c PORT src/system/options.c
    LIBS SDL3::SDL3)
# The worker pool's size from XG_WORKERS (workers.c), one child run per value.
xg_port_test(workerstest src/system/test/workerstest.c PORT src/system/workers.c LIBS SDL3::SDL3)
# The content sweeps' state log (system/sweeplog.c, xg-jip7f): the line format, XG_SWEEP_STOP's count ("V" lines
# not counted) and an unwritable XG_SWEEP_LOG, each in a child run of this program (the switches are read once).
xg_port_test(sweeplogtest src/system/test/sweeplogtest.c PORT src/system/sweeplog.c LIBS SDL3::SDL3)
# Netplay's protocol and lockstep over a loopback pair (system/netplay_core.c).
xg_port_test(netplaytest src/system/test/netplaytest.c PORT src/system/netplay_core.c src/system/net.c
    src/system/settings.c LIBS SDL3::SDL3 $<$<BOOL:${WIN32}>:ws2_32>)
# Its input queue against a scripted peer (system/netplay_core.c whole; net.h and the clock are the test's own).
xg_port_test(netplay_queuetest src/system/test/netplay_queuetest.c LIBS SDL3::SDL3)
# host:port parsing, the resolver's list and the address text (system/net.c whole, name lookup stubbed).
xg_port_test(nettest src/system/test/nettest.c LIBS SDL3::SDL3 $<$<BOOL:${WIN32}>:ws2_32>)
# Netplay's SETTINGS and WELCOME decoders against bad peer bytes, no socket (system/netplay_core.c).
xg_port_test(netplay_packettest src/system/test/netplay_packettest.c PORT src/system/netplay_core.c src/system/net.c
    src/system/settings.c LIBS SDL3::SDL3 $<$<BOOL:${WIN32}>:ws2_32>)
# --netplay host's terms from the arguments (system/netplay.c whole): a value the packet would wrap is refused.
xg_port_test(netplayargstest src/system/test/netplayargstest.c GC PORT src/system/netplay_core.c src/system/net.c
    src/system/settings.c src/system/minigame.c LIBS SDL3::SDL3 $<$<BOOL:${WIN32}>:ws2_32>)
# How a menu session's handshake ends (system/netplay.c whole): the line, the BYE, the thread and the socket let go
# once each; all of them the test's own.
xg_port_test(netplaymenutest src/system/test/netplaymenutest.c GC PORT src/system/netplay_core.c src/system/net.c
    src/system/settings.c src/system/minigame.c LIBS SDL3::SDL3 $<$<BOOL:${WIN32}>:ws2_32>)
# How a session that has begun ends (system/netplay.c whole): the end both players are told, and where the game goes
# after it. The protocol and the game around it are the test's own.
xg_port_test(netplayendtest src/system/test/netplayendtest.c GC PORT src/system/settings.c LIBS SDL3::SDL3)
# How a session is held to real time (system/netplay.c whole): which vblanks wait and how long, and a stall taken out
# of the count. Both clocks are the test's own.
xg_port_test(netplaypacetest src/system/test/netplaypacetest.c GC LIBS SDL3::SDL3)
# The netplay menu's saved port and input delay clamped at load (system/netplay_settings.c).
xg_port_test(netplay_settingstest src/system/test/netplay_settingstest.c PORT src/system/netplay_settings.c)
# The online roster lobby's proposal check (system/netplay_launch.c whole, xg-8dmmf): a refusal's text cleared by
# the review that follows it; the session and the socket stubbed, no network.
xg_port_test(netplaylaunchtest src/system/test/netplaylaunchtest.c PORT src/system/arena_roster.c LIBS SDL3::SDL3)
# MDEC decoder: measured vectors; given the four disc images, retail movie frames.
xg_port_test(mdectest src/mdec/test/mdectest.c PORT src/mdec/mdec.c src/mdec/vlc.c)
# The MDEC and VLC decoders' world parts: a fresh part is power-on, a swap undoes itself.
xg_port_test(partswaptest src/mdec/test/partswaptest.c PORT src/mdec/mdec.c src/mdec/vlc.c)
# LIBPRESS's world of its own: fresh, no ResetCallback inside, callbacks and staging kept apart.
xg_port_test(mdec_pressworldtest src/mdec/test/pressworldtest.c PORT src/mdec/libpress.c src/mdec/mdec.c
    src/mdec/vlc.c)
# Save states: the codec on memory-like data and damaged input, and libc's seed through savestate.c (included).
xg_port_test(state_codectest src/system/test/statecodectest.c GC
    PORT src/system/statecodec.c src/system/libc.c LIBS SDL3::SDL3)
xg_port_test(stateharnesstest src/system/test/stateharnesstest.c)
# The interrupt side's and SPU's world (system/world.c) against stub parts: create, destroy, allocation failures.
xg_port_test(system_hwworldparts src/system/test/hwworldparts.c PORT src/system/world.c)
# LIBAPI's BIOS events (system/libapi.c, included) against stub hw calls: descriptors, delivery, TestEvent, pending.
xg_port_test(system_apievents src/system/test/apievents.c)
# LIBAPI's root counters (system/libapi.c, included) against stub hw calls: mode, rate, wrap, generation guard.
xg_port_test(system_apircnt src/system/test/apircnt.c)
# LIBAPI's world part (system/libapi.c, included): fresh is power-on, a swap undoes itself, one-flag critical section.
xg_port_test(system_apiparts src/system/test/apiparts.c)
# The same world's order and guards: power-on between the swaps, the SPU's bytes exchanged, enter/leave guards.
xg_port_test(system_hwworldorder src/system/test/hwworldorder.c PORT src/system/world.c)
xg_port_test(stateschematest src/system/test/stateschematest.c
    PORT src/system/stateschema.c src/system/json.c src/system/statecodec.c)
# statecanon.py convert in C (system/stateconvert.c): two small layouts of one program; with a state pair,
# the conversion tools/test_stateconvert_c.py compares with statecanon's.
xg_port_test(stateconverttest src/system/test/stateconverttest.c src/system/stateconvert.c
    DEFINES XG_TRACE_STATE_GUARD PORT src/system/stateschema.c src/system/json.c src/system/statecodec.c)
xg_port_test(rewindpacktest src/system/test/rewindpacktest.c PORT src/system/statecodec.c LIBS SDL3::SDL3 m)
# The state file's header (the engine id, region, disc, app version), thumbnail and body round trip.
xg_port_test(statefiletest src/system/test/statefiletest.c PORT src/system/statefile.c src/system/statecodec.c
    src/system/settings.c src/system/release.c third_party/monocypher/monocypher.c
    third_party/monocypher/monocypher-ed25519.c LIBS SDL3::SDL3 m)
xg_port_test(stateportabletest src/system/test/stateportabletest.c PORT src/system/statefile.c src/system/statecodec.c
    src/system/stateconvert.c src/system/stateschema.c src/system/json.c src/system/settings.c src/system/release.c
    third_party/monocypher/monocypher.c third_party/monocypher/monocypher-ed25519.c LIBS SDL3::SDL3 m)
xg_port_test(stateslotstest src/system/test/stateslotstest.c src/system/stateslots.c src/system/statefile.c
    DEFINES XG_STATE_SLOTS_TEST PORT
    src/system/stateabout.c src/system/statecodec.c src/system/settings.c src/system/release.c
    third_party/monocypher/monocypher.c third_party/monocypher/monocypher-ed25519.c LIBS SDL3::SDL3 m)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_options(stateslotstest PRIVATE -Wl,--wrap=fcntl)
    target_compile_definitions(stateslotstest PRIVATE TEST_FILE_LOCKS)
endif()
# Which release a copy is (release.c, xg-4oq.14.1): versions, release files, the state header's version.
xg_port_test(releasetest src/system/test/releasetest.c PORT src/system/release.c src/system/statefile.c
    src/system/statecodec.c src/system/settings.c third_party/monocypher/monocypher.c
    third_party/monocypher/monocypher-ed25519.c LIBS SDL3::SDL3 m)
# A release's update manifest and its Ed25519 signature (update/update_manifest.c, xg-4oq.14.2;
# Monocypher, port/third_party/monocypher): RFC 8032's vectors, a signed fixture, refusals.
xg_port_test(updatemanifesttest src/update/test/updatemanifesttest.c PORT src/update/update_manifest.c
    src/system/release.c third_party/monocypher/monocypher.c third_party/monocypher/monocypher-ed25519.c
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/third_party/monocypher" LIBS SDL3::SDL3 m)
# The update check (update/update_check.c, xg-4oq.14.3) with a fake fetcher: the setting, the daily
# rule, a manifest judged (newer, latest, skipped, switched off, untrusted), no request when off.
# With "--fetch URL" it fetches through this system's own fetcher (update_fetch.c) instead.
xg_port_test(updatechecktest src/update/test/updatechecktest.c PORT src/update/update_check.c
    src/update/update_fetch.c src/update/update_manifest.c src/system/http.c src/system/release.c src/system/settings.c
    third_party/monocypher/monocypher.c third_party/monocypher/monocypher-ed25519.c
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/third_party/monocypher" LIBS SDL3::SDL3 m $<$<BOOL:${WIN32}>:winhttp>)
# The one-click update (update/update_install.c, update_archive.c with puff, xg-4oq.14.4): zip and
# tar.gz read and refused, the download checked, files unpacked beside a copy and swapped, undone,
# finished after a crash, tidied; with a fake fetcher and download, in a folder of its own.
# "--unpack ARCHIVE" lists an archive as the updater reads it (tools/test_update_install.py).
xg_port_test(updateinstalltest src/update/test/updateinstalltest.c PORT src/update/update_install.c
    src/update/update_archive.c src/update/update_check.c src/update/update_fetch.c src/update/update_manifest.c
    src/system/http.c src/system/release.c src/system/settings.c src/system/engine.c third_party/puff/puff.c
    third_party/monocypher/monocypher.c third_party/monocypher/monocypher-ed25519.c
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/third_party/monocypher" "${CMAKE_CURRENT_SOURCE_DIR}/third_party/puff"
    LIBS SDL3::SDL3 m)
if(WIN32)
    target_link_libraries(updateinstalltest PRIVATE winhttp ole32)
endif()
# These include gp0.c whole and link only what their checks reach: GC drops the functions whose callees
# (Vulkan, texture, VRAM layers) are undefined. Load-bearing: GNU ld for ELF and lld only resolve the
# sections they keep, GNU ld for PE (MinGW) resolves every input section, so these link on ELF hosts only.
# rewindpacktest and battlepacingtest define their unreached callees instead and link everywhere without it.
xg_port_test(batchrastertest src/gpu/test/batchrastertest.c GC PORT src/gpu/vram.c LIBS SDL3::SDL3 m)
xg_port_test(seamreusetest src/gpu/test/seamreusetest.c GC LIBS SDL3::SDL3 m)
xg_port_test(spansteptest src/gpu/test/spansteptest.c GC LIBS SDL3::SDL3 m)
xg_port_test(battlepacingtest src/system/test/battlepacingtest.c src/system/slowdown.c
    DEFINES slowdownVSyncReturn=observedSlowdownVSyncReturn
    PORT src/system/libetc.c src/system/speedup.c src/system/settings.c LIBS SDL3::SDL3 m)
xg_port_test(battlepacingtest_boot src/system/test/battlepacingtest.c src/system/slowdown.c
    DEFINES XG_TEST_BOOT_ALIGNMENT slowdownVSyncReturn=observedSlowdownVSyncReturn
    PORT src/system/libetc.c src/system/speedup.c src/system/settings.c LIBS SDL3::SDL3 m)
# hw.c's host presentation budget and display lock across clock changes (includes hw.c whole).
xg_port_test(hostpolltest src/system/test/hostpolltest.c
    PORT src/system/displaylock.c src/system/settings.c LIBS SDL3::SDL3 m)
# The stepped clock when an interrupt crosses the next deadline (includes hw.c whole).
xg_port_test(hwclocktest src/system/test/hwclocktest.c LIBS SDL3::SDL3 m)
xg_port_test(cputimetest src/system/test/cputimetest.c LIBS SDL3::SDL3 m)
# display_lock on and off, its tolerance's clamp and its re-check (xg-bjl8n; includes displaylock.c whole).
xg_port_test(displaylocktest src/system/test/displaylocktest.c PORT src/system/settings.c LIBS SDL3::SDL3 m)
# ps1time.c's model tables as gpuCycles and init use them (xg-ezb88; includes ps1time.c whole).
xg_port_test(ps1timetest src/system/test/ps1timetest.c LIBS m)
# XG_QUIT_AT's parse and what quitAtInit starts from it (xg-zqj6i; includes quit_at.c whole).
xg_port_test(quitattest src/system/test/quitattest.c LIBS SDL3::SDL3)
xg_port_test(imagejobtest src/gpu/test/imagejobtest.c LIBS SDL3::SDL3 Vulkan::Headers)
# XG_TILT_RADIUS's clamp to DofConstants' 16-bit field (scene_env.h, xg-i7nb4).
xg_port_test(scene_envtest src/gpu/test/scene_envtest.c LIBS m)
# Footstep dust's steps: sides, frame rates, the world map's moving origin (scene_dust.h, xg-12d2).
xg_port_test(scene_dusttest src/gpu/test/scene_dusttest.c LIBS m)
# The game's own stack: a function run on the thread's stack from the game's (gamestack.c gameStackOnHost).
xg_port_test(gamestacktest src/system/test/gamestacktest.c PORT src/system/gamestack.c LIBS SDL3::SDL3)
# The game's identity in a save's free tail (gameid.c).
xg_port_test(gameidtest src/system/test/gameidtest.c PORT src/system/gameid.c LIBS SDL3::SDL3 m)
# portTodo reports each name once, past the 512 its table once held (todo.c, xg-vjkwp).
xg_port_test(todotest src/system/test/todotest.c PORT src/system/todo.c)
# The settings menu's dialogue text colours: entries 1 and 2 of the text CLUT (uidata.c, xg-x2q9g).
xg_port_test(uidatatest src/system/test/uidatatest.c PORT src/system/uidata.c)
# The word pictures' table walk and merge on tables it builds (xg-xpcqp; includes wordpictures.c whole).
xg_port_test(wordpicturestest src/system/test/wordpicturestest.c)
# The save folder (system/settings.h userFolder): XG_DATA_DIR, a portable copy's portable.txt, SDL's folder
# otherwise. The test compiles settings.c in itself (each case starts from nothing).
xg_port_test(userfoldertest src/system/test/userfoldertest.c LIBS SDL3::SDL3)
# Battle speed (xg-mrj.2): hw.c's audio clock, libapi.c's root counter 2 and
# battlespeed.c's decisions (includes the three whole); gameplay.c's enemy-info
# Select rule beside its chord. (settings.c and gameplay.c compiled here:
# tools/test_story_battle_speed.py builds its own test with these commands.)
xg_port_test(battlespeedtest src/system/test/battlespeedtest.c src/system/settings.c src/system/gameplay.c
    LIBS SDL3::SDL3 m)
# The stall watchdog in the app's background (stall.c, xg-mrj.3.19): SDL's
# lifecycle events, polls without a thread or a clock.
xg_port_test(stallwatchtest src/system/test/stallwatchtest.c PORT src/system/stall.c src/system/symbols.c
    LIBS SDL3::SDL3 m)
# A run's log file and a crash's lines in it (crashlog.c, xg-ev49y): runs of the test itself that crash on each kind
# of stack and thread. Exported names are not needed: the executable's own symbol table names its functions.
xg_port_test(crashlogtest src/system/test/crashlogtest.c PORT src/system/crashlog.c src/system/logaddress.c
    src/system/runlog.c src/system/symbols.c src/system/gamestack.c LIBS SDL3::SDL3)
# The safe-point audit's count (safeaudit.c, xg-4htah): a stretch past SAFE_WAIT counted when parks come every
# 2nd or 3rd vblank, and measured in vblanks before the first safe point; its own report, no clock.
xg_port_test(safeaudittest src/system/test/safeaudittest.c PORT src/system/safeaudit.c)
# Save states from the gamepad (statepad.c, xg-dv76): Select+R1 and Select+L1 with the setting on,
# and Select kept from the game as a chord's (includes statepad.c and selectchord.c whole).
xg_port_test(statepadtest src/system/test/statepadtest.c PORT src/system/settings.c LIBS SDL3::SDL3 m)
xg_port_test(stateanchortest src/system/test/stateanchortest.c PORT src/system/statecodec.c LIBS SDL3::SDL3)
xg_port_test(gte_precisiontest src/gte/test/precisiontest.c PORT src/gte/gte.c src/gte/precision.c LIBS m)
# The GTE and LIBGTE against results measured in the Beetle PSX core (gte_vectors.inc, from tools/beetle_gte.py).
xg_port_test(gte_vectortest src/gte/test/vectortest.c PORT src/gte/gte.c src/gte/precision.c src/gte/libgte.c
    LIBS m)
xg_port_test(model_geometrytest src/game/main/test/geometrytest.c src/game/main/render.c
    PORT src/gte/gte.c src/gte/precision.c LIBS m)
# (the game's C and the GTE it calls compiled here, each function in its own section)
xg_port_test(thin_geometrytest src/game/main/test/thin_geometrytest.c
    src/game/battling/ground.c src/game/battling/shadow.c src/game/worldmap/ground.c
    "${XG_GAME_ROOT}/src/main/light.c" "${XG_GAME_ROOT}/src/battle/b_800B15D8.c"
    src/system/memory.c src/gte/libgte.c src/gte/gte.c src/gte/precision.c GC LIBS m)
if(WIN32)
    target_compile_options(thin_geometrytest PRIVATE -mcmodel=small -fno-asynchronous-unwind-tables -fno-unwind-tables)
endif()
# A match's end, Rematch / Leave (game/main/arena.c): who decides, the presses, and its lines as game text,
# in each release's words.
xg_port_test(arenaprompttest src/game/main/test/arenaprompttest.c src/game/main/arena.c GC)
xg_port_test(arenaprompttest_jp src/game/main/test/arenaprompttest.c src/game/main/arena.c GC VERSION JP)
xg_port_test(slidestacktest src/game/field/test/slidestacktest.c
    src/game/field/slidestack.c src/game/main/retailheap.c)
xg_port_test(retailheaptest src/game/main/test/retailheaptest.c)
xg_port_test(lzsstest src/game/main/test/lzsstest.c)
# The disc model conversions (convert.c) on a synthetic model and lone block: fields, pointers, typed ranges.
xg_port_test(modelconverttest src/game/main/test/modelconverttest.c)
# The table readers (trig.c) on a synthetic table, and misc.c's clearMemoryRange.
xg_port_test(trigtest src/game/main/test/trigtest.c src/game/main/trig.c src/game/main/misc.c)
# The canonical save states' typed ranges (statetypes.c): type hashing, update, overflow, compaction.
xg_port_test(statetypestest src/game/main/test/statetypestest.c)
# The field loop's waits' safe point (field/resume.c with statetypes.c): the pause and the controller wait save at
# PC_SAFE_FIELD_WAIT and a load takes that wait up; the loop's top, the menus and the other modes as before.
xg_port_test(fieldwaitresumetest src/game/field/test/fieldwaitresumetest.c)
# The palette fades (palette.c) on the software GTE: clamps, zero count, transparency, carry.
xg_port_test(palettetest src/game/main/test/palettetest.c src/game/main/palette.c
    PORT src/gte/gte.c src/gte/precision.c LIBS m)
xg_port_test(gallery_mediatest src/extras/test/mediatest.c PORT src/extras/gallery_refs.c)
# The offset bundle reader (files.c): xgBundleParse's bounds and xgBundleMember, the sandbox stubbed.
xg_port_test(extras_bundletest src/extras/test/bundletest.c PORT src/extras/files.c)
# The Gear animation VM's op check (models_vm.c): xgMechaOpSafe's bounds in both copies.
xg_port_test(extras_modelsvmtest src/extras/test/modelsvmtest.c PORT src/extras/models_vm.c)
# The LZSS stream check (files.c): xgLzssCheck's walk and refusals, the sandbox stubbed; xgFieldSectionBytes' ends.
xg_port_test(extras_lzsschecktest src/extras/test/lzsschecktest.c PORT src/extras/files.c src/extras/field_assets.c)
# The sound file readers (files.c): xgWdsPresets' count overflow, xgSedsEffects, xgSmdsName.
xg_port_test(extras_soundfiletest src/extras/test/soundfiletest.c PORT src/extras/files.c)
xg_port_test(gallery_battletest src/extras/test/battletest.c PORT src/extras/gallery_battle.c)
xg_port_test(gallery_scenetest src/extras/test/scenetest.c PORT src/extras/gallery_scene.c src/system/options.c
    LIBS SDL3::SDL3)
xg_port_test(options_gamestatetest src/system/test/options_gamestatetest.c PORT src/system/options.c
    LIBS SDL3::SDL3)
xg_port_test(optionstest src/system/test/optionstest.c PORT src/system/options.c LIBS SDL3::SDL3)

# Gameplay tests drive real game C with synthetic state. xg_gameplay_code
# compiles game files like the game (VERSION selects another release).
# xg_gameplay_test is an xg_port_test of a
# test with the gameplay and settings code (PORT: more of the platform layer)
# and, off Windows, the GAME object libraries and HOST files of the platform
# layer it needs (GC drops the rest of each overlay).
function(xg_gameplay_code name)
    cmake_parse_arguments(T "" "VERSION" "" ${ARGN})
    if(NOT T_VERSION)
        set(T_VERSION ${XG_VERSION})
    endif()
    add_library(${name} OBJECT EXCLUDE_FROM_ALL ${T_UNPARSED_ARGUMENTS})
    target_include_directories(${name} PRIVATE "${XG_GAME_ROOT}/include")
    target_compile_definitions(${name} PRIVATE PLATFORM_PC VERSION_${T_VERSION} _LANGUAGE_C)
    target_compile_options(${name} PRIVATE ${XG_GAME_OPTIONS} -ffunction-sections -fdata-sections
        $<$<BOOL:${WIN32}>:-fno-asynchronous-unwind-tables;-fno-unwind-tables>)
endfunction()

function(xg_gameplay_test name)
    cmake_parse_arguments(T "" "" "SOURCES;PORT;GAME;HOST" ${ARGN})
    set(game)
    if(NOT WIN32)
        foreach(lib IN LISTS T_GAME)
            list(APPEND game $<TARGET_OBJECTS:${lib}>)
        endforeach()
        list(APPEND T_PORT ${T_HOST})
    endif()
    xg_port_test(${name} ${T_SOURCES} ${game} PORT src/system/gameplay.c src/system/settings.c ${T_PORT}
        GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie> LIBS SDL3::SDL3)
endfunction()

if(NOT WIN32)
    xg_gameplay_code(fieldcompass_code "${XG_GAME_ROOT}/src/field/f_80072140.c"
        "${XG_GAME_ROOT}/src/field/f_80078B5C.c" "${XG_GAME_ROOT}/src/field/f_8006FDEC.c"
        "${XG_GAME_ROOT}/src/field/f_800972F4.c")
    set(fieldcompass_game $<TARGET_OBJECTS:fieldcompass_code>
        src/gte/libgte.c src/gte/gte.c src/gte/precision.c)
endif()
xg_port_test(fieldcompasstest src/game/field/test/fieldcompasstest.c ${fieldcompass_game}
    PORT src/system/settings.c GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>
    LIBS SDL3::SDL3 m)

# The field selector and the port GTE it calls, with a synthetic walkmesh.
xg_gameplay_code(fieldwalkmesh_code "${XG_GAME_ROOT}/src/field/f_80078B5C.c")
xg_port_test(fieldwalkmeshtest src/game/field/test/fieldwalkmeshtest.c
    $<TARGET_OBJECTS:fieldwalkmesh_code> $<TARGET_OBJECTS:fieldaction_code>
    src/gte/libgte.c src/gte/gte.c src/gte/precision.c
    DEFINES XG_FIELDWALKMESH_MOVE_CHECK
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie> LIBS m)

# Field talk dispatch with synthetic actors and script slots.
xg_gameplay_code(fieldaction_code "${XG_GAME_ROOT}/src/field/f_8008083C.c")
xg_port_test(fieldactiontest src/game/field/test/fieldactiontest.c
    $<TARGET_OBJECTS:fieldaction_code>
    src/gte/libgte.c src/gte/gte.c src/gte/precision.c
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie> LIBS m)
xg_port_test(fieldinteractionrangetest src/game/field/test/fieldinteractionrangetest.c
    $<TARGET_OBJECTS:fieldaction_code>
    src/gte/libgte.c src/gte/gte.c src/gte/precision.c
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie> LIBS m)
xg_port_test(fieldinteractionboxtest src/game/field/test/fieldinteractionboxtest.c
    $<TARGET_OBJECTS:fieldaction_code>
    src/gte/libgte.c src/gte/gte.c src/gte/precision.c
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie> LIBS m)
# Link the real effect dispatcher while recording sequence lifecycle calls.
xg_gameplay_code(fieldmoviesound_code "${XG_GAME_ROOT}/src/main/sound.c")
target_compile_definitions(fieldmoviesound_code PRIVATE
    stopAllSounds=unusedStopAllSounds loadSequence=unusedLoadSequence
    unloadSequence=unusedUnloadSequence)
xg_port_test(fieldmoviesoundcursortest src/game/field/test/fieldmoviesoundcursortest.c
    $<TARGET_OBJECTS:fieldaction_code> $<TARGET_OBJECTS:fieldmoviesound_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)
# Save state and restart requests (savestate.c, included): what waits, what is refused, where the game parks, and what
# a load resets. The game's own soft reset runs for a restart asked for while the game still boots (xg-eifpv).
xg_gameplay_code(softreboot_code "${XG_GAME_ROOT}/src/main/kernel.c" "${XG_GAME_ROOT}/src/main/sound.c")
xg_port_test(staterequesttest src/system/test/staterequesttest.c $<TARGET_OBJECTS:softreboot_code>
    PORT src/system/options.c GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie> LIBS SDL3::SDL3)
# The sprite arena's clear on the PC (shape_transfer.c) leaves a freed arena alone (xg-ux8up): the real file,
# with the heap and the state's typed ranges recorded.
xg_gameplay_code(shapetransfer_code "${XG_GAME_ROOT}/src/main/shape_transfer.c")
xg_port_test(shapetransferarenatest src/game/main/test/shapetransferarenatest.c
    $<TARGET_OBJECTS:shapetransfer_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Field-script opcode checks with the real interpreter and operand readers.
xg_gameplay_code(fieldflagbranch_code "${XG_GAME_ROOT}/src/field/f_800A19B0.c"
    "${XG_GAME_ROOT}/src/field/f_800A1730.c"
    "${XG_GAME_ROOT}/src/field/f_800AA9DC.c"
    "${XG_GAME_ROOT}/src/field/f_8009CF70.c"
    "${XG_GAME_ROOT}/src/field/f_8009DA1C.c"
    "${XG_GAME_ROOT}/src/field/f_80096214.c"
    "${XG_GAME_ROOT}/src/field/f_80091944.c"
    "${XG_GAME_ROOT}/src/field/f_80099AC0.c")
xg_port_test(fieldflagbranchtest src/game/field/test/fieldflagbranchtest.c
    $<TARGET_OBJECTS:fieldflagbranch_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Touch-script redispatch with the real collision scan and STOP opcode.
xg_port_test(fieldtouchrearmtest src/game/field/test/fieldtouchrearmtest.c
    $<TARGET_OBJECTS:fieldaction_code> $<TARGET_OBJECTS:fieldflagbranch_code>
    src/gte/libgte.c src/gte/gte.c src/gte/precision.c
    GC OPTIONS -fno-pie
    LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie> -Wl,--wrap=getScriptEntryPoint LIBS m)

# Mesh touch latch and vertical step reset across contact loss.
xg_port_test(fieldmeshtouchlatchtest src/game/field/test/fieldmeshtouchlatchtest.c
    $<TARGET_OBJECTS:fieldaction_code>
    src/gte/libgte.c src/gte/gte.c src/gte/precision.c
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie> LIBS m)

# Predicted radial platform contact, step carry and release.
xg_port_test(fieldplatformcarrytest src/game/field/test/fieldplatformcarrytest.c
    $<TARGET_OBJECTS:fieldaction_code>
    src/gte/libgte.c src/gte/gte.c src/gte/precision.c
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie> LIBS m)

# Run the stationary push decay fixture against each engine's field code.
function(xg_fieldpushdecay_test name XG_GAME_ROOT enhanced)
    xg_gameplay_code(${name}_code "${XG_GAME_ROOT}/src/field/f_8008083C.c")
    xg_port_test(${name} src/game/field/test/fieldpushdecaytest.c
        $<TARGET_OBJECTS:${name}_code>
        src/gte/libgte.c src/gte/gte.c src/gte/precision.c
        DEFINES FIELD_PUSH_DECAY_ENHANCED=${enhanced}
        GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie> LIBS m)
endfunction()
xg_fieldpushdecay_test(fieldpushdecaytest "${XG_ROOT}" 0)
xg_fieldpushdecay_test(fieldpushdecaytest_enhanced "${XG_ROOT}/engine" 1)

# Radial side-push buildup and quarter-step transfer.
xg_port_test(fieldsidepushtest src/game/field/test/fieldsidepushtest.c
    $<TARGET_OBJECTS:fieldaction_code>
    src/gte/libgte.c src/gte/gte.c src/gte/precision.c
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie> LIBS m)

# Enhanced side-push buildup and transfer between native ticks.
xg_port_test(fieldpushoffticktest src/game/field/test/fieldpushoffticktest.c
    $<TARGET_OBJECTS:fieldpushdecaytest_enhanced_code>
    src/gte/libgte.c src/gte/gte.c src/gte/precision.c
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie> LIBS m)
target_include_directories(fieldpushoffticktest BEFORE PRIVATE "${XG_ROOT}/engine/include")

# Contact selection across overlapping radial platforms.
xg_port_test(fieldcontactselectiontest src/game/field/test/fieldcontactselectiontest.c
    $<TARGET_OBJECTS:fieldaction_code>
    src/gte/libgte.c src/gte/gte.c src/gte/precision.c
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie> LIBS m)

# Actor sound slots with synthetic projection and recorded channel calls.
xg_port_test(fieldactorsoundslotstest src/game/field/test/fieldactorsoundslotstest.c
    $<TARGET_OBJECTS:fieldaction_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Field music polling budget and stream completion with a synthetic sector.
xg_port_test(fieldmusicpolltest src/game/field/test/fieldmusicpolltest.c
    $<TARGET_OBJECTS:fieldaction_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

xg_port_test(fieldmusicstatetest src/game/field/test/fieldmusicstatetest.c
    $<TARGET_OBJECTS:fieldaction_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

xg_port_test(fieldsoundchannelstest src/game/field/test/fieldsoundchannelstest.c
    $<TARGET_OBJECTS:fieldaction_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Pad-mask opcodes with the real handlers and operand reader.
xg_gameplay_code(gameplay_fieldpadmask_code "${XG_GAME_ROOT}/src/field/f_80096078.c"
    "${XG_GAME_ROOT}/src/field/f_800AA9DC.c")
xg_port_test(gameplay_fieldpadmasktest src/game/field/test/fieldpadmasktest.c
    $<TARGET_OBJECTS:gameplay_fieldpadmask_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Party HP/MP opcodes with the real field overlay and operand readers.
xg_gameplay_code(gameplay_fieldpartyadjust_code "${XG_GAME_ROOT}/src/field/f_80096844.c"
    "${XG_GAME_ROOT}/src/field/f_8009CF70.c"
    "${XG_GAME_ROOT}/src/field/f_800AA9DC.c"
    "${XG_GAME_ROOT}/src/field/f_800A19B0.c")
xg_port_test(gameplay_fieldpartyadjusttest src/game/field/test/fieldpartyadjusttest.c
    $<TARGET_OBJECTS:gameplay_fieldpartyadjust_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)
xg_port_test(gameplay_fieldpartyscripttest src/game/field/test/fieldpartyscripttest.c
    $<TARGET_OBJECTS:gameplay_fieldpartyadjust_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)
xg_port_test(gameplay_fieldvarbitopstest src/game/field/test/fieldvarbitopstest.c
    $<TARGET_OBJECTS:gameplay_fieldpartyadjust_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)
xg_port_test(gameplay_fieldvarmathopstest src/game/field/test/fieldvarmathopstest.c
    $<TARGET_OBJECTS:gameplay_fieldpartyadjust_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Field CD wait, movie lifecycle, and white faders use the same field overlay object.
xg_gameplay_code(gameplay_fieldmovie_code "${XG_GAME_ROOT}/src/field/f_800A55B8.c")
xg_port_test(gameplay_fieldcdwaittest src/game/field/test/fieldcdwaittest.c
    $<TARGET_OBJECTS:gameplay_fieldmovie_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)
xg_port_test(gameplay_fieldmovielifecycletest src/game/field/test/fieldmovielifecycletest.c
    $<TARGET_OBJECTS:gameplay_fieldmovie_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)
xg_port_test(gameplay_fieldwhitefadetest src/system/test/fieldwhitefadetest.c
    $<TARGET_OBJECTS:gameplay_fieldmovie_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Field movie opcode with the real script operand reader.
xg_gameplay_code(gameplay_fieldmovieop_code "${XG_GAME_ROOT}/src/field/f_80086D8C.c"
    "${XG_GAME_ROOT}/src/field/f_800AA9DC.c"
    "${XG_GAME_ROOT}/src/field/f_800A19B0.c")
xg_port_test(gameplay_fieldmovieoptest src/game/field/test/fieldmovieoptest.c
    $<TARGET_OBJECTS:gameplay_fieldmovieop_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Actor-owned particle stops with the real field code.
xg_gameplay_code(gameplay_fieldparticlestop_code "${XG_GAME_ROOT}/src/field/f_800A9274.c")
xg_port_test(gameplay_fieldparticlestoptest src/system/test/fieldparticlestoptest.c
    $<TARGET_OBJECTS:gameplay_fieldparticlestop_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Distortion parameter steps with the real setter and fixture-owned state.
xg_gameplay_code(gameplay_fielddistortionparams_code "${XG_GAME_ROOT}/src/field/f_800A47D4.c")
xg_port_test(gameplay_fielddistortionparamstest src/system/test/fielddistortionparamstest.c
    $<TARGET_OBJECTS:gameplay_fielddistortionparams_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Progress and gold opcodes with the real operand readers and variable access.
xg_gameplay_code(gameplay_fieldprogressgold_code "${XG_GAME_ROOT}/src/field/f_80096644.c"
    "${XG_GAME_ROOT}/src/field/f_80095F24.c"
    "${XG_GAME_ROOT}/src/field/f_800AA9DC.c"
    "${XG_GAME_ROOT}/src/field/f_800A19B0.c")
xg_port_test(gameplay_fieldprogressgoldtest src/game/field/test/fieldprogressgoldtest.c
    $<TARGET_OBJECTS:gameplay_fieldprogressgold_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Restore mounted Gear script flags after field resume.
xg_gameplay_code(gameplay_fieldgearscriptflags_code "${XG_GAME_ROOT}/src/field/f_800ACE24.c")
xg_port_test(gameplay_fieldgearscriptflagstest src/game/field/test/fieldgearscriptflagstest.c
    $<TARGET_OBJECTS:gameplay_fieldgearscriptflags_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Field Gear animation track allocation with a fixture-owned pool.
xg_gameplay_code(gameplay_fieldmechatrackpool_code "${XG_GAME_ROOT}/src/field_mecha/field_mecha.c")
xg_port_test(gameplay_fieldmechatrackpooltest src/game/field/test/fieldmechatrackpooltest.c
    $<TARGET_OBJECTS:gameplay_fieldmechatrackpool_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Field Gear keyframe poses with fixture-owned bones and animation tracks.
xg_gameplay_code(gameplay_fieldmechaposecheck_code "${XG_GAME_ROOT}/src/field_mecha/field_mecha.c")
xg_port_test(gameplay_fieldmechaposechecktest src/game/field/test/fieldmechaposechecktest.c
    $<TARGET_OBJECTS:gameplay_fieldmechaposecheck_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Field Gear animation target lookup with fixture-owned selector state.
xg_gameplay_code(gameplay_fieldmechatarget_code "${XG_GAME_ROOT}/src/field_mecha/fm_801E34BC.c")
xg_port_test(gameplay_fieldmechatargettest src/game/field/test/fieldmechatargettest.c
    $<TARGET_OBJECTS:gameplay_fieldmechatarget_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# The field/world-map encounter countdowns, and the field roll's music.
xg_gameplay_code(gameplay_encounter_code "${XG_GAME_ROOT}/src/field/f_80078B5C.c"
    "${XG_GAME_ROOT}/src/field/f_80086D8C.c" "${XG_GAME_ROOT}/src/worldmap/w_800736DC.c"
    "${XG_GAME_ROOT}/src/main/sequencer.c" "${CMAKE_CURRENT_SOURCE_DIR}/src/game/main/songkind.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/game/main/battlemusic.c")
# The world map's encounter timer asks for Perfect Works' half encounters and story mode (system/perfectworks.c).
xg_gameplay_test(gameplay_encountertest SOURCES src/system/test/gameplaytest.c
    PORT src/system/perfectworks.c src/system/pwsig.c GAME gameplay_encounter_code)
if(NOT WIN32)
    target_link_options(gameplay_encountertest PRIVATE -Wl,--wrap=setInitialEncounterData)
endif()

# Re-arming field dialogue choices with a reused window and actor.
xg_gameplay_code(gameplay_fieldchoicereset_code "${XG_GAME_ROOT}/src/field/f_8009BB0C.c"
    "${XG_GAME_ROOT}/src/field/f_8007DCF8.c" "${XG_GAME_ROOT}/src/main/dialog.c")
xg_port_test(gameplay_fieldchoiceresettest src/system/test/fieldchoiceresettest.c
    $<TARGET_OBJECTS:gameplay_fieldchoicereset_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Confirm an open field choice and read it back through the waiting opcode.
xg_port_test(gameplay_fieldchoiceconfirmtest src/system/test/fieldchoiceconfirmtest.c
    $<TARGET_OBJECTS:gameplay_fieldchoicereset_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>
        -Wl,--wrap=addDialogWindowsToOTSub2 -Wl,--wrap=updateAndRenderTextForDialogWindow)

# Wrap an open field choice and check its absolute text highlight.
xg_port_test(gameplay_fieldchoicewraptest src/system/test/fieldchoicewraptest.c
    $<TARGET_OBJECTS:gameplay_fieldchoicereset_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>
        -Wl,--wrap=addDialogWindowsToOTSub2 -Wl,--wrap=updateAndRenderTextForDialogWindow)

# Release a dialog by its script owner and reuse the slot for a new owner.
xg_port_test(gameplay_fielddialogreusetest src/system/test/fielddialogreusetest.c
    $<TARGET_OBJECTS:gameplay_fieldchoicereset_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Native name-entry buffers with synthetic save data.
xg_gameplay_code(gameplay_nameentrybuffers_code "${XG_GAME_ROOT}/src/menu_name_entry/ne_801C5040.c")
xg_port_test(gameplay_nameentrybufferstest src/system/test/nameentrybufferstest.c
    $<TARGET_OBJECTS:gameplay_nameentrybuffers_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Native name-entry button routing with synthetic pad frames.
xg_port_test(gameplay_nameentryinputtest src/system/test/nameentryinputtest.c
    $<TARGET_OBJECTS:gameplay_nameentrybuffers_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Memory-card cursor setup with synthetic coordinates.
xg_gameplay_code(gameplay_menucardcursor_code "${XG_GAME_ROOT}/src/menu/m_801D1EB0.c")
xg_port_test(gameplay_menucardcursortest src/system/test/menucardcursortest.c
    $<TARGET_OBJECTS:gameplay_menucardcursor_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Save-slot eligibility and cursor selection with synthetic card state.
xg_gameplay_code(gameplay_menusaveeligibility_code "${XG_GAME_ROOT}/src/menu/m_801C8D78.c")
xg_port_test(gameplay_menusaveeligibilitytest src/system/test/menusaveeligibilitytest.c
    $<TARGET_OBJECTS:gameplay_menusaveeligibility_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)
xg_port_test(gameplay_menupartylayouttest src/system/test/menupartylayouttest.c
    $<TARGET_OBJECTS:gameplay_menusaveeligibility_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)
xg_port_test(gameplay_menusavegridtest src/system/test/menusavegridtest.c
    $<TARGET_OBJECTS:gameplay_menusaveeligibility_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Main-menu party-card digits and play time with synthetic stats and ticks.
xg_gameplay_code(gameplay_menupartydigits_code "${XG_GAME_ROOT}/src/menu/m_801C65F4.c")
xg_port_test(gameplay_menupartydigitstest src/system/test/menupartydigitstest.c
    $<TARGET_OBJECTS:gameplay_menusaveeligibility_code>
    $<TARGET_OBJECTS:gameplay_menupartydigits_code>
    $<TARGET_OBJECTS:gameplay_menuitemrecipient_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Status submenu label placement and visibility with synthetic menu state.
xg_port_test(gameplay_statussublabeltest src/system/test/statussublabeltest.c
    $<TARGET_OBJECTS:gameplay_menucardcursor_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Consumable recipient selection and character info cards with synthetic party data.
xg_gameplay_code(gameplay_menuitemrecipient_code "${XG_GAME_ROOT}/src/menu/m_801D3674.c")
xg_port_test(gameplay_menuitemrecipienttest src/system/test/menuitemrecipienttest.c
    $<TARGET_OBJECTS:gameplay_menuitemrecipient_code>
    $<TARGET_OBJECTS:gameplay_menupartydigits_code>
    PORT src/gpu/prim.c
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Status shows character weight in kilograms in JP.
xg_gameplay_code(gameplay_menuitemrecipient_jp_code "${XG_GAME_ROOT}/src/menu/m_801D3674.c" VERSION JP)
xg_gameplay_code(gameplay_menupartydigits_jp_code "${XG_GAME_ROOT}/src/menu/m_801C65F4.c" VERSION JP)
xg_port_test(gameplay_menuitemrecipienttest_jp src/system/test/menuitemrecipienttest.c VERSION JP
    $<TARGET_OBJECTS:gameplay_menuitemrecipient_jp_code>
    $<TARGET_OBJECTS:gameplay_menupartydigits_jp_code>
    PORT src/gpu/prim.c
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Field Item, Skills and Status menus with synthetic items and party state.
xg_gameplay_code(gameplay_menuitempicker_code "${XG_GAME_ROOT}/src/menu/m_801D9F98.c"
    "${XG_GAME_ROOT}/src/menu/m_801E3088.c" "${XG_GAME_ROOT}/src/menu/m_801C65F4.c"
    "${XG_GAME_ROOT}/src/menu/m_801E0F78.c" "${XG_GAME_ROOT}/src/menu/m_801DBE54.c"
    "${XG_GAME_ROOT}/src/menu/m_801E2BE4.c" src/game/menu/comfort.c src/game/menu/coach_menu.c
    src/game/main/coach.c)
xg_port_test(gameplay_menuitempickertest src/system/test/menuitempickertest.c
    $<TARGET_OBJECTS:gameplay_menuitempicker_code> $<TARGET_OBJECTS:gameplay_menuitemrecipient_code>
    $<TARGET_OBJECTS:gameplay_menusaveeligibility_code>
    PORT src/system/pwmenu.c
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>
    -Wl,--wrap=setupPartyCard -Wl,--wrap=processLoadSaveMenuSub1
    -Wl,--wrap=menuDraw -Wl,--wrap=iniMenuContext364And380 -Wl,--wrap=processLoadSaveMenuSub7Sub0
    -Wl,--wrap=initItemMenu -Wl,--wrap=setupItemMenuSelection
    -Wl,--wrap=runSkillMenu -Wl,--wrap=runEtherListMenu -Wl,--wrap=freeEtherListMenu
    -Wl,--wrap=loadSharedMenuData2 -Wl,--wrap=setupCharacterNameLabel
    -Wl,--wrap=setupStatusMenuForCharacter3Sub2 -Wl,--wrap=setupStatusScreenEquipNames)

# On-foot party Ether casts with synthetic HP, MP and ability records.
xg_port_test(gameplay_menuethercasttest src/system/test/menuethercasttest.c
    $<TARGET_OBJECTS:gameplay_menuitempicker_code> $<TARGET_OBJECTS:gameplay_menuitemrecipient_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>
    -Wl,--wrap=menuDraw -Wl,--wrap=iniMenuContext364And380 -Wl,--wrap=processLoadSaveMenuSub7Sub0
    -Wl,--wrap=playMenuSoundEffect)

# Single-target Ether selection and cleanup with a sparse synthetic party.
xg_port_test(gameplay_menuethertargettest src/system/test/menuethertargettest.c
    $<TARGET_OBJECTS:gameplay_menuitempicker_code> $<TARGET_OBJECTS:gameplay_menuitemrecipient_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>
    -Wl,--wrap=menuDraw -Wl,--wrap=iniMenuContext364And380 -Wl,--wrap=processLoadSaveMenuSub7Sub0
    -Wl,--wrap=playMenuSoundEffect)

# Main menu setup and info card slide transitions with a sparse synthetic party.
xg_gameplay_code(gameplay_menuinfocard_code "${XG_GAME_ROOT}/src/menu/m_801D29A8.c")
xg_port_test(gameplay_menuinfocardstatetest src/system/test/menuinfocardstatetest.c
    $<TARGET_OBJECTS:gameplay_menuinfocard_code> $<TARGET_OBJECTS:gameplay_menuitempicker_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>
    -Wl,--wrap=menuDraw -Wl,--wrap=updateCharacterInfoCard -Wl,--wrap=j_setupMenuContext4E0
    -Wl,--wrap=countField33C_C -Wl,--wrap=playMenuSoundEffect -Wl,--wrap=updateGoldDisplay
    -Wl,--wrap=setupMenuContext364)

# Field Item scrollbar arithmetic with sparse synthetic inventory IDs.
xg_port_test(gameplay_itemscrolltest src/system/test/itemscrolltest.c
    $<TARGET_OBJECTS:gameplay_menuitempicker_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Party Change cards and confirmation with synthetic active and reserve rosters.
xg_gameplay_code(gameplay_menupartyswap_code "${XG_GAME_ROOT}/src/menu_party/pt_801C5018.c")
xg_gameplay_code(gameplay_partycard_code "${XG_GAME_ROOT}/src/main/font.c" src/game/menu/resume.c)
xg_port_test(gameplay_menupartyswaptest src/system/test/menupartyswaptest.c
    $<TARGET_OBJECTS:gameplay_menupartyswap_code> $<TARGET_OBJECTS:gameplay_partycard_code> PORT src/gpu/prim.c
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Party Change reserve roster with synthetic character availability.
xg_port_test(gameplay_partyreservebuildtest src/system/test/partyreservebuildtest.c
    $<TARGET_OBJECTS:gameplay_menupartyswap_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Shop owned counts with duplicate and missing inventory IDs.
xg_gameplay_code(gameplay_shopinventorycount_code "${XG_GAME_ROOT}/src/menu_shop/sh_801CC720.c")
xg_port_test(gameplay_shopinventorycounttest src/system/test/shopinventorycounttest.c
    $<TARGET_OBJECTS:gameplay_shopinventorycount_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Ordinary shop equipped-item masks with synthetic character availability.
xg_gameplay_code(gameplay_shopequippedmask_code "${XG_GAME_ROOT}/src/menu_shop/sh_801CC720.c"
    "${XG_GAME_ROOT}/src/menu_shop/sh_801C5040.c")
xg_port_test(gameplay_shopequippedmasktest src/system/test/shopequippedmasktest.c
    $<TARGET_OBJECTS:gameplay_shopequippedmask_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Gear submenu board and leave decisions with scripted input.
xg_gameplay_code(gameplay_menugearswitch_code "${XG_GAME_ROOT}/src/menu/m_801E23CC.c")
xg_port_test(gameplay_menugearswitchtest src/system/test/menugearswitchtest.c
    $<TARGET_OBJECTS:gameplay_menugearswitch_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# On-foot weapon candidate eligibility, and Square's strongest weapon on foot and for a Gear,
# with synthetic inventory and equipment.
xg_gameplay_code(gameplay_equipcandidates_code "${XG_GAME_ROOT}/src/menu/m_801DE29C.c"
    "${XG_GAME_ROOT}/src/menu/m_801C65F4.c"
    "${XG_GAME_ROOT}/src/menu/m_801E3088.c" src/game/menu/comfort.c)
xg_gameplay_test(gameplay_equipcandidatestest SOURCES src/system/test/equipcandidatestest.c
    GAME gameplay_equipcandidates_code)
# The objects with the bitmask and stat routines also contain presentation code.
target_link_options(gameplay_equipcandidatestest PRIVATE
    -Wl,--wrap=menuDraw -Wl,--wrap=loadSharedMenuData2 -Wl,--wrap=initMenuContext_1DE0
    -Wl,--wrap=playMenuSoundEffect)

# Ground location-entry decisions with synthetic exit rows and input edges.
xg_gameplay_code(gameplay_worldmapentryinput_code "${XG_GAME_ROOT}/src/worldmap/w_800907F4.c")
xg_port_test(gameplay_worldmapentryinputtest src/system/test/worldmapentryinputtest.c
    $<TARGET_OBJECTS:gameplay_worldmapentryinput_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)
xg_port_test(gameplay_worldmapexitlookuptest src/system/test/worldmapexitlookuptest.c
    $<TARGET_OBJECTS:gameplay_worldmapentryinput_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Cheats: the settings, and the battle's side (damage, EP and fuel, costs, knock-out statuses); the
# combat test below links its hooks too.
xg_gameplay_code(gameplay_cheats_code "${CMAKE_CURRENT_SOURCE_DIR}/src/game/battle/cheats.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/game/battle/practice.c")
xg_gameplay_test(gameplay_cheatstest SOURCES src/game/battle/test/cheatstest.c GAME gameplay_cheats_code)
xg_gameplay_test(gameplay_practicetest SOURCES src/game/battle/test/practicetest.c
    $<TARGET_OBJECTS:gameplay_cheats_code>)
xg_port_test(gameplay_practicetest_jp src/game/battle/test/practicetest.c
    src/game/battle/cheats.c src/game/battle/practice.c VERSION JP
    PORT src/system/gameplay.c src/system/settings.c GC LIBS SDL3::SDL3)

# Perfect Works Build's battle rules (port/src/game/battle/pwb_*.c): the battle's C calls them, so the tests that
# link the battle's C link them and the switchboard too (port/src/system/perfectworks.c).
xg_gameplay_code(gameplay_pwb_code "${CMAKE_CURRENT_SOURCE_DIR}/src/game/battle/pwb_rules.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/game/battle/pwb_battle.c")
set(XG_PW_TEST_PORT src/system/perfectworks.c src/system/pwsig.c)

# Enemy stats at battle load, native HP damage/healing, turn timing, Attack and Item targets, and Ether admission.
xg_gameplay_code(gameplay_combat_code "${XG_GAME_ROOT}/src/battle_loader/bld_801E4048.c"
    "${XG_GAME_ROOT}/src/battle/b_80085350.c" "${XG_GAME_ROOT}/src/battle/b_80089B50.c"
    "${XG_GAME_ROOT}/src/battle/b_80079674.c" "${XG_GAME_ROOT}/src/battle/b_800769E8.c"
    "${XG_GAME_ROOT}/src/battle/b_80070E2C.c" "${XG_GAME_ROOT}/src/battle/b_800941A4.c"
    "${XG_GAME_ROOT}/src/battle/b_80083FF4.c" "${XG_GAME_ROOT}/src/battle/b_80080AE4.c")
if(NOT WIN32)
    target_sources(gameplay_combat_code PRIVATE "${XG_GAME_ROOT}/src/battle/b_8008B478.c"
        "${XG_GAME_ROOT}/src/battle/b_8008AC88.c")
endif()
xg_gameplay_test(gameplay_combattest SOURCES src/system/test/combattest.c PORT ${XG_PW_TEST_PORT}
    GAME gameplay_combat_code gameplay_pwb_code gameplay_cheats_code HOST src/gte/libgte.c)
if(NOT WIN32)
    target_link_options(gameplay_combattest PRIVATE -Wl,--wrap=rand -Wl,--wrap=pcCheatDamage
        -Wl,--wrap=freeBattleVar1_AE -Wl,--wrap=freeBattleVar1_96
        -Wl,--wrap=removeTargetSelectionCursors -Wl,--wrap=removeBillyWindow
        -Wl,--wrap=battleRenderDebugAndMain -Wl,--wrap=abilitySelectTarget
        -Wl,--wrap=performAttack -Wl,--wrap=updateGearHudFuel
        -Wl,--wrap=loadGearCommandText -Wl,--wrap=drawCircleMenuGearSpecial_update -Wl,--wrap=executeAbility
        -Wl,--wrap=performAttackSub3 -Wl,--wrap=performAttackSub6
        -Wl,--wrap=initJumpData -Wl,--wrap=moveEntityToOtherEntity -Wl,--wrap=moveEntityToShootEntity
        -Wl,--wrap=updateTargetSelectionMarkerSub1 -Wl,--wrap=cancelJumpAnim
        -Wl,--wrap=battleSoundEffect -Wl,--wrap=battleInitPoly4
        -Wl,--wrap=loadImageSync -Wl,--wrap=battleSetupStringInPolyFT4Large)
endif()

# The Select enemy-info window's rows (port/src/game/battle/enemyinfo.h) on synthetic battle entities.
xg_port_test(gameplay_enemyinfotest src/system/test/enemyinfotest.c)

# EXP and gold on the result screen.
xg_gameplay_code(gameplay_reward_code "${XG_GAME_ROOT}/src/battle_result/br_801DE5C4.c")
xg_gameplay_test(gameplay_rewardtest SOURCES src/system/test/rewardtest.c GAME gameplay_reward_code)
if(NOT WIN32 AND XG_ENGINE_OWN STREQUAL "original")
    target_sources(gameplay_reward_code PRIVATE "${XG_GAME_ROOT}/src/battle/b_80089B50.c")
    target_compile_definitions(gameplay_reward_code PRIVATE XG_REWARD_WALLET_TEST)
    target_compile_definitions(gameplay_rewardtest PRIVATE XG_REWARD_WALLET_TEST)
endif()

# Deathblow practice in the native attack resolution.
xg_gameplay_code(gameplay_deathblow_code "${XG_GAME_ROOT}/src/battle/b_800941A4.c")
xg_gameplay_test(gameplay_deathblowtest SOURCES src/system/test/deathblowtest.c PORT ${XG_PW_TEST_PORT}
    GAME gameplay_deathblow_code gameplay_pwb_code)

# Perfect Works Build's battle rules: the arithmetic alone, and the battle's C with them, each feature on and off
# (the test switches the features itself).
xg_port_test(pwbrulestest src/game/battle/test/pwbrulestest.c src/game/battle/pwb_rules.c)

# A mixed match's item lists (port/src/game/battle/mixeditems.c): an item used, and the per-id inventory.
xg_port_test(mixeditemstest src/game/battle/test/mixeditemstest.c src/game/battle/mixeditems.c)
xg_gameplay_test(gameplay_pwbattletest SOURCES src/game/battle/test/pwbattletest.c
    GAME gameplay_deathblow_code gameplay_pwb_code)

# The party COM's plan on foot (revive, heal item, Combo, attack or defend) and its first press.
xg_gameplay_code(gameplay_com_code "${CMAKE_CURRENT_SOURCE_DIR}/src/game/battle/com.c")
xg_gameplay_test(gameplay_comtest SOURCES src/game/battle/test/comtest.c GAME gameplay_com_code)

# Uninterrupted combos: the setting and its decisions for the battle sprite VM.
xg_gameplay_code(gameplay_uninterrupted_code "${CMAKE_CURRENT_SOURCE_DIR}/src/game/battle/combo.c")
xg_gameplay_test(gameplay_uninterruptedtest SOURCES src/system/test/uninterruptedtest.c GAME gameplay_uninterrupted_code)

# Battle cue privacy and jump gating with a synthetic sound-effect sequence.
xg_gameplay_code(gameplay_battlecue_code "${XG_GAME_ROOT}/src/battle/b_8008A274.c")
xg_port_test(gameplay_battlecuetest src/system/test/battlecuetest.c
    $<TARGET_OBJECTS:gameplay_battlecue_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Battling Gear gauge admission, overheat cost and action accounting.
xg_gameplay_code(gameplay_battlinggauge_code "${XG_GAME_ROOT}/src/battling/bl_800732CC.c")
xg_port_test(gameplay_battlinggaugetest src/system/test/battlinggaugetest.c
    $<TARGET_OBJECTS:gameplay_battlinggauge_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Battling Gear input FIFO capacity, cursor wraparound and reset.
xg_gameplay_code(gameplay_battlinginputqueue_code "${XG_GAME_ROOT}/src/battling/bl_80075060.c")
xg_port_test(gameplay_battlinginputqueuetest src/system/test/battlinginputqueuetest.c
    $<TARGET_OBJECTS:gameplay_battlinginputqueue_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Gear HUD marker movement with scripted RNG.
xg_gameplay_code(gameplay_gearhudmarkerpath_code "${XG_GAME_ROOT}/src/battle/b_8008860C.c")
xg_port_test(gameplay_gearhudmarkerpathtest src/system/test/gearhudmarkerpathtest.c
    $<TARGET_OBJECTS:gameplay_gearhudmarkerpath_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Battle status sprite lookup, deletion and spawn with synthetic tasks.
xg_gameplay_code(gameplay_battlestatussprite_code "${XG_GAME_ROOT}/src/battle/b_800BFC80.c")
xg_port_test(gameplay_battlestatusspritetest src/system/test/gameplay_battlestatusspritetest.c
    $<TARGET_OBJECTS:gameplay_battlestatussprite_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Sound submenu navigation and audio-mode selection.
xg_gameplay_code(gameplay_soundmenu_code "${XG_GAME_ROOT}/src/menu/m_801D9808.c")
xg_port_test(gameplay_soundmenutest src/system/test/gameplay_soundmenutest.c
    $<TARGET_OBJECTS:gameplay_soundmenu_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Save submenu label configuration selection.
xg_port_test(gameplay_savelabelconfigtest src/system/test/gameplay_savelabelconfigtest.c
    $<TARGET_OBJECTS:gameplay_soundmenu_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Memory card event registration and handle order.
xg_port_test(gameplay_cardeventtest src/system/test/gameplay_cardeventtest.c
    $<TARGET_OBJECTS:gameplay_soundmenu_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Memory card session callback ownership and teardown state.
xg_port_test(gameplay_cardsessiontest src/system/test/gameplay_cardsessiontest.c
    $<TARGET_OBJECTS:gameplay_soundmenu_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Polygon shade modes and menu box packet parity.
xg_gameplay_code(gameplay_menupolyshade_code "${XG_GAME_ROOT}/src/menu/m_801E8018.c")
xg_port_test(gameplay_menupolyshadetest src/system/test/gameplay_menupolyshadetest.c
    $<TARGET_OBJECTS:gameplay_menupolyshade_code> PORT src/gpu/prim.c
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Polygon geometry, UV wrapping and shade modes on a local FT4 packet.
xg_port_test(gameplay_menupolysetuptest src/system/test/menupolysetuptest.c
    $<TARGET_OBJECTS:gameplay_menupolyshade_code> PORT src/gpu/prim.c
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Label placement and selection flags across menu modes.
xg_port_test(gameplay_menulabelselectiontest src/system/test/gameplay_menulabelselectiontest.c
    $<TARGET_OBJECTS:gameplay_menupolyshade_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Main menu glyph placement and selection across polygon buffers.
xg_port_test(gameplay_mainmenuglyphtest src/system/test/gameplay_mainmenuglyphtest.c
    $<TARGET_OBJECTS:gameplay_menupolyshade_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Save submenu glyph staging and selection redraw.
xg_port_test(gameplay_savesubmenuglyphtest src/system/test/gameplay_savesubmenuglyphtest.c
    $<TARGET_OBJECTS:gameplay_menupolyshade_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

xg_port_test(gameplay_battledigitstest src/game/battle/test/battledigitstest.c
    $<TARGET_OBJECTS:gameplay_battlecue_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

xg_port_test(gameplay_battleeventwaittest src/game/battle/test/battleeventwaittest.c
    $<TARGET_OBJECTS:gameplay_battlecue_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

xg_port_test(gameplay_battleexpticktest src/game/battle/test/battleexpticktest.c
    $<TARGET_OBJECTS:gameplay_battlecue_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

xg_port_test(gameplay_battlehudticktest src/system/test/battlehudticktest.c
    $<TARGET_OBJECTS:gameplay_battlecue_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Battle geometry and trail sampling with synthetic curve weights.
xg_gameplay_code(gameplay_battlegeometry_code "${XG_GAME_ROOT}/src/battle/b_800BFC80.c")
xg_port_test(gameplay_battlegeometrytest src/system/test/battlegeometrytest.c
    $<TARGET_OBJECTS:gameplay_battlegeometry_code>
    src/gte/libgte.c src/gte/gte.c src/gte/precision.c
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie> LIBS m)

# Disable battle flashes: additive battle fader suppression and glass-shatter brightness.
xg_gameplay_code(gameplay_battleflashes_code "${XG_GAME_ROOT}/src/battle/b_800B15D8.c" "${XG_GAME_ROOT}/src/battle/b_800B6F0C.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/game/battle/wide_shatter.c")
xg_gameplay_test(gameplay_battleflashestest SOURCES src/system/test/battleflashestest.c GAME gameplay_battleflashes_code)

# Battle mecha slot swaps, idle override and draw gate with synthetic mechas.
xg_gameplay_code(gameplay_mechaslots_code "${XG_GAME_ROOT}/src/battle/b_800A8B0C.c")
xg_port_test(gameplay_mechaslotstest src/system/test/mechaslotstest.c
    $<TARGET_OBJECTS:gameplay_mechaslots_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Billy Gear ammo lookup, loading and battle copies.
xg_gameplay_code(gameplay_billygearload_code "${XG_GAME_ROOT}/src/battle/b_8009E268.c")
xg_port_test(gameplay_billygearloadtest src/system/test/billygearloadtest.c
    $<TARGET_OBJECTS:gameplay_billygearload_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Gear status message indices, aliases and exact-bit lookup.
xg_port_test(gameplay_gearstatusmessagetest src/system/test/gearstatusmessagetest.c
    $<TARGET_OBJECTS:gameplay_billygearload_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Billy Gear attack dispatch and ammo depletion in the engine mirror.
xg_gameplay_code(gameplay_billygearspend_code "${XG_ROOT}/engine/src/battle/b_8009E268.c")
target_include_directories(gameplay_billygearspend_code BEFORE PRIVATE "${XG_ROOT}/engine/include")
xg_port_test(gameplay_billygearspendtest src/system/test/billygearspendtest.c
    $<TARGET_OBJECTS:gameplay_billygearspend_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)
target_include_directories(gameplay_billygearspendtest BEFORE PRIVATE "${XG_ROOT}/engine/include")

# Gear attack effect writes on a synthetic battle target.
xg_port_test(gameplay_gearattackeffectstest src/system/test/gearattackeffectstest.c
    $<TARGET_OBJECTS:gameplay_billygearload_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Battle mecha collider dimensions and root scaling.
xg_port_test(gameplay_mechacollidertest src/system/test/mechacollidertest.c
    $<TARGET_OBJECTS:gameplay_mechaslots_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Battle mecha animation lookahead on synthetic damage entries.
xg_port_test(gameplay_mechaanimpeektest src/system/test/mechaanimpeektest.c
    $<TARGET_OBJECTS:gameplay_mechaslots_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Battle mecha animation selectors return a slot and a separate target mask.
xg_port_test(gameplay_mechatargetmasktest src/system/test/mechatargetmasktest.c
    src/game/battle/mirror.c $<TARGET_OBJECTS:gameplay_mechaslots_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Battle mecha subtree visibility, track release and enabled flag transfer.
xg_gameplay_code(gameplay_mechatracks_code "${XG_GAME_ROOT}/src/battle/b_8009EBA8.c")
xg_port_test(gameplay_mechabonestest src/system/test/mechabonestest.c
    $<TARGET_OBJECTS:gameplay_mechaslots_code> $<TARGET_OBJECTS:gameplay_mechatracks_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)

# Auto-run: the field's run button read the other way round, where the game listens to it.
xg_gameplay_code(gameplay_autorun_code "${CMAKE_CURRENT_SOURCE_DIR}/src/game/field/autorun.c")
xg_gameplay_test(gameplay_autoruntest SOURCES src/system/test/autoruntest.c GAME gameplay_autorun_code)

# Field Party Change with the field VM, actor binding and follower history.
# Keep openFieldMenu's probes separate from the VM and renderer definitions.
xg_gameplay_code(gameplay_partychange_code src/game/field/partyroom.c
    "${XG_GAME_ROOT}/src/field/f_80078B5C.c" "${XG_GAME_ROOT}/src/field/f_80086D8C.c")
target_compile_definitions(gameplay_partychange_code PRIVATE setVar=partyMenuSetVar
    copyScreenToTransitionStrips=partyMenuCopyScreen runMenuReturnScript=partyMenuReturnScript
    clearFieldOrderingTable=partyMenuClearOT initFontSystem=partyMenuInitFont)
xg_gameplay_code(gameplay_partygraphics_code "${XG_GAME_ROOT}/src/field/f_80072140.c" "${XG_GAME_ROOT}/src/main/pad.c")
xg_gameplay_test(gameplay_partychangetest SOURCES src/system/test/partychangetest.c
    GAME gameplay_partychange_code gameplay_partygraphics_code fieldaction_code fieldflagbranch_code
    HOST src/system/pad.c src/system/selectchord.c src/gte/libgte.c src/gte/gte.c src/gte/precision.c
    src/system/statefile.c src/system/statecodec.c src/system/stateconvert.c src/system/stateschema.c
    src/system/json.c src/system/release.c third_party/monocypher/monocypher.c third_party/monocypher/monocypher-ed25519.c)
if(NOT WIN32)
    # The safe point fixture also includes stateportable.c, which needs the host headers.
    target_sources(gameplay_partychangetest PRIVATE src/game/field/test/partymenustate.c)
    target_compile_definitions(gameplay_partychangetest PRIVATE pcDiscardQueuedFieldStart=partyMenuDiscardQueuedFieldStart)
endif()
target_link_libraries(gameplay_partychangetest PRIVATE m)

# A jump pressed as a random battle comes (Original-game bug fixes).
xg_gameplay_code(gameplay_battlejump_code "${CMAKE_CURRENT_SOURCE_DIR}/src/game/field/battlejump.c")
xg_gameplay_test(gameplay_battlejumptest SOURCES src/system/test/battlejumptest.c GAME gameplay_battlejump_code)

# Dialogue speed, hold and auto-advance settings.
xg_gameplay_test(gameplay_dialoguetest SOURCES src/system/test/dialoguetest.c src/system/netplay.c
    src/system/netplay_core.c src/system/arena.c src/system/perfectworks.c src/system/speedup.c)
target_compile_definitions(gameplay_dialoguetest PRIVATE XG_DIALOGUE_TERMS_TEST)
if(MINGW)
    # Drop unused game and transport dependencies before the PE linker resolves them.
    target_compile_options(gameplay_dialoguetest PRIVATE -flto)
    target_link_options(gameplay_dialoguetest PRIVATE -flto)
endif()

# Netplay's party checks and the status line a session's end writes, on synthetic records.
xg_gameplay_test(gameplay_netplaypartytest SOURCES src/system/test/netplaypartytest.c src/system/netplay.c
    src/system/netplay_core.c src/system/arena.c src/system/perfectworks.c src/system/speedup.c
    src/card/party.c src/card/saves.c)
target_compile_definitions(gameplay_netplaypartytest PRIVATE XG_NETPLAY_PARTY_TEST)
if(MINGW)
    # Drop unused game and transport dependencies before the PE linker resolves them.
    target_compile_options(gameplay_netplaypartytest PRIVATE -flto)
    target_link_options(gameplay_netplaypartytest PRIVATE -flto)
endif()

# The stored field60slow setting the options and presets read (xg-dzg).
xg_gameplay_test(gameplay_field60slowtest SOURCES src/system/test/field60slowtest.c)

# The retry setting's checkpoint of a battle.
xg_gameplay_code(gameplay_retry_code "${CMAKE_CURRENT_SOURCE_DIR}/src/game/main/retry.c")
xg_gameplay_test(gameplay_retrytest SOURCES src/system/test/retrytest.c GAME gameplay_retry_code)

# Gauntlets: the run's plan, settings and records, and the game's side.
xg_gameplay_code(gameplay_gauntlet_code "${CMAKE_CURRENT_SOURCE_DIR}/src/game/main/gauntlet.c")
xg_gameplay_test(gameplay_gauntlettest SOURCES src/system/test/gauntlettest.c PORT src/system/gauntlet.c
    GAME gameplay_gauntlet_code)

# The original bug fixes in the gear shop, menus and battle.
xg_gameplay_code(gameplay_bugfix_code "${XG_GAME_ROOT}/src/menu_gear_shop/gs_801D1304.c")
# Route the Gear Shop transaction to fixture UI without replacing the item shop's UI.
foreach(helper askYesNoQuestion setupShopTotalNumber iniMenuContext364And380 menuDraw
        setupDraw428 disableDraw428 processLoadSaveMenuSub7Sub0 playMenuSoundEffect)
    target_compile_definitions(gameplay_bugfix_code PRIVATE ${helper}=gearShopTest_${helper})
endforeach()
xg_gameplay_code(gameplay_bugfix_save_code "${XG_GAME_ROOT}/src/menu/m_801E3088.c")
# The two overlays normally keep identically named helpers local to each module.
foreach(helper applyGearAccessoryBonuses applyGearArmorStats applyGearEngineStats applyGearFrameStats
        applyGearWeaponStats computeGearAgilityPenalty computeGearStatusStats)
    target_compile_definitions(gameplay_bugfix_save_code PRIVATE ${helper}=save_${helper})
endforeach()
xg_gameplay_code(gameplay_bugfix_battle_code "${XG_GAME_ROOT}/src/battle/b_800941A4.c" "${XG_GAME_ROOT}/src/battle/b_800B7C28.c")
xg_gameplay_code(gameplay_bugfix_equip_code "${XG_GAME_ROOT}/src/menu/m_801DE29C.c")
xg_gameplay_code(gameplay_bugfix_shop_code "${XG_GAME_ROOT}/src/menu_shop/sh_801C5040.c"
    "${XG_GAME_ROOT}/src/menu_shop/sh_801CC720.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/game/field/sfxkeep.c")
foreach(helper completeShopSale findInventoryCount initMenuContext_1DE0 setupMenuContext364 setupMenuContext4E0)
    target_compile_definitions(gameplay_bugfix_shop_code PRIVATE ${helper}=shop_${helper})
endforeach()
xg_gameplay_code(gameplay_bugfix_party_code "${XG_GAME_ROOT}/src/menu_party/pt_801C5018.c")
# The party overlay carries its own copy of the menu library the shop's has.
foreach(helper computeMenuBorders disableDraw428 draw380 drawMenu2_sub drawMenu2_sub_sub0 drawMenu2_sub_sub1
        drawMenu2_sub_sub2 drawMenuBackground drawMenuBoxBackground drawMenuBoxBottomFrame drawMenuBoxCorners
        drawMenuBoxInnerFrame drawMenuBoxLeftFrame drawMenuBoxRightFrame drawMenuBoxTopFrame drawMenuBoxes
        drawMenuSpecificElements drawMenu_380 drawMenu_428 fillStringDisplayBuffer iniMenuContext364And380
        initMemoryCardPolyVerts initMenuContext32C initMenuContext330 initMenuContext33C initMenuContext348
        initMenuContext350MainMenu initMenuContext354 initMenuContext4E0 initMenuContext_1DE0 initMenuGlobals
        initMenuTiles1 initMenuTiles1Sub initMenuTiles4 initMenuTiles5 initMenuTiles6 initMenuTilesBottomFrame
        initMenuTilesTopFrame initPrimitives_348_cursor loadBlankImage loadMenuSharedResources menu2CheckBitmask
        menuDraw playMenuSoundEffect processLoadSaveMenuSub7Sub0 resetCursorState resetMenuOddOrEven setupDraw428
        setupMenuContext364 setupMenuContext4E0 setupPolyG4 updateMenuInput)
    target_compile_definitions(gameplay_bugfix_party_code PRIVATE ${helper}=party_${helper})
endforeach()
# The field-script corrections (the test stubs the variables and music calls).
xg_gameplay_code(gameplay_bugfix_field_code "${CMAKE_CURRENT_SOURCE_DIR}/src/game/field/scriptfix.c")
set(bugfix_hob_test)
set(bugfix_hob_host)
if(NOT WIN32)
    set(bugfix_hob_test src/system/test/gametext_hobtest.c)
    set(bugfix_hob_host src/system/gametext_font.c src/system/gametext_disc.c src/system/gametext_pack.c
        src/system/gametext_names.c src/extras/gallery_refs.c src/cd/verify.c ${XG_DISC_PORT})
endif()
xg_gameplay_test(gameplay_bugfixtest SOURCES src/system/test/bugfixtest.c ${bugfix_hob_test}
    PORT ${XG_PW_TEST_PORT} src/system/pwmenu.c
    GAME gameplay_bugfix_code gameplay_bugfix_save_code gameplay_bugfix_battle_code gameplay_bugfix_equip_code
    gameplay_bugfix_shop_code gameplay_bugfix_party_code gameplay_bugfix_field_code gameplay_pwb_code
    HOST src/gpu/prim.c ${bugfix_hob_host})

# Dialogue portraits.
xg_gameplay_code(gameplay_portrait_code "${XG_GAME_ROOT}/src/field/f_8009BB0C.c" "${XG_GAME_ROOT}/src/field/f_8006FDEC.c"
    "${XG_GAME_ROOT}/src/field/f_8007DCF8.c")
xg_gameplay_test(gameplay_portraittest SOURCES src/system/test/portraittest.c src/game/main/retailheap.c
    PORT src/system/portraitfix.c GAME gameplay_portrait_code HOST src/gpu/prim.c)

foreach(module IN LISTS XG_MODULES)
    xg_game_objects(${module})
endforeach()

# Field speed (xg-mrj.6, tools/test_field_speed.py): fieldspeed.c, battlespeed.c's
# vblank on hw.c's clock (the test includes those two whole) and the field's
# own movie calls in game/field/wide.c, compiled as the game's. The rest of
# wide.c reaches the renderer: GC drops it, so this links on ELF hosts only (as
# seamreusetest and spansteptest). fieldspeed.c and settings.c are compiled
# here: tools/test_field_speed.py builds the test again from these commands.
xg_gameplay_code(fieldspeedtest_wide "${CMAKE_CURRENT_SOURCE_DIR}/src/game/field/wide.c")
xg_port_test(fieldspeedtest src/system/test/fieldspeedtest.c src/system/fieldspeed.c src/system/settings.c
    $<TARGET_OBJECTS:fieldspeedtest_wide> PORT src/system/wide_room_note.c
    GC OPTIONS -fno-pie LINK_OPTIONS -no-pie LIBS SDL3::SDL3 m)

# Every module is linked into the executable. tools/pc_link.py generates what
# the game C does not define on the PC: stubs for missing functions (stubs.c),
# each module's data that lives in the PS1 build's assembly (<module>.c, from
# the player's disc, so it stays in the build directory), each module's export
# list, and the overlay table (modules.c). Each module then becomes one
# partially linked object whose symbols are local except its exports, and each
# overlay's data and BSS get their own sections so the port can reset them when
# the game "loads" the overlay again.
# The platform layer: port/src (entry, defaults) and its subsystems. It may use
# the game's types (include/, PLATFORM_PC) next to system headers.
file(GLOB XG_PLATFORM_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/system/*.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/cd/*.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/gpu/*.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/gte/*.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mdec/*.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/spu/*.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/card/*.c")
add_library(platform OBJECT ${XG_PLATFORM_SOURCES} ${XG_MENU_SHORTCUT})
target_compile_features(platform PRIVATE c_std_11)
target_include_directories(platform PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src" "${XG_GAME_ROOT}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/rcheevos/include" "${CMAKE_CURRENT_SOURCE_DIR}/third_party/rcheevos/src")
# XG_ROOT, the repository's folder, only in a development build (XG_DIST above), and only for the two files that read
# it: the others' objects are then the same in every checkout (XG_SHARED_OBJECTS).
if(NOT XG_DIST)
    set(xg_in_platform "$<STREQUAL:$<TARGET_PROPERTY:NAME>,platform>") # (the tests compile engine.c too, without it)
    set(xg_in_plain "$<STREQUAL:$<TARGET_PROPERTY:NAME>,platform_plain>")
    set_property(SOURCE src/main.c src/system/engine.c APPEND PROPERTY COMPILE_DEFINITIONS
        "$<$<OR:${xg_in_platform},${xg_in_plain}>:XG_ROOT=\"${XG_ROOT}\">")
endif()
target_compile_definitions(platform PRIVATE PLATFORM_PC VERSION_${XG_VERSION}
    XG_ENGINE_ENHANCED=${XG_ENGINE_ENHANCED})
if(XG_ENGINE_PART)
    # One engine of an executable with both: its entry's name (main.c) and the other engine in this same file (engine.c).
    target_compile_definitions(platform PRIVATE XG_ENGINE_BOTH=1 XG_ENGINE_ENTRY=${XG_ENGINE_ENTRY})
endif()
if(XG_BOTH_RELEASES)
    # One release of an executable with both: the other release is in this same file (engine.c).
    target_compile_definitions(platform PRIVATE XG_BOTH_RELEASES=1)
endif()
# Save state slots that other builds load (port/src/system/stateportable.c), in every build since
# canonical states' compatibility phase: the first release that writes them is the
# first canonical one, and from then on each release's slots load in every earlier canonical release
# and theirs in it (the state-compat gate at each release cut). OFF writes and converts none: every
# slot is "This version only", as in the releases before.
option(XG_PORTABLE_SLOTS "save state slots that other builds load" ${XG_STATE_SCHEMA})
if(XG_DIST AND (NOT XG_PORTABLE_SLOTS OR NOT XG_STATE_SCHEMA))
    message(FATAL_ERROR "Release builds require XG_PORTABLE_SLOTS and XG_STATE_SCHEMA. "
        "Reused build directories keep cached OFF values. Reconfigure with "
        "-DXG_PORTABLE_SLOTS=ON -DXG_STATE_SCHEMA=ON, or use a fresh build directory with those options.")
endif()
if(NOT XG_PORTABLE_SLOTS)
    target_compile_definitions(platform PRIVATE XG_PORTABLE_SLOTS_OFF=1)
endif()
# -fno-strict-aliasing: platform code reads the game's packets and buffers
# through the same punned views the game uses.
target_compile_options(platform PRIVATE ${XG_PIC_OPTIONS} -fno-strict-aliasing ${XG_WIN32_LAYOUT_OPTIONS})
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(platform PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()
target_link_libraries(platform PRIVATE SDL3::SDL3)
# Slang shader presets, .slang/.slangp (port/src/gpu/shaderchain.c), are
# compiled at run time by Khronos glslang, an optional component: off
# (-DXG_GLSLANG=OFF) or not found, a preset is refused with a note.
option(XG_GLSLANG "Shader presets: link Khronos glslang" ON)
set(XG_GLSLANG_LIBS)
set(XG_GLSLANG_LICENSE "")
if(XG_GLSLANG)
    find_package(glslang CONFIG QUIET)
    if(glslang_FOUND)
        # Some glslang packages reference the optimizer without importing its
        # target. Import it so the link also gets the base SPIRV-Tools library.
        get_target_property(glslang_dependencies glslang::glslang INTERFACE_LINK_LIBRARIES)
        if("SPIRV-Tools-opt" IN_LIST glslang_dependencies AND NOT TARGET SPIRV-Tools-opt)
            find_package(SPIRV-Tools-opt CONFIG REQUIRED)
        endif()
        set(XG_GLSLANG_LIBS glslang::glslang glslang::glslang-default-resource-limits)
        set(XG_GLSLANG_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/glslang/LICENSE.txt")
        target_compile_definitions(platform PRIVATE XG_HAVE_GLSLANG=1)
        target_link_libraries(platform PRIVATE ${XG_GLSLANG_LIBS})
    else()
        message(STATUS "glslang not found: no shader presets (tools/build_glslang_mingw.sh for Windows)")
    endif()
endif()
# AV1 videos in movie packs (port/src/gpu/av1video.c) are decoded by dav1d,
# an optional component: off (-DXG_DAV1D=OFF) or not found, a pack's .webm
# movies are skipped with a note (its PNG frames still work).
option(XG_DAV1D "Movie pack videos: link dav1d (AV1)" ON)
set(XG_DAV1D_LIBS)
set(XG_DAV1D_LICENSE "")
if(XG_DAV1D)
    find_path(XG_DAV1D_INCLUDE dav1d/dav1d.h)
    find_library(XG_DAV1D_LIBRARY NAMES dav1d)
    if(XG_DAV1D_INCLUDE AND XG_DAV1D_LIBRARY)
        set(XG_DAV1D_LIBS "${XG_DAV1D_LIBRARY}")
        set(XG_DAV1D_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/dav1d/COPYING")
        target_compile_definitions(platform PRIVATE XG_HAVE_DAV1D=1)
        target_include_directories(platform PRIVATE "${XG_DAV1D_INCLUDE}")
        target_link_libraries(platform PRIVATE ${XG_DAV1D_LIBS})
    else()
        message(STATUS "dav1d not found: no AV1 movie videos (tools/build_dav1d_mingw.sh for Windows)")
    endif()
endif()
# port/src/gpu/gpu.cmake (optional): Vulkan, shaders.
include("${CMAKE_CURRENT_SOURCE_DIR}/src/gpu/gpu.cmake" OPTIONAL)

# The settings menu (port/src/ui) drawn with Dear ImGui (port/third_party/imgui,
# unmodified): C++ for these files only; the game and the platform layer stay C.
enable_language(CXX)
set(XG_IMGUI_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui")
file(GLOB XG_UI_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/*.cpp")
add_library(ui OBJECT ${XG_UI_SOURCES}
    "${XG_IMGUI_DIR}/imgui.cpp" "${XG_IMGUI_DIR}/imgui_draw.cpp" "${XG_IMGUI_DIR}/imgui_tables.cpp"
    "${XG_IMGUI_DIR}/imgui_widgets.cpp" "${XG_IMGUI_DIR}/backends/imgui_impl_sdl3.cpp"
    "${XG_IMGUI_DIR}/backends/imgui_impl_vulkan.cpp")
target_compile_features(ui PRIVATE cxx_std_17)
# The menu's tests (xg_port_test, above): its C++ with Dear ImGui's, no device.
set(XG_IMGUI_TEST_SOURCES "${XG_IMGUI_DIR}/imgui.cpp" "${XG_IMGUI_DIR}/imgui_draw.cpp"
    "${XG_IMGUI_DIR}/imgui_tables.cpp" "${XG_IMGUI_DIR}/imgui_widgets.cpp")
xg_port_test(ui_motiontest src/ui/test/motiontest.cpp src/ui/motion.cpp ${XG_IMGUI_TEST_SOURCES} CXX
    INCLUDES "${XG_IMGUI_DIR}")
xg_port_test(ui_f1_pagetest src/ui/test/f1_pagetest.cpp ${XG_IMGUI_TEST_SOURCES} CXX
    INCLUDES "${XG_IMGUI_DIR}" LIBS SDL3::SDL3)
xg_port_test(ui_nameentry_edit_test src/ui/test/nameentry_edit_test.cpp src/ui/name_entry.cpp ${XG_IMGUI_TEST_SOURCES} CXX
    INCLUDES "${XG_IMGUI_DIR}" LIBS SDL3::SDL3)
xg_port_test(ui_nameentry_session_test src/ui/test/nameentry_session_test.cpp src/ui/name_entry.cpp ${XG_IMGUI_TEST_SOURCES} CXX
    INCLUDES "${XG_IMGUI_DIR}" LIBS SDL3::SDL3)
xg_port_test(ui_nameentry_grid_test src/ui/test/nameentry_grid_test.cpp CXX)
xg_port_test(ui_nameentry_hit_test src/ui/test/nameentry_hit_test.cpp CXX)
xg_port_test(ui_hotkeytest src/ui/test/hotkeytest.cpp CXX LIBS SDL3::SDL3)
xg_port_test(ui_sfxtest src/ui/test/sfxtest.cpp CXX LIBS SDL3::SDL3)
xg_port_test(ui_menu_soundstest src/ui/test/menu_soundstest.cpp CXX)
xg_port_test(ui_skintest src/ui/test/skintest.cpp src/ui/skin.cpp ${XG_IMGUI_TEST_SOURCES}
    "${XG_IMGUI_DIR}/backends/imgui_impl_sdl3.cpp" CXX
    PORT src/system/settings.c INCLUDES "${XG_IMGUI_DIR}" "${XG_IMGUI_DIR}/backends" LIBS SDL3::SDL3)
# The first-run question and its real settings, with no window, device or fetch.
xg_port_test(updatequestiontest src/ui/test/updatequestiontest.cpp src/ui/updates.cpp
    ${XG_IMGUI_TEST_SOURCES} CXX DEFINES XG_UPDATER=1
    PORT src/update/update_check.c src/update/update_fetch.c src/update/update_manifest.c src/update/update_install.c
    src/update/update_archive.c src/system/http.c src/system/release.c src/system/settings.c src/system/engine.c src/system/openurl.c
    third_party/puff/puff.c third_party/monocypher/monocypher.c third_party/monocypher/monocypher-ed25519.c
    INCLUDES "${XG_IMGUI_DIR}" LIBS SDL3::SDL3 m)
if(WIN32)
    target_link_libraries(updatequestiontest PRIVATE winhttp ole32)
endif()
# Japanese line breaking in the menus' text (xg-em4y): no ImGui, no SDL.
xg_port_test(ui_textwraptest src/ui/test/textwraptest.cpp src/ui/textwrap.cpp CXX)
xg_port_test(ui_legend_inputtest src/ui/test/legend_inputtest.cpp CXX)
xg_port_test(ui_backlog_scrolltest src/ui/test/backlog_scrolltest.cpp CXX)
xg_port_test(ui_backlog_layouttest src/ui/test/backlog_layouttest.cpp ${XG_IMGUI_TEST_SOURCES} CXX
    INCLUDES "${XG_IMGUI_DIR}")
xg_port_test(ui_backlog_closetest src/ui/test/backlog_closetest.cpp ${XG_IMGUI_TEST_SOURCES} CXX
    INCLUDES "${XG_IMGUI_DIR}")
xg_port_test(ui_state_slot_actionstest src/ui/test/state_slot_actionstest.cpp CXX)
xg_port_test(ui_arena_memberpicktest src/ui/test/arena_memberpicktest.cpp CXX)
xg_port_test(ui_arena_partyoutputtest src/ui/test/arena_partyoutputtest.cpp src/ui/arena_saves.cpp
    ${XG_IMGUI_TEST_SOURCES} CXX INCLUDES "${XG_IMGUI_DIR}" LIBS SDL3::SDL3)
xg_port_test(ui_arena_saverefreshtest src/ui/test/arena_saverefreshtest.cpp src/ui/arena_saves.cpp ${XG_IMGUI_TEST_SOURCES} CXX INCLUDES "${XG_IMGUI_DIR}" LIBS SDL3::SDL3)
# Keep the formatters and discard the picker and its UI dependencies at link time.
xg_port_test(ui_arena_partyreasontest src/ui/test/arena_partyreasontest.cpp src/ui/arena_saves.cpp CXX GC
    INCLUDES "${XG_IMGUI_DIR}" LIBS SDL3::SDL3)
xg_port_test(ui_shader_presettest src/ui/test/shader_presettest.cpp CXX
    PORT src/system/settings.c src/gpu/slangp.c LIBS SDL3::SDL3)

target_include_directories(ui PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src" "${XG_IMGUI_DIR}" "${XG_IMGUI_DIR}/backends"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/qrcodegen" "${CMAKE_BINARY_DIR}/gen" "${XG_GAME_ROOT}/include")
# The Vulkan functions come from SDL's loader (as in vk.c); clipboard and the
# shell through SDL on Windows too.
target_compile_definitions(ui PRIVATE PLATFORM_PC VERSION_${XG_VERSION} XG_ENGINE_ENHANCED=${XG_ENGINE_ENHANCED} IMGUI_IMPL_VULKAN_NO_PROTOTYPES
    $<$<BOOL:${WIN32}>:IMGUI_DISABLE_WIN32_FUNCTIONS>)
if(XG_ENGINE_PART)
    target_compile_definitions(ui PRIVATE XG_ENGINE_BOTH=1)
endif()
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    set_source_files_properties(${XG_UI_SOURCES} PROPERTIES COMPILE_OPTIONS "-Wall;-Wextra;-Wno-unused-parameter")
endif()
target_link_libraries(ui PRIVATE SDL3::SDL3 Vulkan::Headers)
# The opt-in update check (port/src/update, xg-4oq.14.3): the question before the game, F1 >
# System > Engine and updates, the system's own HTTPS (system/http.c: WinHTTP, Android's HttpURLConnection,
# libcurl loaded at run time). On in every build to hand out (XG_DIST: each release's packages,
# Linux, Windows, Arch and Gentoo; the Android APK by tools/build_android.sh --updater) since the
# first canonical release, whose save states load both ways with every later one's (xg-4oq.14.7);
# off in a development build. The check is still asked before it ever runs.
# Without it nothing of it is built.
option(XG_UPDATER "the opt-in update check (port/src/update)" ${XG_DIST})
# Monocypher's BLAKE2b and Ed25519 in every build: save states' MAC and cross-device signatures
# (system/statefile.c, xg-89ft.5, xg-htn.60.20.4), and the updater's release manifest signatures.
target_sources(platform PRIVATE third_party/monocypher/monocypher.c third_party/monocypher/monocypher-ed25519.c)
target_include_directories(platform PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/monocypher")
set_source_files_properties(third_party/monocypher/monocypher.c third_party/monocypher/monocypher-ed25519.c
    PROPERTIES COMPILE_OPTIONS "-w")
# The .chd and .pbp readers' libraries (XG_CHDR_SOURCES above), in every build; puff serves the updater too.
target_sources(platform PRIVATE ${XG_CHDR_SOURCES} third_party/puff/puff.c ${XG_RCHEEVOS_SOURCES})
# The QR code of the menu's Report a problem (ui/report.cpp). Android's app has a report screen of its own instead.
if(NOT ANDROID)
    target_sources(platform PRIVATE third_party/qrcodegen/qrcodegen.c)
endif()
if(XG_UPDATER)
    target_sources(platform PRIVATE src/update/update_check.c src/update/update_fetch.c
        src/update/update_manifest.c src/update/update_install.c src/update/update_archive.c)
    target_include_directories(platform PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/puff")
    # A test build of the updater, never a release: the tests' FIXTURE key trusted too, and with
    # XG_UPDATE_TEST_DIR set, the release's files read from that folder instead of the network: an
    # install run end to end on files made locally (docs: port/src/update/update_check.c).
    option(XG_UPDATER_TEST "a test build of the updater (the FIXTURE key, XG_UPDATE_TEST_DIR): never a release" OFF)
    if(XG_UPDATER_TEST)
        if(XG_DIST)
            message(FATAL_ERROR "XG_UPDATER_TEST with XG_DIST: a build to hand out never trusts the test key")
        endif()
        target_compile_definitions(platform PRIVATE XG_UPDATER_TEST=1)
    endif()
    target_compile_definitions(platform PRIVATE XG_UPDATER=1)
    target_compile_definitions(ui PRIVATE XG_UPDATER=1)
endif()
# What the About section says of the build (port/cmake/buildinfo.cmake), looked at again at each build;
# an Android build ships the NDK's C++ runtime, whose licence About shows too.
set(XG_LIBCXX_LICENSE "")
if(ANDROID)
    set(XG_LIBCXX_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/llvm-libcxx/LICENSE.txt")
endif()
add_custom_target(ui_buildinfo
    COMMAND ${CMAKE_COMMAND} -DOUT=${CMAKE_BINARY_DIR}/gen/ui_buildinfo.h -DROOT=${XG_ROOT}
            -DVERSION=${XG_VERSION} "-DTYPE=${CMAKE_BUILD_TYPE}${XG_BUILD_TYPE_SUFFIX}" -DIMGUI_LICENSE=${XG_IMGUI_DIR}/LICENSE.txt
            -DSDL_LICENSE=${SDL3_DIR}/../../../share/licenses/SDL3/LICENSE.txt
            "-DGLSLANG_LICENSE=${XG_GLSLANG_LICENSE}" "-DDAV1D_LICENSE=${XG_DAV1D_LICENSE}"
            "-DLIBCXX_LICENSE=${XG_LIBCXX_LICENSE}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/buildinfo.cmake"
    BYPRODUCTS "${CMAKE_BINARY_DIR}/gen/ui_buildinfo.h"
    VERBATIM)
add_dependencies(ui ui_buildinfo)
# The commit it is made from and the day, apart from the rest: only src/ui/buildrev.cpp has them, so a commit
# does not compile the menu's largest files again.
add_custom_target(ui_buildrev
    COMMAND ${CMAKE_COMMAND} -DOUT=${CMAKE_BINARY_DIR}/gen/ui_buildrev.h -DROOT=${XG_ROOT}
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/buildrev.cmake"
    BYPRODUCTS "${CMAKE_BINARY_DIR}/gen/ui_buildrev.h"
    VERBATIM)
add_dependencies(ui ui_buildrev)
# A compile cache can spell an included file relative to the physical build
# directory, even when Ninja knows it through a symlink. Target dependencies
# order generation before compilation but don't invalidate a clean object.
# Give each consumer a file dependency using the generator's own output path.
set_property(SOURCE src/ui/sections.cpp APPEND PROPERTY OBJECT_DEPENDS "${CMAKE_BINARY_DIR}/gen/ui_buildinfo.h")
set_property(SOURCE src/ui/buildrev.cpp APPEND PROPERTY OBJECT_DEPENDS "${CMAKE_BINARY_DIR}/gen/ui_buildrev.h")

# The extras (port/src/extras/extras.cmake): their C joins the platform layer
# (their asset readers in every build, XG_EXTRAS=OFF too), their C++ the
# menu's library; their own shaders.
include("${CMAKE_CURRENT_SOURCE_DIR}/src/extras/extras.cmake" OPTIONAL)

find_package(Python3 REQUIRED COMPONENTS Interpreter)

# Pixel fallback for Japanese characters absent from the player's native
# font. Normal builds need no system fonts or external font tools.
set(XG_JUKEBOX_FONT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/jukebox-font/glyphs.bin")
set(XG_JUKEBOX_FONT_HEADER "${CMAKE_BINARY_DIR}/gen/jukebox_font.h")
add_custom_command(OUTPUT "${XG_JUKEBOX_FONT_HEADER}"
    COMMAND "${Python3_EXECUTABLE}" "${XG_ROOT}/tools/jukebox_font.py" embed
        "${XG_JUKEBOX_FONT}" "${XG_JUKEBOX_FONT_HEADER}"
    DEPENDS "${XG_JUKEBOX_FONT}" "${XG_ROOT}/tools/jukebox_font.py"
    VERBATIM)
add_custom_target(ui_jukebox_font DEPENDS "${XG_JUKEBOX_FONT_HEADER}")
add_dependencies(ui ui_jukebox_font)
set_property(SOURCE src/ui/assets.cpp src/ui/test/assetstest.cpp
    APPEND PROPERTY OBJECT_DEPENDS "${XG_JUKEBOX_FONT_HEADER}")
# The interface's built-in languages (port/src/ui/l10n.h): the PO catalogs in
# port/src/ui/lang as C++ data (standard library Python only).
file(GLOB XG_L10N_CATALOGS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/lang/*.po")
set(XG_L10N_HEADER "${CMAKE_BINARY_DIR}/gen/l10n_catalogs.h")
add_custom_command(OUTPUT "${XG_L10N_HEADER}"
    COMMAND "${Python3_EXECUTABLE}" "${XG_ROOT}/tools/l10n.py" embed "${XG_L10N_HEADER}" ${XG_L10N_CATALOGS}
    DEPENDS ${XG_L10N_CATALOGS} "${XG_ROOT}/tools/l10n.py"
    VERBATIM)
add_custom_target(ui_l10n DEPENDS "${XG_L10N_HEADER}")
set_property(SOURCE src/ui/l10n.cpp src/shared/l10n_shared.cpp
    APPEND PROPERTY OBJECT_DEPENDS "${XG_L10N_HEADER}")
# XG_SHARED_DATA (in every executable made of parts, XG_ENGINE_PART): what every part would otherwise hold its
# own copy of, the compiled shaders (tools/spv_header.py) and the interface's catalogs (tools/l10n.py embed),
# kept once. The parts' platform and menu only declare them; xg_shared_data defines them, linked into the
# executable once, outside the parts (and into a part's own executable, which links alone).
# In an Android app, which carries a game library for each release and engine, the shaders alone are kept once,
# in a library of their own (xgshaders, below). Without debug information, which would name the build folder:
# each game library's build makes the same file (tools/build_android.sh compares them and packs one).
# XG_PACK_SHADERS: that one copy of the shaders is packed (tools/spv_pack.py), a twentieth of its size, and the
# engine that runs unpacks it at its start (src/gpu/spv_pack.c). Off, it lies in the program as it is: the default
# for Windows, where virus scanners suspect a program that unpacks itself. The gates build both ways (tools/gates.sh).
set(xg_pack_shaders ON)
if(WIN32)
    set(xg_pack_shaders OFF)
endif()
option(XG_PACK_SHADERS "the shaders kept once are packed, and unpacked at the start" ${xg_pack_shaders})
if(XG_ENGINE_PART OR ANDROID)
    target_compile_definitions(platform PRIVATE XG_SHARED_DATA=1)
    # (port/src/shared: no source glob takes it into platform or ui, whose parts must not hold it)
    add_library(xg_shared_data OBJECT src/shared/spv_shared.c)
    target_include_directories(xg_shared_data PRIVATE "${XG_GPU_SHADER_OUT}")
    target_compile_options(xg_shared_data PRIVATE ${XG_PIC_OPTIONS})
    add_dependencies(platform gpu_shader_words)
    add_dependencies(xg_shared_data gpu_shader_words)
    set_property(SOURCE src/gpu/vk.c src/gpu/vk_present.c src/gpu/vk_scene.c src/gpu/spv_pack.c
        src/shared/spv_shared.c APPEND PROPERTY OBJECT_DEPENDS "${XG_GPU_SHADER_WORDS}")
    if(XG_PACK_SHADERS)
        target_compile_definitions(platform PRIVATE XG_PACK_SHADERS=1)
        target_compile_definitions(xg_shared_data PRIVATE XG_PACK_SHADERS=1)
        add_dependencies(xg_shared_data gpu_shader_pack)
        set_property(SOURCE src/shared/spv_shared.c APPEND PROPERTY OBJECT_DEPENDS "${XG_GPU_SHADER_PACK}")
    else()
        set_property(SOURCE src/shared/spv_shared.c APPEND PROPERTY OBJECT_DEPENDS
            "${XG_GPU_SHADER_OUT}/xg_spv_plain.inc" ${XG_GPU_SHADER_INCS})
    endif()
    if(ANDROID)
        target_compile_options(xg_shared_data PRIVATE -g0)
    else()
        target_compile_definitions(ui PRIVATE XG_SHARED_DATA=1)
        target_sources(xg_shared_data PRIVATE src/shared/l10n_shared.cpp)
        target_include_directories(xg_shared_data PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/ui" "${CMAKE_BINARY_DIR}/gen")
        add_dependencies(xg_shared_data ui_l10n)
    endif()
endif()
add_dependencies(ui ui_l10n)
# Netplay's compatibility id (tools/netplay_compat.py): a hash of the sources that decide the game,
# made again at each build, so a Linux and a Windows build of the same game play together.
add_custom_target(netplay_compat
    COMMAND "${Python3_EXECUTABLE}" "${XG_ROOT}/tools/netplay_compat.py" "${CMAKE_BINARY_DIR}/gen/netplay_compat.h"
            ${XG_VERSION} ${XG_ENGINE_OWN}
    BYPRODUCTS "${CMAKE_BINARY_DIR}/gen/netplay_compat.h"
    VERBATIM)
add_dependencies(platform netplay_compat)
set_property(SOURCE src/system/netplay.c APPEND PROPERTY OBJECT_DEPENDS "${CMAKE_BINARY_DIR}/gen/netplay_compat.h")
set_property(SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/src/system/netplay.c" APPEND PROPERTY INCLUDE_DIRECTORIES
    "${CMAKE_BINARY_DIR}/gen")
# The game's text from another source (system/gametext.h): fonts, codes, packs; a US disc's round trip.
# gametext_picture.c is included whole by the test (its pack PNG reader, drawPng, is static).
xg_port_test(gametexttest src/system/test/gametexttest.c PORT src/system/gametext_font.c src/system/gametext_disc.c
    src/system/gametext_pack.c src/system/gametext_member.c src/system/gametext_sprite.c
    src/gpu/pngfast.c src/cd/verify.c ${XG_DISC_PORT} src/cd/swap.c src/system/settings.c LIBS SDL3::SDL3)
# A text image's field sections and font on synthetic tables and sectors, no disc: gametext_disc.c included whole.
xg_port_test(gametext_disctest src/system/test/gametext_disctest.c)
# Bounded authored sprite placement, including aliased records and atomic fallback.
xg_port_test(gametext_spritetest src/system/test/gametext_spritetest.c PORT src/system/gametext_sprite.c)
# Names as the player spells them (system/gametext_names.c): a synthetic font, no disc.
xg_port_test(gametext_namestest src/system/test/gametext_namestest.c PORT src/system/gametext_names.c
    src/system/settings.c LIBS SDL3::SDL3)
# A growing window's size (system/gametext.c, included whole) on a made-up font, table and pack, no disc. What the
# checks never reach is not linked, so on ELF hosts only (as seamreusetest).
xg_port_test(gametext_windowtest src/system/test/gametext_windowtest.c GC PORT src/system/gametext_font.c
    src/system/gametext_pack.c src/system/gametext_names.c src/extras/gallery_refs.c
    src/cd/verify.c ${XG_DISC_PORT} src/system/settings.c LIBS SDL3::SDL3)
# Which of the other release's discs are its own, unpatched, while their files change (system/gametext.c, included
# whole) on made-up images, no disc. ELF hosts only, as gametext_windowtest.
xg_port_test(gametext_releasetest src/system/test/gametext_releasetest.c GC PORT src/system/gametext_font.c
    src/system/gametext_disc.c src/system/gametext_pack.c src/system/gametext_names.c src/extras/gallery_refs.c
    src/cd/verify.c ${XG_DISC_PORT} src/system/settings.c LIBS SDL3::SDL3)
# Which button symbols a text types show the player's button (game/main/dialog_buttons.c, included whole) on made-up
# codes and strings, no disc.
xg_port_test(dialogbuttonstest src/system/test/dialogbuttonstest.c GC)
xg_port_test(ui_l10ntest src/ui/test/l10ntest.cpp src/ui/l10n.cpp CXX PORT src/system/settings.c
    INCLUDES "${CMAKE_BINARY_DIR}/gen" LIBS SDL3::SDL3)
add_dependencies(ui_l10ntest ui_l10n)
if(APPLE)
    xg_darwin_linker()
    set(XG_MODULE_FORMAT --darwin)
elseif(CMAKE_SYSTEM_NAME STREQUAL "FreeBSD")
    # GNU ld allocates COMMON symbols with -r -d. FreeBSD's base lld leaves them unresolved.
    find_program(XG_LD NAMES ld.bfd REQUIRED)
    get_filename_component(XG_BINUTILS_DIR "${XG_LD}" DIRECTORY)
    find_program(XG_OBJCOPY NAMES objcopy HINTS "${XG_BINUTILS_DIR}" REQUIRED)
else()
    find_program(XG_LD NAMES ld REQUIRED)
    find_program(XG_OBJCOPY NAMES objcopy REQUIRED)
endif()
# pc_link's layout probes (a cross build's toolchain file names the host gcc).
if(NOT XG_PROBE_CC)
    set(XG_PROBE_CC "${CMAKE_C_COMPILER}")
endif()
string(TOLOWER "${XG_VERSION}" XG_VERSION_LOWER)
set(XG_GEN_DIR "${CMAKE_BINARY_DIR}/gen")
set(XG_ALL_OBJECTS)
set(XG_GEN_OUTPUTS "${XG_GEN_DIR}/stubs.c" "${XG_GEN_DIR}/modules.c"
    "${XG_GEN_DIR}/stubs.txt" "${XG_GEN_DIR}/tails.txt"
    "${XG_GEN_DIR}/unconverted.txt" "${XG_GEN_DIR}/report.txt")
foreach(module IN LISTS XG_MODULES)
    list(APPEND XG_ALL_OBJECTS $<TARGET_OBJECTS:game_${module}>)
    list(APPEND XG_GEN_OUTPUTS "${XG_GEN_DIR}/${module}.c" "${XG_GEN_DIR}/${module}.exports")
endforeach()
# pc_link also reads the PS1 split (asm/<ver>, rewritten by tools/configure.py,
# which rewrites build.ninja too), the symbol files, and the shared
# handwritten symbol metadata in config/handwritten.yaml.
file(GLOB XG_PCLINK_INPUTS CONFIGURE_DEPENDS
    "${XG_ROOT}/config/${XG_VERSION_LOWER}/symbols/*.txt"
    "${XG_ROOT}/config/${XG_VERSION_LOWER}/*.yaml"
    "${XG_ROOT}/config/handwritten.yaml")
if(EXISTS "${XG_ROOT}/build.ninja")
    list(APPEND XG_PCLINK_INPUTS "${XG_ROOT}/build.ninja")
endif()

# What the link takes from the disc (xg-4oq.8): which of the game's data is
# zero, where its pointers are, and where on the disc each copied byte is.
#   disc    from the PS1 split (asm/<ver>), the extracted images (disc/<ver>)
#           and the PS1 build (build/<ver>), as tools/extract.py,
#           tools/configure.py and ninja leave them.
#   tables  from port/link-tables: the same facts as files (addresses, sizes,
#           offsets and hashes, no game byte), so a checkout without a disc
#           links. They are one region's, one engine's and one platform's,
#           and the source data plans one compiler's: a build they were not
#           made for stops with what differs. The executable reads the game
#           from the player's disc at every start either way.
#   auto    the disc where asm/<ver> is, else the tables.
# XG_WRITE_LINK_TABLES writes a disc-backed build's tables to
# <build>/link-tables; tools/link_tables.py gathers builds' tables into
# port/link-tables and checks them.
set(XG_LINK_FROM "auto" CACHE STRING "What the link reads: auto, disc or tables")
set_property(CACHE XG_LINK_FROM PROPERTY STRINGS auto disc tables)
set(XG_LINK_TABLES "${CMAKE_CURRENT_SOURCE_DIR}/link-tables" CACHE PATH "The link tables (XG_LINK_FROM=tables)")
option(XG_WRITE_LINK_TABLES "Write this disc-backed build's link tables to <build>/link-tables" OFF)
string(TOLOWER "${XG_ENGINE_OWN}-${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR}" XG_TABLES_CONFIG)
set(xg_link_from "${XG_LINK_FROM}")
if(xg_link_from STREQUAL "auto")
    if(EXISTS "${XG_ROOT}/asm/${XG_VERSION_LOWER}")
        set(xg_link_from disc)
    else()
        set(xg_link_from tables)
    endif()
endif()
set(XG_LINK_INPUTS)
set(XG_LINK_TABLE_FILES)
if(xg_link_from STREQUAL "tables")
    if(XG_WRITE_LINK_TABLES)
        message(FATAL_ERROR "XG_WRITE_LINK_TABLES: the tables are written from a disc-backed link (XG_LINK_FROM=disc)")
    endif()
    set(tables "${XG_LINK_TABLES}/${XG_VERSION_LOWER}")
    set(XG_MODULE_PLAN_DIR "${tables}/${XG_TABLES_CONFIG}/srcdata")
    set(XG_LINK_TABLE_FILES "${tables}/${XG_TABLES_CONFIG}/facts.json" "${tables}/asm-layout.json")
    foreach(file IN LISTS XG_LINK_TABLE_FILES)
        if(NOT EXISTS "${file}")
            message(FATAL_ERROR "No link table ${file}.\n"
                "This checkout has no PS1 split (asm/${XG_VERSION_LOWER}) and no tables for ${XG_VERSION} "
                "${XG_TABLES_CONFIG}. Build from your disc (tools/extract.py, tools/configure.py, ninja: "
                "docs/building.md), or extract a release's link tables (its link-tables.tar.gz) as "
                "port/link-tables and build a configuration they were made for.")
        endif()
    endforeach()
    list(GET XG_LINK_TABLE_FILES 0 facts)
    list(GET XG_LINK_TABLE_FILES 1 asm_layout)
    set(XG_LINK_INPUTS --facts "${facts}" --asm-layout "${asm_layout}")
    # The PS1 object facts are there when the tables were made beside a PS1 build (the release's builder has none).
    if(EXISTS "${tables}/${XG_TABLES_CONFIG}/ps1-objects.json")
        list(APPEND XG_LINK_TABLE_FILES "${tables}/${XG_TABLES_CONFIG}/ps1-objects.json")
        list(APPEND XG_LINK_INPUTS --ps1-objects "${tables}/${XG_TABLES_CONFIG}/ps1-objects.json")
    endif()
    message(STATUS "Link from the tables in ${tables} (${XG_TABLES_CONFIG}): no disc is read")
    # The source data plans fit one compiler's objects (tools/pc_srcdata.py): say so before the build does.
    if(EXISTS "${tables}/${XG_TABLES_CONFIG}/compiler.txt")
        file(STRINGS "${tables}/${XG_TABLES_CONFIG}/compiler.txt" made_with LIMIT_COUNT 1)
        if(NOT made_with STREQUAL "${CMAKE_C_COMPILER_ID} ${CMAKE_C_COMPILER_VERSION}")
            message(WARNING "The link tables were made with ${made_with}; this compiler is ${CMAKE_C_COMPILER_ID} "
                "${CMAKE_C_COMPILER_VERSION}. Where it lays an object's data out differently, the build stops at a "
                "stale source data plan: build in the release's builder (build-release.sh) or from your disc.")
        endif()
    endif()
elseif(xg_link_from STREQUAL "disc")
    if(NOT EXISTS "${XG_ROOT}/asm/${XG_VERSION_LOWER}")
        message(FATAL_ERROR "XG_LINK_FROM=disc: no PS1 split in ${XG_ROOT}/asm/${XG_VERSION_LOWER} "
            "(tools/extract.py, tools/configure.py, ninja)")
    endif()
    if(XG_WRITE_LINK_TABLES)
        set(XG_WRITE_TABLES_DIR "${CMAKE_BINARY_DIR}/link-tables")
        file(MAKE_DIRECTORY "${XG_WRITE_TABLES_DIR}/srcdata")
        # Which tables these are, for tools/link_tables.py.
        file(WRITE "${XG_WRITE_TABLES_DIR}/config.txt" "${XG_VERSION_LOWER} ${XG_TABLES_CONFIG}\n")
        file(WRITE "${XG_WRITE_TABLES_DIR}/compiler.txt" "${CMAKE_C_COMPILER_ID} ${CMAKE_C_COMPILER_VERSION}\n")
        set(XG_LINK_INPUTS --write-facts "${XG_WRITE_TABLES_DIR}/facts.json"
            --write-asm-layout "${XG_WRITE_TABLES_DIR}/asm-layout.json")
        set(XG_LINK_TABLE_BYPRODUCTS BYPRODUCTS "${XG_WRITE_TABLES_DIR}/facts.json"
            "${XG_WRITE_TABLES_DIR}/asm-layout.json")
        # The PS1 object facts come from the PS1 build's images: written where that build stands.
        if(EXISTS "${XG_ROOT}/build/${XG_VERSION_LOWER}/main.elf")
            list(APPEND XG_LINK_INPUTS --write-ps1-objects "${XG_WRITE_TABLES_DIR}/ps1-objects.json")
            list(APPEND XG_LINK_TABLE_BYPRODUCTS "${XG_WRITE_TABLES_DIR}/ps1-objects.json")
        else()
            file(REMOVE "${XG_WRITE_TABLES_DIR}/ps1-objects.json")
        endif()
    endif()
else()
    message(FATAL_ERROR "XG_LINK_FROM must be auto, disc or tables, not ${XG_LINK_FROM}")
endif()
# Of the platform layer, pc_link takes the names its objects define and use. They are in a file that is written only
# when they change, so a change inside the layer's functions generates and links nothing of the game again.
set(XG_PLATFORM_NAMES "${XG_GEN_DIR}/platform.names")
add_custom_command(OUTPUT "${XG_PLATFORM_NAMES}"
    COMMAND Python3::Interpreter "${XG_ROOT}/tools/pc_link.py" platform-names "${XG_PLATFORM_NAMES}"
            $<TARGET_OBJECTS:platform>
    DEPENDS $<TARGET_OBJECTS:platform> "${XG_ROOT}/tools/pc_link.py" "${XG_ROOT}/tools/pc_macho.py"
    COMMENT "Reading the platform layer's names (tools/pc_link.py)"
    COMMAND_EXPAND_LISTS
    VERBATIM
)
add_custom_command(
    OUTPUT ${XG_GEN_OUTPUTS}
    COMMAND Python3::Interpreter "${XG_ROOT}/tools/pc_link.py" --ver ${XG_VERSION_LOWER}
            ${XG_MODULE_FORMAT} ${XG_LINK_INPUTS} --cc "${XG_PROBE_CC}" --game-root "${XG_GAME_ROOT}"
            "${XG_GEN_DIR}" ${XG_ALL_OBJECTS} --platform-names "${XG_PLATFORM_NAMES}"
    ${XG_LINK_TABLE_BYPRODUCTS}
    DEPENDS ${XG_ALL_OBJECTS} "${XG_PLATFORM_NAMES}" "${XG_ROOT}/tools/pc_link.py" "${XG_ROOT}/tools/pc_macho.py"
            ${XG_PCLINK_INPUTS} ${XG_LINK_TABLE_FILES}
    WORKING_DIRECTORY "${XG_ROOT}"
    COMMENT "Generating stubs, data and export lists (tools/pc_link.py)"
    COMMAND_EXPAND_LISTS
    VERBATIM
)

set(XG_MODULE_OBJECTS)
set(XG_SRCDATA_SOURCES)
foreach(module IN LISTS XG_MODULES)
    xg_link_module(${module})
    set(out "${CMAKE_BINARY_DIR}/modules/${module}.o")
    list(APPEND XG_MODULE_OBJECTS "${out}")
    list(APPEND XG_SRCDATA_SOURCES "${XG_GEN_DIR}/${module}.src.c")
endforeach()
set_source_files_properties(${XG_MODULE_OBJECTS} PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
add_library(game_generated OBJECT "${XG_GEN_DIR}/stubs.c" "${XG_GEN_DIR}/modules.c" ${XG_SRCDATA_SOURCES})
target_compile_options(game_generated PRIVATE -w ${XG_PIC_OPTIONS})

# Platform layer and entry point: the executable, or (XG_SHARED) the game
# library xenogears_game (libxenogears.so) and the launcher executable.
if(XG_SHARED)
    set(XG_GAME_TARGET xenogears_game)
    add_library(xenogears_game SHARED
        $<TARGET_OBJECTS:platform>
        $<TARGET_OBJECTS:ui>
        ${XG_MODULE_OBJECTS}
        $<TARGET_OBJECTS:game_generated>
    )
    target_compile_definitions(platform PRIVATE XG_SHARED_LIBRARY=1)
    # Bind definitions inside the library. Only Android's loader also needs
    # the pause callback, including when the game thread is blocked in SDL.
    set(game_exports "${CMAKE_CURRENT_SOURCE_DIR}/cmake/libxenogears.map")
    if(ANDROID)
        set(game_exports "${CMAKE_CURRENT_SOURCE_DIR}/cmake/libxenogears-android.map")
    endif()
    target_link_options(xenogears_game PRIVATE -Wl,-Bsymbolic -Wl,--no-undefined
        "-Wl,--version-script=${game_exports}")
    set_property(TARGET xenogears_game APPEND PROPERTY LINK_DEPENDS "${game_exports}")
    if(ANDROID)
        # The app (port/android): SDL's activity runs libxgloader.so's SDL_main,
        # which loads the region's game library, libxenogears-us.so or -jp.so,
        # at a fixed reserved address (port/android/loader/xgloader.c).
        # Images the activity opened through the Storage Access Framework are read
        # through their descriptors (/proc/self/fd/N): port/src/system/android.c.
        target_link_options(xenogears_game PRIVATE -Wl,--wrap=fopen)
        # It tells the discs in a .chd or .pbp apart as the game reads them (container.c).
        # Its run's log file: src/system/runlog.c, with the runs before kept by android/loader/runlog.c, and
        # without the addresses that src/system/logaddress.c finds.
        add_library(xgloader SHARED android/loader/xgloader.c android/loader/runlog.c src/system/runlog.c
            src/system/logaddress.c src/cd/container.c third_party/puff/puff.c ${XG_CHDR_SOURCES})
        target_include_directories(xgloader PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src" "${XG_GAME_ROOT}/include")
        target_link_libraries(xgloader PRIVATE SDL3::SDL3 log dl)
        # The compiled shaders, once for all the app's game libraries: libxgshaders.so, which each of them needs
        # and the system's linker finds beside it.
        add_library(xgshaders SHARED $<TARGET_OBJECTS:xg_shared_data>)
        set_target_properties(xgshaders PROPERTIES LINKER_LANGUAGE C)
        target_link_libraries(xenogears_game PRIVATE xgshaders)
    else()
        add_executable(xenogears src/launcher/launcher.c)
        target_link_libraries(xenogears PRIVATE xenogears_game)
        set_target_properties(xenogears PROPERTIES BUILD_RPATH "$ORIGIN" INSTALL_RPATH "$ORIGIN")
    endif()
elseif(XG_ENGINE STREQUAL "both")
    # The executable with both engines: main (src/launcher/engines.c) and the two engines' parts,
    # this build's own and the Enhanced's from the build inside this one (both made at the end
    # of this file, where the link's options are known).
    set(XG_GAME_TARGET xenogears)
    set(XG_PART_OBJECT "${CMAKE_BINARY_DIR}/engine-${XG_ENGINE_OWN}.o")
    set(XG_OTHER_BUILD "${CMAKE_BINARY_DIR}/enhanced")
    set(XG_OTHER_PART_OBJECT "${XG_OTHER_BUILD}/engine-enhanced.o")
    set(xg_more_parts)
    if(XG_BOTH_RELEASES)
        # The Japanese release's parts, from the builds inside this one (end of this file).
        set(XG_JP_BUILD "${CMAKE_BINARY_DIR}/jp")
        set(XG_JP_ENHANCED_BUILD "${CMAKE_BINARY_DIR}/jp-enhanced")
        set(xg_more_parts "${XG_JP_BUILD}/engine-original.o" "${XG_JP_ENHANCED_BUILD}/engine-enhanced.o")
    endif()
    set_source_files_properties("${XG_PART_OBJECT}" "${XG_OTHER_PART_OBJECT}" ${xg_more_parts}
        PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
    add_executable(xenogears src/launcher/engines.c "${XG_PART_OBJECT}" "${XG_OTHER_PART_OBJECT}" ${xg_more_parts}
        $<TARGET_OBJECTS:xg_shared_data>) # (the parts' one copy of what they share)
    target_compile_options(xenogears PRIVATE ${XG_PIC_OPTIONS})
    if(XG_BOTH_RELEASES)
        target_compile_definitions(xenogears PRIVATE XG_BOTH_RELEASES=1)
    endif()
else()
    set(XG_GAME_TARGET xenogears)
    add_executable(xenogears
        $<TARGET_OBJECTS:platform>
        $<TARGET_OBJECTS:ui>
        ${XG_MODULE_OBJECTS}
        $<TARGET_OBJECTS:game_generated>
    )
    if(XG_ENGINE_PART)
        # The build inside an XG_ENGINE=both build makes its engine's part (engine_part, at the
        # end of this file). Its own executable is the same objects linked alone, with a main that
        # calls the part's entry: what the payload audit reads (tools/payloadcheck.py), not handed out.
        set(XG_PART_OBJECT "${CMAKE_BINARY_DIR}/engine-${XG_ENGINE_OWN}.o")
        target_sources(xenogears PRIVATE src/launcher/alone.c)
        target_sources(xenogears PRIVATE $<TARGET_OBJECTS:xg_shared_data>) # (kept out of the part itself)
        set_property(SOURCE src/launcher/alone.c APPEND PROPERTY COMPILE_DEFINITIONS XG_ENGINE_ENTRY=${XG_ENGINE_ENTRY})
        set_property(SOURCE src/launcher/alone.c APPEND PROPERTY COMPILE_OPTIONS ${XG_PIC_OPTIONS})
    endif()
endif()
set_target_properties(${XG_GAME_TARGET} PROPERTIES LINKER_LANGUAGE CXX)

if(ANDROID)
    if(NOT XG_SHARED)
        message(FATAL_ERROR "Android builds are shared libraries: -DXG_SHARED=ON (tools/build_android.sh)")
    endif()
    if(XG_ENGINE_OWN STREQUAL "enhanced")
        set_target_properties(xenogears_game PROPERTIES OUTPUT_NAME xenogears-enhanced-${XG_VERSION_LOWER})
    else()
        set_target_properties(xenogears_game PROPERTIES OUTPUT_NAME xenogears-${XG_VERSION_LOWER})
    endif()
elseif(XG_BOTH_RELEASES AND XG_VERSION STREQUAL "JP")
    # A Japanese part of the executable with both releases: its schema, named after this, beside the US ones.
    if(XG_ENGINE STREQUAL "enhanced")
        set_target_properties(xenogears PROPERTIES OUTPUT_NAME xenogears-enhanced-jp)
    else()
        set_target_properties(xenogears PROPERTIES OUTPUT_NAME xenogears-jp)
    endif()
elseif(XG_ENGINE STREQUAL "enhanced")
    set_target_properties(xenogears PROPERTIES OUTPUT_NAME xenogears-enhanced)
    if(XG_SHARED)
        set_target_properties(xenogears_game PROPERTIES OUTPUT_NAME xenogears-enhanced)
    endif()
elseif(XG_SHARED)
    set_target_properties(xenogears_game PROPERTIES OUTPUT_NAME xenogears)
endif()
# The image's state schema (XG_STATE_SCHEMA above), written after each link of the game. The file
# to ship is named after the image (XG_STATE_SCHEMA_FILE: xenogears.xgschema,
# xenogears-enhanced.xgschema, Android's libxenogears-us.xgschema ...), as the game looks for it
# (port/src/system/stateportable.c XG_STATE_SCHEMA_NAME); the install rules put it where that
# says (Windows: beside the executable; Linux: port/cmake/deb.cmake).
if(XG_STATE_SCHEMA)
    get_target_property(xg_image_name ${XG_GAME_TARGET} OUTPUT_NAME)
    if(NOT xg_image_name)
        set(xg_image_name ${XG_GAME_TARGET})
    endif()
    if(XG_SHARED)
        set(xg_image_name "lib${xg_image_name}")
    endif()
    set(XG_STATE_SCHEMA_FILE "${xg_image_name}.xgschema")
    set(xg_schema_lookup "${XG_STATE_SCHEMA_FILE}")
    if(ANDROID)
        # in the APK's assets, a folder per ABI (tools/build_android.sh puts each library's there)
        set(xg_schema_lookup "schemas/${ANDROID_ABI}/${XG_STATE_SCHEMA_FILE}")
    endif()
    set_property(SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/src/system/stateportable.c" APPEND PROPERTY
        COMPILE_DEFINITIONS "XG_STATE_SCHEMA_NAME=\"${xg_schema_lookup}\"")
    set(xg_schema_gcc)
    if(XG_SCHEMA_GCC)
        set(xg_schema_gcc --gcc "${XG_SCHEMA_GCC}")
    endif()
    if(XG_ENGINE STREQUAL "both")
        # Two schemas of the one image, each engine's own, read by its part of the image
        # (tools/state_schema.py --part): the Original's from this build's folder under this
        # executable's name, the Enhanced's from the build inside this one under the name its
        # own executable has (XG_OTHER_STATE_SCHEMA_FILE, which that engine's
        # stateportable.c looks for), both beside the executable. In a build to hand out the
        # debug information calls the two folders build and build/enhanced (XG_DIST_BUILD_NAME).
        set(XG_OTHER_STATE_SCHEMA_FILE "xenogears-enhanced.xgschema")
        set(xg_schema_own_dir "${XG_COMPILED_IN}")
        set(xg_schema_other_dir "${XG_OTHER_BUILD}")
        if(XG_SHARED_OBJECTS)
            set(xg_schema_other_dir "${XG_COMPILED_IN}/enhanced")
        endif()
        if(XG_DIST)
            set(xg_schema_own_dir "${XG_DIST_BUILD_NAME}")
            set(xg_schema_other_dir "${XG_DIST_BUILD_NAME}/enhanced")
        endif()
        # With both releases (XG_BOTH_RELEASES) the Japanese parts' two as well, from their builds inside this
        # one, under the names their parts look for (xenogears-jp.xgschema, xenogears-enhanced-jp.xgschema).
        set(xg_jp_schema_commands)
        set(xg_jp_schema_files)
        if(XG_BOTH_RELEASES)
            foreach(xg_jp IN ITEMS "jp|original-jp|xenogears-jp" "jp-enhanced|enhanced-jp|xenogears-enhanced-jp")
                string(REPLACE "|" ";" xg_jp "${xg_jp}")
                list(GET xg_jp 0 xg_jp_dir)
                list(GET xg_jp 1 xg_jp_part)
                list(GET xg_jp 2 xg_jp_name)
                set(xg_jp_comp "${XG_COMPILED_IN}/${xg_jp_dir}")
                if(XG_DIST)
                    set(xg_jp_comp "${XG_DIST_BUILD_NAME}/${xg_jp_dir}")
                endif()
                list(APPEND xg_jp_schema_commands
                    COMMAND Python3::Interpreter "${XG_ROOT}/tools/state_schema.py" "${CMAKE_BINARY_DIR}/${xg_jp_dir}"
                            --image $<TARGET_FILE:xenogears> --part ${xg_jp_part} --map "$<TARGET_FILE:xenogears>.map"
                            --comp-dir "${xg_jp_comp}" --dwarfdump "${XG_DWARFDUMP}" ${xg_schema_gcc}
                            --ship "${CMAKE_BINARY_DIR}/${xg_jp_name}.xgschema" --quiet)
                list(APPEND xg_jp_schema_files "${CMAKE_BINARY_DIR}/${xg_jp_name}.xgschema"
                    "${CMAKE_BINARY_DIR}/${xg_jp_dir}/state_schema.json" "${CMAKE_BINARY_DIR}/${xg_jp_dir}/state_schema.json.gz")
            endforeach()
        endif()
        add_custom_command(TARGET xenogears POST_BUILD
            COMMAND Python3::Interpreter "${XG_ROOT}/tools/state_schema.py" "${CMAKE_BINARY_DIR}"
                    --image $<TARGET_FILE:xenogears> --part original --map "$<TARGET_FILE:xenogears>.map"
                    --comp-dir "${xg_schema_own_dir}" --dwarfdump "${XG_DWARFDUMP}" ${xg_schema_gcc}
                    --ship "${CMAKE_BINARY_DIR}/${XG_STATE_SCHEMA_FILE}" --quiet
            COMMAND Python3::Interpreter "${XG_ROOT}/tools/state_schema.py" "${XG_OTHER_BUILD}"
                    --image $<TARGET_FILE:xenogears> --part enhanced --map "$<TARGET_FILE:xenogears>.map"
                    --comp-dir "${xg_schema_other_dir}" --dwarfdump "${XG_DWARFDUMP}" ${xg_schema_gcc}
                    --ship "${CMAKE_BINARY_DIR}/${XG_OTHER_STATE_SCHEMA_FILE}" --quiet
            ${xg_jp_schema_commands}
            BYPRODUCTS "${CMAKE_BINARY_DIR}/state_schema.json" "${CMAKE_BINARY_DIR}/state_schema.json.gz"
                       "${CMAKE_BINARY_DIR}/${XG_STATE_SCHEMA_FILE}"
                       "${XG_OTHER_BUILD}/state_schema.json" "${XG_OTHER_BUILD}/state_schema.json.gz"
                       "${CMAKE_BINARY_DIR}/${XG_OTHER_STATE_SCHEMA_FILE}" ${xg_jp_schema_files}
            WORKING_DIRECTORY "${XG_ROOT}"
            COMMENT "Writing the engines' state schemas of ${xg_image_name} (tools/state_schema.py)"
            VERBATIM)
    elseif(NOT XG_ENGINE_PART)
        # (not for an engine's part linked alone: its schema is read from the executable with both)
        add_custom_command(TARGET ${XG_GAME_TARGET} POST_BUILD
            COMMAND Python3::Interpreter "${XG_ROOT}/tools/state_schema.py" "${CMAKE_BINARY_DIR}"
                    --image $<TARGET_FILE:${XG_GAME_TARGET}> --dwarfdump "${XG_DWARFDUMP}" ${xg_schema_gcc}
                    --ship "${CMAKE_BINARY_DIR}/${XG_STATE_SCHEMA_FILE}" --quiet
            BYPRODUCTS "${CMAKE_BINARY_DIR}/state_schema.json" "${CMAKE_BINARY_DIR}/state_schema.json.gz"
                       "${CMAKE_BINARY_DIR}/${XG_STATE_SCHEMA_FILE}"
            WORKING_DIRECTORY "${XG_ROOT}"
            COMMENT "Writing the state schema of ${xg_image_name} (tools/state_schema.py)"
            VERBATIM)
    endif()
    # A change to what the schema is made of writes it again (the link, then the step above).
    set_property(TARGET ${XG_GAME_TARGET} APPEND PROPERTY LINK_DEPENDS "${XG_ROOT}/tools/state_schema.py"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/system/savestate_inventory.txt")
    if(WIN32)
        install(FILES "${CMAKE_BINARY_DIR}/${XG_STATE_SCHEMA_FILE}" DESTINATION .)
        if(XG_OTHER_STATE_SCHEMA_FILE)
            install(FILES "${CMAKE_BINARY_DIR}/${XG_OTHER_STATE_SCHEMA_FILE}" DESTINATION .)
        endif()
        if(XG_BOTH_RELEASES)
            install(FILES "${CMAKE_BINARY_DIR}/xenogears-jp.xgschema" "${CMAKE_BINARY_DIR}/xenogears-enhanced-jp.xgschema"
                DESTINATION .)
        endif()
    endif()
endif()
target_link_libraries(${XG_GAME_TARGET} PRIVATE SDL3::SDL3 m ${XG_GLSLANG_LIBS} ${XG_DAV1D_LIBS})
if(ANDROID)
    target_link_libraries(${XG_GAME_TARGET} PRIVATE android) # ANativeWindow_fromSurface (src/system/android.c)
endif()
# Use the production menu and platform, with a headless entry point. The
# fixture includes options.cpp to inspect the index and, with the player
# callbacks stubbed, jukebox.cpp to seed its library without a public test API.
set(xg_searchtest_cpp "menu|options|sections|states")
if(XG_EXTRAS)
    string(APPEND xg_searchtest_cpp "|shell|picker")
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND XG_EXTRAS)
    string(APPEND xg_searchtest_cpp "|jukebox")
endif()
# (The platform layer's objects: with XG_FAT_LTO below.)
xg_port_test(ui_searchtest src/ui/test/searchtest.cpp src/ui/menu.cpp src/ui/sections.cpp src/ui/states.cpp
    "$<FILTER:$<TARGET_OBJECTS:ui>,EXCLUDE,/(${xg_searchtest_cpp})\\.cpp\\.(o|obj)$>"
    ${XG_MODULE_OBJECTS} $<TARGET_OBJECTS:game_generated>
    CXX INCLUDES "${XG_IMGUI_DIR}" "${CMAKE_BINARY_DIR}/gen")
target_compile_definitions(ui_searchtest PRIVATE XG_UI_SEARCH_TEST $<TARGET_PROPERTY:ui,COMPILE_DEFINITIONS>)
if(XG_EXTRAS)
    target_sources(ui_searchtest PRIVATE src/extras/shell.cpp src/extras/picker.cpp)
    target_compile_definitions(ui_searchtest PRIVATE XG_UI_SEARCH_EXTRAS)
endif()
target_include_directories(ui_searchtest PRIVATE $<TARGET_PROPERTY:ui,INCLUDE_DIRECTORIES>)
target_link_libraries(ui_searchtest PRIVATE Vulkan::Headers $<TARGET_PROPERTY:${XG_GAME_TARGET},LINK_LIBRARIES>)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_compile_definitions(ui_searchtest PRIVATE XG_UI_SEARCH_SHADER_PROBE)
    # platform's fat LTO objects would let the linker inline/clone wrapped calls
    # (such as texture_pack.c -> enginePackDir) past -Wl,--wrap; link their plain code.
    target_link_options(ui_searchtest PRIVATE -fno-lto
        -Wl,--wrap=shaderChainAvailable -Wl,--wrap=shaderChainEdit -Wl,--wrap=enginePackDir -Wl,--wrap=gvkHiLimits
        -Wl,--wrap=settingsSave -Wl,--wrap=settingsOverride
        -Wl,--wrap=shaderChainSetPath -Wl,--wrap=shaderChainPasses -Wl,--wrap=SDL_ShowOpenFileDialog
        -Wl,--wrap=SDL_StartTextInput -Wl,--wrap=SDL_StartTextInputWithProperties -Wl,--wrap=SDL_StopTextInput
        -Wl,--wrap=regionalCaptionsAvailable
        -Wl,--wrap=engineThis -Wl,--wrap=engineExecutable -Wl,--wrap=engineRestart -Wl,--wrap=netplayActive
        -Wl,--wrap=pcHeroMenuActive
        -Wl,--wrap=pcArenaMatchAvailable -Wl,--wrap=pcArenaMinigameReady -Wl,--wrap=pcArenaMatchStart
        -Wl,--wrap=pcArenaMatchStartPractice -Wl,--wrap=pcArenaMatchStartSaved -Wl,--wrap=pcArenaMatchPhase
        -Wl,--wrap=pcArenaPractice -Wl,--wrap=pcArenaMatchQuit -Wl,--wrap=cdSwapPath
        -Wl,--wrap=xgVersusScanBegin -Wl,--wrap=xgVersusScanStep -Wl,--wrap=xgVersusScanProgress
        -Wl,--wrap=xgVersusScanResult -Wl,--wrap=xgVersusScanFree
        -Wl,--wrap=xgBeastsRead -Wl,--wrap=pcArenaLoadoutEncode
        -Wl,--wrap=_ZN4menu15arenaSavesPanelEiP13XgPartyRecordbb -Wl,--wrap=_ZN4menu19arenaItemSavePickerEi
        -Wl,--wrap=extrasJukeboxSongCount -Wl,--wrap=extrasJukeboxSongTitle -Wl,--wrap=extrasJukeboxPreview
        -Wl,--wrap=_ZN4skin10beginComboEPKcS1_if -Wl,--wrap=_ZN4skin9comboItemEPKcb
        -Wl,--wrap=_ZN4skin13comboItemNameEPKcib
        -Wl,--wrap=_ZN4skin8endComboEv)
    if(XG_EXTRAS)
        target_compile_definitions(ui_searchtest PRIVATE XG_UI_SEARCH_JUKEBOX)
        target_link_options(ui_searchtest PRIVATE
            -Wl,--wrap=SDL_GetWindowSizeInPixels
            -Wl,--wrap=xgDiscReadFile -Wl,--wrap=xgJbLoadBank -Wl,--wrap=xgJbMute
            -Wl,--wrap=xgJbPlay -Wl,--wrap=xgJbStop -Wl,--wrap=xgJbDestroy
            -Wl,--wrap=xgJbStatus -Wl,--wrap=xgJbRender)
    endif()
endif()
if(TARGET xg_shared_data)
    target_sources(ui_searchtest PRIVATE $<TARGET_OBJECTS:xg_shared_data>)
endif()
if(NOT XG_PIE AND NOT WIN32)
    target_link_options(ui_searchtest PRIVATE -no-pie)
endif()
if(XG_ENGINE STREQUAL "both")
    # Where the link put each engine's part: the state schemas above and the payload audit read it.
    target_link_options(xenogears PRIVATE "-Wl,-Map,$<TARGET_FILE:xenogears>.map")
    if(CMAKE_SYSTEM_NAME STREQUAL "FreeBSD")
        # FreeBSD's lld merges equal strings across its inputs (-O1, its default): a string both engines'
        # parts hold (a library C's message) then sits once, outside both parts, where the payload audit
        # cannot tell it is the game C's own (tools/payloadcheck.py, "neither engine"). -O0 merges none, as
        # --unique=.rodata.str* below keeps GNU ld's string pools apart for the archive audit.
        target_link_options(xenogears PRIVATE -Wl,-O0)
    endif()
endif()
set(XG_ELF_PAYLOAD_MAP OFF CACHE INTERNAL "Use archive provenance in the ELF payload audit" FORCE)
if(XG_DIST AND NOT XG_SHARED AND CMAKE_SYSTEM_NAME STREQUAL "Linux" AND
        CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$" AND
        CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND XG_GLSLANG_LIBS)
    get_target_property(glslang_type glslang::glslang TYPE)
    if(glslang_type STREQUAL "STATIC_LIBRARY")
        set(XG_ELF_PAYLOAD_MAP ON CACHE INTERNAL "Use archive provenance in the ELF payload audit" FORCE)
        set(elf_audit_name xenogears)
        if(XG_ENGINE STREQUAL "enhanced")
            set(elf_audit_name xenogears-enhanced)
        endif()
        # Keep the input offsets of string pools intact for the archive audit.
        target_link_options(xenogears PRIVATE -Wl,--unique=.rodata.str*
            "-Wl,-Map,$<TARGET_FILE:xenogears>.map")
        set_property(TARGET xenogears APPEND PROPERTY LINK_DEPENDS
            "${XG_ROOT}/tools/payloadcheck.py" "${XG_ROOT}/tools/payload_elf.py"
            "${XG_ROOT}/tools/payload_pe.py")
        add_custom_command(TARGET xenogears POST_BUILD
            COMMAND Python3::Interpreter "${XG_ROOT}/tools/payloadcheck.py" --record-elf-map
                    $<TARGET_FILE:xenogears> "${CMAKE_STRIP}"
            BYPRODUCTS "${CMAKE_CURRENT_BINARY_DIR}/${elf_audit_name}.map"
                       "${CMAKE_CURRENT_BINARY_DIR}/${elf_audit_name}.payload.json"
            VERBATIM)
    endif()
endif()
if(WIN32)
    # Where the image sits. XG_PIE (xg-89ft.12): relocatable (a dynamic base,
    # with its base relocations) and high-entropy, so the system's address
    # randomisation places it anywhere in the 64-bit space, above 4 GB, at a
    # new address after each boot; its preferred base is MinGW's own for such
    # an image, 0x140000000, above 4 GB too, where Wine keeps it. Its states
    # hold the load bias as on Linux (statefile.c imageBiasInit). Without it, a
    # development build's fixed layout: image base 0x400000, never relocated.
    # Linux's 8 MB main stack. The C and GCC runtimes linked in, so only
    # SDL3.dll ships beside the executable:
    #   cmake --install <build> --prefix <folder>   (tools/build_windows.sh)
    if(XG_PIE)
        set(xg_win_image -Wl,--dynamicbase -Wl,--high-entropy-va -Wl,--image-base,0x140000000)
    else()
        set(xg_win_image -Wl,--image-base,0x400000 -Wl,--disable-dynamicbase -Wl,--disable-high-entropy-va)
    endif()
    # Sections start at multiples of 8 KB, not 4: ld puts the first one that far into the image, and the
    # headers before it hold a line for each section, two for each module of each engine and release. 4 KB
    # has room for 91 (one release's engines have 88, both releases' 166), and past that Windows does not
    # start the file, though Wine does. payload_pe.py refuses a file without the room.
    target_link_options(xenogears PRIVATE ${xg_win_image} -Wl,--section-alignment,0x2000
        -Wl,--stack,0x800000 -static "-Wl,-Map,$<TARGET_FILE:xenogears>.map")
    # A GUI program (-mwindows): a start from Explorer or the Start menu opens no console window
    # beside the game (xg-l5p4). A start from a terminal still logs there:
    # main() attaches to its console (system/win32.c win32AttachConsole).
    set_target_properties(xenogears PROPERTIES WIN32_EXECUTABLE TRUE)
    # COFF symbols do not carry ELF sizes. Keep exact input placement for
    # the payload audit, with hashes that reject a stale image or map.
    set_property(TARGET xenogears APPEND PROPERTY LINK_DEPENDS
        "${XG_ROOT}/tools/payloadcheck.py" "${XG_ROOT}/tools/payload_pe.py")
    add_custom_command(TARGET xenogears POST_BUILD
        COMMAND Python3::Interpreter "${XG_ROOT}/tools/payloadcheck.py" --record-map $<TARGET_FILE:xenogears>
        BYPRODUCTS "${CMAKE_CURRENT_BINARY_DIR}/xenogears.exe.map"
                   "${CMAKE_CURRENT_BINARY_DIR}/xenogears.exe.payload.json"
        VERBATIM)
    target_link_libraries(xenogears PRIVATE ws2_32) # netplay's UDP (system/net.c)
    target_link_libraries(xenogears PRIVATE winhttp) # HTTPS (system/http.c)
    if(XG_UPDATER)
        target_link_libraries(xenogears PRIVATE ole32) # COM on the thread that starts the setup (update_install.c)
    endif()
    # The program icon, the manifest (UTF-8 process code page, long paths) and the program's details, with the version
    # of the release that the build is for (tools/build_windows.sh --release).
    set(XG_RC_VERSION 0.0.0.0)
    if(XG_PACKAGE_VERSION MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+\\.[0-9]+$")
        set(XG_RC_VERSION "${XG_PACKAGE_VERSION}")
    endif()
    string(REGEX REPLACE "\\.0([0-9])" ".\\1" XG_RC_NUMBERS "${XG_RC_VERSION}") # (a number with a 0 before it is octal)
    string(REPLACE "." "," XG_RC_NUMBERS "${XG_RC_NUMBERS}")
    enable_language(RC)
    target_sources(xenogears PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/cmake/xenogears.rc")
    set_property(SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/cmake/xenogears.rc" APPEND PROPERTY
        OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/cmake/xenogears.manifest"
                       "${CMAKE_CURRENT_SOURCE_DIR}/cmake/xenogears.ico")
    set_property(SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/cmake/xenogears.rc" APPEND PROPERTY
        COMPILE_DEFINITIONS XG_RC_NUMBERS=${XG_RC_NUMBERS} XG_RC_VERSION=${XG_RC_VERSION})
    install(TARGETS xenogears RUNTIME DESTINATION .)
    install(FILES $<TARGET_RUNTIME_DLLS:xenogears> DESTINATION .)
    install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/third_party/jukebox-font/LICENSE.txt"
        DESTINATION . RENAME LICENSE-Jukebox-font.txt)
    install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/third_party/libchdr/LICENSES.txt" DESTINATION . RENAME LICENSE-libchdr.txt)
    install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/third_party/rcheevos/LICENSE" DESTINATION . RENAME LICENSE-rcheevos.txt)
    install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/COPYING" DESTINATION . RENAME COPYING.txt)
    if(XG_GLSLANG_LIBS)
        install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/third_party/glslang/LICENSE.txt"
            DESTINATION . RENAME LICENSE-glslang.txt)
    endif()
    if(XG_DAV1D_LIBS)
        install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/third_party/dav1d/COPYING"
            DESTINATION . RENAME LICENSE-dav1d.txt)
    endif()
    # SDL3.dll beside the executable in the build directory too, so it runs from there.
    add_custom_command(TARGET xenogears POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_RUNTIME_DLLS:xenogears> $<TARGET_FILE_DIR:xenogears>
        COMMAND_EXPAND_LISTS)
elseif(XG_PIE)
    target_compile_definitions(platform PRIVATE XG_PIE=1)
    if(TARGET xenogears)
        target_link_options(xenogears PRIVATE -pie)
    endif()
else()
    # Non-PIE: fixed addresses (save states hold them), and initialised pointers
    # stay in .data (one section per overlay to reset).
    target_link_options(xenogears PRIVATE -no-pie)
endif()
# Linux: install rules and the .deb (port/cmake/deb.cmake; cpack -G DEB). FreeBSD: the same install
# rules, the stage packaging/freebsd_release.py makes its package from (release.txt kind freebsd).
if((CMAKE_SYSTEM_NAME STREQUAL "Linux" OR CMAKE_SYSTEM_NAME STREQUAL "FreeBSD") AND NOT ANDROID AND NOT XG_SHARED)
    include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/deb.cmake")
endif()

# Link-time optimisation of the platform layer (xg-htn.41.5; on by default:
# frames and audio stay bit-identical, about 2-3% fewer instructions run): its
# objects carry GCC's intermediate code and are optimised together when the
# executable is linked. The game C is not: pc_link links each module with ld -r
# and localises its symbols, which needs ordinary objects. -DXG_LTO=OFF builds
# without it.
option(XG_LTO "link-time optimisation of the platform layer" ON)
# Fat objects: ordinary code beside the intermediate code. The executable takes none of it, but ui_searchtest links it,
# tools/statecheck.py and tools/payloadcheck.py read it, and Clang's engine parts are made of it. A GCC build to play
# and test does without (-DXG_FAT_LTO=OFF): the same executable, the largest files compiled in a third of the time, and
# ui_searchtest links the layer compiled once more for it (platform_plain).
option(XG_FAT_LTO "the platform layer's objects hold ordinary code too (the gates read it)" ON)
set(xg_searchtest_platform platform)
set(xg_lto_launcher)
if(XG_LTO)
    include(CheckIPOSupported)
    check_ipo_supported(RESULT XG_IPO OUTPUT XG_IPO_WHY LANGUAGES C CXX)
    if(XG_IPO)
        set_property(TARGET platform ${XG_GAME_TARGET} PROPERTY INTERPROCEDURAL_OPTIMIZATION TRUE)
        if(XG_FAT_LTO OR XG_DIST OR NOT CMAKE_C_COMPILER_ID STREQUAL "GNU")
            target_compile_options(platform PRIVATE -ffat-lto-objects)
        else()
            set(xg_searchtest_platform platform_plain)
            add_library(platform_plain OBJECT EXCLUDE_FROM_ALL $<TARGET_PROPERTY:platform,SOURCES>)
            foreach(property IN ITEMS COMPILE_DEFINITIONS COMPILE_FEATURES COMPILE_OPTIONS INCLUDE_DIRECTORIES LINK_LIBRARIES)
                set_property(TARGET platform_plain PROPERTY ${property} "$<TARGET_PROPERTY:platform,${property}>")
            endforeach()
            add_dependencies(platform_plain platform) # (the headers made for it)
        endif()
        # Read the job budget at link time. The same tree can serve both
        # a background build and an ordinary build. For XG_ENGINE=both
        # the expensive links are the custom engine_part commands below.
        if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
            find_program(XG_BASH bash NO_CMAKE_FIND_ROOT_PATH)
            if(XG_BASH)
                set(xg_lto_launcher "${XG_BASH}" "${XG_ROOT}/tools/yield.sh" --gcc-link)
                set_property(TARGET ${XG_GAME_TARGET} PROPERTY CXX_LINKER_LAUNCHER
                    ${xg_lto_launcher} ${CMAKE_CXX_LINKER_LAUNCHER})
            endif()
        endif()
    else()
        message(STATUS "XG_LTO: no link-time optimisation here (${XG_IPO_WHY})")
    endif()
endif()
target_sources(ui_searchtest PRIVATE
    "$<FILTER:$<TARGET_OBJECTS:${xg_searchtest_platform}>,EXCLUDE,/src/main\\.c\\.(o|obj)$>")
# XG_MARCH=x86-64-v3 (or native): the platform layer and the menu built for
# this machine's CPU, for local builds only. Empty (the default) keeps the
# baseline x86-64 that distributed builds need. The game C keeps the default
# target. Floating point still rounds as at the baseline (-ffp-contract=off
# for all port C, at the top).
set(XG_MARCH "" CACHE STRING "-march for the platform layer and the menu (empty: the compiler's default)")
if(XG_MARCH)
    target_compile_options(platform PRIVATE -march=${XG_MARCH})
    target_compile_options(ui PRIVATE -march=${XG_MARCH})
endif()

# Hardening (xg-89ft.11) of the port's own code: the platform layer with the extras' C (platform),
# the menu with the extras' C++ (ui), the launcher and the Android loader. Never the game C
# (cmake/game-modules.cmake: the PS1 compiler's semantics, and the state schema reads its layout).
# Several compilers do some of this by themselves (Gentoo's, Arch's and Ubuntu's GCC, the Android
# NDK's flags); here it is the same whichever builds the port:
#   - -fstack-protector-strong only where a save state's frames get this run's guard
#     (port/src/system/savestate.c stackGuard, relocateGuard: Linux and Android on x86-64 and
#     AArch64, Windows and FreeBSD on x86-64). Elsewhere a state saved in another run could stop at
#     the first restored frame that returns, so the compiler's own default stays: macOS, whose guard
#     stackGuard reads too, has no build of the port to check it in (cmake/game-modules.cmake).
#   - _FORTIFY_SOURCE=2 in optimised builds, unless the compiler defines it itself (perhaps at a
#     higher level, which stays). MinGW-w64 11 and later have the checked functions in their C
#     runtime; an older one takes them from GCC's libssp (-lssp, linked statically as the rest).
#   - full RELRO on ELF images (-z relro -z now): the relocated pointers read-only once started.
option(XG_HARDEN "stack protector, _FORTIFY_SOURCE and full RELRO for the port's own code" ON)
if(XG_HARDEN AND CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    include(CheckCSourceCompiles)
    set(xg_harden_compile)
    set(xg_harden_link)
    if(XG_STACK_PROTECTOR)
        list(APPEND xg_harden_compile -fstack-protector-strong)
    endif()
    set(CMAKE_REQUIRED_QUIET ON)
    set(CMAKE_REQUIRED_FLAGS -O2)
    check_c_source_compiles("#ifndef _FORTIFY_SOURCE\n#error none\n#endif\nint main(void) { return 0; }"
        XG_FORTIFY_PREDEFINED)
    if(NOT XG_FORTIFY_PREDEFINED)
        # A call the checks reach (a copy of unknown length into a known buffer), linked.
        set(xg_fortify_probe "#include <stdio.h>\n#include <string.h>\nint main(int argc, char** argv) {\n"
            "    char b[8];\n    strcpy(b, argv[argc - 1]);\n    snprintf(b, sizeof b, \"%s\", argv[0]);\n"
            "    return b[0];\n}\n")
        set(CMAKE_REQUIRED_FLAGS "-O2 -D_FORTIFY_SOURCE=2")
        check_c_source_compiles("${xg_fortify_probe}" XG_FORTIFY_LINKS)
        set(xg_fortify_lib)
        if(NOT XG_FORTIFY_LINKS)
            set(CMAKE_REQUIRED_LIBRARIES ssp)
            check_c_source_compiles("${xg_fortify_probe}" XG_FORTIFY_LINKS_SSP)
            unset(CMAKE_REQUIRED_LIBRARIES)
            if(XG_FORTIFY_LINKS_SSP)
                set(xg_fortify_lib ssp)
            endif()
        endif()
        if(XG_FORTIFY_LINKS OR XG_FORTIFY_LINKS_SSP)
            list(APPEND xg_harden_compile "$<$<CONFIG:Release,RelWithDebInfo,MinSizeRel>:-D_FORTIFY_SOURCE=2>")
            if(xg_fortify_lib)
                target_link_libraries(${XG_GAME_TARGET} PRIVATE ${xg_fortify_lib})
            endif()
        else()
            message(STATUS "XG_HARDEN: no _FORTIFY_SOURCE (the checked functions do not link here)")
        endif()
    endif()
    unset(CMAKE_REQUIRED_FLAGS)
    unset(CMAKE_REQUIRED_QUIET)
    if(NOT WIN32 AND NOT APPLE)
        list(APPEND xg_harden_link -Wl,-z,relro,-z,now)
    endif()
    set(xg_harden_targets platform ui)
    set(xg_harden_images ${XG_GAME_TARGET})
    if(TARGET xenogears)
        list(APPEND xg_harden_targets xenogears) # its own sources: the launcher (src/launcher)
        list(APPEND xg_harden_images xenogears)
    endif()
    if(TARGET xgloader)
        list(APPEND xg_harden_targets xgloader)
        list(APPEND xg_harden_images xgloader xgshaders)
    endif()
    list(REMOVE_DUPLICATES xg_harden_images)
    foreach(target IN LISTS xg_harden_targets)
        target_compile_options(${target} PRIVATE "$<$<COMPILE_LANGUAGE:C,CXX>:${xg_harden_compile}>")
    endforeach()
    if(xg_harden_link)
        foreach(target IN LISTS xg_harden_images)
            target_link_options(${target} PRIVATE ${xg_harden_link})
        endforeach()
    endif()
endif()

# An executable with both engines (XG_ENGINE=both, above): each engine's part, and the
# Enhanced's build inside this one. Here, after the link's options are all known.
if(XG_ENGINE_PART)
    # The part: every object the engine's own executable links, in one relocatable object
    # (the compiler driver's -r, with the options an executable's link has), then
    # tools/engine_part.py: every name local but the entry, the module sections tagged.
    # Link-time optimisation runs in this link, not the executable's. Not as a whole program
    # (-fwhole-program would let it drop what an executable's link drops, about 1.5% of the
    # code): it renames what it makes local (stateServe.lto_priv.0), and a save state names
    # functions, the game looks two up to know its schema is its own (stateportable.c), and
    # another release's game finds a state's functions by the names they had there.
    string(TOUPPER "${CMAKE_BUILD_TYPE}" xg_part_config)
    separate_arguments(xg_part_flags NATIVE_COMMAND "${CMAKE_CXX_FLAGS} ${CMAKE_CXX_FLAGS_${xg_part_config}}")
    get_directory_property(xg_part_link_options LINK_OPTIONS)
    set(xg_part_lto)
    if(XG_LTO AND XG_IPO)
        if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
            set(xg_part_lto ${CMAKE_CXX_COMPILE_OPTIONS_IPO} -flinker-output=nolto-rel)
        else()
            # Clang (FreeBSD): no such switch. Its relocatable link takes the objects' own code.
            set(xg_part_lto ${CMAKE_CXX_COMPILE_OPTIONS_IPO})
        endif()
    endif()
    set(xg_part_format)
    if(NOT WIN32)
        # ELF: a C++ inline function's section group is given out here, where its one copy is
        # chosen; left a group, the two parts' copies would be one in the executable.
        set(xg_part_format -Wl,--force-group-allocation)
    endif()
    # (Its link map, engine-<name>.o.map: where each object's sections are in the part. With the
    # executable's own map, which only knows the part, the payload audit places every input in the
    # image, tools/payloadcheck.py.)
    add_custom_command(OUTPUT "${XG_PART_OBJECT}"
        COMMAND ${xg_lto_launcher} "${CMAKE_CXX_COMPILER}" ${xg_part_flags} ${xg_part_link_options} ${xg_part_lto} ${XG_PIC_OPTIONS}
                -r -nostdlib -Wl,-d ${xg_part_format} "-Wl,-Map,${XG_PART_OBJECT}.map" -o "${XG_PART_OBJECT}.raw"
                $<TARGET_OBJECTS:platform> $<TARGET_OBJECTS:ui> ${XG_MODULE_OBJECTS} $<TARGET_OBJECTS:game_generated>
        COMMAND Python3::Interpreter "${XG_ROOT}/tools/engine_part.py" part --objcopy "${XG_OBJCOPY}" --nm "${CMAKE_NM}"
                --ld "${XG_LD}" --entry ${XG_ENGINE_ENTRY} --tag ${XG_ENGINE_TAG} "${XG_PART_OBJECT}.raw" "${XG_PART_OBJECT}"
        COMMAND ${CMAKE_COMMAND} -E rm -f "${XG_PART_OBJECT}.raw"
        BYPRODUCTS "${XG_PART_OBJECT}.map"
        DEPENDS platform ui game_generated $<TARGET_OBJECTS:platform> $<TARGET_OBJECTS:ui> ${XG_MODULE_OBJECTS}
                $<TARGET_OBJECTS:game_generated> "${XG_ROOT}/tools/engine_part.py"
        ${XG_LOCAL_STEP}
        COMMENT "Linking the ${XG_ENGINE_OWN} engine's part (engine-${XG_ENGINE_OWN}.o)"
        COMMAND_EXPAND_LISTS
        VERBATIM)
    add_custom_target(engine_part DEPENDS "${XG_PART_OBJECT}")
endif()
if(XG_ENGINE STREQUAL "both")
    # The other parts' builds, inside this one: this file configured again with this build's own
    # options (its cache: what was given on the command line, every XG_ option, the compilers and
    # where packages were found) and XG_ENGINE_PART=ON, as the Enhanced engine (<build>/enhanced), and
    # with both releases (XG_BOTH_RELEASES) as the Japanese release's two engines (<build>/jp,
    # <build>/jp-enhanced: XG_VERSION=JP). Each one's engine_part target is built at every build of
    # this one, one part at a time after this build's own, and says itself what is out of date.
    get_cmake_property(xg_cache_names CACHE_VARIABLES)
    # The Enhanced engine of this build's own release (a JP build's is JP: the release's local JP build of both
    # engines); with both releases the Japanese release's two are added below.
    set(xg_other_builds "enhanced|enhanced|${XG_VERSION}|Enhanced engine's")
    if(XG_BOTH_RELEASES)
        list(APPEND xg_other_builds "jp|original|JP|Japanese release's Original" "jp-enhanced|enhanced|JP|Japanese release's Enhanced")
    endif()
    set(xg_previous engine_part)
    set(xg_other_targets)
    foreach(xg_spec IN LISTS xg_other_builds)
        string(REPLACE "|" ";" xg_spec "${xg_spec}")
        list(GET xg_spec 0 xg_dir)
        list(GET xg_spec 1 xg_engine)
        list(GET xg_spec 2 xg_version)
        list(GET xg_spec 3 xg_what)
        set(xg_build "${CMAKE_BINARY_DIR}/${xg_dir}")
        set(xg_other_cache "# ${xg_build}: the options of the build around it (port/CMakeLists.txt XG_ENGINE=both).\n")
        foreach(name IN LISTS xg_cache_names)
            get_property(type CACHE "${name}" PROPERTY TYPE)
            get_property(help CACHE "${name}" PROPERTY HELPSTRING)
            if(type MATCHES "^(INTERNAL|STATIC)$" OR
                    name MATCHES "^(XG_ENGINE|XG_ENGINE_PART|XG_DIST_BUILD_NAME|XG_SHARED_BUILD_NAME|XG_VERSION)$")
                continue()
            endif()
            if(name MATCHES "^XG_" OR help MATCHES "specified on the command line" OR name MATCHES "_DIR$" OR
                    name MATCHES "^(CMAKE_BUILD_TYPE|CMAKE_TOOLCHAIN_FILE|CMAKE_PREFIX_PATH|CMAKE_INSTALL_PREFIX|CMAKE_(C|CXX|RC)_COMPILER|CMAKE_(C|CXX|RC|EXE_LINKER)_FLAGS(_[A-Z]+)?|Python3_EXECUTABLE)$")
                if(type STREQUAL "UNINITIALIZED")
                    set(type STRING)
                endif()
                string(APPEND xg_other_cache "set(${name} [==[${${name}}]==] CACHE ${type} \"\" FORCE)\n")
            endif()
        endforeach()
        string(APPEND xg_other_cache "set(XG_ENGINE ${xg_engine} CACHE STRING \"\" FORCE)\n"
            "set(XG_VERSION ${xg_version} CACHE STRING \"\" FORCE)\n"
            "set(XG_ENGINE_PART ON CACHE BOOL \"\" FORCE)\n")
        if(XG_DIST)
            string(APPEND xg_other_cache "set(XG_DIST_BUILD_NAME [==[${XG_DIST_BUILD_NAME}/${xg_dir}]==] CACHE STRING \"\" FORCE)\n")
        elseif(XG_SHARED_OBJECTS)
            string(APPEND xg_other_cache "set(XG_SHARED_BUILD_NAME [==[${XG_COMPILED_IN}/${xg_dir}]==] CACHE STRING \"\" FORCE)\n")
        endif()
        set(xg_other_cache_file "${CMAKE_BINARY_DIR}/${xg_dir}-options.cmake")
        file(GENERATE OUTPUT "${xg_other_cache_file}" CONTENT "${xg_other_cache}")
        add_custom_command(OUTPUT "${xg_build}/configured.stamp"
            COMMAND ${CMAKE_COMMAND} -S "${CMAKE_CURRENT_SOURCE_DIR}" -B "${xg_build}" -G "${CMAKE_GENERATOR}"
                    -C "${xg_other_cache_file}"
            COMMAND ${CMAKE_COMMAND} -E touch "${xg_build}/configured.stamp"
            DEPENDS "${xg_other_cache_file}"
            COMMENT "Configuring the ${xg_what} build (${xg_build})"
            VERBATIM)
        # engine_other: the Enhanced engine's; engine_other_jp, engine_other_jp_enhanced: the Japanese release's.
        string(REPLACE "-" "_" xg_target "engine_other_${xg_dir}")
        if(xg_dir STREQUAL "enhanced")
            set(xg_target engine_other)
        endif()
        add_custom_target(${xg_target}
            COMMAND ${CMAKE_COMMAND} --build "${xg_build}" --target engine_part
            DEPENDS "${xg_build}/configured.stamp"
            BYPRODUCTS "${xg_build}/engine-${xg_engine}.o"
            COMMENT "Building the ${xg_what} part (${xg_build})"
            USES_TERMINAL
            VERBATIM)
        add_dependencies(${xg_target} ${xg_previous})
        set(xg_previous ${xg_target})
        list(APPEND xg_other_targets ${xg_target})
    endforeach()
    add_dependencies(xenogears engine_part ${xg_other_targets})
endif()

# ---- The port's unit tests: port/tests.d, and the check of every one ------------------------------------------
# (To the end of this file; tools/test_port_tests.py runs this part on a small project of its own.)
# The tests with a file each, port/tests.d/<target>.cmake (xg_port_test, above, says what it holds): included
# here, after every function, list and library they may use, each with variables of its own (the function's).
# The extras' are left out of a build without them (XG_EXTRAS=OFF). file(GLOB) sorts: one order on every host.
# A file's "# run:" lines, its runs with arguments, are tools/port_tests.py's to read and check: comments here.
function(xg_include_test file)
    include("${file}")
endfunction()

file(GLOB xg_test_files CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests.d/*.cmake")
set(xg_tests_in_files)
set(xg_tests_wrong)
foreach(file IN LISTS xg_test_files)
    cmake_path(GET file STEM LAST_ONLY name)
    list(APPEND xg_tests_in_files ${name})
    file(STRINGS "${file}" how REGEX "^# test:")
    if(NOT how MATCHES "^# test:[ \t]+(plain|settings|planned|elsewhere)([ \t]+extras)?[ \t]*$")
        list(APPEND xg_tests_wrong "port/tests.d/${name}.cmake: needs one line '# test: <how> [extras]' (port/tests.txt)")
    elseif(TARGET ${name})
        list(APPEND xg_tests_wrong "port/tests.d/${name}.cmake: ${name} is declared elsewhere too, keep one of the two")
    elseif(XG_EXTRAS OR NOT how MATCHES "extras")
        xg_include_test("${file}")
        if(NOT TARGET ${name})
            list(APPEND xg_tests_wrong "port/tests.d/${name}.cmake: declares no target ${name}, its own name")
        endif()
    endif()
endforeach()

# Every test target of this configuration (an executable not built by default: xg_port_test's, here and in
# src/gpu/gpu.cmake and src/extras/extras.cmake) is a line of port/tests.txt or a file of port/tests.d, one of
# the two, and every line is a target, but for the extras' in a build without them (XG_EXTRAS=OFF).
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/tests.txt" xg_test_lines)
set(xg_tests_listed ${xg_tests_in_files})
foreach(line IN LISTS xg_test_lines)
    string(REGEX REPLACE "#.*" "" line "${line}")
    string(REGEX MATCHALL "[^ \t]+" words "${line}")
    if(NOT words)
        continue()
    endif()
    list(GET words 0 name)
    list(APPEND xg_tests_listed ${name})
    if(name IN_LIST xg_tests_in_files)
        list(APPEND xg_tests_wrong "port/tests.d/${name}.cmake: ${name} is a line of port/tests.txt too, keep one of the two")
    endif()
    if(NOT TARGET ${name} AND NOT ("extras" IN_LIST words AND NOT XG_EXTRAS))
        list(APPEND xg_tests_wrong "${name}: listed, and no target")
    endif()
endforeach()
get_property(xg_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
foreach(target IN LISTS xg_targets)
    get_target_property(type ${target} TYPE)
    get_target_property(excluded ${target} EXCLUDE_FROM_ALL)
    if(type STREQUAL "EXECUTABLE" AND excluded AND NOT target IN_LIST xg_tests_listed)
        list(APPEND xg_tests_wrong "${target}: a test target (an executable not built by default), not listed")
    endif()
endforeach()
if(xg_tests_wrong)
    list(JOIN xg_tests_wrong "\n  " xg_tests_wrong)
    message(FATAL_ERROR "port/tests.txt and port/tests.d, the port's unit tests that tools/port_tests.py builds "
        "and runs, and this configuration's test targets differ:\n  ${xg_tests_wrong}")
endif()
