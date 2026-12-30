#!/usr/bin/env bash
# Run every gate the PC port keeps green, for US and JP, and print one summary.
#
#   tools/gates.sh              # every gate
#   tools/gates.sh --no-ninja   # skip the PS1 build (it was just run)
#   tools/gates.sh --no-tests   # skip the port's unit tests
#   tools/gates.sh --only check_bss,hostcheck   # only these gates (and what they need)
#   tools/gates.sh --require state-compat,port-tests  # these must run: a skip of one fails
#   tools/gates.sh --changed           # only what this change can affect (since main; --changed=COMMIT)
#   tools/gates.sh --state-history latest  # developer check against the newest release, both ways
#   tools/yield.sh tools/gates.sh  # beside the user's game: nice 19, capped jobs
#
# Each gate's line starts with ok, FAIL or skip. skip: the gate could not run here (no
# configured build, no disc, no tool) and proves nothing; the summary counts them. A
# skip fails nothing unless the gate is required:
#   --only GATES     (or XG_GATES_ONLY) run only these gates; GATES is a list of names
#                    separated by commas or spaces, each a name, a shell pattern (state-*)
#                    or a name without its -us/-jp (hostcheck: both). A name that matches no
#                    gate that ran is a failure. Steps a gate needs (configuring its build)
#                    run only for a gate chosen.
#   --require GATES  (or XG_GATES_REQUIRE, added to the option's) a listed gate that skips
#                    fails, and so does one that never ran (left out by --only, --no-ninja
#                    or --no-tests). "all" requires every gate that runs. Releases and
#                    automated runs name what they rely on here.
#
#   --changed[=BASE]  run only the gates that what changed since BASE (default main) can affect,
#                    and of the port tests and the tool tests only those (tools/changed.py says
#                    which and why). With --only as well: those too. The nightly run is every gate,
#                    so what is left out here is seen there.
#
# Gates:
#   ninja       the PS1 build: every image hash-matches retail (run under
#               $XG_BUILD_LOCK, default work/agents/build.lock, so parallel
#               agents never build at once)
#   check_bss   C statics at their yaml addresses (sha1 can't see it)
#   hostcheck   64-bit hazards in the game C (per version); hostcheck-game-* and
#               hostcheck-enhanced-* the same over port/src/game and the Enhanced engine's
#               engine/ (with port/src/game as each engine compiles it)
#   declcheck   one symbol declared with different types (per version); declcheck-game-*
#               and declcheck-enhanced-* as hostcheck's (reviewed views in
#               tools/declcheck_allow.txt)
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
#   mali-shaders every shader module of the port-tests build that Mali can
#               use, compiled by Arm's Mali Offline Compiler for twelve Mali
#               GPUs (tools/check_mali_shaders.py, xg-th6ej); skipped without
#               malioc (Arm Performance Studio: XG_MALIOC or work/tools)
#   uninit      possibly uninitialised locals in the game C (clang and gcc -O2,
#               US+JP): each gets a PC fix or a reason in tools/uninit_allow.txt
#   scratchpad  PS1 scratchpad addresses (0x1F800000-0x1F800FFF) in C only
#               through PSX_SCRATCH (include/common.h; tools/scratchpadcheck.py)
#   envcheck    every XG_* environment switch read in port/, engine/, src/ or tools/ is in
#               the registry (port/src/system/env_switches.txt), read through env.h's
#               accessor of its type (tools/envcheck.py; --doc writes its listing)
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
#   windows-syntax  the Windows release's port/src files with MinGW, both engines,
#               without linking. With --changed, the changed sources and users of
#               changed headers. Skipped without the cross compiler or its dependencies.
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
#   port-tests-jp the same port tests in the Japanese build, with separate logs
#               and scratch. --only port-tests selects both releases.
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
#   enhanced-jp the JP executable with the Enhanced engine (engine/'s VERSION_JP code, which
#               no other gate compiles), in $XG_ENHANCED_BUILD_JP (default
#               build/pc/gates-enhanced-jp, configured on first use like the US one): it
#               links; skipped when an explicit one is missing
#   payload-enhanced-jp  the payload gate on that executable
#   jp-fights   Japanese Disc 1 on both builds above: attack on foot and in Gears, including
#               Yamikei, Yang Power and Yin Power. With Extras, each party member's first Deathblow
#               and Ether in the Attack viewer, including both Robo Beam and Robo Missile
#               with Full battle off. Headless Vulkan (a software driver works).
#               Skipped without the disc image or when an explicit build is missing.
#   attack-viewer  nightly: every party command on US and JP Disc 1, both engines, with and
#               without Full battle. Each short preview must finish within three times the
#               full scene's length. Needs Extras and headless Vulkan, as for jp-fights.
#   both-engines the executable a release hands out (-DXG_ENGINE=both: one xenogears with
#               both engines), in $XG_BOTH_BUILD (default build/pc/gates-both, configured
#               on first use like the US one): it links, and started headless on the
#               disc as each engine (XG_ENGINE=original, enhanced, and none) it runs that
#               engine to its quit vblank (tools/check_both_engines.py: the engine named in
#               a save state's header); skipped without the disc or an explicit build
#   both-engines-config-jp  configure a JP build with both engines and check the
#               Enhanced sub-build's cache (no game compilation or disc boot)
#   four-part   opt-in build of the one executable for both releases (-DXG_ENGINE=both
#               -DXG_BOTH_RELEASES=ON: one xenogears with the US and the JP game, each with both
#               engines), in $XG_FOUR_PART_BUILD (default build/pc/gates-four-part, configured
#               on first use like the US one with -DXG_PIE=ON, and with -DXG_PACK_SHADERS=OFF: its
#               shaders lie in it as Windows keeps them, both-engines' are packed). An older
#               default build without one of the two is configured again. Checks the link and
#               verifies all four parts in the link map (tools/engine_part.py). Select with --only
#               or require the gate by name, as android-compile (--no-tests does not leave it out).
#               Skipped when an explicit build is missing
#   payload-four-part  opt-in too: the payload gate on that executable, against both releases'
#               module images. Naming it alone builds the executable; skipped unless four-part
#               passed
#   four-part-start  opt-in headless runs of that executable on US Disc 1 and JP Disc 1
#               (tools/check_both_engines.py), as each engine and with the default. Naming it
#               alone builds the executable. Skipped unless four-part passed and at least one
#               image is present. The summary names any disc left out
#   tailcheck   tables the C declares shorter than the PS1 data at their label, which
#               the PC link cuts at the declared size (tools/tailcheck.py, xg-htn.35.154):
#               each gets a PC fix or a reason in tools/tailcheck_allow.txt; in the US,
#               JP and Enhanced builds above (<build>/gen/tails.txt)
#   stubcheck   calls the PC link turned into stubs returning 0 (a function nothing
#               defines; <build>/gen/stubs.txt), each fixed or reviewed in
#               tools/stubcheck_allow.txt (tools/stubcheck.py), in the same builds
#   state-compat save states between releases (tools/state_compat.py, xg-htn.60.5): every
#               earlier canonical release's corpus ($XG_STATE_CORPORA, default
#               work/state-corpus: made by tools/state_corpus.py release) loads in the
#               state gates' builds (below), and those builds' own corpus (made in
#               $XG_STATE_COMPAT_WORK) loads in each earlier release's executables (its
#               Linux tarball, cached in /mnt/Games/scratch/xg-release-cache): no refusal,
#               no crash, the invariant and sweep logs of 600 vblanks the writer's. Passes
#               vacuously, saying so, while no release is canonical; forward-heavy and bounded
#               as releases grow: the first canonical release and the $XG_STATE_COMPAT_FULL (2)
#               most recent get every case forward, up to $XG_STATE_COMPAT_MAX_OLDER (6; 0 for
#               every release) evenly spaced older releases between them get
#               $XG_STATE_COMPAT_SAMPLE (6; 0 for every case) cases per configuration, and
#               backward loads run into the $XG_STATE_COMPAT_BACKWARD_RECENT (2; -1 for every
#               checked release, 0 for forward only) newest releases. $XG_STATE_COMPAT_ROTATE=N
#               (unset or empty: no rotation) is for a run each night: no older release is left
#               out, and one of N parts of them gets every case, another part each night by the
#               date, so that N nights in a row load every case of every release; K/N is part K,
#               a night's again. Both directions of every case need BACKWARD_RECENT=-1 with it;
#               a MAX_OLDER other than 0, or SAMPLE=0, fails the gate with it.
#               $XG_STATE_COMPAT_MAX_SAMPLED=M (unset or 0: no cap; read only with ROTATE) has at
#               most M releases sampled in one of its nights, others the next night, and the rest
#               not loaded that night (the summary counts them): the N nights still load every
#               case of every release. The releases BACKWARD_RECENT asks for beside the FULL ones
#               are never left out and count in M, which fails the gate unless it is more.
#               $XG_STATE_COMPAT_CASES names the only cases to run (us-original/disc2, apart by
#               blanks: a second look at those that failed); skipped without release corpora, and
#               as the state gates' builds say
#   state-compat-four-part  opt-in state-compat on the four-part executable alone, with the same
#               history and sampling options, its work in four-part/ under state-compat's and its
#               report in state-compat-four-part.json. Naming it alone builds the executable unless
#               there are no release corpora or address randomisation is off. Skipped then, or if
#               four-part did not pass, the executable is not position-independent or it has no
#               state schema. --only 'state-*' also selects this gate and its build, even with
#               --no-tests
#   state-sweep translated dialogue after a restart (tools/state_sweep.py). Save, restart at
#               another address, load and compare 600 vblanks with the other release's text,
#               a generated text pack and optional settings. Compare pictures while printing
#               and holding the second language too. Needs both releases' discs, no release
#               history. --changed runs the sample on US Original, otherwise on all four builds.
#               XG_STATE_SWEEP=all runs every scene in each set on all four (overnight).
#   state-untyped pointers no annotation types (tools/state_untyped.py, xg-ety3): each corpus
#               case (tools/state_corpus.py's) saved twice by each of the state gates' builds,
#               each run at an address of its own (--aslr: the shift is the difference of the
#               two load biases); every word that moves by the shift where the converter would
#               not move it, and the source's allocations of pointer-holding types that name
#               none. Zero findings is the pass (reviewed leftovers:
#               tools/state_untyped_allow.txt). The gate samples $XG_STATE_UNTYPED_SAMPLE (10)
#               cases per configuration, the three battle command menus always; "all" for every
#               case. The fixed layouts 16 MiB apart (build/pc/schema and schema2,
#               work/canon/untyped_layouts.sh) are tools/state_untyped.py without --aslr, by hand.
#               Skipped as the state gates' builds say
#               The state gates' builds (xg-89ft.12): build/pc/gates-pie (US Original),
#               gates-pie-enhanced (US Enhanced), gates-pie-jp (JP Original) and
#               gates-pie-jp-enhanced (JP Enhanced), Release with
#               extras and -DXG_PIE=ON: position-independent, as every Linux release is, so each
#               run of them lands where the system's address randomisation puts it, as a
#               player's does (the two tools' --aslr checks that). Configured on first use and
#               built here, holding each folder's lock, only for a state gate that runs. Both
#               gates skip where address randomisation is off (kernel.randomize_va_space 0,
#               setarch -R), where a build is not configured, or where none has a state schema;
#               a build that does not link fails both
#   payload-android  the payload gate on each Android game and shader library in
#               build/android (tools/build_android.sh), up to XG_YIELD_JOBS
#               independent libraries at once; skipped when none is built
#   android-compile  opt-in native Android build for x86_64 (US, both engines
#               and the loader, with the release updater). Select with --only
#               or require the gate by name. Uses tools/build_android.sh
#               --native-only and writes to build/gates-android. A missing
#               NDK skips the gate unless it is required.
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
#   link-tables-us, link-tables-jp  the committed link tables (port/link-tables/<ver>):
#               no run of retail bytes (tools/check_link_tables.py); skipped without them
#   modsig      the release's code fingerprints against the extracted modules
#               (tools/modsig.py --check); skipped without disc/us and disc/jp
#   fork-drift  src/ and include/ PC changes the Enhanced engine's engine/ has not received
#               since engine/FORK_MANIFEST.json's synced_through: each mirrored, or a reason
#               in its drift_allow (tools/fork_drift.py --gate; after mirroring,
#               tools/fork_drift.py --update moves the sync point)
#   fork-verify the fork's resolver still rebuilds the fork from its commit and resolves
#               today's src/ as the compiler sees it (tools/fork_engine.py --verify)
#   publish-classes every tracked path is listed public or private for the public trees
#               (tools/publish/paths-public.txt, paths-private.txt), and what they publish
#               loads and names only what they publish and has no line that the publisher
#               refuses: a date in code, a time of day with its zone, a personal detail
#               (tools/publish_decomp.py check: the staging area; XG_PUBLISH_REV=disk, the
#               working tree with its new files, for work that is not staged)
#               fork-drift, fork-verify, publish-classes and menu-paths need this
#               repository's own history and publisher: the public trees skip them,
#               as they skip every gate whose tool is private
#   menu-paths  every F1 menu direction written in the players' pages and port/src/
#               names a real place in the menu (tools/check_menu_paths.py)
#   l10n        the interface catalogs (port/src/ui/lang) against every source that
#               uses ui/l10n.h: none new, stale or untranslated, a glyph for every
#               character, no unchanged entry moved or rewrapped against HEAD
#               (tools/l10n.py check --glyphs)
#   tool-manifest every tools/test_*.py, test_*.sh and check_*.py is in tools/tool_tests.toml,
#               which says what runs it (a gate, a port test, the runner below) or why
#               nothing does (tools/tool_tests.py --check)
#   tool-tests  the manifest's tests that no other gate or port test runs, each whose needs
#               are met here (tools/tool_tests.py: a configured build, the disc images, a C
#               compiler...); the ones it cannot run are listed as skipped, with the tests
#   configure, configure-jp, configure-updater, configure-enhanced, configure-enhanced-jp,
#   configure-both, configure-four-part, configure-pie, configure-pie-enhanced,
#   configure-pie-jp  only on a failure: the gates' own build could not be configured (every
#               gate on it then skips)
#
# Every configure and cmake --build of a build folder here (and in tools/port_tests.py and
# tools/tool_tests.py) holds that folder's lock (tools/build_lock.py): runs that share one
# wait for each other instead of building it at once.
#
# Full outputs go to build/gates/<gate>.txt ($XG_GATES_OUT overrides the
# directory, so parallel agents keep their own). The exit status is the number of
# failed gates; skipped ones count only when required.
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
ONLY="${XG_GATES_ONLY:-}"
REQUIRE="${XG_GATES_REQUIRE:-}"
STATE_HISTORY=
CHANGED=
TEST_BUILD="${XG_TEST_BUILD:-build/pc/gates}"
SCHEMA_BUILD="${XG_SCHEMA_BUILD:-build/pc/schema}"
TEST_BUILD_JP="${XG_TEST_BUILD_JP:-build/pc/gates-jp}"
UPDATER_BUILD="${XG_UPDATER_BUILD:-build/pc/gates-updater}"
ENHANCED_BUILD="${XG_ENHANCED_BUILD:-build/pc/gates-enhanced}"
ENHANCED_BUILD_JP="${XG_ENHANCED_BUILD_JP:-build/pc/gates-enhanced-jp}"
BOTH_BUILD="${XG_BOTH_BUILD:-build/pc/gates-both}"
FOUR_PART_BUILD="${XG_FOUR_PART_BUILD:-build/pc/gates-four-part}"
while [ $# -gt 0 ]; do
    case "$1" in
    --no-ninja) NINJA=0 ;;
    --no-tests) TESTS=0 ;;
    --only | --require)
        [ $# -ge 2 ] || { echo "gates.sh: $1 needs a list of gates" >&2; exit 2; }
        if [ "$1" = --only ]; then ONLY="$ONLY $2"; else REQUIRE="$REQUIRE $2"; fi
        shift ;;
    --changed) CHANGED=main ;;
    --changed=*) CHANGED=${1#--changed=} ;;
    --only=*) ONLY="$ONLY ${1#--only=}" ;;
    --require=*) REQUIRE="$REQUIRE ${1#--require=}" ;;
    --state-history)
        [ $# -ge 2 ] || { echo "gates.sh: --state-history needs all, latest or representative" >&2; exit 2; }
        STATE_HISTORY=$2
        shift ;;
    --state-history=*) STATE_HISTORY=${1#--state-history=} ;;
    -h | --help) sed -n '2,/^set /p' "$0" | sed '$d; s/^# \{0,1\}//'; exit 0 ;;
    *) echo "gates.sh: unknown option $1" >&2; exit 2 ;;
    esac
    shift
