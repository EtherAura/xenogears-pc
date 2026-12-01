#!/usr/bin/env bash
# Run every gate the PC port keeps green, for US and JP, and print one summary.
#
#   tools/gates.sh              # every gate
#   tools/gates.sh --no-ninja   # skip the PS1 build (it was just run)
#   tools/gates.sh --no-tests   # skip the port's unit tests
#   tools/yield.sh tools/gates.sh  # beside the user's game: nice 19, capped jobs
#
# Gates:
#   ninja       the PS1 build: every image hash-matches retail (run under
#               $XG_BUILD_LOCK, default work/agents/build.lock, so parallel
#               agents never build at once)
#   check_bss   C statics at their yaml addresses (sha1 can't see it)
#   hostcheck   64-bit hazards in the game C (per version)
#   declcheck   one symbol declared with different types (per version)
#   heapsizes   literal sizes of types that grow on the PC: 'grows' sites
#               fail, 'partial'/'mismatch' are leads and only reported
#   argorder    call arguments that depend on evaluation order (per version)
#   cuttables   `extern T x[];` tables cut at a label no C names (per version)
#   busywait    game loops that can go round without a safe point (US+JP):
#               each gets PORT_YIELD or a reason in tools/busywait_allow.txt
#   port-tests  the port's unit tests (tools/port_tests.py) in the configured
#               build $XG_TEST_BUILD (default build/pc/gates, configured on
#               first use: US Release with extras; never the user's launcher
#               build/pc/release); skipped when an explicit one is missing
#   uninit      possibly uninitialised locals in the game C (clang and gcc -O2,
#               US+JP): each gets a PC fix or a reason in tools/uninit_allow.txt
#   scratchpad  PS1 scratchpad addresses (0x1F800000-0x1F800FFF) in C only
#               through PSX_SCRATCH (include/common.h; tools/scratchpadcheck.py)
#   xmodcheck   cross-module data references the PC link would split into
#               separate copies (names differ between modules; per version)
#   darwin-plans the macOS module check's committed plans (port/src/system/
#               test/macos_modules/us-original) against field's and battle's
#               objects cross-built for arm64 macOS (tools/darwin_plans.py;
#               `write` rewrites a stale one from the disc): skipped without a
#               clang that targets AArch64
#   darwin-link that module check linked as the macOS workflow links it, with
#               ld64 955.13 (tools/darwin_link.py; the linker from
#               tools/build_ld64.sh), and its checks short of running it:
#               skipped without that linker
#   state-schema the canonical states' schema (tools/state_schema.py, xg-htn.60) of the
#               build with debug information $XG_SCHEMA_BUILD (default build/pc/schema,
#               cmake -DCMAKE_BUILD_TYPE=RelWithDebInfo; read as it is, not rebuilt): its
#               coverage, reported (P0 measures, nothing fails yet); skipped without one
#   state-schema-tests the schema reader on a small program built here (with the tests)
#   engine-part-tests an executable with both engines in small (tools/engine_part.py: two
#               parts of the same names in one program, each with its own data and
#               module sections; tools/state_schema.py --part: each engine's schema)
#   stateschema-c the state schema's C reader (port/src/system/stateschema.c) gives every
#               index tools/statecanon.py's Schema does, on $SCHEMA_BUILD's schema
#   statecanon-tests canonical states' reference converter (tools/statecanon.py) on a
#               small program built twice 16 MiB apart: decoded across the layouts
#               as the other build has it, and a round trip unchanged (with the tests)
#   state-compat-tests the state corpus' manifest, the canonical set, the release tarball cache
#               and the gate's verdicts, without the game (tools/test_state_compat.py)
#   statevars   every writable static of the platform layer in $XG_TEST_BUILD
#               is classified for save states (port/src/system/
#               savestate_inventory.txt; tools/statecheck.py inventory):
#               skipped when there is no configured build
#   payload     the executable in $XG_TEST_BUILD holds no retail module data
#               (tools/payloadcheck.py; port code that matches by coincidence or
#               is SDK data has a reason in tools/payload_allow.txt); skipped
#               when there is no configured build
#   port-jp     the JP executable links in $XG_TEST_BUILD_JP (default
#               build/pc/gates-jp, configured on first use like the US one):
#               tools/pc_link.py with the JP symbol files and layouts, which the
#               US build never runs; skipped when an explicit one is missing
#   payload-jp  the payload gate on that JP executable
#   updater     the US executable with the update check (-DXG_UPDATER=ON:
#               port/src/update, ui/updates.cpp), which no other build has
#               while releases leave it out (xg-4oq.14.7), in
#               $XG_UPDATER_BUILD (default build/pc/gates-updater, configured
#               on first use like the US one): it links, and holds the
#               updater; skipped when an explicit one is missing
#   statevars-updater, payload-updater  those gates on that executable (the
#               updater's statics are classified, no retail data came with it);
#               its unit tests (updatechecktest) run with the port tests
#   enhanced    the US executable with the Enhanced engine (-DXG_ENGINE=enhanced:
#               engine/ and engine/include, hand-edited copies of src/ and
#               include/ that no other gate compiles, so a header changed in
#               include/ alone broke it unseen, xg-htn.35.153), in
#               $XG_ENHANCED_BUILD (default build/pc/gates-enhanced, configured
#               on first use like the US one): it links; skipped when an
#               explicit one is missing
#   payload-enhanced  the payload gate on that executable
#   tailcheck   tables the C declares shorter than the PS1 data at their label, which
#               the PC link cuts at the declared size (tools/tailcheck.py, xg-htn.35.154):
#               each gets a PC fix or a reason in tools/tailcheck_allow.txt; in the US,
#               JP and Enhanced builds above (<build>/gen/tails.txt)
#   state-compat save states between releases (tools/state_compat.py, xg-htn.60.5): every
#               earlier canonical release's corpus ($XG_STATE_CORPORA, default
#               work/state-corpus: made by tools/state_corpus.py release) loads in the
#               US, Enhanced and JP builds above, and those builds' own corpus (made in
#               $XG_STATE_COMPAT_WORK) loads in each earlier release's executables (its
#               Linux tarball, cached in /mnt/Games/scratch/xg-release-cache): no refusal,
#               no crash, the invariant and sweep logs of 600 vblanks the writer's. Passes
#               vacuously, saying so, while no release is canonical; about 1.5 min plus
#               1-1.5 min per earlier release run in full: the first canonical release and the
#               $XG_STATE_COMPAT_FULL (3) most recent, the ones between sampled
#               ($XG_STATE_COMPAT_SAMPLE, 8 cases per configuration and direction, about 15 s
#               each); skipped when no build has a state schema
#   state-untyped pointers no annotation types (tools/state_untyped.py, xg-ety3): each corpus
#               case (tools/state_corpus.py's) saved in two layouts 16 MiB apart (build/pc/schema
#               and schema2 for the US Original, $XG_UNTYPED_LAYOUTS/<config>-a and -b for the
#               US Enhanced, JP Original and JP Enhanced: work/canon/untyped_layouts.sh), each
#               built first; every word that moves by the shift where the converter would not
#               move it, and the source's allocations of pointer-holding types that name none.
#               Zero findings is the pass (reviewed leftovers: tools/state_untyped_allow.txt).
#               A full run is about 4 min (128 cases); the gate samples
#               $XG_STATE_UNTYPED_SAMPLE (10) cases per configuration, the three battle command
#               menus always (about 1.5 min); "all" for every case. Skipped without layouts
#   payload-android  the payload gate on each Android game library built in
#               build/android (tools/build_android.sh); skipped when none is
#   beetle-capture frame-boundary capture regressions, without a core or discs
#   retail-heap retail heap address-model and read-only inspection regressions
#   interpolation-coverage sampled motion evidence and honest coverage reports
#   payload-tests synthetic PE/ELF payload attribution and rejection regressions
#   deps-tests  the pinned source tarballs (tools/deps.json): fetch and sum checks
#               on fixtures, no network (tools/test_deps.py)
#   android-start-tests the release APKs' start check's judgement (tools/android_start_check.py:
#               crashes, the app's processes, a game run's lines, the twin APK) on logcat
#               fixtures, no emulator (tools/test_android_start_check.py)
#   dav1d-helper which tarball tools/build_dav1d_mingw.sh takes, with stub tools
#               (tools/check_dav1d_mingw.py)
#   port-runner filtered fixtures and concurrent output ownership regressions
#   state-runner reject crashes even when state/pixel/audio captures were written
#   deb-package-us the Debian package's CPack settings, install plan and .deb
#               (tools/check_deb_package.py; builds the port in build/pc/deb-us)
#   deb-assets-us the package's .sha256 and SBOM (tools/check_deb_release_assets.py)
#   deb-build-us the build-to-staged-set helper, fixtures and its own real build
#               (tools/check_deb_build.py)
#   deb-ubuntu-us the Ubuntu builder's refusals, on fixtures (tools/check_deb_ubuntu.py)
#   deb-container-us the Ubuntu builder image recipe's text and its argv on this
#               host (tools/check_deb_container.py; no image built or run)
#               None of the five is an Ubuntu build or installation; they run
#               with the tests (not under --no-tests).
#   deb-container-run-us the builder image's launcher, its refusals and argv
#               against a fixture runtime (tools/check_deb_container_run.py;
#               no docker, image or container), with the tests
#
# Full outputs go to build/gates/<gate>.txt ($XG_GATES_OUT overrides the
# directory, so parallel agents keep their own). The exit status is the number of
# failed gates.
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT" || exit 1
PY="$ROOT/.venv/bin/python"
[ -x "$PY" ] || PY=python3
OUT="${XG_GATES_OUT:-$ROOT/build/gates}"
LOCK="${XG_BUILD_LOCK:-$ROOT/work/agents/build.lock}"
mkdir -p "$OUT" "$(dirname "$LOCK")"

