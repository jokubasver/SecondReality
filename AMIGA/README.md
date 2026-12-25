# Second Reality - Amiga port

A port of Future Crew's Second Reality (PC, 1993) to the Amiga 500:
Kickstart 1.3, OCS/ECS, 1 MB chip RAM, no fast RAM.  It boots from two
disks with its own trackloader and does not use the operating system.

## Building

Needs `m68k-linux-gnu-gcc`/`binutils`, Python 3 with Pillow and pyelftools,
and a C compiler for the packer (`tools/lzpack.c`).  The original sources
and data are read from the directories next to this one.

    python3 build.py                 # build/SecondReality1.adf, SecondReality2.adf
    python3 build.py --release       # no debug aids (crash screen etc.)

Test builds:

    python3 build.py --test PART --music N --order O   # run one part in a loop,
                                                       # music N from order O
    python3 build.py --skip-intro                      # start at PAM
    OVERLAY=1 python3 build.py ...                     # loader/phase overlay

`tools/emu.sh disk.adf prefix t1 t2 ...` runs FS-UAE (A500, 1 MB chip)
headless and takes screenshots; put disk 2 in DF1 with
`EMU_ARGS="--floppy_drive_1=build/SecondReality2.adf"`.

## Disks

Disk 1 holds the kernel, music 0 (intro) and music 1, and the parts up to
TECHNO; disk 2 holds the rest and music 0 again for the end.  With one
drive the demo asks for disk 2; with a second drive it reads DF1.

The parts on disk 2 only work with the kernel of the same build.  Both boot
blocks carry a version number, and the demo says "wrong version of disk 2"
instead of starting one from another build.

## WHDLoad

The build also writes `build/whdload/SecondReality` (`SecondReality.slave`,
`disk.1`, `disk.2`, `ReadMe`).  The slave (`src/whdload/slave.S`) loads both
disk images into ExpMem (2.5 MB with the pools for the options), copies the kernel to 0x400 and enters it
at 0x408; the kernel then reads files from memory instead of the drive.
F10 quits; the demo returns to WHDLoad after the end scroller.

`tools/whdtest.py` builds `build/whdtest.adf`, a boot disk that stands in
for WHDLoad in the emulator (reads the two ADFs from DF1/DF2 into fast
memory and calls the slave):

    python3 tools/whdtest.py
    FAST_MEM=8192 EMU_ARGS="--floppy_drive_1=build/SecondReality1.adf \
      --floppy_drive_2=build/SecondReality2.adf" tools/emu.sh build/whdtest.adf w 100

`WHD_CUSTOM1=n` and `WHD_CUSTOM2=n` in the environment of `whdtest.py` set
the options; `--cpu=68020` in `EMU_ARGS` emulates an accelerator.

Options (both off by default, set in the WHDLoad window or as tooltypes):

- `CUSTOM1`, music: 0 = the floppy version's 4 voices, 1 or 2 = all 8 voices
  mixed by the CPU at 16.5 or 8.3 kHz.
- `CUSTOM2=1`, effects in fast RAM: `k_run_part` puts a part's code, data,
  variables and the stack in ExpMem, and `k_alloc_fast` its big tables.
  Data that the custom chips read has to stay in chip memory: mark it with
  `chip=True` (`gfxconv.Header.array`) or `CHIPDATA`, or use `k_alloc`.

Release files are in `dist/`.

## Structure

- `src/kernel`: boot block, kernel (interrupts, trackloader, LZ unpacker,
  memory, music player, part loader), `demo.c` is the demo script
  (the part order of MAIN/U2.ASM).
- `src/parts/NAME`: one directory per part; `gendata.py` converts the
  original data into C headers (in `build/gen`), the part is linked as a
  relocatable image against the kernel.
- `src/common`: the VISU 3D engine port (U2A, U2E) and helpers: `v3xform.S`
  (points, from products shared between points with equal coordinates),
  `v3poly.S` (culling, polygon edges, small polygons, the chain of blits).
