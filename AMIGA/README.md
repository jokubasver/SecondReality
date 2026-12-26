# Second Reality - Amiga port

A port of Future Crew's Second Reality (PC, 1993) to the Amiga 500:
Kickstart 1.3, OCS/ECS, 1 MB chip RAM, no fast RAM.  It boots from two
disks with its own trackloader and does not use the operating system.

## Building

Needs `m68k-linux-gnu-gcc`/`binutils`, Python 3 with Pillow, pyelftools,
numpy, scipy and shapely, and a C compiler (`gcc`) for the packer and the
music's voice search.  The original sources and data are read from the
directories next to this one.

    python3 build.py                 # build/SecondReality1.adf, SecondReality2.adf
    python3 build.py --release       # no debug aids (crash screen etc.)

Test builds:

    python3 build.py --test PART --music N --order O   # run one part in a loop,
                                                       # music N from order O
    python3 build.py --skip-intro                      # start at PAM
    OVERLAY=1 python3 build.py ...                     # loader/phase overlay
    SCENES=1 python3 build.py --release                # number and name of the part and the time above the picture
    FPSSTAT=1 XDEFS=FPSN=200 python3 build.py --release  # log of the frame rates at 0x100 (see k_stat)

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
`disk.1`, `disk.2`, `disk.3`, `ReadMe`).  The slave (`src/whdload/slave.S`)
loads the disk images into ExpMem (2.8 MB with the pools for the options),
copies the kernel to 0x400 and enters it at 0x408; the kernel then reads its
files from memory instead of the drive.  `disk.3` has files the floppy
version has no room for (disk 3 in `tools/manifest.py`).  F10 quits; the demo
returns to WHDLoad after the end scroller.

`tools/whdtest.py` builds `build/whdtest.adf`, a boot disk that stands in
for WHDLoad in the emulator (reads the disk images from DF1-DF3 into fast
memory and calls the slave; needs a 68020):

    python3 tools/whdtest.py
    FAST_MEM=8192 EMU_ARGS="--cpu=68020 \
      --floppy_drive_1=build/SecondReality1.adf \
      --floppy_drive_2=build/SecondReality2.adf \
      --floppy_drive_3=build/whdtest3.adf" tools/emu.sh build/whdtest.adf w 100

`WHD_CUSTOM1=n` and `WHD_CUSTOM2=n` in the environment of `whdtest.py` set
the options.

Options (both off by default, set in the WHDLoad window or as tooltypes):

- `CUSTOM1=1`, music: all 8 voices throughout, see below.
- `CUSTOM2=1`, effects in fast RAM: `k_run_part` puts a part's code, data,
  variables and the stack in ExpMem, and `k_alloc_fast` its big tables.
  Data that the custom chips read has to stay in chip memory: mark it with
  `chip=True` (`gfxconv.Header.array`) or `CHIPDATA`, or use `k_alloc`.

Release files are in `dist/`; the `_scenes` disks are the `SCENES=1` build.

## Structure

- `src/kernel`: boot block, kernel (interrupts, trackloader, LZ unpacker,
  memory, music player, part loader), `demo.c` is the demo script
  (the part order of MAIN/U2.ASM).
- `src/parts/NAME`: one directory per part; `gendata.py` converts the
  original data into C headers (in `build/gen`), the part is linked as a
  relocatable image against the kernel.
- `src/common`: the vector animation player (`vecplay.c`, `vecasm.S`: U2A,
  U2E), the queue of background blits (`blitq.h`), blitter lines
  (`valine.h`); `visu3d.c`, the VISU 3D engine, only runs when building.
- `tools`: converters (S3M to Paula, pictures, VISU scenes to vector
  animations), the packer, the disk image writer, emulator scripts;
  `vacheck.py` compares the pictures of the vector animations with what the
  68000 code decodes;
  `tools/host` runs code of the port natively or in qemu for testing.

## Music

The two 8 channel S3M modules are not played as modules.
`tools/s3m2paula.py` emulates them (ST3 semantics) and writes a stream of
what Paula has to do in each tick, and a bank of samples.  The DIS music
sync calls (`dis_musplus`, `dis_sync`, frame counters) are kept.

- Which voices sound (`tools/opt_alloc.py`, `tools/valloc.c`): every voice is
  analysed in 24 frequency bands, and a search over the whole song finds the
  choice whose loudness in each band and ear stays closest to the full mix,
  so voices that others mask are dropped first.  Leaving out a note, cutting
  it short or starting it late costs extra, playing only some notes of a line
  even more, and drums count four times.
