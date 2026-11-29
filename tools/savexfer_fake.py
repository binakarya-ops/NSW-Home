# Made-up emulator folders for tools/savexfer_test.sh (issue #25: copying one game's save from one
# emulator profile to another). Nothing here reads or writes a real emulator's folder.
#   python tools/savexfer_fake.py ryuprofiles <Profiles.json> <id>=<name>...
#   python tools/savexfer_fake.py edenprofiles <data dir> <id>=<name>...
#   python tools/savexfer_fake.py ryusave <data dir> <save n> <title id> <user id> <text> [dup]
#       (dup: a second index entry for that game and profile, as a damaged index has)
#       a Ryujinx save: bis/user/save/<n>/{0,1}/save.bin (both the same), ExtraData0/1, and its
#       entry in the index bis/system/save/8000000000000000/0/imkvdb.arc (added or replaced)
#   python tools/savexfer_fake.py edensave <data dir> <title id> <user id> <text>
#       a yuzu-family save: nand/user/save/0000000000000000/<user, back to front>/<TITLE>/save.bin
#       and its .yuzu_save_size
#   python tools/savexfer_fake.py tree <folder>     every file below it: path, size, content hash
import base64, hashlib, json, os, struct, sys

def ryuprofiles(path, pairs):
    jpeg = base64.b64encode(b'\xff\xd8\xff\xd9').decode()
    ps = [a.split('=', 1) for a in pairs]
    os.makedirs(os.path.dirname(path), exist_ok=True)
    json.dump({'profiles': [{'user_id': i, 'name': n, 'account_state': 'Closed', 'online_play_state': 'Closed',
                             'last_modified_timestamp': 1700000000, 'image': jpeg} for i, n in ps],
               'last_opened': ps[0][0]}, open(path, 'w', encoding='utf-8'), indent=2)

def edenprofiles(d, pairs):
    p = os.path.join(d, 'nand', 'system', 'save', '8000000000000010', 'su', 'avators')
    os.makedirs(p, exist_ok=True)
    os.makedirs(os.path.join(d, 'config'), exist_ok=True)
    rec = lambda uid, name: bytes.fromhex(uid) * 2 + bytes(8) + name.encode().ljust(32, b'\0') + bytes(0x80)
    recs = b''.join(rec(*a.split('=', 1)) for a in pairs)
    open(os.path.join(p, 'profiles.dat'), 'wb').write(bytes(0x10) + recs + bytes((8 - len(pairs)) * 0xC8))

def ryu_user(uid):
    # The index and ExtraData keep the id as two 64-bit halves, each low byte first (emudata.cpp).
    b = bytes.fromhex(uid)
    return b[7::-1] + b[15:7:-1]

def ryusave(d, n, title, uid, text, dup=''):
    n = int(n, 16)
    save = os.path.join(d, 'bis', 'user', 'save', '%016x' % n)
    for sub in ('0', '1'):
        os.makedirs(os.path.join(save, sub), exist_ok=True)
        open(os.path.join(save, sub, 'save.bin'), 'w').write(text)
    extra = struct.pack('<Q', int(title, 16)) + ryu_user(uid) + struct.pack('<QBBH', 0, 1, 0, 0)
    extra = extra.ljust(0x58, bytes(1)) + struct.pack('<QQ', 0x300000, 0x80000)  # DataSize, JournalSize
    extra = extra.ljust(0x200, b'\0')
    for k in ('ExtraData0', 'ExtraData1'):
        open(os.path.join(save, k), 'wb').write(extra)
    idx_dir = os.path.join(d, 'bis', 'system', 'save', '8000000000000000', '0')
    os.makedirs(idx_dir, exist_ok=True)
    idx = os.path.join(idx_dir, 'imkvdb.arc')
    entries = []
    if os.path.exists(idx):
        data = open(idx, 'rb').read()
        count = struct.unpack_from('<I', data, 8)[0]
        at = 12
        for _ in range(count):
            key, val = data[at + 12:at + 12 + 0x40], data[at + 12 + 0x40:at + 12 + 0x80]
            entries.append((key, val))
            at += 12 + 0x80
    key = (struct.pack('<Q', int(title, 16)) + ryu_user(uid) + bytes(8) + bytes([1])).ljust(0x40, b'\0')
    val = bytearray(0x40)
    struct.pack_into('<Q', val, 0, n)
    val[0x18] = 1
    entries = [e for e in entries if dup or e[0] != key] + [(key, bytes(val))]
    out = b'IMKV' + bytes(4) + struct.pack('<I', len(entries))
    for k, v in entries:
        out += b'IMEN' + struct.pack('<II', 0x40, 0x40) + k + v
    open(idx, 'wb').write(out)

def edensave(d, title, uid, text):
    user = bytes.fromhex(uid)[::-1].hex().upper()
    p = os.path.join(d, 'nand', 'user', 'save', '0000000000000000', user, title.upper())
    os.makedirs(p, exist_ok=True)
    open(os.path.join(p, 'save.bin'), 'w').write(text)
    open(os.path.join(p, '.yuzu_save_size'), 'wb').write(struct.pack('<QQ', 0x400000, 0x100000))

def tree(d):
    for root, dirs, files in sorted(os.walk(d)):
        dirs.sort()
        for f in sorted(files):
            p = os.path.join(root, f)
            print(os.path.relpath(p, d).replace('\\', '/'), os.path.getsize(p), hashlib.sha1(open(p, 'rb').read()).hexdigest()[:12])

cmd, args = sys.argv[1], sys.argv[2:]
if cmd == 'ryuprofiles': ryuprofiles(args[0], args[1:])
elif cmd == 'edenprofiles': edenprofiles(args[0], args[1:])
elif cmd == 'ryusave': ryusave(*args)
elif cmd == 'edensave': edensave(*args)
elif cmd == 'tree': tree(args[0])
else: sys.exit('unknown command ' + cmd)