done
read -ra ASKED_LIST <<< "${ONLY//,/ }"  # what --only names itself: each must be a gate that runs
changed=()
if [ -n "$CHANGED" ]; then
    affected=$("$PY" tools/changed.py --gates "$CHANGED") || exit 2
    if [ "$affected" = all ]; then
        echo "gates.sh: every gate (tools/changed.py $CHANGED says why)"
        ONLY=""
        ASKED_LIST=()
    else
        [ -n "$affected$ONLY" ] || { echo "gates.sh: nothing changed since $CHANGED"; exit 0; }
        echo "gates.sh: only what changed since $CHANGED can affect: ${affected:-none}"
        echo "gates.sh: tools/changed.py $CHANGED says why, and what is left to the nightly run"
        ONLY="$ONLY $affected"
        changed=(--changed "$CHANGED")
        STATE_HISTORY=${STATE_HISTORY:-latest}
    fi
fi
STATE_HISTORY=${STATE_HISTORY:-all}
case "$STATE_HISTORY" in
all | latest | representative) ;;
*) echo "gates.sh: --state-history needs all, latest or representative" >&2; exit 2 ;;
esac
# The lists as words (read -a: no pathname expansion of a pattern); "all" requires every gate.
read -ra ONLY_LIST <<< "${ONLY//,/ }"
read -ra REQUIRE_LIST <<< "${REQUIRE//,/ }"
for p in "${REQUIRE_LIST[@]}"; do [ "$p" = all ] && REQUIRE_LIST=('*') && break; done
ONLY="${ONLY_LIST[*]}"
REQUIRE="${REQUIRE_LIST[*]}"

