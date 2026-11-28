# Builds a stand-in game dump for the title-language tests (tools/titles_test.sh): an NSP holding
# one control NCA whose NACP carries a different title and publisher per language, and one icon
# per language. Nothing of a real game or of real keys is in it: the header key is made up (it is
# written to <keys dir>/prod.keys, the only key the reader then needs) and the section is stored
# unencrypted.
#   make_fake_nsp.py <out.nsp> <keys dir> <title id hex> <lang>=<Title>|<Publisher>[|-] ...
# <lang> is the dump's number for a language, 0..15 (the order of NAMES below). A trailing "|-"
# leaves that language without an icon. Each icon is a 256x256 JPEG showing the language's name
# (plain colour when Pillow is missing), with the comment "ICON-<Language>" in it so that a test
# can tell which one was taken.
import io
import os
import struct
import sys

from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes

# AES-XTS wants two different halves.
HEADER_KEY = bytes(range(32))
NAMES = ["AmericanEnglish", "BritishEnglish", "Japanese", "French", "German", "LatinAmericanSpanish", "Spanish",
         "CanadianFrench", "Italian", "Dutch", "Portuguese", "Russian", "Korean", "TraditionalChinese",
         "SimplifiedChinese", "BrazilianPortuguese"]
COLOURS = [(40, 90, 200), (30, 60, 140), (200, 40, 60), (60, 140, 220), (60, 60, 60), (230, 140, 30), (200, 160, 20),
           (90, 160, 230), (40, 150, 80), (240, 120, 40), (30, 120, 60), (120, 50, 160), (20, 110, 130), (170, 30, 40),
           (210, 60, 30), (50, 170, 70)]


def icon(idx, tid):
    mark = ('ICON-' + NAMES[idx]).encode()
    comment = b'\xff\xfe' + struct.pack('>H', len(mark) + 2) + mark
    try:
        from PIL import Image, ImageDraw, ImageFont
    except ImportError:
        return b'\xff\xd8' + comment + b'\xff\xd9'
    img = Image.new('RGB', (256, 256), COLOURS[idx])
    draw = ImageDraw.Draw(img)
    draw.rectangle([16, 16, 239, 239], outline=(255, 255, 255), width=6)
    try:
        font = ImageFont.truetype('arialbd.ttf', 30)
    except OSError:
        font = ImageFont.load_default()
    # The name on two or three lines, split at its capitals.
    parts, cur = [], ''
    for ch in NAMES[idx]:
        if ch.isupper() and cur:
            parts.append(cur)
            cur = ''
        cur += ch
    parts.append(cur)
    y = 128 - 20 * len(parts) - 20
    for p in parts + ['%04X' % (tid >> 16 & 0xFFFF)]:
        draw.text((128, y + 20), p, fill=(255, 255, 255), font=font, anchor='mm')
        y += 40
    out = io.BytesIO()
    img.save(out, 'JPEG', quality=85)
    jpeg = out.getvalue()
    return jpeg[:2] + comment + jpeg[2:]


def xts(data, first_sector):
    out = b''
    for s in range(len(data) // 0x200):
        tweak = bytes(8) + struct.pack('>Q', first_sector + s)
        enc = Cipher(algorithms.AES(HEADER_KEY), modes.XTS(tweak)).encryptor()
        out += enc.update(data[s * 0x200:(s + 1) * 0x200]) + enc.finalize()
    return out


def control_nca(tid, titles):
    """The control NCA of a game: `titles` are the <lang>=<Title>|<Publisher>[|-] arguments."""
    nacp = bytearray(0x4000)
    icons = []
    for arg in titles:
        idx, text = arg.split('=', 1)
        idx = int(idx)
        fields = text.split('|')
        t, p = fields[0].encode('utf-8'), fields[1].encode('utf-8')
        nacp[idx * 0x300:idx * 0x300 + len(t)] = t
        nacp[idx * 0x300 + 0x200:idx * 0x300 + 0x200 + len(p)] = p
        if len(fields) < 3 or fields[2] != '-':
            icons.append(('icon_%s.dat' % NAMES[idx], icon(idx, tid)))
    nacp[0x3060:0x3065] = b'1.0.0'

    # RomFS: a file table the reader walks (one flat directory), then the files.
    files = [('control.nacp', bytes(nacp))] + icons
    meta, data = b'', b''
    for name, body in files:
        n = name.encode()
        meta += struct.pack('<IIQQII', 0, 0xFFFFFFFF, len(data), len(body), 0xFFFFFFFF, len(n)) + n + bytes(-len(n) % 4)
        data += body + bytes(-len(body) % 16)
    romfs = bytearray(0x50)
    struct.pack_into('<Q', romfs, 0, 0x50)
    struct.pack_into('<QQQ', romfs, 0x38, 0x50, len(meta), 0x50 + len(meta))
    romfs = bytes(romfs) + meta + data
    romfs += bytes(-len(romfs) % 0x200)

    # NCA3 header: content type control, one section (RomFS, no encryption), encrypted with the
    # made-up header key.
    h = bytearray(0xc00)
    h[0x200:0x204] = b'NCA3'
    h[0x205] = 2
    struct.pack_into('<Q', h, 0x210, tid)
    struct.pack_into('<II', h, 0x240, 6, 6 + len(romfs) // 0x200)
    fh = 0x400
    h[fh + 2], h[fh + 3], h[fh + 4] = 0, 3, 1
    h[fh + 8:fh + 12] = b'IVFC'
    struct.pack_into('<I', h, fh + 0x14, 2)
    struct.pack_into('<QQ', h, fh + 0x18, 0, len(romfs))
    return xts(bytes(h[:0x400]), 0) + xts(bytes(h[0x400:]), 2) + romfs


def write_keys(keys):
    os.makedirs(keys, exist_ok=True)
    with open(os.path.join(keys, 'prod.keys'), 'w') as f:
        f.write('header_key = ' + HEADER_KEY.hex() + '\n')


def main():
    out, keys, tid = sys.argv[1], sys.argv[2], int(sys.argv[3], 16)
    nca = control_nca(tid, sys.argv[4:])
    name = b'00000000000000000000000000000001.nca\0'
    name += bytes(-len(name) % 16)
    pfs = b'PFS0' + struct.pack('<III', 1, len(name), 0) + struct.pack('<QQII', 0, len(nca), 0, 0) + name + nca
    if os.path.dirname(out):
        os.makedirs(os.path.dirname(out), exist_ok=True)
    with open(out, 'wb') as f:
        f.write(pfs)
    write_keys(keys)


if __name__ == '__main__':
    main()
