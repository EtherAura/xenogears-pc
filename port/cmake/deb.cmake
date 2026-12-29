# The Ubuntu package (amd64; Ubuntu 26.04 LTS and later; Debian 14 only if the
# same package passes the install and start test in a clean debian:forky
# container, unproven so far; not Debian 13), made from a Linux Release build
# with CPack:
#   cmake -S port -B <build> -G Ninja -DCMAKE_BUILD_TYPE=Release -DXG_VERSION=US -DXG_EXTRAS=ON \
#       -DXG_ENGINE=both -DXG_PACKAGE_VERSION=<release version without the v>
#   cmake --build <build> && (cd <build> && cpack -G DEB)
# gives xenogears-pc_<version>_amd64.deb: the executable (both engines) in
# /usr/bin, the licences in /usr/share/doc/xenogears-pc, and the release file
# and the executable's state schemas, one per part, in
# /usr/share/xenogears-pc (tools/check_deb_package.py checks it).
# SDL3, glslang and dav1d come from the system's packages, with their licences;
# Depends is worked out by dpkg-shlibdeps from what the executable links. The
# release's Depends must come from building in an Ubuntu 26.04 container (its
# libraries are the oldest of the targets): a host without dpkg records of its
# libraries gives none, so a package built there proves nothing about them. No
# game data: the port reads the player's own disc.

# The version comes from the release (its tag without the v), never written
# here; local builds are 0~dev, which sorts before every release (empty too:
# an existing build's cache may hold the variable empty).
set(XG_PACKAGE_VERSION "0~dev" CACHE STRING "Package version (the release's tag without its v)")
if(XG_PACKAGE_VERSION STREQUAL "")
    set_property(CACHE XG_PACKAGE_VERSION PROPERTY VALUE "0~dev")
    set(XG_PACKAGE_VERSION "0~dev")
endif()
if(NOT XG_PACKAGE_VERSION MATCHES "^[0-9][A-Za-z0-9.+~]*(-[A-Za-z0-9.+~]+)?$")
    message(FATAL_ERROR "XG_PACKAGE_VERSION '${XG_PACKAGE_VERSION}' is not a Debian version "
        "(digits first, then letters, digits and . + ~; a release tag's v left out)")
endif()

# A release's file of what it is (port/src/system/release.h: the in-app updater
# reads it, xg-4oq.14): its version and the kind of package that installed it.
# deb by default on Linux (this file's package), freebsd on FreeBSD (the stage of
# packaging/freebsd_release.py); the PKGBUILD and the ebuild name their own
# (-DXG_INSTALL_KIND=arch, gentoo); the Linux tarball is the .deb's files
# with tarball written in (packaging/linux_release.py). A build of any other
# version (0~dev, a test package's) installs none: it is never offered an update.
if(CMAKE_SYSTEM_NAME STREQUAL "FreeBSD")
    set(_xg_kind_default freebsd)
else()
    set(_xg_kind_default deb)
endif()
set(XG_INSTALL_KIND "${_xg_kind_default}" CACHE STRING
    "The package a release's install is (release.txt's kind): deb, arch, gentoo, freebsd")
set_property(CACHE XG_INSTALL_KIND PROPERTY STRINGS deb arch gentoo freebsd)
if(NOT XG_INSTALL_KIND MATCHES "^(deb|arch|gentoo|freebsd)$")
    message(FATAL_ERROR "XG_INSTALL_KIND '${XG_INSTALL_KIND}' is not deb, arch, gentoo or freebsd")
endif()
# release-version: begin
# A release's version, by the rules packaging/release_version.py defines (a check in the development
# repository runs these lines alone, with cmake -P, on that file's table of versions): YYYY.MM.N through
# November 2026's counter 40, then YYYY.MM.DD.R from 1 December 2026 (a real day, R 0 through 99), at
# most 15 characters. out is YES for a release's version, SHAPE for one written in either form that
# breaks a rule (a mistake, refused below), and NO for anything else (0~dev, a test package's).
# A leading zero is octal to math(), and 08 is not an octal number: month and day are 01-09.
function(_xg_decimal text out)
    string(REGEX REPLACE "^0+" "" _stripped "${text}")
    if(_stripped STREQUAL "")
        set(_stripped 0)
    endif()
    math(EXPR _n "${_stripped}")
    set(${out} ${_n} PARENT_SCOPE)
endfunction()
# 2000 through 2099: 2000 is a leap year, and every fourth year is.
function(_xg_days_in_month year month out)
    if(month EQUAL 2)
        math(EXPR _leap "${year} % 4")
        if(_leap EQUAL 0)
            set(${out} 29 PARENT_SCOPE)
        else()
            set(${out} 28 PARENT_SCOPE)
        endif()
    elseif(month EQUAL 4 OR month EQUAL 6 OR month EQUAL 9 OR month EQUAL 11)
        set(${out} 30 PARENT_SCOPE)
    else()
        set(${out} 31 PARENT_SCOPE)
    endif()