failed=0
skipped=0
summary=()
recorded=()

# matches NAME PATTERN...: NAME is one of the patterns, or one of them with -us or -jp after it.
matches() {
    local name=$1 p
    shift
    for p in "$@"; do
        # shellcheck disable=SC2053  # (a pattern on purpose)
        [[ $name == $p || $name == $p-us || $name == $p-jp ]] && return 0
    done
    return 1
}

# want NAME...: one of these gates is to run (no --only, or --only names it).
want() {
    local n
    [ -z "$ONLY" ] && return 0
    for n in "$@"; do
        matches "$n" "${ONLY_LIST[@]}" && return 0
    done
    return 1
}

# opted_in NAME: the opt-in gate NAME is to run: --only names it, or --require lists it by name ("all" does not).
opted_in() {
    want "$1" && { [ -n "$ONLY" ] || [[ " $REQUIRE " == *" $1 "* ]]; }
}

# record NAME STATUS DETAIL: STATUS 0 passes, skip did not run (a failure when NAME is required),
# anything else fails.
record() {
    local mark=ok detail=$3
    if [ "$2" = skip ]; then
        mark=skip
        if [ -n "${REQUIRE:-}" ] && matches "$1" "${REQUIRE_LIST[@]}"; then
            mark=FAIL
            detail="required, but skipped: $detail"
        fi
    elif [ "$2" != 0 ]; then
        mark=FAIL
    fi
    case $mark in
    FAIL) failed=$((failed + 1)) ;;
    skip) skipped=$((skipped + 1)) ;;
    esac
    recorded+=("$1")
    summary+=("$(printf '%-4s  %-14s %s' "$mark" "$1" "$detail")")
}

# skip NAME WHY: the gate could not run here (when chosen).
skip() {
    want "$1" && record "$1" skip "$2"
}

# private_gate NAME PY SCRIPT ARGS...: gate NAME, or a skip where SCRIPT is not in this tree (the public
# repositories leave the private tools out: tools/publish/paths-private.txt).
private_gate() {
    if [ -f "$3" ]; then
        gate "$@"
    else
        skip "$1" "$3 is not in this tree"
    fi
}

# gate NAME CMD...: run, keep the output; the detail is the tool's summary
# line (it starts with the tool's name), else the last line. A tool that ran
# but had nothing to check says so as its summary ("<tool>: skipped: <why>",
# exit 0): the gate is a skip.
gate() {
    local name=$1
    shift
    if [ -n "${ONLY:-}" ] && ! want "$name"; then
        return 0
    fi
    "$@" > "$OUT/$name.txt" 2>&1
    local st=$?
    local line
    line=$(grep -m1 "^${name%-[uj][sp]}" "$OUT/$name.txt" || grep -v '^\s*$' "$OUT/$name.txt" | tail -1)
    if [ "$st" = 0 ] && [[ $line =~ ^[[:alnum:]_.-]+:\ skipped:\  ]]; then
        st=skip
    fi
    record "$name" "$st" "$line"
}

# locked DIR CMD...: CMD holding the build folder DIR's lock (tools/build_lock.py).
locked() {
    "$PY" tools/build_lock.py "$@"
}

# configure_default NAME DIR CMAKE_OPTION...: configure the gates' own build DIR when it has
# no cache yet (tools/pc_sources.py, then cmake, holding DIR's lock); a failure is gate NAME's.
configure_default() {
    local name=$1 dir=$2
    shift 2
    if [ -f "$dir/CMakeCache.txt" ]; then
        # Upgrade the gates' own four-part build once. Leave a different configuration for the cache check.
        [ "$name" = configure-four-part ] || return 0
        four_part_check "$dir" upgrade 2> /dev/null || return 0
    fi
    { "$PY" tools/pc_sources.py && locked "$dir" cmake -S port -B "$dir" -G Ninja "$@"; } > "$OUT/$name.txt" 2>&1 && return 0
    record "$name" 1 "$(cut -c1-200 <<< "$(grep -m1 -iE 'error|failed' "$OUT/$name.txt" || tail -1 "$OUT/$name.txt")") (${OUT#"$ROOT"/}/$name.txt)"
}

# no_build DIR [SUFFIX]: why a gate on the build DIR skips (configure_default's gate configureSUFFIX).
no_build() {
    if [[ " ${recorded[*]} " == *" configure${2:-} "* ]]; then
        echo "no configured build in $1 (its configure failed: see the gate configure${2:-})"
    else
        echo "no configured build in $1"
    fi
}

