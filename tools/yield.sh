#!/usr/bin/env bash
# Run a build or a test run so that what the user runs meanwhile (the game
# above all) keeps the CPU: nice 19, the idle I/O class, and at most
# XG_YIELD_JOBS jobs side by side (default: a quarter of the CPUs, at least 2).
#
#   tools/yield.sh ninja
#   tools/yield.sh cmake --build build/pc/release
#   tools/yield.sh tools/gates.sh
#   tools/yield.sh python tools/port_tests.py --build build/pc/gates
#
# The cap is the part that frees CPUs most: a scheduler that judges tasks by how
# they behave (sched_ext LAVD, the default on CachyOS) gives nice little
# weight, and a game thread waiting for a CPU loses its vblank and drains
# the sound's queue. cmake --build and make read the cap from the environment
# (CMAKE_BUILD_PARALLEL_LEVEL, MAKEFLAGS); ninja gets -j here unless the
# command names one in its top-level options. The port's GCC link and the test
# runners also read XG_YIELD_JOBS.
set -euo pipefail
[ $# -gt 0 ] || { sed -n '2,/^set /p' "$0" | sed '$d; s/^# \{0,1\}//'; exit 2; }

# CMake's linker launcher. GCC can start one LTO worker per host CPU for
# a single Ninja job, ignoring MAKEFLAGS=-jN. Only bound automatic LTO in
# a yielded build. Pass ordinary links through with unchanged priority.
#
# XG_LTO_CACHE=<folder> (test builds only; GCC 15 or later): what this link has optimised before comes from
# that folder. A name with no / in front is in the link's own folder, and so each build's own: the debug
# information of what comes from there names the folder it was made in, by which the state schema tells two
# engines apart. The program is the one a link without it makes; its debug information and build ID are not,
# so nothing that is handed out sets this.
if [[ $1 == --gcc-link ]]; then
    shift
    if [[ -n ${XG_LTO_CACHE:-} && " $* " == *" -flto"* ]]; then
        gcc=$("$1" -dumpversion 2> /dev/null) || gcc=
        if [[ ${gcc%%.*} =~ ^[0-9]+$ ]] && (( ${gcc%%.*} >= 15 )) && mkdir -p "$XG_LTO_CACHE"; then
            set -- "$@" "-flto-incremental=$XG_LTO_CACHE" -flto-incremental-cache-size=1024
        fi
    fi
    if [[ ${XG_YIELD_JOBS:-} =~ ^[1-9][0-9]*$ ]]; then
        link=()
        for arg in "$@"; do
            if [[ $arg == -flto=auto ]]; then arg="-flto=$XG_YIELD_JOBS"; fi
            link+=("$arg")
        done
        set -- "${link[@]}"
    fi
    exec "$@"
fi

cpus=$(nproc 2>/dev/null || echo 4)
jobs=${XG_YIELD_JOBS:-$(( cpus / 4 > 2 ? cpus / 4 : 2 ))}
if [[ ! $jobs =~ ^[1-9][0-9]*$ ]]; then
    printf 'yield.sh: XG_YIELD_JOBS must be a positive integer, got %q\n' "$jobs" >&2
    exit 2
fi
export XG_YIELD_JOBS=$jobs CMAKE_BUILD_PARALLEL_LEVEL=$jobs MAKEFLAGS="-j$jobs"

ninja_has_job_option() {
    local group
    while (( $# )); do
        case $1 in
            --) return 1 ;;
            --*) shift; continue ;;
            -?*) ;;
            *) shift; continue ;;
        esac
        group=${1:1}
        shift
        while [[ -n $group ]]; do
            case $group in
                j*) return 0 ;;
                t*) return 1 ;;
                [dfklwC]*)
                    # A value consumes the rest of the group or the next word.
                    if [[ ${#group} == 1 ]] && (( $# )); then shift; fi
                    break
                    ;;
                [nvh]*) group=${group:1} ;;
                *) break ;;
            esac
        done
    done
    return 1
}

if [ "$(basename "$1")" = ninja ]; then
    ninja_has_job_option "${@:2}" || set -- "$1" -j "$jobs" "${@:2}"
fi
# nice 19 itself, not 19 more: an agent's shell may start below 0 (an Electron
# host app raises its own main thread to -8, and every build it starts inherits it).
by=$(( 19 - $(nice) ))
if command -v ionice > /dev/null; then
    exec nice -n "$by" ionice -c 3 "$@"
fi
exec nice -n "$by" "$@"