NINJA=1
TESTS=1
TEST_BUILD="${XG_TEST_BUILD:-build/pc/gates}"
SCHEMA_BUILD="${XG_SCHEMA_BUILD:-build/pc/schema}"
TEST_BUILD_JP="${XG_TEST_BUILD_JP:-build/pc/gates-jp}"
UPDATER_BUILD="${XG_UPDATER_BUILD:-build/pc/gates-updater}"
ENHANCED_BUILD="${XG_ENHANCED_BUILD:-build/pc/gates-enhanced}"
for a in "$@"; do
    case "$a" in
    --no-ninja) NINJA=0 ;;
    --no-tests) TESTS=0 ;;
    -h | --help) sed -n '2,/^set /p' "$0" | sed '$d; s/^# \{0,1\}//'; exit 0 ;;
    *) echo "gates.sh: unknown option $a" >&2; exit 2 ;;
    esac
done

failed=0
summary=()

# record NAME STATUS DETAIL
record() {
    local mark=ok
    if [ "$2" != 0 ]; then
        mark=FAIL
        failed=$((failed + 1))
    fi
    summary+=("$(printf '%-4s  %-14s %s' "$mark" "$1" "$3")")
}

# gate NAME CMD...: run, keep the output; the detail is the tool's summary
# line (it starts with the tool's name), else the last line.
gate() {
    local name=$1
    shift
    "$@" > "$OUT/$name.txt" 2>&1
    local st=$?
    local line
    line=$(grep -m1 "^${name%-[uj][sp]}" "$OUT/$name.txt" || grep -v '^\s*$' "$OUT/$name.txt" | tail -1)
    record "$name" "$st" "$line"
}