# four_part_check DIR cache|upgrade|image|pie: status 0 when DIR is configured for the executable of four parts
# (cache: tools/state_corpus.py holds_both_releases, which in a build folder reads the cache and not the
# executable; upgrade: that cache still needs XG_PIE or XG_PACK_SHADERS=OFF), when its executable holds them
# (image: tools/engine_part.py finds each part's place in the link map, inside the executable's loaded
# sections), or when it is a PIE (pie).
four_part_check() {
    (cd tools && "$PY" -c '
import sys
from pathlib import Path
import engine_part, state_corpus, state_schema
root, folder, what = sys.argv[1:]
exe = Path(root, folder, state_corpus.BOTH_EXECUTABLE)
if what in ("cache", "upgrade"):
    if not state_corpus.holds_both_releases(exe):
        sys.exit(f"{folder} is not configured with -DXG_ENGINE=both -DXG_BOTH_RELEASES=ON")
    if state_corpus.cache_value(exe.parent, "XG_VERSION") not in (None, "US"):
        sys.exit(f"{folder} is not configured with -DXG_VERSION=US")
    if what == "upgrade" and state_corpus.cache_flag(exe.parent, "XG_PIE") \
            and state_corpus.cache_value(exe.parent, "XG_PACK_SHADERS") == "OFF":
        sys.exit(1)
elif what == "pie":
    import statecheck
    if not statecheck.position_independent(exe):
        sys.exit(f"{folder}/{exe.name} is not position-independent (configure with -DXG_PIE=ON)")
else:
    link_map = Path(f"{exe}.map").read_text(errors="replace")
    loaded = state_schema.loaded_ranges(exe)
    missing = ", ".join(p for p in state_schema.PART_TAGS if not engine_part.part_ranges(link_map, p, loaded))
    if missing:
        sys.exit(f"{folder}/{exe.name} does not hold all four parts: no {missing}")
' "$ROOT" "$@")
}

# pie_build SUFFIX DIR CMAKE_OPTION...: one of the state gates' position-independent builds (below), configured
# on first use (configure_default: a failure is the gate configure-pieSUFFIX's) and built holding its lock (the
# gates run what is there). DIR joins pie_ready when it links; else pie_skip (not configured) or pie_fail (it
# did not link) says why, each keeping its first reason.
pie_build() {
    local suffix=$1 dir=$2 log line
    shift 2
    log="$OUT/pie-build$suffix.txt"
    configure_default "configure-pie$suffix" "$dir" -DCMAKE_BUILD_TYPE=Release -DXG_EXTRAS=ON -DXG_PIE=ON "$@"
    if [ ! -f "$dir/CMakeCache.txt" ]; then
        [ -n "$pie_skip" ] || pie_skip=$(no_build "$dir" "-pie$suffix")
    elif locked "$dir" cmake --build "$dir" --target xenogears > "$log" 2>&1; then
        pie_ready+=("$dir")
    else
        line=$(grep -m1 -E 'error:|undefined reference' "$log" || grep -m1 '^pc_link:' "$log" || grep -m1 'FAILED' "$log" ||
            tail -1 "$log")
        [ -n "$pie_fail" ] || pie_fail="build: $(cut -c1-200 <<< "$line") (${log#"$ROOT"/})"
    fi
}

# state_corpora, state_aslr: a missing prerequisite prints the reason for skipping a state gate.
state_corpora() {
    compgen -G "$corpora/*/manifest.json" > /dev/null && return 0
    echo "no release corpora in $corpora (tools/state_corpus.py release makes them; XG_STATE_CORPORA)"
    return 1
}

state_aslr() {
    local off
    off=$(cd tools && "$PY" -c 'import statecheck as s; print(s.randomisation_off() or "")' 2> /dev/null)
    [ -z "$off" ] && return 0
    echo "address randomisation is off here ($off); the state gates run at random addresses"
    return 1
}

# state_compat_args NAME --new BUILD ...: both gates give state_compat.py the same history, cases and bounds.
# Keep each gate's runs and report apart.
state_compat_args() {
    local name=$1 compat_work c
    local -a compat_history compat_bounds compat_cases
    shift
    compat_work="${XG_STATE_COMPAT_WORK:-}"
    if [ -z "$compat_work" ]; then
        if [ -d /mnt/Games/scratch ] && [ -w /mnt/Games/scratch ]; then
            compat_work="/mnt/Games/scratch/xg-state-compat/$(printf '%s' "$OUT" | sha1sum | cut -c1-12)"
        else
            compat_work="$OUT/state-compat"
        fi
    fi
    [ "$name" = state-compat-four-part ] && compat_work="$compat_work/four-part"
    compat_history=(--require-history)
    compat_bounds=()
    if [ "$STATE_HISTORY" != all ]; then
        compat_history=(--history "$STATE_HISTORY")
    elif [ -n "${XG_STATE_COMPAT_ROTATE:-}" ]; then
        # Every older release is in the rotation: no cap by default, and the tool refuses one that is set.
        compat_bounds=(--rotate "$XG_STATE_COMPAT_ROTATE" --max-older "${XG_STATE_COMPAT_MAX_OLDER:-0}"
                       --backward-recent "${XG_STATE_COMPAT_BACKWARD_RECENT:-2}")
        [ -n "${XG_STATE_COMPAT_MAX_SAMPLED:-}" ] && compat_bounds+=(--max-sampled "$XG_STATE_COMPAT_MAX_SAMPLED")
    else
        compat_bounds=(--max-older "${XG_STATE_COMPAT_MAX_OLDER:-6}"
                       --backward-recent "${XG_STATE_COMPAT_BACKWARD_RECENT:-2}")
    fi
    compat_cases=()
    for c in ${XG_STATE_COMPAT_CASES:-}; do
        compat_cases+=(--case "$c")
    done
    compat_args=(--aslr --corpora "$corpora" "${compat_history[@]}" "$@" "${compat_cases[@]}"
                 --work "$compat_work" --sample "${XG_STATE_COMPAT_SAMPLE:-6}" --full "${XG_STATE_COMPAT_FULL:-2}"
                 "${compat_bounds[@]}" --report "$OUT/$name.json")
}

# pie_builds: the state gates' builds (PIE_BUILD, PIE_BUILD_ENHANCED, PIE_BUILD_JP, PIE_BUILD_JP_ENHANCED) made
# ready for the state gates that run: none where nothing is randomised (kernel.randomize_va_space 0, setarch -R:
# statecheck.py randomisation_off), where all skip, and none for state-compat alone without release corpora
# ($corpora).
pie_builds() {
    pie_skip=$(state_aslr) || return 0
    if want state-untyped || { want state-compat && state_corpora > /dev/null; } ||
            { want state-sweep && [ -z "${sweep_skip:-}" ] && [ "${sweep_one:-}" != 1 ]; }; then
        pie_build "" "$PIE_BUILD" -DXG_VERSION=US
        pie_build -enhanced "$PIE_BUILD_ENHANCED" -DXG_VERSION=US -DXG_ENGINE=enhanced
        pie_build -jp "$PIE_BUILD_JP" -DXG_VERSION=JP
        pie_build -jp-enhanced "$PIE_BUILD_JP_ENHANCED" -DXG_VERSION=JP -DXG_ENGINE=enhanced
    elif want state-sweep && [ -z "${sweep_skip:-}" ]; then
        pie_build "" "$PIE_BUILD" -DXG_VERSION=US
    fi
}

# pie_unready NAME: when the state gate NAME cannot run on those builds, its verdict (a skip, or a failure when
# one did not link) and status 0; else status 1.
pie_unready() {
    if [ -n "$pie_fail" ]; then
        record "$1" 1 "$pie_fail"
    elif [ -n "$pie_skip" ]; then
        skip "$1" "$pie_skip"
    else
        return 1
    fi
    return 0
}

if [ "$NINJA" = 1 ] && want ninja; then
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
gate envcheck "$PY" tools/envcheck.py

for ver in us jp; do
    gate "hostcheck-$ver" "$PY" tools/hostcheck.py --ver "$ver"
    gate "declcheck-$ver" "$PY" tools/declcheck.py --ver "$ver"
    # The same over the game modules' port C (port/src/game) and the Enhanced engine's game C (engine/).
    gate "hostcheck-game-$ver" "$PY" tools/hostcheck.py --ver "$ver" --game
    gate "hostcheck-enhanced-$ver" "$PY" tools/hostcheck.py --ver "$ver" --engine enhanced --game
    gate "declcheck-game-$ver" "$PY" tools/declcheck.py --ver "$ver" --game
    gate "declcheck-enhanced-$ver" "$PY" tools/declcheck.py --ver "$ver" --engine enhanced --game

    if want "heapsizes-$ver"; then
        "$PY" tools/heapsizes.py --ver "$ver" > "$OUT/heapsizes-$ver.txt" 2>&1
        st=$?
        line=$(grep '^heapsizes ' "$OUT/heapsizes-$ver.txt" | tail -1)
        grows=$(sed -n 's/.*grows \([0-9]*\).*/\1/p' <<< "$line")
        [ "$st" = 0 ] && [ "${grows:-0}" != 0 ] && st=1
        [ -z "$line" ] && st=1 && line=$(tail -1 "$OUT/heapsizes-$ver.txt")
        record "heapsizes-$ver" "$st" "${line#*; }"
    fi

    gate "argorder-$ver" "$PY" tools/argorder.py --ver "$ver"
    gate "cuttables-$ver" "$PY" tools/cuttables.py --ver "$ver"
    gate "xmodcheck-$ver" "$PY" tools/xmodcheck.py --ver "$ver"
    # The committed link tables (what a checkout without a disc links from): no run of retail bytes.
    if [ -d "port/link-tables/$ver" ]; then
        # shellcheck disable=SC2046  # (one argument per table file)
        gate "link-tables-$ver" "$PY" tools/check_link_tables.py --ver "$ver" \
            --tables $(find "port/link-tables/$ver" -type f | sort)
    else
        skip "link-tables-$ver" "no port/link-tables/$ver (tools/link_tables.py gathers them)"
    fi
done
# The plans the public macOS workflow links field and battle from: a data change
# there makes them stale, and only that run would see it.
gate darwin-plans "$PY" tools/darwin_plans.py check
gate darwin-link "$PY" tools/darwin_link.py
gate windows-syntax "$PY" -B tools/windows_syntax.py "${changed[@]}"
# The release's code fingerprints a modified disc is compared with (port/src/system/modsig.c, xg-mrj.4.9):
# what the extracted modules give, where they are.
if [ -f disc/us/main.exe ] && [ -f disc/jp/main.exe ]; then
    gate modsig "$PY" tools/modsig.py --check
else
    skip modsig "no extracted disc/us/main.exe and disc/jp/main.exe (tools/extract.py)"
fi
# The Enhanced engine's fork: src/ and include/ PC changes engine/ has not received (each mirrored, or a
# reason in engine/FORK_MANIFEST.json drift_allow), and the resolver that made the fork still reproduces it.
# Both read this repository's history, which the public trees do not have.
private_gate fork-drift "$PY" tools/fork_drift.py --gate
if [ -f tools/fork_drift.py ]; then
    gate fork-verify "$PY" tools/fork_engine.py --verify
else
    skip fork-verify "tools/fork_drift.py is not in this tree (the fork's history is not either)"
fi
# Every tracked path is listed public or private for the public trees (tools/publish/paths-*.txt), and what
# they publish loads and names only what they publish and has no line that the push would refuse.
private_gate publish-classes "$PY" tools/publish_decomp.py check --rev "${XG_PUBLISH_REV:-index}"
# Every F1 menu direction written in the players' pages and port/src/ names a real place in the menu.
private_gate menu-paths "$PY" tools/check_menu_paths.py

# The interface catalogs against the sources: no string new, stale or untranslated, a glyph for every character.
gate l10n "$PY" tools/l10n.py check --glyphs
# The manifest of the tools' own tests: every one is listed, with what runs it or why nothing does.
gate tool-manifest "$PY" tools/tool_tests.py --check

# The default test build is the gates' own (the tests build the executable
# too, and build/pc/release is the user's launcher).
if [ "$TESTS" = 1 ] && [ -z "${XG_TEST_BUILD:-}" ] &&
    want port-tests payload statevars tailcheck tool-tests attack-viewer; then
    configure_default configure "$TEST_BUILD" -DCMAKE_BUILD_TYPE=Release -DXG_VERSION=US -DXG_EXTRAS=ON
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
    private_gate art-tags "$PY" tools/test_art_tags.py
    private_gate chapter-row "$PY" tools/test_chapter_row.py
    private_gate doll-queue "$PY" tools/test_doll_queue.py
    # The release's signed files (xg-4oq.14.2, xg-4oq.14.6): fixture keys and packages only.
    private_gate update-manifest-tests "$PY" tools/test_update_manifest.py
    private_gate apt-repo-tests "$PY" tools/test_apt_repo.py
    # The FreeBSD package's packaging and build script, with stand-ins (xg-yab1): no disc, no FreeBSD.
    private_gate freebsd-release-tests "$PY" tools/test_freebsd_release.py
    if [ -f "$TEST_BUILD/CMakeCache.txt" ]; then
        gate port-tests "$PY" tools/port_tests.py --build "$TEST_BUILD" "${changed[@]}"
    else
        skip port-tests "$(no_build "$TEST_BUILD")"
    fi
    # The shader modules port-tests' build made, through Arm's Mali compiler (xg-th6ej).
    private_gate mali-shaders "$PY" tools/check_mali_shaders.py --shaders "$TEST_BUILD/gpu_shaders"
    # Share only the compiled objects between matching build profiles. The
    # package checks keep their own staging/fixture outputs and can run alone.
    deb_dev_build=()
    if [ -z "${XG_BOTH_BUILD:-}" ] && want both-engines; then
        deb_dev_build=(--shared-development-build "$BOTH_BUILD")
    fi
    deb_real_build=()
    if [ -f tools/check_deb_release_assets.py ] && want deb-assets-us; then
        deb_real_build=(--real-build build/pc/deb-assets-us/build)
    fi
    gate deb-package-us "$PY" tools/check_deb_package.py --ver us "${deb_dev_build[@]}"
    private_gate deb-assets-us "$PY" tools/check_deb_release_assets.py --ver us
    private_gate deb-build-us "$PY" tools/check_deb_build.py --ver us "${deb_real_build[@]}"
    private_gate deb-ubuntu-us "$PY" tools/check_deb_ubuntu.py --ver us
    private_gate deb-container-us "$PY" tools/check_deb_container.py --ver us
    private_gate deb-container-run-us "$PY" tools/check_deb_container_run.py --ver us
fi

if [ -f "$TEST_BUILD/CMakeCache.txt" ]; then
    gate payload "$PY" tools/payloadcheck.py --build "$TEST_BUILD"
    gate statevars "$PY" tools/statecheck.py inventory "$TEST_BUILD"
else
    skip payload "$(no_build "$TEST_BUILD")"
    skip statevars "$(no_build "$TEST_BUILD")"
fi
if [ -x "$SCHEMA_BUILD/xenogears" ]; then
    gate state-schema "$PY" tools/state_schema.py "$SCHEMA_BUILD"
    # (after state-schema: its state_schema.json)
    gate stateschema-c "$PY" tools/test_stateschema_c.py "$SCHEMA_BUILD"
else
    skip state-schema "no build with debug information in $SCHEMA_BUILD (-DCMAKE_BUILD_TYPE=RelWithDebInfo)"
    skip stateschema-c "no build with debug information in $SCHEMA_BUILD"
fi

# The JP executable: pc_link with the JP symbol files and layouts (only a JP
# build runs it), then its payload.
jp_linked=0
if [ "$TESTS" = 1 ] && [ -z "${XG_TEST_BUILD_JP:-}" ] && want port-jp payload-jp port-tests-jp tailcheck tool-tests jp-fights attack-viewer; then
    configure_default configure-jp "$TEST_BUILD_JP" -DCMAKE_BUILD_TYPE=Release -DXG_VERSION=JP -DXG_EXTRAS=ON
fi
if [ "$TESTS" = 1 ] && want port-tests-jp; then
    if [ -f "$TEST_BUILD_JP/CMakeCache.txt" ]; then
        gate port-tests-jp env XG_PORT_TESTS_OUT="${XG_PORT_TESTS_OUT:-$OUT/port_tests}-jp" \
            "$PY" tools/port_tests.py --build "$TEST_BUILD_JP" "${changed[@]}"
    else
        skip port-tests-jp "$(no_build "$TEST_BUILD_JP" -jp)"
    fi
fi
if [ "$TESTS" = 1 ] && [ -f "$TEST_BUILD_JP/CMakeCache.txt" ] && want port-jp payload-jp jp-fights attack-viewer; then
    locked "$TEST_BUILD_JP" cmake --build "$TEST_BUILD_JP" --target xenogears > "$OUT/port-jp.txt" 2>&1
    st=$?
    if [ "$st" = 0 ]; then
        jp_linked=1
        record port-jp 0 "JP executable linked in ${TEST_BUILD_JP#"$ROOT"/}"
        gate payload-jp "$PY" tools/payloadcheck.py --build "$TEST_BUILD_JP"
    else
        line=$(grep -m1 '^pc_link:' "$OUT/port-jp.txt" || grep -m1 'error:' "$OUT/port-jp.txt" ||
            grep -m1 'FAILED' "$OUT/port-jp.txt")
        record port-jp 1 "$(cut -c1-200 <<< "$line")"
    fi
elif [ "$TESTS" = 1 ]; then
    skip port-jp "$(no_build "$TEST_BUILD_JP" -jp)"
fi

# The update check (port/src/update, xg-4oq.14.3): built only with -DXG_UPDATER=ON, which the
# test builds, the user's launcher and releases leave off until xg-4oq.14.7. The executable with
# it, so that its code is compiled and linked as it changes, then the gates on that executable.
if [ "$TESTS" = 1 ] && [ -z "${XG_UPDATER_BUILD:-}" ] && want updater statevars-updater payload-updater; then
    configure_default configure-updater "$UPDATER_BUILD" -DCMAKE_BUILD_TYPE=Release -DXG_VERSION=US -DXG_EXTRAS=ON \
        -DXG_UPDATER=ON
fi
if [ "$TESTS" = 1 ] && [ -f "$UPDATER_BUILD/CMakeCache.txt" ] && want updater statevars-updater payload-updater; then
    if ! grep -q '^XG_UPDATER:BOOL=ON$' "$UPDATER_BUILD/CMakeCache.txt"; then
        record updater 1 "$UPDATER_BUILD is not configured with -DXG_UPDATER=ON"
    elif locked "$UPDATER_BUILD" cmake --build "$UPDATER_BUILD" --target xenogears > "$OUT/updater.txt" 2>&1; then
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
    skip updater "$(no_build "$UPDATER_BUILD" -updater)"
fi

# The Enhanced engine (engine/, docs/ENGINE_PLAN.md): the game C the other builds never
# compile, with its own copies of the headers. It links, then the payload gate on it.
enhanced_linked=0
if [ "$TESTS" = 1 ] && [ -z "${XG_ENHANCED_BUILD:-}" ] && want enhanced payload-enhanced tailcheck tool-tests attack-viewer; then
    configure_default configure-enhanced "$ENHANCED_BUILD" -DCMAKE_BUILD_TYPE=Release -DXG_VERSION=US -DXG_EXTRAS=ON \
        -DXG_ENGINE=enhanced
fi
if [ "$TESTS" = 1 ] && [ -f "$ENHANCED_BUILD/CMakeCache.txt" ] && want enhanced payload-enhanced attack-viewer; then
    if ! grep -q '^XG_ENGINE:STRING=enhanced$' "$ENHANCED_BUILD/CMakeCache.txt"; then
        record enhanced 1 "$ENHANCED_BUILD is not configured with -DXG_ENGINE=enhanced"
    elif locked "$ENHANCED_BUILD" cmake --build "$ENHANCED_BUILD" --target xenogears > "$OUT/enhanced.txt" 2>&1; then
        enhanced_linked=1
        record enhanced 0 "Enhanced US executable linked in ${ENHANCED_BUILD#"$ROOT"/}"
        gate payload-enhanced "$PY" tools/payloadcheck.py --build "$ENHANCED_BUILD" --exe "$ENHANCED_BUILD/xenogears-enhanced"
    else
        line=$(grep -m1 'error:' "$OUT/enhanced.txt" || grep -m1 '^pc_link:' "$OUT/enhanced.txt" ||
            grep -m1 'FAILED' "$OUT/enhanced.txt")
        record enhanced 1 "$(cut -c1-200 <<< "$line")"
    fi
elif [ "$TESTS" = 1 ]; then
    skip enhanced "$(no_build "$ENHANCED_BUILD" -enhanced)"
fi

# The JP Enhanced engine: engine/'s VERSION_JP code, which no other build compiles. It links, then the
# payload gate on it.
enhanced_jp_linked=0
if [ "$TESTS" = 1 ] && [ -z "${XG_ENHANCED_BUILD_JP:-}" ] && want enhanced-jp payload-enhanced-jp jp-fights attack-viewer; then
    configure_default configure-enhanced-jp "$ENHANCED_BUILD_JP" -DCMAKE_BUILD_TYPE=Release -DXG_VERSION=JP \
        -DXG_EXTRAS=ON -DXG_ENGINE=enhanced
fi
if [ "$TESTS" = 1 ] && [ -f "$ENHANCED_BUILD_JP/CMakeCache.txt" ] && want enhanced-jp payload-enhanced-jp jp-fights attack-viewer; then
    if ! grep -q '^XG_ENGINE:STRING=enhanced$' "$ENHANCED_BUILD_JP/CMakeCache.txt" ||
        ! grep -q '^XG_VERSION:STRING=JP$' "$ENHANCED_BUILD_JP/CMakeCache.txt"; then
        record enhanced-jp 1 "$ENHANCED_BUILD_JP is not configured with -DXG_VERSION=JP -DXG_ENGINE=enhanced"
    elif locked "$ENHANCED_BUILD_JP" cmake --build "$ENHANCED_BUILD_JP" --target xenogears > "$OUT/enhanced-jp.txt" 2>&1; then
        enhanced_jp_linked=1
        record enhanced-jp 0 "Enhanced JP executable linked in ${ENHANCED_BUILD_JP#"$ROOT"/}"
        gate payload-enhanced-jp "$PY" tools/payloadcheck.py --build "$ENHANCED_BUILD_JP" \
            --exe "$ENHANCED_BUILD_JP/xenogears-enhanced"
    else
        line=$(grep -m1 'error:' "$OUT/enhanced-jp.txt" || grep -m1 '^pc_link:' "$OUT/enhanced-jp.txt" ||
            grep -m1 'FAILED' "$OUT/enhanced-jp.txt")
        record enhanced-jp 1 "$(cut -c1-200 <<< "$line")"
    fi
elif [ "$TESTS" = 1 ]; then
    skip enhanced-jp "$(no_build "$ENHANCED_BUILD_JP" -enhanced-jp)"
fi

# Never play a previous build left in the folder after a failed link.
if [ "$TESTS" = 1 ] && want jp-fights; then
    if [ "$jp_linked" = 1 ] && [ "$enhanced_jp_linked" = 1 ]; then
        gate jp-fights "$PY" tools/check_jp_fights.py "$TEST_BUILD_JP" "$ENHANCED_BUILD_JP" --work "$OUT/jp-fights"
    else
        skip jp-fights "needs both Japanese builds (port-jp and enhanced-jp)"
    fi
fi

if [ "$TESTS" = 1 ] && want attack-viewer; then
    # The US Original is normally built by port-tests, which may not have run.
    if [ "$jp_linked" != 1 ] || [ "$enhanced_jp_linked" != 1 ] || [ "$enhanced_linked" != 1 ] ||
        [ ! -f "$TEST_BUILD/CMakeCache.txt" ]; then
        skip attack-viewer "needs Original and Enhanced builds for US and JP"
    elif locked "$TEST_BUILD" cmake --build "$TEST_BUILD" --target xenogears > "$OUT/attack-viewer-build.txt" 2>&1; then
        gate attack-viewer "$PY" tools/check_attack_viewer.py "$TEST_BUILD" "$ENHANCED_BUILD" \
            "$TEST_BUILD_JP" "$ENHANCED_BUILD_JP" --work "$OUT/attack-viewer"
    else
        record attack-viewer 1 "could not build the US executable (see attack-viewer-build.txt)"
    fi
fi

# The executable a release hands out (-DXG_ENGINE=both: one xenogears with both engines, the Enhanced built
# in <build>/enhanced): it links, and started as each engine it runs that engine (tools/check_both_engines.py).
if [ "$TESTS" = 1 ] && [ -z "${XG_BOTH_BUILD:-}" ] && want both-engines; then
    configure_default configure-both "$BOTH_BUILD" -DCMAKE_BUILD_TYPE=Release -DXG_VERSION=US -DXG_EXTRAS=ON \
        -DXG_ENGINE=both
fi
if [ "$TESTS" = 1 ] && [ -f "$BOTH_BUILD/CMakeCache.txt" ] && want both-engines; then
    if ! grep -q '^XG_ENGINE:STRING=both$' "$BOTH_BUILD/CMakeCache.txt"; then
        record both-engines 1 "$BOTH_BUILD is not configured with -DXG_ENGINE=both"
    elif locked "$BOTH_BUILD" cmake --build "$BOTH_BUILD" --target xenogears > "$OUT/both-engines-build.txt" 2>&1; then
        gate both-engines locked "$BOTH_BUILD" "$PY" tools/check_both_engines.py --build "$BOTH_BUILD"
    else
        line=$(grep -m1 'error:' "$OUT/both-engines-build.txt" || grep -m1 '^pc_link:' "$OUT/both-engines-build.txt" ||
            grep -m1 'FAILED' "$OUT/both-engines-build.txt")
        record both-engines 1 "build: $(cut -c1-200 <<< "$line")"
    fi
elif [ "$TESTS" = 1 ]; then
    skip both-engines "$(no_build "$BOTH_BUILD" -both)"
fi

# Configure the Enhanced part with the same generated cache initializer as the release build.
if [ "$TESTS" = 1 ] && want both-engines-config-jp; then
    jp_both_build=build/pc/gates-both-config-jp
    jp_both_log="$OUT/both-engines-config-jp.txt"
    # Refresh the generated initializer on every run so it reflects the current CMake source.
    if ! { "$PY" tools/pc_sources.py && locked "$jp_both_build" cmake -S port -B "$jp_both_build" -G Ninja \
            -DCMAKE_BUILD_TYPE=Release -DXG_VERSION=JP -DXG_EXTRAS=ON -DXG_ENGINE=both -DXG_BOTH_RELEASES=OFF; \
        } > "$jp_both_log" 2>&1; then
        record both-engines-config-jp 1 "JP both-engines configure failed ($jp_both_log)"
    elif ! locked "$jp_both_build/enhanced" cmake -S port -B "$jp_both_build/enhanced" -G Ninja \
            -C "$jp_both_build/enhanced-options.cmake" >> "$jp_both_log" 2>&1; then
        record both-engines-config-jp 1 "Enhanced configure failed ($jp_both_log)"
    else
        jp_enhanced_cache="$jp_both_build/enhanced/CMakeCache.txt"
        if grep -qx 'XG_VERSION:STRING=JP' "$jp_enhanced_cache" &&
           grep -qx 'XG_ENGINE:STRING=enhanced' "$jp_enhanced_cache" &&
           grep -qx 'XG_ENGINE_PART:BOOL=ON' "$jp_enhanced_cache"; then
            record both-engines-config-jp 0 "Enhanced engine part configured with XG_VERSION=JP"
        else
            record both-engines-config-jp 1 "expected a JP Enhanced engine part ($jp_enhanced_cache)"
        fi
    fi
fi

# The executable of four parts (-DXG_BOTH_RELEASES=ON: one xenogears that plays the US and the JP disc, each with
# both engines), opt-in as android-compile is, since it compiles the game four times: it links and holds all four
# parts. The audit, the start and the save-state check run only when named and only after four-part passes.
corpora="${XG_STATE_CORPORA:-work/state-corpus}"
four_part_states=0
if opted_in state-compat-four-part; then
    if why=$(state_corpora && state_aslr); then
        four_part_states=1
    else
        skip state-compat-four-part "$why"
    fi
fi
if opted_in four-part || opted_in payload-four-part || opted_in four-part-start || [ "$four_part_states" = 1 ]; then
    four_part_log="$OUT/four-part.txt"
    four_part_why="four-part did not pass (see that gate)"
    if [ -z "${XG_FOUR_PART_BUILD:-}" ]; then
        configure_default configure-four-part "$FOUR_PART_BUILD" -DCMAKE_BUILD_TYPE=Release -DXG_VERSION=US \
            -DXG_EXTRAS=ON -DXG_ENGINE=both -DXG_BOTH_RELEASES=ON -DXG_PIE=ON -DXG_PACK_SHADERS=OFF
    fi
    if [ ! -f "$FOUR_PART_BUILD/CMakeCache.txt" ] || [[ " ${recorded[*]} " == *" configure-four-part "* ]]; then
        four_part_why=$(no_build "$FOUR_PART_BUILD" -four-part)
        skip four-part "$four_part_why"
    elif ! four_part_check "$FOUR_PART_BUILD" cache > "$four_part_log" 2>&1; then
        record four-part 1 "$(tail -1 "$four_part_log")"
    elif ! locked "$FOUR_PART_BUILD" cmake --build "$FOUR_PART_BUILD" --target xenogears > "$four_part_log" 2>&1; then
        line=$(grep -m1 -E 'error:|undefined reference' "$four_part_log" || grep -m1 '^pc_link:' "$four_part_log" ||
            grep -m1 'FAILED' "$four_part_log" || tail -1 "$four_part_log")
        record four-part 1 "build: $(cut -c1-200 <<< "$line") (${four_part_log#"$ROOT"/})"
    elif ! four_part_check "$FOUR_PART_BUILD" image >> "$four_part_log" 2>&1; then
        record four-part 1 "$(tail -1 "$four_part_log")"
    else
        four_part_why=""
        record four-part 0 "US and JP executable with both engines (four parts) linked in ${FOUR_PART_BUILD#"$ROOT"/}"
    fi
    if opted_in payload-four-part; then
        if [ -z "$four_part_why" ]; then
            gate payload-four-part "$PY" tools/payloadcheck.py --build "$FOUR_PART_BUILD"
        else
            skip payload-four-part "$four_part_why"
        fi
    fi
    if opted_in four-part-start; then
        if [ -z "$four_part_why" ]; then
            gate four-part-start locked "$FOUR_PART_BUILD" "$PY" tools/check_both_engines.py --build "$FOUR_PART_BUILD"
        else
            skip four-part-start "$four_part_why"
        fi
    fi
    if [ "$four_part_states" = 1 ]; then
        if [ -n "$four_part_why" ]; then
            skip state-compat-four-part "$four_part_why"
        elif ! four_part_check "$FOUR_PART_BUILD" pie >> "$four_part_log" 2>&1; then
            skip state-compat-four-part "$(tail -1 "$four_part_log")"
        elif [ ! -f "$FOUR_PART_BUILD/state_schema.json" ]; then
            skip state-compat-four-part "no state schema in $FOUR_PART_BUILD"
        else
            state_compat_args state-compat-four-part --new "$FOUR_PART_BUILD"
            gate state-compat-four-part locked "$FOUR_PART_BUILD" "$PY" tools/state_compat.py "${compat_args[@]}"
        fi
    fi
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
    skip tailcheck "no configured build in $TEST_BUILD, $TEST_BUILD_JP or $ENHANCED_BUILD"
fi
# Calls the PC link turned into stubs (functions nothing defines; pc_link writes each build's
# gen/stubs.txt): each reviewed in tools/stubcheck_allow.txt or fixed.
if [ ${#tail_builds[@]} -gt 0 ]; then
    gate stubcheck "$PY" tools/stubcheck.py "${tail_builds[@]}"
else
    skip stubcheck "no configured build in $TEST_BUILD, $TEST_BUILD_JP or $ENHANCED_BUILD"
fi

# The state gates' own builds (xg-89ft.12): position-independent (-DXG_PIE=ON), as every Linux release is, so
# that each run of them lands where the system's address randomisation puts it, as a player's does, which both
# tools' --aslr checks. One engine each, and together the four configurations a release has: US and JP, Original
# and Enhanced (pie_builds).
PIE_BUILD=build/pc/gates-pie
PIE_BUILD_ENHANCED=build/pc/gates-pie-enhanced
PIE_BUILD_JP=build/pc/gates-pie-jp
PIE_BUILD_JP_ENHANCED=build/pc/gates-pie-jp-enhanced
pie_ready=()
pie_skip=""
pie_fail=""
sweep_skip=""
sweep_one=0
if [ "$TESTS" = 1 ] && want state-sweep; then
    if [[ $OSTYPE = linux* && ! -d /dev/dri && -z ${XG_VK_DEVICE:-}${VK_DRIVER_FILES:-}${VK_ICD_FILENAMES:-} ]]; then
        sweep_skip="no graphics device (set XG_VK_DEVICE to select one)"
    elif ! "$PY" -c 'import sys
from pathlib import Path
from tools.xgrun import DISCS
sys.exit(not all(Path(p).is_file() for p in DISCS.values()))'; then
        sweep_skip="needs disc 1 and 2 of both releases"
    fi
    if [ -n "${CHANGED:-}" ] && [ "${XG_STATE_SWEEP:-}" != all ]; then sweep_one=1; fi
fi
if [ "$TESTS" = 1 ] && want state-compat state-untyped state-sweep; then
    pie_builds
fi

# Canonical save states between releases: the state gates' builds (each with its state_schema.json), at random
# addresses, against every earlier canonical release's corpus, both ways. Its runs and the builds' corpus in
# scratch of this output folder's own, off the root disk when there is room for it elsewhere. Where the corpora
# are (a release made them here), the whole canonical history must be: --require-history, as the publisher's
# verify runs it; a checkout without them (another clone, a worktree, the public tree) skips, saying so, rather
# than passing on nothing. --state-history can limit the developer check to the latest release, or to the
# first and latest with representative. Release verification always checks the complete history.
if [ "$TESTS" = 1 ] && want state-compat; then
    compat_new=()
    for b in "${pie_ready[@]}"; do
        [ -f "$b/state_schema.json" ] && compat_new+=(--new "$b")
    done
    if ! why=$(state_corpora); then
        skip state-compat "$why"
    elif pie_unready state-compat; then
        :
    elif [ ${#compat_new[@]} -eq 0 ]; then
        skip state-compat "no build with a state schema in $PIE_BUILD, $PIE_BUILD_ENHANCED, $PIE_BUILD_JP or $PIE_BUILD_JP_ENHANCED"
    else
        state_compat_args state-compat "${compat_new[@]}"
        gate state-compat "$PY" tools/state_compat.py "${compat_args[@]}"
    fi
fi

# These same-build cases need no history. In particular the generated packs
# and their paths never become part of an older release's obligations.
if [ "$TESTS" = 1 ] && want state-sweep; then
    if [ -n "$sweep_skip" ]; then
        skip state-sweep "$sweep_skip"
    elif pie_unready state-sweep; then
        :
    else
        sweep_args=("${pie_ready[@]}")
        [ "$sweep_one" = 1 ] && sweep_args=("$PIE_BUILD")
        [ "${XG_STATE_SWEEP:-}" = all ] && sweep_args+=(--full)
        gate state-sweep "$PY" tools/state_sweep.py "${sweep_args[@]}" --work "$OUT/state-sweep"
    fi
fi

# Pointers in untyped memory: each of the state gates' builds (each with its state_schema.json.gz) against itself,
# its two runs of a case at two random addresses, a sample of the corpus' cases unless
# XG_STATE_UNTYPED_SAMPLE=all; its runs in scratch of this output folder's own.
if [ "$TESTS" = 1 ] && want state-untyped; then
    untyped_sample=(--sample "${XG_STATE_UNTYPED_SAMPLE:-10}")
    [ "${XG_STATE_UNTYPED_SAMPLE:-}" = all ] && untyped_sample=()
    if [ -d /mnt/Games/scratch ] && [ -w /mnt/Games/scratch ]; then
        untyped_work="/mnt/Games/scratch/xg-state-untyped/$(printf '%s' "$OUT" | sha1sum | cut -c1-12)"
    else
        untyped_work="$OUT/state-untyped"
    fi
    untyped_builds=()
    for b in "${pie_ready[@]}"; do
        [ -f "$b/state_schema.json.gz" ] && untyped_builds+=(--aslr "$b")
    done
    if pie_unready state-untyped; then
        :
    elif [ ${#untyped_builds[@]} -eq 0 ]; then
        skip state-untyped "no build with a state schema in $PIE_BUILD, $PIE_BUILD_ENHANCED, $PIE_BUILD_JP or $PIE_BUILD_JP_ENHANCED"
    else
        gate state-untyped "$PY" tools/state_untyped.py "${untyped_builds[@]}" "${untyped_sample[@]}" \
            --work "$untyped_work" --report "$OUT/state-untyped.json"
    fi
fi

# Keep the native compile opt-in so desktop checks need no Android SDK.
android_compile() {
    local build="$ROOT/build/gates-android"
    local sdk="${ANDROID_HOME:-$HOME/Android/sdk}"
    local ndk_version="${XG_NDK_VERSION:-29.0.14206865}"
    if [ ! -f "$sdk/ndk/$ndk_version/build/cmake/android.toolchain.cmake" ]; then
        echo "android-compile: skipped: NDK $ndk_version toolchain missing under ANDROID_HOME (default: ~/Android/sdk)"
        return 0
    fi
    "$PY" tools/pc_sources.py || return
    XG_ANDROID_OUT="$build" locked "$build" tools/yield.sh bash tools/build_android.sh \
        --native-only --abi x86_64 --region us --updater || return
    echo "android-compile: x86_64 US game libraries and loader built"
}

if want android-compile && { [ -n "$ONLY" ] || [[ " $REQUIRE " == *" android-compile "* ]]; }; then
    gate android-compile android_compile
fi

# The Android game and shader libraries (tools/build_android.sh), when built in this tree: what an APK
# carries, checked as the Linux executable is.
android_payload_check() {
    local lib=$1
    echo "== $lib"
    if ! "$PY" tools/android_payload_current.py "$lib" "$OUT"; then
        echo "stale or unverifiable Android library: $lib"
        return 1
    fi
    "$PY" tools/payloadcheck.py --build "$(dirname "$lib")" --exe "$lib"
}

android_libs=()
for lib in build/android/*-*/libxenogears-*.so build/android/*-*/libxgshaders.so; do
    [ -f "$lib" ] && android_libs+=("$lib")
done
if [ ${#android_libs[@]} -gt 0 ] && want payload-android; then
    if audit_dir=$(mktemp -d "$OUT/payload-android.XXXXXX"); then
        workers=${XG_YIELD_JOBS:-1}
        [[ $workers =~ ^[1-9][0-9]*$ ]] || workers=1
        st=0
        pids=()
        logs=()
        for lib in "${android_libs[@]}"; do
            log="$audit_dir/${#logs[@]}.txt"
            android_payload_check "$lib" > "$log" 2>&1 &
            pids+=("$!")
            logs+=("$log")
            if (( ${#pids[@]} >= workers )); then
                wait "${pids[0]}" || st=1
                pids=("${pids[@]:1}")
            fi
        done
        for pid in "${pids[@]}"; do wait "$pid" || st=1; done
        # Keep each library's diagnostics together and the same order as a serial audit.
        cat "${logs[@]}" > "$OUT/payload-android.txt" || st=1
        rm -rf -- "$audit_dir"
        stale=$(grep -c '^stale or unverifiable Android library:' "$OUT/payload-android.txt")
        record payload-android "$st" "$(grep -c '^payload ok' "$OUT/payload-android.txt") of ${#android_libs[@]} Android libraries hold no retail module data; $stale stale or unverifiable (see $OUT/payload-android.txt)"
    else
        record payload-android 1 "could not create temporary audit logs under $OUT"
    fi
elif [ ${#android_libs[@]} -eq 0 ]; then
    skip payload-android "no Android libraries in build/android (tools/build_android.sh)"
fi

# The tools' own tests that nothing above runs (tools/tool_tests.toml), each whose needs are met here,
# on the builds above; last, so that the JP and Enhanced builds are configured.
if [ "$TESTS" = 1 ]; then
    gate tool-tests "$PY" tools/tool_tests.py --build "$TEST_BUILD" --build-jp "$TEST_BUILD_JP" \
        --build-enhanced "$ENHANCED_BUILD" --schema-build "$SCHEMA_BUILD" "${changed[@]}"
fi

# What --only and --require name, and nothing ran under that name.
for p in "${ASKED_LIST[@]}"; do
    hit=0
    for n in "${recorded[@]}"; do matches "$n" "$p" && hit=1 && break; done
    [ "$hit" = 1 ] || record "$p" 1 "--only names it, but no gate of that name ran"
done
for p in "${REQUIRE_LIST[@]}"; do
    hit=0
    for n in "${recorded[@]}"; do matches "$n" "$p" && hit=1 && break; done
    [ "$hit" = 1 ] || record "$p" 1 "required, but it did not run (--only, --no-ninja or --no-tests left it out)"
done

echo "gates (full outputs in ${OUT#"$ROOT"/}/):"
printf '  %s\n' "${summary[@]}"
note=""
[ "$skipped" = 0 ] || note=" ($skipped skipped: they prove nothing here)"
if [ "$failed" = 0 ]; then
    echo "all gates pass$note"
else
    echo "$failed gate(s) failed$note"
fi
exit "$failed"