- `tools`: converters (S3M to Paula register streams, pictures, VISU
  scenes), the packer, the disk image writer, emulator scripts;
  `tools/host` runs the VISU engine natively for testing.

## Music

The 8 channel S3M modules are played by a converter
(`tools/s3m2paula.py`): the songs are emulated (ST3 semantics) and written
as a stream of Paula register writes; the DIS music sync calls
(`dis_musplus`, `dis_sync`, frame counters) are kept.

- Voices to channels (`tools/opt_alloc.py`, `tools/valloc.c`): 4 of the 8
  voices can sound at a time.  Every voice is analysed in 24 frequency
  bands, and a search over the whole song finds the choice whose loudness in
  each band and ear stays closest to the full mix, so voices that others
  mask are dropped first.  Leaving out a note, cutting it short or starting
  it late costs extra.  (`paula_alloc.py`, the earlier note by note choice,
  is still used for `MIXMASK` builds and with `--prio`, the note priorities
  from Estrayk's 4 channel arrangement, see `tools/expert_prio.py`.)
- Phase-inverted sample copies (the S3Ms' Dolby Surround trick) are played
  as the original sample.
- Samples are resampled to fit the budget (MUSIC0 200 KB, MUSIC1 320 KB)
  and normalised, with Paula volume compensating.  The MUSIC1 bank keeps
  the samples heard until late in the song first and is cut to 128 KB at
  order 92, which makes room for the last parts.
- The audio filter ("LED") is switched off.  The A500 has a second low-pass
  at 4.4 kHz that is always on; the samples' treble is raised to make up for
  it (`EMPHASIS` in `s3m2paula.py`).

Software mixer (`src/kernel/mixer.c`/`mixasm.S`): only used with WHDLoad's
`CUSTOM1` option, where it plays all 8 voices, two per Paula channel, from
the audio interrupt.  The floppy version's build can also use it for fewer
voices: `MIXMASK=8` (5 voices) or `MIXMASK=12` (6 voices); `rm -rf
build/music` after changing it.  At 8287 Hz on a 68000, 5 voices cost 16.6%
of the CPU and 6 voices 31.6%, too much for the effects, so the floppy
version plays 4 voices.

`tools/musdiff.py` renders the original 8 voice mix and the conversion and
reports where they differ (`--wav` writes both).

## The parts

Everything is timed by the music like the original; effects that ran at
70 frames per second on VGA are scaled to the Amiga's 50.

| part | Amiga version |
|------|---------------|
| ALKU | horizon pictures and the scrolling texts |
| U2A | VISU engine: ships over the horizon (6-7 frames per update for the mothership, 15-18 for the fighters) |
| PAM | the explosion animation, unpacked band by band |
| BEGLOGO | title picture from white |
| GLENZ | zoomer, plate, glenz vectors (blitter XOR fill, only the changed area is cleared) |
| TUNNELI | dot tunnel (mirrored pairs of dots from a table made at the start) |
| TECHNO | interference circles, beat columns, bars, the troll |
| PANICEND | the dot and the fade |
| MNTSCRL | text lighting up the landscape (1 plane mapper) |
| LNS&ZOOM | reveal, lens (2x2 cells, three tint zones), rotozoomer (4x4 cells), both from a calmer texture than the full picture |
| PLZPART | copper plasma (40x70 cells of 12 bit colour, the two plasmas mixed by a checkerboard plane), textured plasma cube (5 planes, 10 shades per face colour) |
| MINVBALL | 512 bouncing balls with shadows, copper floor |
| RAYSCRL | sword reflections as colours of their own over the raytraced picture, only changed columns are drawn |
| 3DSINFLD | voxel waves: copper chunky 40x70, ray march generated from DOLOOP.C |
| JPLOGO | the picture at 7 widths, copper modulos do the bounce and bulge |
| U2E | VISU engine: the city |
| ENDLOGO | Future Crew picture |
| CRED | the 21 credit screens |
| ENDSCRL | hires 2 plane end scroller |
