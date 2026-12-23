#!/bin/bash
# SPDX-License-Identifier: WTFPL
# Run-ahead benchmark in Dolphin: fps for run-ahead 0..3 on uCity and Tobu,
# and the snapshot's cost against SameBoy's save and load state.
#
# usage: tools/runahead-bench/bench.sh <outdir>
#
# Builds rabench.c (with source/runahead.c and the project's core and build
# flags) inside a copy of the shared gcbench harness, then runs it with the
# shared Dolphin runner, gc-bench.sh, which queues for the USB Gecko port.
set -eu
REFS=${REFS:-$HOME/Downloads/sameboy-gc-refs}
HERE=$(dirname "$(readlink -f "$0")")
ROOT=$(readlink -f "$HERE/../..")
OUT=$(mkdir -p "$1" && readlink -f "$1")

W=$OUT/rabench
rm -rf "$W"
cp -r "$REFS/tools/accuracy/gc/gcbench" "$W"
rm "$W/source/"*.c
cp "$HERE/rabench.c" "$ROOT/source/runahead.c" "$ROOT/source/runahead.h" \
   "$ROOT/source/snapshot.c" "$ROOT/source/snapshot.h" "$W/source/"

# The project's own core files, defines and optimisation flags (Makefile's
# SAMEBOY_CORE, SAMEBOY_DEFS and OPT) in place of the harness's.
var() {
	printf 'include Makefile\n$(info $(%s))\nx:\n\t@:\n' "$1" | make -s -C "$ROOT" -f - x
}
perl -0pi -e 's/CORE_FILES := [^\n]*\\\n[^\n]*\n/CORE_FILES = \$(PROJECT_CORE)\n/s;
              s/ *-DGB_DISABLE_TIMEKEEPING.*?\x27"2026"\x27\n/           \$(PROJECT_DEFS)\n/s' "$W/Makefile"
grep -q PROJECT_CORE "$W/Makefile" && grep -q PROJECT_DEFS "$W/Makefile"
make -s -C "$W" BUILD=build TARGET=rabench SAMEBOY="$ROOT/third_party/SameBoy" \
	OPT="$(var OPT)" PROJECT_CORE="$(var SAMEBOY_CORE)" PROJECT_DEFS="$(var SAMEBOY_DEFS)" \
	> "$OUT/rabench-build.log" 2>&1 ||
	{ tail -30 "$OUT/rabench-build.log"; exit 1; }
"$REFS/tools/gc-bench.sh" "$W/rabench.dol" rabench "$OUT" 600
