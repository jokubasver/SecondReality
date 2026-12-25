#!/bin/bash
# usage: tools/ptest.sh name src_tree "ENV=.. ENV=.." part:music:order t1 t2 ...
# Builds src_tree (an AMIGA directory) as a test disk for the part and runs it
# with screenshots at the given times: /tmp/claude-0/mb/<name>/s_<t>.png
N=$1; T=$2; E=$3; IFS=: read P M O <<< "$4"; shift 4
D=/tmp/claude-0/mb/$N; rm -rf "$D"; mkdir -p "$D"
( cd "$T" && rm -f build/SecondReality[12].adf && env $E python3 build.py --test $P --music $M --order $O > "$D/build.log" 2>&1 ) &&
  [ -f "$T/build/SecondReality2.adf" ] || { echo "$N: BUILD FAILED"; grep -iE "error|FAILED|too large" "$D/build.log" | cut -c1-200; exit 1; }
cp "$T"/build/SecondReality[12].adf "$D/"
cd "$(dirname "$0")/.."
EMU_ARGS="--floppy_drive_1=$D/SecondReality2.adf $EMU_ARGS" tools/emu.sh "$D/SecondReality1.adf" "$D/s" "$@" > "$D/emu.log" 2>&1
echo "$N: $(ls "$D"/s_*.png | wc -l) shots"