if [ "$NINJA" = 1 ]; then
    if command -v ninja > /dev/null && [ -f build.ninja ]; then
        flock "$LOCK" ninja ${XG_YIELD_JOBS:+-j "$XG_YIELD_JOBS"} > "$OUT/ninja.txt" 2>&1
        st=$?
        if [ "$st" = 0 ]; then
            # A second run must have nothing left to do.
            flock "$LOCK" ninja ${XG_YIELD_JOBS:+-j "$XG_YIELD_JOBS"} > "$OUT/ninja2.txt" 2>&1
            grep -q "no work to do" "$OUT/ninja2.txt" || st=1
        fi
        n=$(grep -c '^build .*: check ' build.ninja)
        if [ "$st" = 0 ]; then
            record ninja 0 "$n images match retail"
        else
            record ninja 1 "$(grep -m3 -E 'FAILED|WARNING|mismatch|did not' "$OUT/ninja.txt" | tr '\n' ' ')"
        fi
    else
        record ninja 1 "no build.ninja (run tools/configure.py)"
    fi
fi

gate check_bss "$PY" tools/check_bss.py
gate busywait "$PY" tools/busywait.py
gate uninit "$PY" tools/uninit.py
gate scratchpad "$PY" tools/scratchpadcheck.py

for ver in us jp; do
    gate "hostcheck-$ver" "$PY" tools/hostcheck.py --ver "$ver"
    gate "declcheck-$ver" "$PY" tools/declcheck.py --ver "$ver"

    "$PY" tools/heapsizes.py --ver "$ver" > "$OUT/heapsizes-$ver.txt" 2>&1
    st=$?
    line=$(grep '^heapsizes ' "$OUT/heapsizes-$ver.txt" | tail -1)
    grows=$(sed -n 's/.*grows \([0-9]*\).*/\1/p' <<< "$line")
    [ "$st" = 0 ] && [ "${grows:-0}" != 0 ] && st=1
    [ -z "$line" ] && st=1 && line=$(tail -1 "$OUT/heapsizes-$ver.txt")
    record "heapsizes-$ver" "$st" "${line#*; }"

    gate "argorder-$ver" "$PY" tools/argorder.py --ver "$ver"
    gate "cuttables-$ver" "$PY" tools/cuttables.py --ver "$ver"
    gate "xmodcheck-$ver" "$PY" tools/xmodcheck.py --ver "$ver"
    # The committed link tables (what a checkout without a disc links from): no run of retail bytes.
    if [ -d "port/link-tables/$ver" ]; then
        gate "link-tables-$ver" "$PY" tools/check_link_tables.py --ver "$ver" \
            --tables $(find "port/link-tables/$ver" -type f | sort)
    fi
