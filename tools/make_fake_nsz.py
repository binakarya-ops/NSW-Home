# Builds stand-in dumps for the tests of compressed dumps (tools/nsz_test.sh): plain ones (.nsp),
# compressed ones (.nsz, .xcz) and damaged ones. Nothing of a real game or of real keys is in
# them: the header key is the made-up one of tools/make_fake_nsp.py (written to <keys
# dir>/prod.keys), the sections are stored unencrypted, the "program" is filler and the key in an
# .ncz's section table is a made-up constant.
#   make_fake_nsz.py <out folder> <keys dir> [fuzz count]
# Writes, below <out folder>:
#   good/     dumps that read: plain, compressed in each way, as a card image (.xcz), an update
#   both/     one game as .nsp and as .nsz
#   bad/      damaged and hostile ones (cut short, sizes past the end, zero and huge counts, an
#             .ncz where a plain NCA is expected)
#   fuzz/     [fuzz count] copies of a good .nsz and of a good .xcz with bytes of their tables
#             changed at random (seeded: the same files every time)
#   expect.txt  what tools/nsz_test.cpp must print for good/, both/ and bad/
#
# What a compressed dump is (nsz, docs/formats.md, nsz/SolidCompressor.py, BlockCompressor.py):
# the same PFS0 (.nsz) or card image (.xcz), in which the big NCAs (program, data) are stored as
# <id>.ncz: the NCA's first 0x4000 bytes as they were, "NCZSECTN" + count + count 0x40-byte
# section records, then either "NCZBLOCK" + a table of blocks (each its own zstd frame) or one
# zstd stream ("solid"). The metadata and control NCAs stay plain.
import os
import random
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from make_fake_nsp import control_nca, write_keys, xts  # noqa: E402

APP, PATCH, ADDON = 0x80, 0x81, 0x82
PROGRAM, META, CONTROL, DATA = 0, 1, 2, 4      # an NCA header's content type
C_PROGRAM, C_DATA, C_CONTROL = 1, 2, 3          # a metadata record's content type


