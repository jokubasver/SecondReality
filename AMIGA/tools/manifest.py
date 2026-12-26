"""Demo file manifest: the order here defines file ids (F_<name>) and disk layout."""

# Where the part on the screen leaves the CPU time for it, the music gets more
# than Paula's 4 voices: first-last order:voices to add:percent of the CPU
MIX0 = ('0-3:4:60,4-5:2:15:cheap,'          # ALKU: texts, landscape
        '6-6:1:11:cheap,7-7:1:8:cheap,8-8:1:11:cheap,' # U2A (the most to draw here)
        '9-10:1:10:cheap,11-12:1:12:cheap,' # U2A, PAM
        '13-17:2:35/'                       # BEGLOGO
        '18-24:2:15:cheap,'                 # U2E
        '25-43:4:65,44-255:4:60')           # ENDLOGO and CRED, ENDSCRL
MIX1 = ('4-14:1:12:cheap,'                  # GLENZ
        '20-38:2:40,39-41:2:35,42-44:2:40,' # TECHNO, PANIC, MNTSCRL
        '45-60:1:12:cheap,'                 # LENS
        '62-67:1:12:cheap,68-76:1:9:cheap,' # PLZ: plasma (the dense patterns), cube
        '77-85:1:8:cheap,'                  # DOTS
        '86-90:2:20:cheap,91-95:1:12:cheap,' # WATER, COMAN
        '96-255:2:40')                      # JPLOGO

# name, module, stream start orders, sample budget, extra converter options
MUSIC = [
    ('mus0', '../MAIN/MUSIC0.S3M', '0,18', 200000, ['--all8', '--mix', MIX0]),
    ('mus1', '../MAIN/MUSIC1.S3M', '0', 320000, ['--all8', '--mix', MIX1]),
]

# part directories under src/parts
PARTS = ['test', 'alku', 'u2a', 'pam', 'beglogo', 'glenz', 'tunneli', 'techno', 'panic', 'mntscrl', 'lens', 'plz', 'dots', 'water', 'coman', 'jplogo', 'u2e', 'endlogo', 'cred', 'endscrl']

# Files on "disk 3" are only in the WHDLoad version (disk.3, this many bytes)
EXTRA_SIZE = 0x34000

# (id, path, packing: lz | delta | store, disk)
FILES = [
    ('MUS0_BANK', 'build/music/mus0_0.smp', 'delta', 1),
    ('MUS0_S0', 'build/music/mus0_0.str', 'store', 1),
    # (as it is: it is loaded to where it stays, long before it is played)
    ('MUS1_BANK', 'build/music/mus1_0.smp', 'store', 1),
    ('MUS1_S0', 'build/music/mus1_0.str', 'store', 1),
    # all 8 voices mixed by the CPU (WHDLoad's music option)
    ('MUS0_S0_8', 'build/music/mus08_0.str', 'store', 3),
    ('MUS1_S0_8', 'build/music/mus18_0.str', 'store', 3),
    ('PART_TEST', 'build/parts/test.prt', 'lz', 1),
    ('PART_ALKU', 'build/parts/alku.prt', 'lz', 1),
    ('PART_U2A', 'build/parts/u2a.prt', 'lz', 1),
    ('PART_PAM', 'build/parts/pam.prt', 'store', 1),   # (its pictures are packed)
    ('PART_BEGLOGO', 'build/parts/beglogo.prt', 'lz', 1),
    ('PART_GLENZ', 'build/parts/glenz.prt', 'lz', 1),
    ('PART_TUNNELI', 'build/parts/tunneli.prt', 'lz', 1),
    ('PART_TECHNO', 'build/parts/techno.prt', 'store', 1),   # (ready in no time)
    ('TROLL', 'build/gen/troll.bin', 'lz', 1),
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
    ('MUS0_BANK2', 'build/music/mus0_18.smp', 'delta', 2),
    ('MUS0_S18', 'build/music/mus0_18.str', 'store', 2),
    ('MUS0_S18_8', 'build/music/mus08_18.str', 'store', 3),
]
