#!/usr/bin/env python3
"""Convert a part ELF (linked at 0 with -q) into the kernel's relocatable
part format: 'SRPT', image size, chip offset, entry, nrel, rel[], image.  What
follows the chip offset is read by the custom chips; the rest of the image may
be moved to fast memory (relocations know where each part went)."""
import sys, struct
from elftools.elf.elffile import ELFFile
from elftools.elf.relocation import RelocationSection

R_68K_32, R_68K_PC32, R_68K_PC16, R_68K_PC8 = 1, 4, 5, 6

def main(elfpath, out):
    f = ELFFile(open(elfpath, 'rb'))
    image = bytearray()
    sects = {}
    for name in ('.text', '.rodata', '.data'):
        s = f.get_section_by_name(name)
        if s is None or s['sh_size'] == 0: continue
        addr = s['sh_addr']
        if len(image) < addr: image += bytes(addr - len(image))
        assert len(image) == addr, (name, hex(addr), hex(len(image)))
        image += s.data()
        sects[name] = s
    # the bss is stored as zeros (they pack to almost nothing): the kernel
    # then needs no second, larger copy of the part when loading it
    bss = f.get_section_by_name('.bss')
    if bss is not None and bss['sh_size']:
        if len(image) < bss['sh_addr']: image += bytes(bss['sh_addr'] - len(image))
        image += bytes(bss['sh_size'])
    image += bytes((-len(image) & 3) + 64)  # the gap in part.ld
    chip = len(image)
    s = f.get_section_by_name('.chip')
    if s is not None and s['sh_size']:
        assert s['sh_addr'] >= chip
        image += bytes(s['sh_addr'] - chip)
        chip = s['sh_addr']
        image += s.data()
    symtab = f.get_section_by_name('.symtab')
    entry = None
    for sym in symtab.iter_symbols():
        if sym.name == 'part_main': entry = sym['st_value']
    assert entry is not None, 'no part_main'
    rels = []
    for s in f.iter_sections():
        if not isinstance(s, RelocationSection): continue
        tgt = f.get_section(s['sh_info']).name
        if tgt not in ('.text', '.rodata', '.data', '.chip'): continue
        for r in s.iter_relocations():
            t = r['r_info_type']
            sym = symtab.get_symbol(r['r_info_sym'])
            if t in (R_68K_PC32, R_68K_PC16, R_68K_PC8):
                if sym['st_shndx'] == 'SHN_ABS':
                    sys.exit('PC-relative reference to kernel symbol %s' % sym.name)
                if (sym['st_value'] + r['r_addend'] >= chip) != (r['r_offset'] >= chip):
                    sys.exit('PC-relative reference to chip data %s' % sym.name)
                continue
            if t != R_68K_32:
                sys.exit('unsupported relocation type %d (%s)' % (t, sym.name))
            if sym['st_shndx'] == 'SHN_ABS':
                continue    # kernel symbol: absolute already
            # the kernel tells by the address where a pointer goes: one before
            # or past the end of its data must not look like the other kind
            v = sym['st_value'] + r['r_addend']
            if (v >= chip) != (f.get_section(sym['st_shndx']).name == '.chip'):
                sys.exit('pointer to %s + %d would be moved to the wrong memory' % (sym.name or f.get_section(sym['st_shndx']).name, r['r_addend']))
            rels.append(r['r_offset'])
    rels.sort()
    hdr = struct.pack('>4sIIII', b'SRPT', len(image), chip, entry, len(rels))
    hdr += b''.join(struct.pack('>I', x) for x in rels)
    open(out, 'wb').write(hdr + image)
    print('%s: image %d chip at %d relocs %d' % (out, len(image), chip, len(rels)))

if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2])