def nca(content_type, tid, fs_type, hash_type, body, superblock=b'', gen=0):
    """An NCA3 with one unencrypted section; its header encrypted with the made-up header key.
    gen: a key generation the keys file has no key for, the section marked encrypted with it."""
    body += bytes(-len(body) % 0x200)
    h = bytearray(0xc00)
    h[0x200:0x204] = b'NCA3'
    h[0x205] = content_type
    struct.pack_into('<Q', h, 0x210, tid)
    struct.pack_into('<II', h, 0x240, 6, 6 + len(body) // 0x200)
    fh = 0x400
    h[fh + 2], h[fh + 3], h[fh + 4] = fs_type, hash_type, 3 if gen else 1
    if gen:
        h[0x220] = gen
    h[fh + 8:fh + 8 + len(superblock)] = superblock
    return xts(bytes(h[:0x400]), 0) + xts(bytes(h[0x400:]), 2) + body


def pfs0(entries):
    names, table, data = b'', b'', b''
    for name, body in entries:
        table += struct.pack('<QQII', len(data), len(body), len(names), 0)
        names += name.encode() + b'\0'
        data += body
    names += bytes(-len(names) % 16)
    return b'PFS0' + struct.pack('<III', len(entries), len(names), 0) + table + names + data


def hfs0(entries):
    names, table, data = b'', b'', b''
    for name, body in entries:
        table += struct.pack('<QQIIQ', len(data), len(body), len(names), 0, 0) + bytes(32)
        names += name.encode() + b'\0'
        data += body
    names += bytes(-len(names) % 16)
    return b'HFS0' + struct.pack('<III', len(entries), len(names), 0) + table + names + data


def card(entries):
    """A card image as nsz writes an .xcz: the card header, the root partition at 0xF000."""
    head = bytearray(0xf000)
    head[0x100:0x104] = b'HEAD'
    struct.pack_into('<Q', head, 0x130, 0xf000)
    return bytes(head) + hfs0([('update', hfs0([])), ('normal', hfs0([])), ('secure', hfs0(entries))])


def meta_nca(kind, tid, version, records, app=0, gen=0):
    """The metadata NCA: a PFS0 section holding <...>.cnmt. `records`: (NCA id hex, type)."""
    ext = struct.pack('<QQ', app if kind != APP else tid + 0x800, 0)
    c = struct.pack('<QIBBHHHI', tid, version, kind, 0, len(ext), len(records), 0, 0) + bytes(8) + ext
    assert len(c) == 0x20 + len(ext)
    for nca_id, ctype in records:
        c += bytes(0x20) + bytes.fromhex(nca_id) + bytes(6) + bytes([ctype, 0])
    image = pfs0([('Application_%016x.cnmt' % tid, c)])
    sb = bytearray(0x50)                      # HierarchicalSha256: where the PFS0 is in the section
    struct.pack_into('<QQ', sb, 0x38, 0, len(image))
    return nca(META, tid, 1, 2, image, bytes(sb), gen)


def program_nca(tid, size=0x9000, gen=0):
    filler = bytes((i * 7 + 3) & 0xff for i in range(size))
    return nca(PROGRAM, tid, 0, 3, filler, gen=gen)


def zstd_stored(data):
    """A zstd frame whose blocks are stored as they are (no compressor needed to write it)."""
    out = b'\x28\xb5\x2f\xfd' + bytes([0xa0]) + struct.pack('<I', len(data))
    chunks = [data[i:i + 0x10000] for i in range(0, len(data), 0x10000)] or [b'']
    for i, ch in enumerate(chunks):
        out += struct.pack('<I', (len(ch) << 3) | (1 if i == len(chunks) - 1 else 0))[:3] + ch
    return out


def ncz(plain, how='solid', count=1, magic=b'NCZSECTN'):
    """The .ncz of an NCA. how: 'solid', 'block', or 'none' (nothing after the section table)."""
    rest = plain[0x4000:]
    out = plain[:0x4000] + magic + struct.pack('<Q', count)
    for _ in range(min(count, 4)):
        # offset, size, crypto type (3: CTR), padding, the section's key and counter (made up)
        out += struct.pack('<QQQQ', 0x4000, len(rest), 3, 0) + b'\x11' * 16 + bytes(16)
    if how == 'block':
        exp = 14
        blocks = [rest[i:i + (1 << exp)] for i in range(0, len(rest), 1 << exp)]
        out += b'NCZBLOCK' + bytes([2, 1, 0, exp]) + struct.pack('<IQ', len(blocks), len(rest))
        out += b''.join(struct.pack('<I', len(b)) for b in blocks) + b''.join(blocks)  # stored plain
    elif how == 'solid':
        out += zstd_stored(rest)
    return out


CID, PID, MID = '0c' * 16, '0a' * 16, '0e' * 16


def game(tid, titles, how=None, control_packed=False, with_meta=True):
    """The entries of a game's dump. how: None plain, 'solid' / 'block' compressed program."""
    control = control_nca(tid, titles)
    program = program_nca(tid)
    entries = []
    if with_meta:
        entries.append((MID + '.cnmt.nca', meta_nca(APP, tid, 0, [(PID, C_PROGRAM), (CID, C_CONTROL)])))
    entries.append((PID + '.ncz', ncz(program, how)) if how else (PID + '.nca', program))
    entries.append((CID + '.ncz', ncz(control + bytes(0x4000), 'solid')) if control_packed else (CID + '.nca', control))
    return entries


def update(app, version, titles, how):
    tid = app + 0x800
    return [(MID + '.cnmt.nca', meta_nca(PATCH, tid, version, [(PID, C_PROGRAM), (CID, C_CONTROL)], app)),
            (PID + '.ncz', ncz(program_nca(app), how)),
            (CID + '.nca', control_nca(app, titles))]


def dlc(app, index, how):
    tid = app + 0x1000 + index
    data = nca(DATA, tid, 0, 3, bytes(0x9000))
    return [(MID + '.cnmt.nca', meta_nca(ADDON, tid, 0, [(PID, C_DATA)], app)), (PID + '.ncz', ncz(data, how))]


def put(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'wb') as f:
        f.write(data)


def patch(data, offset, new):
    return data[:offset] + new + data[offset + len(new):]


def main():
    out, keys = sys.argv[1], sys.argv[2]
    fuzz = int(sys.argv[3]) if len(sys.argv) > 3 else 0
    write_keys(keys)
    expect = []  # folder/file | what ReadTitle gives | compression (PackedKind)

    def add(folder, name, data, read, packed):
        put(os.path.join(out, folder, name), data)
        expect.append('%s/%s | %s | %d' % (folder, name, read, packed))

    def ok(tid, name, version='1.0.0', packed=0):
        return 'ok %016x "%s" %s packed %d' % (tid, name, version, packed)

    A, B, C, D, E, F, G = (0x0100f00000010000 + (i << 16) for i in range(7))
    t = lambda n: ['0=%s|Pub %s' % (n, n), '6=%s ES|Pub %s' % (n, n)]  # noqa: E731

    # ---- good
    add('good', 'plain.nsp', pfs0(game(A, t('Plain'))), ok(A, 'Plain'), 0)
    add('good', 'solid.nsz', pfs0(game(B, t('Solid'), 'solid')), ok(B, 'Solid', packed=2), 2)
    add('good', 'block.NSZ', pfs0(game(C, t('Block'), 'block')), ok(C, 'Block', packed=1), 1)
    add('good', 'card.xcz', card(game(D, t('Card'), 'block')), ok(D, 'Card', packed=1), 1)
    add('good', 'pfs-shaped.xcz', pfs0(game(E, t('Shaped'), 'solid')), ok(E, 'Shaped', packed=2), 2)
    # no metadata NCA in it: the control NCA is found by looking at the headers
    add('good', 'no-meta.nsz', pfs0(game(F, t('NoMeta'), 'solid', with_meta=False)), ok(F, 'NoMeta', packed=2), 2)
    # the extension says compressed, nothing in it is
    add('good', 'not-packed.nsz', pfs0(game(G, t('NotPacked'))), ok(G, 'NotPacked'), 0)
    # an .nsp that holds an .ncz all the same
    add('good', 'misnamed.nsp', pfs0(game(G + 0x10000, t('Misnamed'), 'block')), ok(G + 0x10000, 'Misnamed', packed=1), 1)
    # an update and a DLC of game A, compressed: not games of their own
    add('good', 'plain [UPD].nsz', pfs0(update(A, 0x10000, t('Plain'), 'solid')), ok(A, 'Plain', packed=2), 2)
    add('good', 'plain [DLC].nsz', pfs0(dlc(A, 1, 'block')), 'ok %016x "" - packed 1' % (A + 0x1001), 1)

    # ---- the other way round (for an emulator that opens one kind only): the update by blocks,
    # the DLC as one stream
    add('kinds', 'other [UPD].nsz', pfs0(update(A, 0x20000, t('Plain'), 'block')), ok(A, 'Plain', packed=1), 1)
    add('kinds', 'other [DLC].nsz', pfs0(dlc(A, 2, 'solid')), 'ok %016x "" - packed 2' % (A + 0x1002), 2)

    # ---- issue #30: an update of game A whose keys are of a newer generation than the keys
    # file has (as Mario Kart 8 Deluxe 3.0.5 with older keys): only its ticket's name and its NCA
    # headers can be read. It is still an update, no game of its own. (Not in expect.txt.)
    tid = A + 0x800
    put(os.path.join(out, 'locked', 'Plain v3.0.5.nsp'),
        pfs0([(MID + '.cnmt.nca', meta_nca(PATCH, tid, 0x30000, [(PID, C_PROGRAM), (CID, C_CONTROL)], A, gen=0x20)),
              (PID + '.nca', program_nca(A, gen=0x20)),
              ('%016x%016x.tik' % (tid, 0x20), bytes(0x2c0))]))

    # ---- one game twice
    H = 0x0100f000000a0000
    add('both', 'twice (a).nsz', pfs0(game(H, t('Twice'), 'solid')), ok(H, 'Twice', packed=2), 2)
    add('both', 'twice (b).nsp', pfs0(game(H, t('Twice'))), ok(H, 'Twice'), 0)

    # ---- damaged
    X = 0x0100f000000b0000
    good = pfs0(game(X, t('Bad'), 'solid'))
    entries = game(X, t('Bad'), 'solid')
    # where the .ncz entry (the second) begins in the file
    names_size = struct.unpack_from('<I', good, 8)[0]
    data_start = 0x10 + 0x18 * len(entries) + names_size
    ncz_at = data_start + struct.unpack_from('<Q', good, 0x10 + 0x18)[0]
    # (the control NCA comes last in the file: a file cut inside the .ncz has lost it)
    add('bad', 'cut-in-ncz.nsz', good[:ncz_at + 0x4004], 'BAD_FORMAT', 1)
    add('bad', 'cut-in-table.nsz', good[:0x30], 'BAD_FORMAT', 0)
    add('bad', 'empty.nsz', b'', 'BAD_FORMAT', 0)
    add('bad', 'four-bytes.xcz', b'PFS0', 'BAD_FORMAT', 0)
    add('bad', 'not-a-dump.nsz', bytes(range(256)) * 64, 'BAD_FORMAT', 0)
    # the .ncz entry says it is 16 EiB long / begins far past the end
    add('bad', 'size-past-end.nsz', patch(good, 0x10 + 0x18 + 8, struct.pack('<Q', 0xffffffffffffffff)), 'BAD_FORMAT', 1)
    add('bad', 'offset-past-end.nsz', patch(good, 0x10 + 0x18, struct.pack('<Q', 0x7fffffffffffffff)), 'BAD_FORMAT', 1)
    add('bad', 'offset-wraps.nsz', patch(good, 0x10 + 0x18, struct.pack('<Q', 0xfffffffffffffff0)), 'BAD_FORMAT', 0)
    # the container's own counts
    add('bad', 'no-entries.nsz', patch(good, 4, struct.pack('<I', 0)), 'NO_CONTROL_NCA', 0)
    add('bad', 'huge-entry-count.nsz', patch(good, 4, struct.pack('<I', 0xffffffff)), 'BAD_FORMAT', 0)
    add('bad', 'huge-names.nsz', patch(good, 8, struct.pack('<I', 0xfffffff0)), 'BAD_FORMAT', 0)
    # the .ncz's section count: none, more than the entry can hold, and one that wraps 64 bits
    for name, count in (('zero', 0), ('huge', 0x0fffffffffffffff), ('wrapping', 0x0400000000000000), ('too-many', 0x400)):
        add('bad', 'sections-%s.nsz' % name, patch(good, ncz_at + 0x4008, struct.pack('<Q', count)), ok(X, 'Bad', packed=1), 1)
    add('bad', 'sections-no-magic.nsz', patch(good, ncz_at + 0x4000, b'XXXXXXXX'), ok(X, 'Bad', packed=1), 1)
    # an .ncz too short to have a section table, and one that ends right after it
    add('bad', 'ncz-short.nsz', pfs0([(PID + '.ncz', bytes(0x100))] + game(X, t('Bad'))[2:]), ok(X, 'Bad', packed=1), 1)
    add('bad', 'ncz-ends-at-table.nsz', pfs0([(PID + '.ncz', ncz(program_nca(X), 'none'))] + game(X, t('Bad'))[2:]),
        ok(X, 'Bad', packed=1), 1)
    add('bad', 'ncz-unknown-stream.nsz', pfs0([(PID + '.ncz', ncz(program_nca(X), 'none') + b'\0' * 64)] + game(X, t('Bad'))[2:]),
        ok(X, 'Bad', packed=1), 1)
    # the control NCA is compressed too (no tool writes that): the game keeps its id, from its
    # metadata, and has no title; without metadata there is nothing to go by
    add('bad', 'control-packed.nsz', pfs0(game(X, t('Bad'), 'solid', control_packed=True)), 'ok %016x "" - packed 2' % X, 2)
    add('bad', 'control-packed-no-meta.nsz', pfs0(game(X, t('Bad'), 'solid', control_packed=True, with_meta=False)),
        'NO_CONTROL_NCA', 2)
    # an .ncz under the name of the plain control NCA: its header reads, its section is not there
    lying = game(X, t('Bad'), 'solid')
    lying[2] = (CID + '.nca', ncz(lying[2][1] + bytes(0x4000), 'solid')[:0x4100])
    add('bad', 'ncz-named-nca.nsz', pfs0(lying), 'ok %016x "" - packed 2' % X, 2)
    # the same in a plain dump: not read, as it never was
    lying[1] = (PID + '.nca', program_nca(X))
    add('bad', 'ncz-named-nca.nsp', pfs0(lying), 'BAD_NCA', 0)
    # a card image whose partitions point past the end, and one cut in the header
    c = card(game(X, t('Bad'), 'block'))
    add('bad', 'card-root-past-end.xcz', patch(c, 0x130, struct.pack('<Q', 0x7fffffffffffff00)), 'BAD_FORMAT', 0)
    add('bad', 'card-cut.xcz', c[:0xf020], 'BAD_FORMAT', 0)
    add('bad', 'card-secure-past-end.xcz', patch(c, 0xf010 + 0x40 * 2, struct.pack('<Q', 0x7ffffffffffff000)), 'BAD_FORMAT', 0)

    with open(os.path.join(out, 'expect.txt'), 'w', encoding='utf-8', newline='\n') as f:
        f.write('\n'.join(sorted(expect)) + '\n')

    # ---- fuzz: the tables of a good file, a few bytes changed
    rng = random.Random(20261128)
    seeds = [('nsz', good, [(0, data_start), (ncz_at + 0x4000, 0x80)]),
             ('xcz', c, [(0x100, 0x100), (0xf000, 0x400), (len(c) - len(hfs0(game(X, t('Bad'), 'block'))), 0x200)])]
    for i in range(fuzz):
        ext, base, zones = seeds[i % 2]
        b = bytearray(base)
        for _ in range(rng.randint(1, 4)):
            start, length = zones[rng.randrange(len(zones))]
            at = start + rng.randrange(length)
            for k in range(rng.choice((1, 1, 4, 8))):
                if at + k < len(b):
                    b[at + k] = rng.choice((0, 0xff, 0x7f, 0x80, rng.randrange(256)))
        if rng.random() < 0.15:
            b = b[:rng.randrange(len(b))]
        put(os.path.join(out, 'fuzz', 'f%04d.%s' % (i, ext)), bytes(b))


if __name__ == '__main__':
    main()
