"""Pre-renders kernel message bitmaps (1 bitplane, 160x12, shown at twice the size) into build/gen/kmsg.h."""
import sys, os
from PIL import Image, ImageDraw, ImageFont
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gfxconv

def render(text, h=12):
    font = ImageFont.load_default()
    im = Image.new('1', (160, h), 0)
    d = ImageDraw.Draw(im)
    w = d.textlength(text, font=font)
    assert w <= 160, text
    d.text(((160 - w) // 2, 0), text, fill=1, font=font)
    rows = [[im.getpixel((x, y)) for x in range(160)] for y in range(h)]
    return gfxconv.planes(rows, 1, width=160)[0]

out = sys.argv[1]
H = gfxconv.Header('kmsg.h')
H.array('kmsg', b''.join(bytes(render(t)) for t in (
    'NEEDS 1 MB CHIP RAM',
    'PLEASE INSERT DISK 1',
    'PLEASE INSERT DISK 2',
    'WRONG VERSION OF DISK 2')))
H.define('KMSG_H', 24)
H.write(out)
