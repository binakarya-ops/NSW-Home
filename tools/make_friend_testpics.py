# Makes the small pictures the --shot states of the friends pages use
# (friends-list-pic, friends-pic-bad...: ui_friends.inc, DebugFriends) and
# writes them as C++ byte arrays:
#   python tools/make_friend_testpics.py src/friends_testpics.inc [folder]
# With a folder, each picture is also left there as a file (pic_<name>.bin).
# Needs Pillow. Another version of Pillow may give other bytes for the same
# drawings; any pictures will do as long as the first two pass
# friends::PictureCheck.
import io, sys
from PIL import Image, ImageDraw

OUT = sys.argv[1]
S = sys.argv[2] if len(sys.argv) > 2 else None

def face(side, top, bottom, skin, hair, k):
    big = side * 4
    im = Image.new('RGB', (big, big))
    d = ImageDraw.Draw(im)
    for y in range(big):
        t = y / (big - 1)
        d.line([(0, y), (big, y)], fill=tuple(int(top[i] + (bottom[i] - top[i]) * t) for i in range(3)))
    u = big / 128.0
    # thin diagonal stripes in a corner and a fine ring: what shows whether the picture is sharp
    for i in range(0, 40, 6):
        d.line([(u * (4 + i), u * 4), (u * 4, u * (4 + i))], fill=(255, 255, 255), width=int(u * 1.2))
    d.ellipse([u * 20, u * 100, u * 108, u * 190], fill=hair)                    # shoulders
    d.ellipse([u * 36, u * 22, u * 92, u * 84], fill=hair)                       # hair
    d.ellipse([u * 40, u * 30, u * 88, u * 92], fill=skin)                       # face
    d.ellipse([u * 51, u * 52, u * 58, u * 60], fill=(30, 30, 40))               # eyes
    d.ellipse([u * 70, u * 52, u * 77, u * 60], fill=(30, 30, 40))
    d.arc([u * 52, u * 60, u * 76, u * 82], 20, 160, fill=(150, 40, 50), width=int(u * 2))
    if k:
        d.rectangle([u * 96, u * 8, u * 120, u * 32], outline=(255, 255, 255), width=int(u * 1.5))
        d.line([(u * 96, u * 8), (u * 120, u * 32)], fill=(255, 255, 255), width=int(u * 1.5))
    return im.resize((side, side), Image.LANCZOS)

# A game's icon as a friend's PC would send it: a made-up cover, 112 pixels.
def cover(side, sky, ground, sun, kind):
    big = side * 4
    im = Image.new('RGB', (big, big), sky)
    d = ImageDraw.Draw(im)
    u = big / 112.0
    d.ellipse([u * 66, u * 10, u * 100, u * 44], fill=sun)
    if kind == 0:
        # a road running to the horizon, with its centre line
        d.rectangle([0, u * 62, big, big], fill=ground)
        d.polygon([(u * 50, u * 62), (u * 62, u * 62), (u * 104, big), (u * 8, big)], fill=(60, 60, 70))
        for i in range(5):
            y = u * (66 + i * 10)
            d.line([(u * 56, y), (u * 56, y + u * 5)], fill=(255, 255, 255), width=int(u * (1 + i * 0.5)))
    else:
        # hills and a checked board
        d.pieslice([u * -30, u * 50, u * 70, u * 150], 180, 360, fill=ground)
        d.pieslice([u * 40, u * 60, u * 150, u * 170], 180, 360, fill=tuple(int(c * 0.8) for c in ground))
        for i in range(4):
            for k in range(4):
                if (i + k) % 2 == 0:
                    d.rectangle([u * (10 + i * 8), u * (10 + k * 8), u * (18 + i * 8), u * (18 + k * 8)], fill=(255, 255, 255))
    # a fine frame: what shows whether the picture is sharp, and where its edge is
    d.rectangle([u * 2, u * 2, big - u * 2, big - u * 2], outline=(255, 255, 255), width=int(u * 1))
    return im.resize((side, side), Image.LANCZOS)

def jpeg(im, q):
    b = io.BytesIO()
    im.save(b, 'JPEG', quality=q, subsampling=2, optimize=False, progressive=False)
    return b.getvalue()

a = jpeg(face(128, (255, 170, 60), (220, 60, 120), (250, 214, 180), (70, 40, 30), True), 72)
dd = jpeg(face(64, (60, 200, 190), (40, 90, 200), (236, 190, 150), (240, 220, 120), False), 70)
wide = jpeg(Image.new('RGB', (96, 64), (200, 40, 40)), 50)
large = jpeg(Image.new('RGB', (320, 320), (40, 160, 60)), 50)
png = io.BytesIO()
Image.new('RGB', (64, 64), (40, 60, 200)).save(png, 'PNG')
png = png.getvalue()
icon_a = jpeg(cover(112, (90, 170, 240), (60, 170, 80), (255, 230, 90), 0), 70)
icon_b = jpeg(cover(112, (250, 150, 90), (120, 70, 160), (255, 245, 200), 1), 70)

def arr(name, data):
    out = 'const unsigned char %s[%d] = {\n' % (name, len(data))
    for i in range(0, len(data), 24):
        out += '    ' + ','.join(str(x) for x in data[i:i + 24]) + ',\n'
    return out + '};\n'

for n, b in (('a', a), ('d', dd), ('wide', wide), ('large', large), ('png', png), ('icon_a', icon_a), ('icon_b', icon_b)):
    if S:
        open('%s/pic_%s.bin' % (S, n), 'wb').write(b)
    print(n, len(b), file=sys.stderr)

text = ('// Made-up pictures for the --shot states of the friends pages (ui_friends.inc,\n'
        '// DebugFriends): two small drawings as a friend\'s PC would send them, and\n'
        '// three things that must never be shown. Generated; not edited by hand.\n'
        '// kTestPicA: 128x128; kTestPicD: 64x64 (both baseline JPEG, colour at half\n'
        '// resolution, as friends::PictureCheck wants them).\n'
        '// kTestPicWide: a JPEG of 96x64 (not square); kTestPicLarge: a JPEG of 320x320\n'
        '// (larger than a friend\'s picture may be); kTestPicPng: a PNG.\n'
        '// kTestIconA, kTestIconB: two games\' icons, 112x112, as a friend\'s PC sends them.\n')
text += arr('kTestPicA', a) + arr('kTestPicD', dd) + arr('kTestPicWide', wide) + arr('kTestPicLarge', large) + arr('kTestPicPng', png) + arr('kTestIconA', icon_a) + arr('kTestIconB', icon_b)
open(OUT, 'w', newline='\n').write(text)