endfunction()
function(xg_release_version version out)
    set(_result NO)
    string(LENGTH "${version}" _length)
    if(version MATCHES "^(20[0-9][0-9])\\.(0[1-9]|1[0-2])\\.(0|[1-9][0-9]*)$")
        set(_y "${CMAKE_MATCH_1}")
        set(_m "${CMAKE_MATCH_2}")
        set(_n "${CMAKE_MATCH_3}")
        set(_result SHAPE)
        if(_length LESS_EQUAL 15) # (a longer N is no number to math())
            _xg_decimal("${_y}" _y)
            _xg_decimal("${_m}" _m)
            _xg_decimal("${_n}" _n)
            if(_y LESS 2026 OR (_y EQUAL 2026 AND (_m LESS 11 OR (_m EQUAL 11 AND _n LESS_EQUAL 40))))
                set(_result YES)
            endif()
        endif()
    elseif(version MATCHES "^(20[0-9][0-9])\\.(0[1-9]|1[0-2])\\.(0[1-9]|[12][0-9]|3[01])\\.(0|[1-9][0-9]?)$")
        set(_y "${CMAKE_MATCH_1}")
        set(_m "${CMAKE_MATCH_2}")
        set(_d "${CMAKE_MATCH_3}")
        set(_result SHAPE)
        _xg_decimal("${_y}" _y)
        _xg_decimal("${_m}" _m)
        _xg_decimal("${_d}" _d)
        _xg_days_in_month(${_y} ${_m} _days)
        if(_d LESS_EQUAL _days AND (_y GREATER 2026 OR (_y EQUAL 2026 AND _m EQUAL 12)))
            set(_result YES)
        endif()
    endif()
    set(${out} ${_result} PARENT_SCOPE)
endfunction()
# release-version: end
xg_release_version("${XG_PACKAGE_VERSION}" _xg_release)
if(_xg_release STREQUAL "SHAPE")
    message(FATAL_ERROR "XG_PACKAGE_VERSION '${XG_PACKAGE_VERSION}' is written as a release's version but is "
        "not one: YYYY.MM.N through November 2026's counter 40, then YYYY.MM.DD.R from 1 December 2026 "
        "(a real day, R 0 through 99), at most 15 characters (packaging/release_version.py)")
endif()
if(_xg_release STREQUAL "YES")
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/release.txt.new" "version=${XG_PACKAGE_VERSION}\nkind=${XG_INSTALL_KIND}\n")
    configure_file("${CMAKE_CURRENT_BINARY_DIR}/release.txt.new" "${CMAKE_CURRENT_BINARY_DIR}/release.txt" COPYONLY)
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/release.txt" DESTINATION share/xenogears-pc)
endif()

# The release's executable starts on systems older than its builder, and looks for a library in ../lib before
# the system's folders, whatever LD_LIBRARY_PATH says (an RPATH, not a RUNPATH: Steam sets that variable for the
# programs it starts). Only the Steam Deck's archive has a lib folder, with an SDL of its own
# (packaging/steamdeck_release.py); every Linux download holds this same executable (xg-4ecyi).
if(XG_DIST AND XG_INSTALL_KIND STREQUAL "deb" AND CMAKE_SYSTEM_NAME STREQUAL "Linux" AND
        CMAKE_C_COMPILER_ID STREQUAL "GNU" AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
    set(_xg_older_libm "${CMAKE_CURRENT_SOURCE_DIR}/src/launcher/older_libm.c")
    target_sources(xenogears PRIVATE "${_xg_older_libm}")
    set_property(SOURCE "${_xg_older_libm}" APPEND PROPERTY COMPILE_OPTIONS -fno-lto -fno-builtin)
    foreach(_name acosf acoshf asinf atan2f atanhf coshf log10f remainder remainderf sinhf sqrtf)
        target_link_options(xenogears PRIVATE "-Wl,--wrap=${_name}")
    endforeach()
    target_link_options(xenogears PRIVATE -Wl,--disable-new-dtags)
    set_target_properties(xenogears PROPERTIES BUILD_WITH_INSTALL_RPATH ON INSTALL_RPATH "$ORIGIN/../lib")
endif()

install(TARGETS xenogears RUNTIME DESTINATION bin)
# Desktop launcher entry and icon (matches SDL_SetAppMetadata app_id "xenogears").
# The entry starts xenogears: the executable of a build of both engines
# (XG_ENGINE=both, what a release hands out) and of the Original engine alone.
# A build of the Enhanced engine alone (xenogears-enhanced, for development)
# installs no entry.
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/cmake/xenogears.svg"
    DESTINATION share/icons/hicolor/scalable/apps)
if(NOT XG_ENGINE STREQUAL "enhanced")
    install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/cmake/xenogears.desktop"
        DESTINATION share/applications)