done
# The plans the public macOS workflow links field and battle from: a data change
# there makes them stale, and only that run would see it.
gate darwin-plans "$PY" tools/darwin_plans.py check
gate darwin-link "$PY" tools/darwin_link.py
# The release's code fingerprints a modified disc is compared with (port/src/system/modsig.c, xg-mrj.4.9):
# what the extracted modules give, where they are.
if [ -f disc/us/main.exe ] && [ -f disc/jp/main.exe ]; then
    gate modsig "$PY" tools/modsig.py --check
fi

# The default test build is the gates' own (the tests build the executable
# too, and build/pc/release is the user's launcher).
if [ "$TESTS" = 1 ] && [ -z "${XG_TEST_BUILD:-}" ] && [ ! -f "$TEST_BUILD/CMakeCache.txt" ]; then
    "$PY" tools/pc_sources.py > /dev/null &&
        cmake -S port -B "$TEST_BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release -DXG_VERSION=US -DXG_EXTRAS=ON \
            > "$OUT/configure.txt" 2>&1
fi

if [ "$TESTS" = 1 ]; then
    gate beetle-capture "$PY" tools/test_beetle.py
    gate retail-heap "$PY" tools/test_retail_heap.py
    gate interpolation-coverage "$PY" tools/test_interpolation_coverage.py
    gate payload-tests "$PY" tools/test_payloadcheck.py
    gate deps-tests "$PY" tools/test_deps.py
    gate android-start-tests "$PY" tools/test_android_start_check.py
    gate dav1d-helper "$PY" tools/check_dav1d_mingw.py --ver us
    gate port-runner "$PY" tools/test_port_tests.py
    gate state-runner "$PY" tools/test_statecheck.py
    gate state-schema-tests "$PY" tools/test_state_schema.py
    gate engine-part-tests "$PY" tools/test_engine_part.py
    gate statecanon-tests "$PY" tools/test_statecanon.py
    gate state-compat-tests "$PY" tools/test_state_compat.py
    gate art-tags "$PY" tools/test_art_tags.py
    gate chapter-row "$PY" tools/test_chapter_row.py
    gate doll-queue "$PY" tools/test_doll_queue.py
    # The release's signed files (xg-4oq.14.2, xg-4oq.14.6): fixture keys and packages only.
    gate update-manifest-tests "$PY" tools/test_update_manifest.py
    gate apt-repo-tests "$PY" tools/test_apt_repo.py
    # The FreeBSD package's packaging and build script, with stand-ins (xg-yab1): no disc, no FreeBSD.
    gate freebsd-release-tests "$PY" tools/test_freebsd_release.py
    if [ -f "$TEST_BUILD/CMakeCache.txt" ]; then
        gate port-tests "$PY" tools/port_tests.py --build "$TEST_BUILD"
    else
        record port-tests 0 "skipped: no configured build in $TEST_BUILD"
    fi
    # The Debian package, US: each check keeps its own folder under build/pc/
    # (deb-us, deb-assets-us, deb-build-us, deb-ubuntu-us, deb-container-us) and
    # needs none of the others to have run; the order is the pipeline's.
    gate deb-package-us "$PY" tools/check_deb_package.py --ver us
    gate deb-assets-us "$PY" tools/check_deb_release_assets.py --ver us
    gate deb-build-us "$PY" tools/check_deb_build.py --ver us
    gate deb-ubuntu-us "$PY" tools/check_deb_ubuntu.py --ver us
    gate deb-container-us "$PY" tools/check_deb_container.py --ver us
    gate deb-container-run-us "$PY" tools/check_deb_container_run.py --ver us
