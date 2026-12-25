#!/bin/bash
# usage: tools/emu.sh disk.adf outprefix t1 [t2 ...]   (screenshots at t seconds;
#        an argument kKEY presses KEY via xdotool, e.g. kF10)
ADF=$1; OUT=$2; shift 2
export SDL_AUDIODRIVER=${SDL_AUDIODRIVER:-dummy}
# let Xvfb choose a free display, so that parallel runs never share one
DF=$(mktemp)
Xvfb -displayfd 3 -screen 0 1024x768x24 3>"$DF" >/dev/null 2>&1 & XP=$!
until [ -s "$DF" ]; do sleep 0.1; kill -0 $XP 2>/dev/null || { echo "Xvfb failed"; exit 1; }; done
D=:$(cat "$DF"); rm -f "$DF"
DISPLAY=$D fs-uae --amiga_model=A500 --chip_memory=${CHIP_MEM:-1024} --slow_memory=${SLOW_MEM:-0} --fast_memory=${FAST_MEM:-0} \
  --floppy_drive_0="$ADF" --fullscreen=0 --window_width=960 --window_height=720 \
  --automatic_input_grab=0 --audio_driver=${AUDIO_DRIVER:-null} --floppy_drive_speed=${FLOPPY_SPEED:-0} --accuracy=1 \
  --base_dir=/tmp/claude-0/fsuae ${EMU_ARGS} >"${OUT}_fsuae.log" 2>&1 & FP=$!
T0=0
for t in "$@"; do
  case $t in k*) k=${t#k}; DISPLAY=$D xdotool search --class fs-uae windowactivate --sync key --delay 200 "$k" 2>/dev/null || DISPLAY=$D xdotool key "$k"; continue;; esac
  sleep $(python3 -c "print(max(0, $t - $T0))"); T0=$t
  DISPLAY=$D import -window root "${OUT}_$t.png" || echo "screenshot failed at $t"
done
kill $FP 2>/dev/null; sleep 0.5; kill $XP 2>/dev/null
