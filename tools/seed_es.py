# Builds a Spanish data folder for offscreen comparisons with the console's
# own recordings (ref\sw2\rec_1129b_fixed.mkv): point NSWHOME_DATA at it and
# run --shot / --shotseq. Nothing in it is real or comes from Nintendo: the
# game files are empty stand-ins, the icons and user pictures are drawn here.
#   python tools/seed_es.py <out dir> [--style 1|2] [--light]
# What it holds:
#   config.json      menu in Spanish (EUes), Switch 2 style by default, dark
#                    theme, 24 h clock, set-up done, no emulator configured
#                    (so nothing of the machine's own emulators is picked up)
#   users            Zeik (current) and Rio, each with a drawn picture in avatars\
#   games\           five stand-in dumps, already in library.json (matched by
#                    size and time, so no keys are needed to read them)
#   icons\           a drawn 256x256 icon per game
#   played           play history: the row order is OoT, Cuphead, Pokemon,
#                    Zelda BotW, Fortnite, like the recording at 2:00
#   emudata\         an empty stand-in for %APPDATA%: also set
#                    NSWHOME_EMUDATA=<out dir>\emudata so no real emulator
#                    profile is read
# Friends need nothing here: an offscreen run simulates them (src/netplay.h).
import json
import os
import shutil
import sys

try:
    from PIL import Image, ImageDraw, ImageFont
except ImportError:  # plain colour files are still valid JPEGs only with Pillow
    sys.exit('seed_es.py needs Pillow (pip install pillow)')

USERS = [('5a45494b000000000000000000000001', 'Zeik', (230, 120, 40), '611896103873'),
         ('52494f00000000000000000000000002', 'Rio', (60, 140, 220), '482017559310')]
# title id, title, publisher, colour, hours played, minutes ago last played
GAMES = [('0100f00000a01000', 'The Legend of Zelda: Ocarina of Time', 'Nintendo', (40, 110, 70), 31, 5),
         ('0100f00000a02000', 'Cuphead', 'Studio MDHR', (235, 190, 30), 12, 60 * 26),
         ('0100f00000a03000', 'Pokémon Rojo Fuego', 'Nintendo', (215, 70, 50), 48, 60 * 24 * 3),
         ('0100f00000a04000', 'The Legend of Zelda: Breath of the Wild', 'Nintendo', (60, 150, 200), 120, 60 * 24 * 9),
         ('0100f00000a05000', 'Fortnite', 'Epic Games', (70, 40, 140), 3, 60 * 24 * 30)]


def font(size):
    for f in ['C:/Windows/Fonts/segoeuib.ttf', 'C:/Windows/Fonts/arialbd.ttf']:
        if os.path.exists(f):
            return ImageFont.truetype(f, size)
    return ImageFont.load_default()


def drawn(path, side, colour, text, circle):
    im = Image.new('RGB', (side, side), colour)
    d = ImageDraw.Draw(im)
    if circle:
        d.ellipse([side * 0.12, side * 0.12, side * 0.88, side * 0.88], fill=tuple(min(255, c + 60) for c in colour))
    f = font(side // (3 if len(text) <= 2 else 7))
    box = d.textbbox((0, 0), text, font=f)
    d.text(((side - (box[2] - box[0])) / 2 - box[0], (side - (box[3] - box[1])) / 2 - box[1]), text, fill='white', font=f)
    im.save(path, quality=92)


def iso(minutes_ago):
    import datetime
    t = datetime.datetime(2026, 11, 29, 12, 0, 0) - datetime.timedelta(minutes=minutes_ago)
    return t.strftime('%Y-%m-%dT%H:%M:%SZ')


def main():
    args = sys.argv[1:]
    if not args:
        sys.exit(__doc__ if __doc__ else 'usage: seed_es.py <out dir> [--style 1|2] [--light]')
    out = os.path.abspath(args[0])
    style = int(args[args.index('--style') + 1]) if '--style' in args else 2
    shutil.rmtree(out, ignore_errors=True)
    for d in ['avatars', 'icons', 'games', 'emudata']:
        os.makedirs(os.path.join(out, d))

    for uid, name, colour, _ in USERS:
        drawn(os.path.join(out, 'avatars', uid + '.jpg'), 256, colour, name[0], True)

    cache = {}
    played = {}
    for i, (tid, title, publisher, colour, hours, ago) in enumerate(GAMES):
        f = os.path.join(out, 'games', 'juego%d.nsp' % (i + 1))
        with open(f, 'wb') as h:
            h.write(b'\0' * (4096 + i))
        st = os.stat(f)
        filetime = st.st_mtime_ns // 100 + 116444736000000000
        cache[f.lower()] = {'size': st.st_size, 'mtime': str(filetime), 'titleId': tid, 'name': title,
                            'publisher': publisher, 'version': '1.0.0', 'error': '', 'v': 2,
                            'names': [[n, title, publisher] for n in range(16)], 'icons': list(range(16)),
                            'iconLang': 6}
        words = [w for w in title.replace(':', '').split() if w[0].isupper()]
        drawn(os.path.join(out, 'icons', tid + '.jpg'), 256, colour, ''.join(w[0] for w in words)[:4], False)
        played[USERS[0][0] + '/' + tid] = {'last': iso(ago), 'seconds': hours * 3600}
        if i % 2 == 0:
            played[USERS[1][0] + '/' + tid] = {'last': iso(ago + 90), 'seconds': hours * 1200}

    config = {
        'dark': '--light' not in args, 'clock24': True, 'sounds': True, 'swapAB': False, 'fullscreen': True,
        'identical': True, 'setupDone': True, 'friendsAsked': True, 'monitor': -1, 'captureKey': 'PrintScreen',
        'emuIdent': 1, 'menuStyle': style, 'defaultEmu': '', 'currentUser': 0,
        'users': [{'id': uid, 'name': name, 'friendCode': code} for uid, name, _, code in USERS],
        'title': '', 'ownFirmware': '', 'ownKeys': '', 'pcGames': [],
        'gameDirs': [os.path.join(out, 'games')], 'emulators': {}, 'emuInstalls': [], 'perGame': {},
        'console': {'system.language': 'EUes'}, 'played': played,
    }
    with open(os.path.join(out, 'config.json'), 'w', encoding='utf-8') as h:
        json.dump(config, h, ensure_ascii=False, indent=1)
    with open(os.path.join(out, 'library.json'), 'w', encoding='utf-8') as h:
        json.dump(cache, h, ensure_ascii=False, indent=1)
    print(out)


if __name__ == '__main__':
    main()
