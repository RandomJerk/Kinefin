#!/bin/sh
# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
set -eu
root=$(cd "$(dirname "$0")/.." && pwd -P)

usage() {
    cat <<'USAGE'
Usage: build/build-env.sh build/stress.sh [-n RUNS] [-j PARALLEL] [-b BUILD_DIR] [-f LISTFILE] [SPEC...]

Runs test executables of a build tree many times at once and prints how many runs passed, the distinct failing checks (the QtTest FAIL! lines) and the logs that show a crash or a sanitizer report. The exit status is 1 when any run failed. A new asynchronous or UI test is run this way before it is trusted.

A SPEC is an executable name of BUILD_DIR/bin, then the test functions to run, all in one argument:
  build/build-env.sh build/stress.sh "test_ui_home restoresScrollPosition" test_download_manager
  LISTFILE has one SPEC per line (blank lines are skipped).

  -n RUNS      runs of each SPEC (default 12)
  -j PARALLEL  runs at the same time (default: the cores minus one, at most 6)
  -b BUILD_DIR the build tree (default: the check tree of this checkout, `build/build-dir.sh`; `build/build-dir.sh asan` for the sanitizers, whose options come from the environment)
  -f LISTFILE  SPECs from a file, before those of the arguments

Each run is niced and logs to BUILD_DIR/stress-logs. The runs use the offscreen platform and start in BUILD_DIR, as ctest does.
USAGE
}

runs=12
par=$(($(nproc) - 1))
[ "$par" -ge 1 ] || par=1
[ "$par" -le 6 ] || par=6
bdir=$("$root/build/build-dir.sh" check)
specs=
while getopts 'n:j:b:f:h' opt; do
    case $opt in
        n) runs=$OPTARG ;;
        j) par=$OPTARG ;;
        b) bdir=$OPTARG ;;
        f) specs=$(cat "$OPTARG") ;;
        h) usage; exit 0 ;;
        *) usage >&2; exit 2 ;;
    esac
done
shift $((OPTIND - 1))
for arg in "$@"; do
    specs="$specs
$arg"
done
[ -n "$(printf '%s' "$specs" | tr -d '[:space:]')" ] || { usage >&2; exit 2; }
case $runs$par in *[!0-9]*) echo "RUNS and PARALLEL must be whole numbers" >&2; exit 2 ;; esac

export QT_QPA_PLATFORM="${QT_QPA_PLATFORM:-offscreen}"
logs=$bdir/stress-logs
rm -rf "$logs"
mkdir -p "$logs"
status=0
while read -r exe fns; do
    [ -n "$exe" ] || continue
    [ -x "$bdir/bin/$exe" ] || { echo "$bdir/bin/$exe is not built" >&2; exit 1; }
    # $fns is split into the test function names on purpose
    seq "$runs" | xargs -P "$par" -I '{}' sh -c 'cd "$1" && nice -n 19 "bin/$2" $3 >"$4/$2.$5.log" 2>&1; echo $? >"$4/$2.$5.rc"' sh "$bdir" "$exe" "$fns" "$logs" '{}'
    pass=$(grep -lx 0 "$logs/$exe".*.rc | wc -l)
    echo "$exe: $pass/$runs passed"
    [ "$pass" -eq "$runs" ] || status=1
    grep -h '^FAIL!' "$logs/$exe".*.log | cut -c1-200 | sort | uniq -c | sort -rn | head -n 5
    grep -lE 'Received signal|AddressSanitizer|runtime error:' "$logs/$exe".*.log | head -n 2
done <<EOF
$specs
EOF
exit $status