fi

if [ -f "$TEST_BUILD/CMakeCache.txt" ]; then
    gate payload "$PY" tools/payloadcheck.py --build "$TEST_BUILD"
    gate statevars "$PY" tools/statecheck.py inventory "$TEST_BUILD"
else
    record payload 0 "skipped: no configured build in $TEST_BUILD"
    record statevars 0 "skipped: no configured build in $TEST_BUILD"
fi
if [ -x "$SCHEMA_BUILD/xenogears" ]; then
    gate state-schema "$PY" tools/state_schema.py "$SCHEMA_BUILD"
    # (after state-schema: its state_schema.json)
    gate stateschema-c "$PY" tools/test_stateschema_c.py "$SCHEMA_BUILD"
else
    record state-schema 0 "skipped: no build with debug information in $SCHEMA_BUILD (-DCMAKE_BUILD_TYPE=RelWithDebInfo)"
    record stateschema-c 0 "skipped: no build with debug information in $SCHEMA_BUILD"
fi

# The JP executable: pc_link with the JP symbol files and layouts (only a JP
# build runs it), then its payload.
if [ "$TESTS" = 1 ] && [ -z "${XG_TEST_BUILD_JP:-}" ] && [ ! -f "$TEST_BUILD_JP/CMakeCache.txt" ]; then
    "$PY" tools/pc_sources.py > /dev/null &&
        cmake -S port -B "$TEST_BUILD_JP" -G Ninja -DCMAKE_BUILD_TYPE=Release -DXG_VERSION=JP -DXG_EXTRAS=ON \
            > "$OUT/configure-jp.txt" 2>&1
fi
if [ "$TESTS" = 1 ] && [ -f "$TEST_BUILD_JP/CMakeCache.txt" ]; then
    cmake --build "$TEST_BUILD_JP" --target xenogears > "$OUT/port-jp.txt" 2>&1
    st=$?
    if [ "$st" = 0 ]; then
        record port-jp 0 "JP executable linked in ${TEST_BUILD_JP#"$ROOT"/}"
        gate payload-jp "$PY" tools/payloadcheck.py --build "$TEST_BUILD_JP"
    else
        line=$(grep -m1 '^pc_link:' "$OUT/port-jp.txt" || grep -m1 'error:' "$OUT/port-jp.txt" ||
            grep -m1 'FAILED' "$OUT/port-jp.txt")
        record port-jp 1 "$(cut -c1-200 <<< "$line")"
    fi
elif [ "$TESTS" = 1 ]; then
    record port-jp 0 "skipped: no configured build in $TEST_BUILD_JP"
fi