- More than 4 voices (`tools/ringmix.py`, `src/kernel/mixer.c`,
  `mixasm.S`): up to four more voices are mixed, as many as the part on the
  screen leaves the CPU time for (`MIX0` and `MIX1` in `tools/manifest.py`:
  how many, and percent of the CPU; at most 8 to 12 % in the busiest parts).  A
  Paula channel then loops over a 1 KB ring into which the CPU writes, every
  music tick, exactly the samples Paula plays in the next one: the tick timer
  and Paula run from the same clock, so that number is known when building.
  There are no audio interrupts, and voices join a running ring without a
  gap.  The channel runs at the rate of its faster voice, which is copied
  sample by sample at full quality; only its partner is resampled.  In the
  parts marked `cheap` the partner gets every second sample of the ring only
  (28 cycles per sample for both voices), and two drums of the same rate are
  added four samples at a time (10 cycles per sample).
- Everything the player does is decided when building; `ringmix.render()`
  gives the same samples as the player.  `tools/host/muscheck.py` runs the
  real player in qemu and compares every sample.
- Phase-inverted sample copies (the S3Ms' Dolby Surround trick) are played
  as the original sample.
- Samples are resampled to fit the budget (MUSIC0 200 KB, MUSIC1 320 KB)
  and normalised, with Paula volume compensating.  Each place a song is
  started from has a bank of its own, ordered by when a sample is heard
  last; the kernel frees its end bit by bit while the song goes on, which
  makes room for the parts (`k_music_trims`).
- The audio filter ("LED") is switched off.  The A500 has a second low-pass
  at 4.4 kHz that is always on; the samples' treble is raised to make up for
  it (`EMPHASIS` in `s3m2paula.py`).

WHDLoad's `CUSTOM1` option plays streams made with `--all8`: all 8 voices
from the first to the last note, with the same mixer.  That takes 30 to 40 %
of a 68000's time on average and up to 90 %, so it is for accelerators.

    python3 tools/s3m2paula.py ... --wav     # writes what Paula plays

## The parts

Everything is timed by the music like the original; effects that ran at
70 frames per second on VGA are scaled to the Amiga's 50.

|   | part | Amiga version |
|---|------|---------------|
| 01 | ALKU | horizon pictures and the scrolling texts, 50 fps |
| 02 | U2A | vector animation: outlines and shades worked out when building, played with blitter lines and one fill per plane; 45-50 fps |
| 03 | PAM | the explosion: 39 pictures, each with its own 15 colours, unpacked before; every one is shown, in time with the original |
| 04 | BEGLOGO | title picture from white; stays until music 1 is at the right place |
| 05 | GLENZ | bars closing over the title, plate, glenz vectors (blitter XOR fill, blits queued by interrupt); 50 fps with one object, 25 with both |
| 06 | TUNNELI | dot tunnel, code made for each ring size and pixel position (while the first rings are far away): about 47 fps |
| 07 | TECHNO | rings, interference circles, beat columns, bars made of one line by the copper with a trail of three earlier pictures (pushed out to the side by hardware scrolling), the troll; 50 fps |
| 08 | PANICEND | the dot and the fade |
| 09 | MNTSCRL | text lighting up the landscape, code for each cell; 50 fps |
| 10 | LNS&ZOOM | reveal, lens (2x2 cells, 25 fps), rotozoomer (4x5 cells collected by the blitter, 50 fps) |
| 11 | PLZPART | copper plasma in 12 bit colour, three palettes (45 fps, half of the cells each time), textured plasma cube (22-25 fps) |
| 12 | MINVBALL | 512 bouncing balls with shadows; the floor's greys by the copper, mixed by a grain in a plane of its own; 25 fps |
| 13 | RAYSCRL | sword reflections as colours of their own, only changed pixels are drawn, on the original's pace |
| 14 | 3DSINFLD | voxel waves: copper chunky, half of the columns in each frame; 48-50 fps |
| 15 | JPLOGO | the picture at 13 widths, copper modulos do the bounce, sprites the outline; 50 fps |
| 16 | U2E | vector animation in 32 colours: the city, exactly the original's polygons in every picture; 21-25 fps |
| 17 | ENDLOGO | Future Crew picture |
| 18 | CRED | the 21 credit screens, hardware scrolling; 50 fps |
| 19 | ENDSCRL | hires 2 plane end scroller, 50 fps |

The numbers are those of a `SCENES=1` build.  The frame rates are those of an A500 with 1 MB of chip memory.
