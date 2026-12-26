#!/bin/bash
# muscheck.sh out.bin stream-name [1 [bank.trim]]: runs the player on build/music/<stream-name>.str
cd "$(dirname "$0")/../.."
B=build/host; mkdir -p $B
F="-m68000 -O2 -fno-builtin -w -Isrc/kernel -Ibuild/gen"
m68k-linux-gnu-gcc $F -c -o $B/musplay.o tools/host/musplay.c && m68k-linux-gnu-gcc $F -c -o $B/mixer.o src/kernel/mixer.c &&
m68k-linux-gnu-as -m68000 --register-prefix-optional -o $B/mixasm.o src/kernel/mixasm.S && m68k-linux-gnu-as -m68000 --register-prefix-optional -o $B/unlz.o src/kernel/unlz.S &&
m68k-linux-gnu-gcc -static -m68000 -o $B/musplay $B/musplay.o $B/mixer.o $B/mixasm.o $B/unlz.o &&
qemu-m68k $B/musplay build/music/$(echo $2 | sed 's/^\(mus[01]\)8\?_/\1_/').smp build/music/$2.str $1 $3 $4