# The update check (port/src/update, xg-4oq.14.3): built only with -DXG_UPDATER=ON, which the
# test builds, the user's launcher and releases leave off until xg-4oq.14.7. The executable with
# it, so that its code is compiled and linked as it changes, then the gates on that executable.
if [ "$TESTS" = 1 ] && [ -z "${XG_UPDATER_BUILD:-}" ] && [ ! -f "$UPDATER_BUILD/CMakeCache.txt" ]; then
    "$PY" tools/pc_sources.py > /dev/null &&
        cmake -S port -B "$UPDATER_BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release -DXG_VERSION=US -DXG_EXTRAS=ON \
            -DXG_UPDATER=ON > "$OUT/configure-updater.txt" 2>&1
fi
if [ "$TESTS" = 1 ] && [ -f "$UPDATER_BUILD/CMakeCache.txt" ]; then
    if ! grep -q '^XG_UPDATER:BOOL=ON$' "$UPDATER_BUILD/CMakeCache.txt"; then
        record updater 1 "$UPDATER_BUILD is not configured with -DXG_UPDATER=ON"
    elif cmake --build "$UPDATER_BUILD" --target xenogears > "$OUT/updater.txt" 2>&1; then
        # The manifest's name is the updater's own string: a build that left it out has none.
        if grep -aq 'xenogears-pc-update.txt' "$UPDATER_BUILD/xenogears"; then
            record updater 0 "US executable with the update check linked in ${UPDATER_BUILD#"$ROOT"/}"
        else
            record updater 1 "$UPDATER_BUILD/xenogears has no update check in it"
        fi
        gate statevars-updater "$PY" tools/statecheck.py inventory "$UPDATER_BUILD"
        gate payload-updater "$PY" tools/payloadcheck.py --build "$UPDATER_BUILD"
    else
        line=$(grep -m1 'error:' "$OUT/updater.txt" || grep -m1 '^pc_link:' "$OUT/updater.txt" ||
            grep -m1 'FAILED' "$OUT/updater.txt")
        record updater 1 "$(cut -c1-200 <<< "$line")"
    fi
elif [ "$TESTS" = 1 ]; then
    record updater 0 "skipped: no configured build in $UPDATER_BUILD"
fi

# The Enhanced engine (engine/, docs/ENGINE_PLAN.md): the game C the other builds never
# compile, with its own copies of the headers. It links, then the payload gate on it.
if [ "$TESTS" = 1 ] && [ -z "${XG_ENHANCED_BUILD:-}" ] && [ ! -f "$ENHANCED_BUILD/CMakeCache.txt" ]; then
    "$PY" tools/pc_sources.py > /dev/null &&
        cmake -S port -B "$ENHANCED_BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release -DXG_VERSION=US -DXG_EXTRAS=ON \
            -DXG_ENGINE=enhanced > "$OUT/configure-enhanced.txt" 2>&1
fi
if [ "$TESTS" = 1 ] && [ -f "$ENHANCED_BUILD/CMakeCache.txt" ]; then
    if ! grep -q '^XG_ENGINE:STRING=enhanced$' "$ENHANCED_BUILD/CMakeCache.txt"; then
        record enhanced 1 "$ENHANCED_BUILD is not configured with -DXG_ENGINE=enhanced"
    elif cmake --build "$ENHANCED_BUILD" --target xenogears > "$OUT/enhanced.txt" 2>&1; then
        record enhanced 0 "Enhanced US executable linked in ${ENHANCED_BUILD#"$ROOT"/}"
        gate payload-enhanced "$PY" tools/payloadcheck.py --build "$ENHANCED_BUILD" --exe "$ENHANCED_BUILD/xenogears-enhanced"
    else
        line=$(grep -m1 'error:' "$OUT/enhanced.txt" || grep -m1 '^pc_link:' "$OUT/enhanced.txt" ||
            grep -m1 'FAILED' "$OUT/enhanced.txt")
        record enhanced 1 "$(cut -c1-200 <<< "$line")"
    fi
elif [ "$TESTS" = 1 ]; then
    record enhanced 0 "skipped: no configured build in $ENHANCED_BUILD"
fi

# The PS1 data past tables of a declared size, which the PC link leaves out (pc_link writes each
# build's gen/tails.txt): reviewed in tools/tailcheck_allow.txt or fixed.
tail_builds=()
for b in "$TEST_BUILD" "$TEST_BUILD_JP" "$ENHANCED_BUILD"; do
    [ -f "$b/CMakeCache.txt" ] && tail_builds+=(--build "$b")