endif()
# The executable's state schema (port/CMakeLists.txt XG_STATE_SCHEMA): <prefix>/bin's executable
# reads it from <prefix>/share/xenogears-pc (port/src/system/stateportable.c), one file per engine.
if(XG_STATE_SCHEMA)
    install(FILES "${CMAKE_BINARY_DIR}/${XG_STATE_SCHEMA_FILE}" DESTINATION share/xenogears-pc)
    if(XG_OTHER_STATE_SCHEMA_FILE) # XG_ENGINE=both: the Enhanced engine's, of the same executable
        install(FILES "${CMAKE_BINARY_DIR}/${XG_OTHER_STATE_SCHEMA_FILE}" DESTINATION share/xenogears-pc)
    endif()
    if((XG_INSTALL_KIND STREQUAL "deb" OR XG_INSTALL_KIND STREQUAL "arch"
        OR XG_INSTALL_KIND STREQUAL "gentoo")
       AND XG_ENGINE STREQUAL "both" AND XG_BOTH_RELEASES)
        install(FILES "${CMAKE_BINARY_DIR}/xenogears-jp.xgschema"
                      "${CMAKE_BINARY_DIR}/xenogears-enhanced-jp.xgschema"
                DESTINATION share/xenogears-pc)
    endif()
endif()
set(XG_DOC_DIR share/doc/xenogears-pc)
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/COPYING" DESTINATION ${XG_DOC_DIR})
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/third_party/jukebox-font/LICENSE.txt"
    DESTINATION ${XG_DOC_DIR} RENAME LICENSE-Jukebox-font.txt)
install(FILES "${XG_IMGUI_DIR}/LICENSE.txt" DESTINATION ${XG_DOC_DIR} RENAME LICENSE-imgui.txt)
# libchdr and its decoders (the .chd reader), compiled into the executable.
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/third_party/libchdr/LICENSES.txt" DESTINATION ${XG_DOC_DIR}
    RENAME LICENSE-libchdr.txt)
# rcheevos (achievements runtime), compiled into the executable.
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/third_party/rcheevos/LICENSE" DESTINATION ${XG_DOC_DIR}
    RENAME LICENSE-rcheevos.txt)
# As in the Windows install: their licences beside the port's whenever linked
# (a distribution's glslang may be static libraries, compiled into the executable).
if(XG_GLSLANG_LIBS)
    install(FILES "${XG_GLSLANG_LICENSE}" DESTINATION ${XG_DOC_DIR} RENAME LICENSE-glslang.txt)
endif()
if(XG_DAV1D_LIBS)
    install(FILES "${XG_DAV1D_LICENSE}" DESTINATION ${XG_DOC_DIR} RENAME LICENSE-dav1d.txt)
endif()

set(CPACK_GENERATOR DEB)
set(CPACK_PACKAGE_NAME xenogears-pc)
set(CPACK_PACKAGE_VERSION "${XG_PACKAGE_VERSION}")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Xenogears PC port (reads the player's own disc)")
set(CPACK_PACKAGING_INSTALL_PREFIX /usr)
set(CPACK_STRIP_FILES ON)
# (the umask of whoever runs cpack still takes from these: packaging/deb_build.py runs it with 022)
set(CPACK_INSTALL_DEFAULT_DIRECTORY_PERMISSIONS
    OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
set(CPACK_DEBIAN_PACKAGE_VERSION "${XG_PACKAGE_VERSION}")
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
    set(CPACK_DEBIAN_PACKAGE_ARCHITECTURE amd64)
endif() # elsewhere CPack asks dpkg --print-architecture
if(CPACK_DEBIAN_PACKAGE_ARCHITECTURE)
    set(CPACK_DEBIAN_FILE_NAME "xenogears-pc_${XG_PACKAGE_VERSION}_${CPACK_DEBIAN_PACKAGE_ARCHITECTURE}.deb")
else()
    set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
endif()
set(CPACK_DEBIAN_PACKAGE_MAINTAINER "EtherAura")
set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "https://github.com/EtherAura/xenogears-pc")
set(CPACK_DEBIAN_PACKAGE_SECTION games)
set(CPACK_DEBIAN_PACKAGE_PRIORITY optional)
# Opens the folders two earlier packages left closed (its own comment says which).
set(CPACK_DEBIAN_PACKAGE_CONTROL_EXTRA "${CMAKE_CURRENT_SOURCE_DIR}/cmake/deb/postinst")
set(CPACK_DEBIAN_PACKAGE_CONTROL_STRICT_PERMISSION TRUE)
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
# SDL3 opens the Vulkan loader at run time (dlopen), which shlibdeps cannot see.
set(CPACK_DEBIAN_PACKAGE_DEPENDS libvulkan1)
# The update check (XG_UPDATER) opens libcurl.so.4 at run time too; without it System > Engine and updates
# says no check is possible. Recommends, not Depends: apt installs it by default, and a player
# who leaves it out still has the game (xg-4oq.14.7).
if(XG_UPDATER)
    set(CPACK_DEBIAN_PACKAGE_RECOMMENDS libcurl4t64)
endif()
include(CPack)
