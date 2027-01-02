#!/usr/bin/env python3
"""The edges beside the 4:3 pictures of loading, out of whole wide pictures: loading_edges.py [--sides] LOADSC0.png ...

Each is 16:9 in any size (1920 x 1088 is the screen of the Vita, twice), with the picture of the PS2 in the middle or nothing there. Only the sides are
taken: 117 of 960 pixels on the left and on the right, and when the middle is empty also up to 30 more that reach over the picture, with their alpha.
--sides: never those, for pictures that have a strip of the original there. What lies in vita/loading was made that way: nothing of the game's own is in it.
Goes to vita/loading/loadsc0.png, 294 x 544, left edge beside right edge; build.py packs all that lie there. src/fakersl/LoadingEdges.cpp draws them.
Without this program: the whole picture as ux0:data/reVCS/loading/loadsc0.png on the Vita is taken as it is.
Needs Pillow."""
import pathlib, sys
from PIL import Image

WIDE, HIGH, SIDE, OVER = 960, 544, 117, 30


def edges(picture, sides):
    wide = picture.convert('RGBA')
    empty = wide.getpixel((wide.width // 2, wide.height // 2))[3] < 128
    small = wide.convert('RGBa').resize((WIDE, HIGH), Image.BOX).convert('RGBA')  # RGBa: colours count by their alpha
    out = Image.new('RGBA', (2 * (SIDE + OVER), HIGH), (0, 0, 0, 0))
    over = OVER if empty and not sides else 0
    out.paste(small.crop((0, 0, SIDE + over, HIGH)), (0, 0))
    out.paste(small.crop((WIDE - SIDE - over, 0, WIDE, HIGH)), (SIDE + 2 * OVER - over, 0))
    return out


def main():
    folder = pathlib.Path(__file__).resolve().parent / 'loading'
    folder.mkdir(exist_ok=True)
    sides = '--sides' in sys.argv
    for name in map(pathlib.Path, [a for a in sys.argv[1:] if a != '--sides']):
        picture = Image.open(name)
        if abs(picture.width / picture.height - 16 / 9) > 0.03:
            sys.exit('%s is %d x %d, not 16:9' % (name, *picture.size))
        file = folder / (name.stem.lower() + '.png')
        edges(picture, sides).save(file, optimize=True)
        print(file, file.stat().st_size)


if __name__ == '__main__':
    main()