done
if [ ${#tail_builds[@]} -gt 0 ]; then
    gate tailcheck "$PY" tools/tailcheck.py "${tail_builds[@]}"
else
    record tailcheck 0 "skipped: no configured build in $TEST_BUILD, $TEST_BUILD_JP or $ENHANCED_BUILD"
fi

# Canonical save states between releases: the builds above (each with its state_schema.json) against
# every earlier canonical release's corpus, both ways. Its runs and the builds' corpus in scratch of
# this output folder's own, off the root disk when there is room for it elsewhere.
if [ "$TESTS" = 1 ]; then
    compat_new=()
    for b in "$TEST_BUILD" "$ENHANCED_BUILD" "$TEST_BUILD_JP"; do
        [ -f "$b/state_schema.json" ] && compat_new+=(--new "$b")
    done
    compat_work="${XG_STATE_COMPAT_WORK:-}"
    if [ -z "$compat_work" ]; then
        if [ -d /mnt/Games/scratch ] && [ -w /mnt/Games/scratch ]; then
            compat_work="/mnt/Games/scratch/xg-state-compat/$(printf '%s' "$OUT" | sha1sum | cut -c1-12)"
        else
            compat_work="$OUT/state-compat"
        fi
    fi
    if [ ${#compat_new[@]} -gt 0 ]; then
        gate state-compat "$PY" tools/state_compat.py --corpora "${XG_STATE_CORPORA:-work/state-corpus}" \
            "${compat_new[@]}" --work "$compat_work" --sample "${XG_STATE_COMPAT_SAMPLE:-8}" \
            --full "${XG_STATE_COMPAT_FULL:-3}" \
            --report "$OUT/state-compat.json"
    else
        record state-compat 0 "skipped: no build with a state schema in $TEST_BUILD, $ENHANCED_BUILD or $TEST_BUILD_JP"
    fi
fi

# Pointers in untyped memory across two layouts (each layout built first), a sample of the corpus'
# cases unless XG_STATE_UNTYPED_SAMPLE=all; its runs in scratch of this output folder's own.
if [ "$TESTS" = 1 ]; then
    untyped_sample=(--sample "${XG_STATE_UNTYPED_SAMPLE:-10}")
    [ "${XG_STATE_UNTYPED_SAMPLE:-}" = all ] && untyped_sample=()
    if [ -d /mnt/Games/scratch ] && [ -w /mnt/Games/scratch ]; then
        untyped_work="/mnt/Games/scratch/xg-state-untyped/$(printf '%s' "$OUT" | sha1sum | cut -c1-12)"
    else
        untyped_work="$OUT/state-untyped"
    fi
    gate state-untyped "$PY" tools/state_untyped.py --build "${untyped_sample[@]}" --work "$untyped_work" \
        --report "$OUT/state-untyped.json"
fi

# The Android game libraries (tools/build_android.sh), when built in this tree: what an APK
# carries, checked as the Linux executable is.
android_libs=()
for lib in build/android/*-*/libxenogears-*.so; do
    [ -f "$lib" ] && android_libs+=("$lib")
done
if [ ${#android_libs[@]} -gt 0 ]; then
    : > "$OUT/payload-android.txt"
    st=0
    for lib in "${android_libs[@]}"; do
        echo "== $lib" >> "$OUT/payload-android.txt"
        "$PY" tools/payloadcheck.py --build "$(dirname "$lib")" --exe "$lib" >> "$OUT/payload-android.txt" 2>&1 || st=1
    done
    record payload-android "$st" "$(grep -c '^payload ok' "$OUT/payload-android.txt") of ${#android_libs[@]} Android libraries hold no retail module data"
else
    record payload-android 0 "skipped: no Android libraries in build/android (tools/build_android.sh)"
fi

echo "gates (full outputs in ${OUT#"$ROOT"/}/):"
printf '  %s\n' "${summary[@]}"
if [ "$failed" = 0 ]; then
    echo "all gates pass"
else
    echo "$failed gate(s) failed"
fi
exit "$failed"
