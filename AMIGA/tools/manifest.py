"""Demo file manifest: the order here defines file ids (F_<name>) and disk layout."""

# (output name, module, start orders [a-b = stop at b], sample budget bytes)
# Paula channels mixed by the CPU (2 voices each): 0 = 4 voices,
# 8 = 5 voices (channel 3 mixes), 12 = 6 voices (channels 2 and 3 mix)
import os as _os
MIXMASK = _os.environ.get('MIXMASK', '0')

# name, module, stream start orders, sample budget, extra converter options
MUSIC = [
    ('mus0', '../MAIN/MUSIC0.S3M', '0,18', 200000, ['--mixmask', MIXMASK, '--all8', '214']),
    ('mus1', '../MAIN/MUSIC1.S3M', '0', 320000, ['--trim-order', '92', '--mixmask', MIXMASK, '--all8', '214']),
]

# part directories under src/parts
PARTS = ['test', 'alku', 'u2a', 'pam', 'beglogo', 'glenz', 'tunneli', 'techno', 'panic', 'mntscrl', 'lens', 'plz', 'dots', 'water', 'coman', 'jplogo', 'u2e', 'endlogo', 'cred', 'endscrl']

# Files on "disk 3" are only in the WHDLoad version (disk.3, this many bytes)
EXTRA_SIZE = 0x20000

# (id, path, packing: lz | delta | store, disk)
FILES = [
    ('MUS0_BANK', 'build/music/mus0.smp', 'delta', 1),
    ('MUS0_S0', 'build/music/mus0_0.str', 'store', 1),
    ('MUS1_BANK', 'build/music/mus1.smp', 'delta', 1),
    ('MUS1_S0', 'build/music/mus1_0.str', 'store', 1),
    # all 8 voices mixed by the CPU (WHDLoad's music option)
    ('MUS0_S0_8', 'build/music/mus08_0.str', 'store', 3),
    ('MUS1_S0_8', 'build/music/mus18_0.str', 'store', 3),
    ('PART_TEST', 'build/parts/test.prt', 'lz', 1),
    ('PART_ALKU', 'build/parts/alku.prt', 'lz', 1),
    ('PART_U2A', 'build/parts/u2a.prt', 'lz', 1),
    ('PART_PAM', 'build/parts/pam.prt', 'lz', 1),
    ('PART_BEGLOGO', 'build/parts/beglogo.prt', 'lz', 1),
    ('PART_GLENZ', 'build/parts/glenz.prt', 'lz', 1),
    ('PART_TUNNELI', 'build/parts/tunneli.prt', 'lz', 1),
    ('PART_TECHNO', 'build/parts/techno.prt', 'lz', 1),
    # ---- disk 2
    ('PART_PANIC', 'build/parts/panic.prt', 'lz', 2),
    ('PART_MNTSCRL', 'build/parts/mntscrl.prt', 'lz', 2),
    ('PART_LENS', 'build/parts/lens.prt', 'lz', 2),
    ('PART_PLZ', 'build/parts/plz.prt', 'lz', 2),
    ('PART_DOTS', 'build/parts/dots.prt', 'lz', 2),
    ('PART_WATER', 'build/parts/water.prt', 'lz', 2),
    ('PART_COMAN', 'build/parts/coman.prt', 'lz', 2),
    ('PART_JPLOGO', 'build/parts/jplogo.prt', 'lz', 2),
    ('PART_U2E', 'build/parts/u2e.prt', 'lz', 2),
    ('PART_ENDLOGO', 'build/parts/endlogo.prt', 'lz', 2),
    ('PART_CRED', 'build/parts/cred.prt', 'lz', 2),
    ('PART_ENDSCRL', 'build/parts/endscrl.prt', 'lz', 2),
    ('MUS0_BANK2', 'build/music/mus0.smp', 'delta', 2),
    ('MUS0_S18', 'build/music/mus0_18.str', 'store', 2),
    ('MUS0_S18_8', 'build/music/mus08_18.str', 'store', 3),
]
