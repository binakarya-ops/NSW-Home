#!/usr/bin/env python3
# Writes made-up .nup and .nx files for tools/nupnx_test.sh: the two containers of decrypted
# dumps that src/nupnx.cpp reads. Each file is laid out as its specification says, every part of
# it (NUP: superblock, table of contents with folders and files, extents, metadata blocks; NX:
# both header pages, data blocks, Media, Catalog, Manifest, block index, integrity table,
# snapshot identities), with filler for a program. Nothing of a real game is in any of them.
#
#   make_fake_nupnx.py <out folder> [<how many damaged files> [<seed>]]
#
#   good/    readable files: all the metadata, only a NACP, nothing but an id, the packer's
#            numbering fault, titles and icons per language, a game with updates and DLC, an
#            update alone, a header page damaged, an edited file with two generations...
#   bad/     damaged and hostile ones, each for one check of the reader
#   names/   the wrong content under the right name, and the reverse
#   dup/     a game of the first console as each container, for the checks of a game that is
#            in the folders in several forms
#   fuzz/    files with random damage; half of them with their hashes put right again, so
#            that what lies behind the hashes is reached
#   expect.txt  what tools/nupnx_test.cpp must print for good/, bad/ and names/, read as a
#            menu in Spanish ("es"), in Japanese ("ja") and in Italian ("it") would
#
# The NUP layout is that of github.com/a55uka/nup SPEC.md (1.0-draft); the NX one that of
# github.com/fab918/nxformat docs/SPEC.md (release 1.0.4, header version (0,2)).
import hashlib
import io
import os
import random
import struct
import sys
import zlib

from PIL import Image, ImageDraw, ImageFont


def sha(b):
    return hashlib.sha256(bytes(b)).digest()


def al(n, a):
    return (n + a - 1) // a * a


_CRC = []
for _i in range(256):
    _c = _i
    for _ in range(8):
        _c = (_c >> 1) ^ 0x82f63b78 if _c & 1 else _c >> 1
    _CRC.append(_c)


def crc32c(b):
    c = 0xffffffff
    for x in bytes(b):
        c = _CRC[(c ^ x) & 0xff] ^ (c >> 8)
    return c ^ 0xffffffff


assert crc32c(b'123456789') == 0xe3069283


def zstd_stored(data):
    """A zstd frame whose blocks are stored as they are, with the content size in its header."""
    out = b'\x28\xb5\x2f\xfd' + bytes([0xa0]) + struct.pack('<I', len(data))
    chunks = [data[i:i + 0x10000] for i in range(0, len(data), 0x10000)] or [b'']
    for i, ch in enumerate(chunks):
        out += struct.pack('<I', (len(ch) << 3) | (1 if i == len(chunks) - 1 else 0))[:3] + ch
    return out


# ---------------------------------------------------------------- pictures

def picture(label, kind='jpeg', colour=(40, 90, 200), side=256, lines=None, claim=None):
    """An icon with `lines` drawn on it and the mark "ICON-<label>" inside the file (a JPEG
    comment, a PNG text chunk), which the test reads back. `claim`: a size to lie about."""
    img = Image.new('RGB', (side, side), colour)
    draw = ImageDraw.Draw(img)
    edge = max(2, side // 40)
    draw.rectangle([side // 16, side // 16, side - side // 16 - 1, side - side // 16 - 1], outline=(255, 255, 255), width=edge)
    try:
        font = ImageFont.truetype('arialbd.ttf', max(8, side // 8))
    except OSError:
        font = ImageFont.load_default()
    lines = lines or [label]
    y = side // 2 - (len(lines) - 1) * side // 12
    for text in lines:
        draw.text((side // 2, y), text, fill=(255, 255, 255), font=font, anchor='mm')
        y += side // 6
    mark = ('ICON-' + label).encode()
    out = io.BytesIO()
    if kind == 'jpeg':
        img.save(out, 'JPEG', quality=85)
        b = out.getvalue()
        return b[:2] + b'\xff\xfe' + struct.pack('>H', len(mark) + 2) + mark + b[2:]
    img.save(out, 'PNG')
    b = bytearray(out.getvalue())
    if claim:
        b[16:24] = struct.pack('>II', *claim)
        b[29:33] = struct.pack('>I', zlib.crc32(bytes(b[12:29])))
    body = b'tEXt' + b'Comment\0' + mark
    chunk = struct.pack('>I', len(body) - 4) + body + struct.pack('>I', zlib.crc32(body))
    return bytes(b[:33]) + chunk + bytes(b[33:])


# The sixteen languages in the order a NACP stores them.
NACP_ORDER = ['en-us', 'en-gb', 'ja', 'fr', 'de', 'es-419', 'es', 'it', 'nl', 'fr-ca', 'pt', 'ru', 'ko', 'zh-hant', 'zh-hans', 'pt-br']


def nacp(titles, version):
    """titles: {tag: (title, publisher)}."""
    b = bytearray(0x4000)
    for tag, (title, publisher) in titles.items():
        k = NACP_ORDER.index(tag)
        t, p = title.encode(), publisher.encode()
        b[k * 0x300:k * 0x300 + len(t)] = t
        b[k * 0x300 + 0x200:k * 0x300 + 0x200 + len(p)] = p
    v = version.encode()
    b[0x3060:0x3060 + len(v)] = v
    return bytes(b)


NPDM = b'META' + bytes(0x7c)  # stands in for a main.npdm: never read

# ---------------------------------------------------------------- NUP

NPDM_T, NACP_T, ICON_T, VERSION_T, NAME_T, PUBLISHER_T, BUILD_T, SOURCE_T, TITLES_T, ICONS_T = range(1, 11)
BASE, UPDATE, ADDON = 0, 1, 2


def tlv(kind, payload):
    return struct.pack('<HHI', kind, 0, len(payload)) + payload


def localized(items):
    """§5.1: tag length, tag, data length, data."""
    out = b''
    for tag, data in items:
        if isinstance(data, str):
            data = data.encode()
        out += bytes([len(tag)]) + tag.encode() + struct.pack('<I', len(data)) + data
    return out


def text(s):
    return s.encode()


class Nup:
    """The bytes of a .nup and where its parts are."""

    def __init__(self, packages, shift=False, raw_meta=None):
        # packages: dicts with kind, tid, version, flags, meta (a list of (type, payload) or
        # None), zstd (its file stored as a zstd frame). raw_meta: {package index: bytes}.
        pool = bytearray()
        interned = {}

        def name(s):
            b = s.encode()
            if b not in interned:
                interned[b] = len(pool)
                pool.extend(b)
            return interned[b], len(b)

        count = len(packages)
        dir_count, file_count = count * 2, count
        # Per package: a root folder holding "romfs", which holds one file.
        dirs, files, children = [], [], []
        for i in range(count):
            dirs.append((name(''), [i * 2 + 1]))
            dirs.append((name('romfs'), [dir_count + i]))
        blobs = []
        for i, p in enumerate(packages):
            content = ('NUP made-up file of package %d\n' % i).encode() * 40
            stored = zstd_stored(content) if p.get('zstd') else content
            blobs.append((content, stored, 1 if p.get('zstd') else 0))
        metas = []
        for i, p in enumerate(packages):
            if raw_meta and i in raw_meta:
                metas.append(raw_meta[i])
            elif p.get('meta') is None:
                metas.append(b'')
            else:
                metas.append(b''.join(tlv(k - (1 if shift else 0), v) for k, v in p['meta']))

        child_slots = sum(len(d[1]) for d in dirs)
        name('hello.bin')
        toc_size = 0x30 + count * 0x40 + dir_count * 0x18 + file_count * 0x50 + child_slots * 4 + len(pool)
        self.toc = (0x80, toc_size)
        blob_offset = al(0x80 + toc_size, 16)
        at = blob_offset
        extents = []
        for content, stored, codec in blobs:
            at = al(at, 16)
            extents.append(at)
            at += len(stored)
        self.metas = []
        for m in metas:
            at = al(at, 16)
            self.metas.append((at if m else 0, len(m)))
            at += len(m)
        file_size = at

        toc = bytearray()
        pool_off = toc_size - len(pool)
        toc += struct.pack('<4sIQQQQQ', b'TOC\x01', count, dir_count, file_count, pool_off, len(pool), 0)
        for i, p in enumerate(packages):
            toc += struct.pack('<QIIIIBBHIQI20s', p['tid'], i * 2, i * 2 + 1 if p.get('exefs') else 0xffffffff, i * 2 + 1, p['version'], p['kind'],
                               p.get('flags', 0), 0, 0, self.metas[i][0], self.metas[i][1], b'')
        first = 0
        for (off, ln), kids in dirs:
            toc += struct.pack('<IIIIQ', off, ln, first, len(kids), 0)
            children += kids
            first += len(kids)
        for i, (content, stored, codec) in enumerate(blobs):
            off, ln = name('hello.bin')
            toc += struct.pack('<IIQQQ32sBBH12s', off, ln, len(content), extents[i], len(stored), sha(content), codec, 0, 0, b'')
        toc += b''.join(struct.pack('<I', c) for c in children)
        toc += pool
        assert len(toc) == toc_size

        uuid = sha(b''.join(struct.pack('<QIB', p['tid'], p['version'], p['kind']) for p in packages))[:16]
        sb = struct.pack('<4sHHQQ32sQQII16s32s', b'NUP\x01', 0x80, 1, 0x80, toc_size, sha(toc), blob_offset, file_size, count, 0, uuid, b'')
        b = bytearray(file_size)
        b[0:0x80] = sb
        b[0x80:0x80 + toc_size] = toc
        for i, (content, stored, codec) in enumerate(blobs):
            b[extents[i]:extents[i] + len(stored)] = stored
        for (off, size), m in zip(self.metas, metas):
            b[off:off + size] = m
        self.data = bytes(b)


def nup_fix(b):
    """Puts the table of contents' hash and the file's length right again after a change."""
    b = bytearray(b)
    if len(b) >= 0x80:
        toc_off, toc_size = struct.unpack_from('<QQ', b, 8)
        b[0x40:0x48] = struct.pack('<Q', len(b))
        if toc_off <= len(b) and toc_size <= len(b) - toc_off:
            b[0x18:0x38] = sha(b[toc_off:toc_off + toc_size])
    return bytes(b)


def patch(b, at, new):
    b = bytearray(b)
    b[at:at + len(new)] = new
    return bytes(b)


# ---------------------------------------------------------------- NX

ABSENT = 0xffffffff
NX_BASE, NX_UPDATE, NX_DLC = 0, 1, 2


class Nx:
    """The bytes of an .nx (generation 0, both header pages the same) and where its parts are.

    apps: dicts with tid, platform, title, publisher, icon, nacp, npdm, loc (a list of (tag,
    title or None, icon or None)), snaps (dicts with type, version, display, and tid for a DLC),
    shown (which of its snapshots, in the order given, carries the metadata; None: none).
    tail_at: where the tail goes (an edit appends a new one); generation: the header's.
    """

    def __init__(self, apps, tail_at=None, generation=0, minor=2):
        apps = sorted(apps, key=lambda a: (a['platform'], a['tid']))
        pool = bytearray()
        interned = {}

        def string(s):
            if not s:
                return ABSENT, 0
            b = s.encode()
            if b not in interned:
                interned[b] = len(pool)
                pool.extend(b)
            return interned[b], len(b)

        media = []  # (type, payload)

        def add_media(kind, payload, share=False):
            if payload is None:
                return ABSENT
            if share and (kind, payload) in media:
                return media.index((kind, payload))
            media.append((kind, payload))
            return len(media) - 1

        def icon(payload):
            if payload is None:
                return ABSENT
            return add_media(1 if payload[:4] == b'\x89PNG' else 2, payload, share=True)

        app_rows, program_rows, snap_rows, loc_rows, ext_rows, ext_payloads = [], [], [], [], [], []
        dirs, files, entries, block_refs, blocks, checks, data = [], [], [], [], [], [], bytearray()
        for ai, a in enumerate(apps):
            order = sorted(range(len(a['snaps'])), key=lambda i: (a['snaps'][i]['type'] == NX_DLC, a['snaps'][i]['type'],
                                                                 a['snaps'][i]['version'], a['snaps'][i].get('tid', 0)))
            with_program = [i for i in order if a['snaps'][i]['type'] != NX_DLC]
            program_index = ABSENT
            if with_program:
                program_index = len(program_rows)
                program_rows.append(struct.pack('<QIBBH16sIIII16s', a['tid'], ai, 0, 0, 0, b'', len(snap_rows), len(with_program), ABSENT, 0, b''))
            first_snap = len(snap_rows)
            shown = ABSENT
            for i in order:
                s = a['snaps'][i]
                dlc = s['type'] == NX_DLC
                content = ('NX made-up file, application %016x, snapshot %d\n' % (a['tid'], len(snap_rows))).encode() * 30
                # Manifest: a root folder with one file of one block.
                root, file_id, block_id = len(dirs), len(files), len(blocks)
                dirs.append(struct.pack('<IIII', len(entries), 1, 0, 0))
                entries.append((file_id, 2))
                files.append(struct.pack('<QIIBBH32s12s', len(content), len(block_refs), 1, 16, 0, 0, sha(content), b''))
                block_refs.append(block_id)
                at = al(8192 + len(data), 16)
                data.extend(b'\0' * (at - 8192 - len(data)))
                data.extend(content)
                first_check = len(checks)
                for k in range(0, len(content), 16384):
                    checks.append(crc32c(content[k:k + 16384]))
                blocks.append(struct.pack('<QIIBBHI', at, len(content), len(content), 0, 0, 0, first_check))
                content_id = struct.pack('<Q8s', s['tid'], b'') if dlc else bytes(16)
                # §12: the snapshot's identity.
                ident = b'NX-SNAPSHOT-ID\0' + struct.pack('<HBQQBI', 3, a['platform'], a['tid'], 0xffffffffffffffff if dlc else a['tid'],
                                                         s['type'], s['version']) + content_id + struct.pack('<I', 2)
                ident += struct.pack('<BI', 1, 0) + struct.pack('<BI', 2, 8) + b'data.bin' + struct.pack('<Q', len(content)) + sha(content)
                doff, dlen = string(s.get('display'))
                if a.get('shown') == i:
                    shown = len(snap_rows)
                snap_rows.append(struct.pack('<IBBHIIQII16sII32s32s', ABSENT if dlc else program_index, s['type'], 2 if dlc else 0, 0, s['version'],
                                             root, len(content), doff, dlen, content_id, 0, 0, sha(ident), b''))
            toff, tlen = string(a.get('title'))
            poff, plen = string(a.get('publisher'))
            first_loc = len(loc_rows)
            for tag, title, pic in sorted(a.get('loc', []), key=lambda e: e[0].encode()):
                loff, llen = string(tag)
                ltoff, ltlen = string(title)
                loc_rows.append(struct.pack('<IIIIII', loff, llen, ltoff, ltlen, icon(pic), 0))
            icon_index = icon(a.get('icon'))
            nacp_index = add_media(4, a.get('nacp'))
            if a.get('npdm') is not None:
                # The required extension that ties an NPDM to its snapshot (0x00010005).
                row = struct.pack('<IIII', shown if shown != ABSENT else first_snap, add_media(3, a['npdm']), 0, 0)
                ext_rows.append((0x00010005, 1, 1, ai))
                ext_payloads.append(struct.pack('<4sHHII', b'NXNM', 1, 16, 1, 0) + row)
            types = [s['type'] for s in a['snaps']]
            flags = (1 if NX_BASE in types else 0) | (2 if NX_DLC in types else 0)
            app_rows.append(struct.pack('<QBBHIIIIIIIIIIIIIII8s', a['tid'], a['platform'], flags, 0,
                                        program_index if with_program else ABSENT, 1 if with_program else 0, first_snap, len(order),
                                        toff, tlen, poff, plen, icon_index, first_loc, len(loc_rows) - first_loc, nacp_index, 0, 0, shown, b''))

        # ---- Catalog (§4): tables, the string pool, extension payloads, each 8-aligned.
        at = 128
        offs = []
        for rows in (app_rows, program_rows, snap_rows, loc_rows, [], ext_rows):
            offs.append(at if rows else 0)
            at += sum(32 if isinstance(r, tuple) else len(r) for r in rows)
            at = al(at, 8)
        pool_off = at
        at += len(pool)
        ext_at = []
        for p in ext_payloads:
            at = al(at, 8)
            ext_at.append(at)
            at += len(p)
        cat = bytearray(at)
        cat[0:128] = struct.pack('<4sHHQIIIIIIIIQQQQQQQQ16s', b'NXCT', 1, 128, at, 0, len(app_rows), len(program_rows), len(snap_rows),
                                 len(loc_rows), 0, len(ext_rows), 0, offs[0], offs[1], offs[2], offs[3], 0, offs[5], pool_off, len(pool), b'')
        for off, rows in zip(offs, (app_rows, program_rows, snap_rows, loc_rows, [], [])):
            b = b''.join(rows)
            cat[off:off + len(b)] = b
        for i, (kind, flags, owner_kind, owner) in enumerate(ext_rows):
            cat[offs[5] + i * 32:offs[5] + i * 32 + 32] = struct.pack('<IIHHIQQ', kind, flags, owner_kind, 0, owner, ext_at[i], len(ext_payloads[i]))
        cat[pool_off:pool_off + len(pool)] = pool
        for where, p in zip(ext_at, ext_payloads):
            cat[where:where + len(p)] = p

        # ---- Media (§5): header, records, then the payloads, each 16-aligned.
        med = bytearray()
        self.media_payloads = []
        if media:
            at = al(32 + len(media) * 64, 16)
            med += struct.pack('<4sHHQIHHII', b'NXMD', 1, 32, 0, len(media), 64, 0, 32, at)
            places = []
            for kind, payload in media:
                at = al(at, 16)
                places.append(at)
                at += len(payload)
            for (kind, payload), where in zip(media, places):
                med += struct.pack('<HBBQQQ32sI', kind, 0, 0, len(payload), len(payload), where, sha(payload), 0)
            med.extend(b'\0' * (at - len(med)))
            for (kind, payload), where in zip(media, places):
                med[where:where + len(payload)] = payload
            med[8:16] = struct.pack('<Q', len(med))
            self.media_payloads = places

        # ---- Manifest (§6): folders, files, entries, block references, the path pool.
        path_pool = b'data.bin'
        d_off = 96
        f_off = al(d_off + len(dirs) * 16, 8)
        e_off = al(f_off + len(files) * 64, 8)
        r_off = al(e_off + len(entries) * 24, 4)
        p_off = al(r_off + len(block_refs) * 4, 8)
        man = bytearray(p_off + len(path_pool))
        man[0:96] = struct.pack('<4sHHQIIIIQQQQQQ16s', b'NXMF', 1, 96, len(man), len(dirs), len(files), len(entries), len(block_refs),
                                d_off, f_off, e_off, r_off, p_off, len(path_pool), b'')
        man[d_off:d_off + len(dirs) * 16] = b''.join(dirs)
        man[f_off:f_off + len(files) * 64] = b''.join(files)
        man[e_off:e_off + len(entries) * 24] = b''.join(struct.pack('<QIIBBHI', p_off, 8, target, kind, 0, 0, 0) for target, kind in entries)
        man[r_off:r_off + len(block_refs) * 4] = b''.join(struct.pack('<I', r) for r in block_refs)
        man[p_off:] = path_pool

        index = b''.join(blocks)
        integrity = b''.join(struct.pack('<I', c) for c in checks)

        # ---- the file: two header pages, the data, then the tail.
        data_end = 8192 + len(data)
        at = al(data_end, 16) if tail_at is None else tail_at
        tail = bytearray()
        base = at

        def place(part):
            nonlocal at
            at = al(at, 16)
            tail.extend(b'\0' * (at - base - len(tail)))
            tail.extend(part)
            where = at
            at += len(part)
            return where

        media_off = place(med) if media else 0
        cat_off = place(cat)
        man_off = place(man)
        idx_off = place(index)
        int_off = place(integrity)
        self.tail_at, self.tail = base, bytes(tail)
        self.cat, self.media = (cat_off, len(cat)), (media_off, len(med))
        head = struct.pack('<4sHHIHHQQQQQQQQQQQQQ32s32s32sQI24s', b'NXAR', 0, minor, 256, 1, 0, at, cat_off, len(cat), media_off, len(med),
                           8192, len(data), man_off, len(man), idx_off, len(blocks), int_off, len(integrity), sha(cat), sha(man),
                           sha(index + integrity), generation, 16384, b'')
        self.header = head + struct.pack('<I', crc32c(head))
        b = bytearray(base)
        b[0:256] = self.header
        b[4096:4096 + 256] = self.header
        b[8192:8192 + len(data)] = data
        self.data = bytes(b) + self.tail


def nx_header_fix(b, slots=(0, 4096), catalog=True):
    """Puts a header page's check right again and, with `catalog`, the Catalog's hash before it."""
    b = bytearray(b)
    for s in slots:
        if len(b) < s + 256:
            continue
        cat_off, cat_size = struct.unpack_from('<QQ', b, s + 24)
        if catalog and cat_size <= (16 << 20) and cat_off <= len(b) and cat_size <= len(b) - cat_off:
            b[s + 120:s + 152] = sha(b[cat_off:cat_off + cat_size])
        b[s + 252:s + 256] = struct.pack('<I', crc32c(b[s:s + 252]))
    return bytes(b)


# ---------------------------------------------------------------- the files

def expect_ok(tid, name='', pub='', ver='', plat=0, holds='b--', icon='none', icon_lang=-1, langs=0, icon_langs=0, pkgs=1, shifted=0):
    return 'ok id=%016x name="%s" pub="%s" ver="%s" plat=%d holds=%s icon=%s iconLang=%d langs=%d iconLangs=%d pkgs=%d shifted=%d' % (
        tid, name, pub, ver, plat, holds, icon, icon_lang, langs, icon_langs, pkgs, shifted)


LANGS = ('es', 'ja', 'it')
SPANISH, JAPANESE, ITALIAN, ENGLISH = 6, 2, 8, 0  # as src/nsw.cpp numbers them


def main():
    out = sys.argv[1]
    fuzz = int(sys.argv[2]) if len(sys.argv) > 2 else 0
    seed = int(sys.argv[3]) if len(sys.argv) > 3 else 20261129
    expect = []

    def put(folder, name, data):
        os.makedirs(os.path.join(out, folder), exist_ok=True)
        with open(os.path.join(out, folder, name), 'wb') as f:
            f.write(data)

    def add(folder, name, data, sniff, result):
        """result: one line for every language, or {language: line}."""
        put(folder, name, data)
        for lang in LANGS:
            expect.append('%s/%s | %s | %d | %s' % (folder, name, lang, sniff, result[lang] if isinstance(result, dict) else result))

    def per(tid, common, **by_lang):
        return {lang: expect_ok(tid, **dict(common, **by_lang.get(lang, {}))) for lang in LANGS}

    def base(tid, meta, **more):
        return dict(dict(kind=BASE, tid=tid, version=0, meta=meta), **more)

    N = [0x0400f00000000000 + (i << 16) for i in range(32)]
    X = [0x0400f10000000000 + (i << 16) for i in range(32)]
    pic = lambda label, kind='jpeg', colour=(40, 90, 200), **kw: picture(label, kind, colour, **kw)  # noqa: E731
    nacp_titles = {'en-us': ('Nacp EN', 'Pub EN'), 'es': ('Nacp ES', 'Pub ES'), 'ja': ('ナカプ', 'Pub JA'), 'it': ('Nacp IT', '')}

    # ---- NUP, readable
    def full_meta(tid_label):
        return [(NPDM_T, NPDM), (NACP_T, nacp({'en-us': ('Unused', 'Unused')}, '9.9.9')),
                (ICON_T, pic(tid_label + 'DEF', lines=['NUP', 'default'])), (VERSION_T, text('1.0.0')), (NAME_T, text('Full Game')),
                (PUBLISHER_T, text('Pub Full')), (BUILD_T, bytes(range(32))), (SOURCE_T, text('full [src].nsp')),
                (TITLES_T, localized([('ja', 'フルゲーム'), ('es', 'Juego Completo')])),
                (ICONS_T, localized([('ja', pic(tid_label + 'JA', colour=(200, 40, 60), lines=['NUP', 'ja']))]))]

    def full_expect(tid, label, shifted):
        common = dict(pub='Pub Full', ver='1.0.0', langs=16, icon_langs=16, shifted=shifted)
        return per(tid, common, es=dict(name='Juego Completo', icon='jpeg:%sDEF' % label, icon_lang=SPANISH),
                   ja=dict(name='フルゲーム', icon='jpeg:%sJA' % label, icon_lang=JAPANESE),
                   it=dict(name='Full Game', icon='jpeg:%sDEF' % label, icon_lang=ITALIAN))

    full = Nup([base(N[1], full_meta('F'))])
    add('good', 'full.nup', full.data, 3, full_expect(N[1], 'F', 0))
    shifted = Nup([base(N[2], full_meta('S'))], shift=True)
    add('good', 'shifted.nup', shifted.data, 3, full_expect(N[2], 'S', 1))
    # Shifted and without an NPDM: told by the record numbered 7 (the source's name, not 32 bytes).
    add('good', 'shifted-no-npdm.nup',
        Nup([base(N[3], [(VERSION_T, text('2.0.0')), (NAME_T, text('Shifted Two')), (PUBLISHER_T, text('Pub Shift')), (SOURCE_T, text('st.nsp'))])],
            shift=True).data, 3, expect_ok(N[3], 'Shifted Two', 'Pub Shift', '2.0.0', shifted=1))
    # Numbered right, with a build id of 32 bytes: must not be taken for shifted.
    add('good', 'build-id.nup', Nup([base(N[4], [(VERSION_T, text('3.0.0')), (NAME_T, text('Straight')), (BUILD_T, bytes(32))])]).data, 3,
        expect_ok(N[4], 'Straight', '', '3.0.0'))
    add('good', 'nacp-only.nup', Nup([base(N[5], [(NACP_T, nacp(nacp_titles, '4.5.6'))])]).data, 3,
        per(N[5], dict(ver='4.5.6', langs=4), es=dict(name='Nacp ES', pub='Pub ES'), ja=dict(name='ナカプ', pub='Pub JA'),
            it=dict(name='Nacp IT', pub='Pub EN')))
    add('good', 'id-only.nup', Nup([base(N[6], None)]).data, 3, expect_ok(N[6]))
    add('good', 'png.nup', Nup([base(N[7], [(ICON_T, pic('PNGDEF', 'png', (30, 120, 60), lines=['NUP', 'png'])), (NAME_T, text('Png Game'))])]).data, 3,
        expect_ok(N[7], 'Png Game', icon='png:PNGDEF'))
    bundle = Nup([base(N[8], [(VERSION_T, text('1.0.0')), (NAME_T, text('Bundle')), (PUBLISHER_T, text('Pub B')),
                              (ICON_T, pic('BUN', colour=(120, 50, 160), lines=['NUP', 'bundle']))]),
                  dict(kind=UPDATE, tid=N[8], version=0x10000, meta=[(VERSION_T, text('1.1.0'))], zstd=True),
                  dict(kind=UPDATE, tid=N[8], version=0x20000, meta=[(VERSION_T, text('1.2.0'))], zstd=True),
                  dict(kind=ADDON, tid=N[8] + 0x1001, version=0, meta=None), dict(kind=ADDON, tid=N[8] + 0x1002, version=0, meta=None)])
    add('good', 'bundle.nup', bundle.data, 3, expect_ok(N[8], 'Bundle', 'Pub B', '1.2.0', holds='bud', icon='jpeg:BUN', pkgs=5))
    add('good', 'update-only.nup', Nup([dict(kind=UPDATE, tid=N[9], version=0x10000, flags=1, meta=[(VERSION_T, text('1.0.1')), (NAME_T, text('Only Update'))])]).data,
        3, expect_ok(N[9], 'Only Update', '', '1.0.1', holds='-U-'))
    # Issue #27: dumps whose base/ was empty are packed as updates alone, which Lichii boots.
    # A big Switch 2 game, update and DLC, the name with characters off ASCII: the update has
    # its own ExeFS and the packer's standalone mark.
    add('good', 'Pokémon Pokopia + Update 2.0.1a + DLC.nup',
        Nup([dict(kind=UPDATE, tid=N[17], version=0x20001, exefs=True, flags=1, meta=[(VERSION_T, text('2.0.1a')), (NAME_T, text('Pokémon Pokopia'))]),
             dict(kind=ADDON, tid=N[17] + 0x1001, version=0, meta=None)]).data,
        3, expect_ok(N[17], 'Pokémon Pokopia', '', '2.0.1a', holds='-Ud', pkgs=2))
    # An update with neither (a patch of a base found elsewhere): still no game.
    add('good', 'patch-only.nup', Nup([dict(kind=UPDATE, tid=N[18], version=0x10000, meta=[(VERSION_T, text('1.0.1')), (NAME_T, text('Patch Only'))])]).data,
        3, expect_ok(N[18], 'Patch Only', '', '1.0.1', holds='-u-'))
    # An update with its own ExeFS but no standalone mark: an ordinary update (nearly all have
    # an ExeFS), its RomFS a patch. No game.
    add('good', 'exefs-patch.nup', Nup([dict(kind=UPDATE, tid=N[19], version=0x10000, exefs=True, meta=[(VERSION_T, text('1.0.2')), (NAME_T, text('Exefs Patch'))])]).data,
        3, expect_ok(N[19], 'Exefs Patch', '', '1.0.2', holds='-u-'))
    # A base and a standalone update of the same game side by side: the base wins, though
    # "Twin + Update 1.0.1.nup" comes first in the folder.
    add('good', 'Twin + Update 1.0.1.nup', Nup([dict(kind=UPDATE, tid=N[20], version=0x10000, flags=1, meta=[(VERSION_T, text('1.0.1')), (NAME_T, text('Twin Update'))])]).data,
        3, expect_ok(N[20], 'Twin Update', '', '1.0.1', holds='-U-'))
    # Issue #30: a base at 1.0.0 with two ordinary updates of it as files of their own (the
    # newer sorts first by name): the game shows the version it runs as, the newest.
    add('good', 'Upgraded.nup', Nup([base(N[23], [(VERSION_T, text('1.0.0')), (NAME_T, text('Upgraded'))])]).data, 3,
        expect_ok(N[23], 'Upgraded', '', '1.0.0'))
    add('good', 'Upgraded [UPD 1.0.15].nup', Nup([dict(kind=UPDATE, tid=N[23], version=0xF0000, meta=[(VERSION_T, text('1.0.15')), (NAME_T, text('Upgraded'))])]).data,
        3, expect_ok(N[23], 'Upgraded', '', '1.0.15', holds='-u-'))
    add('good', 'Upgraded [UPD 1.0.2].nup', Nup([dict(kind=UPDATE, tid=N[23], version=0x20000, meta=[(VERSION_T, text('1.0.2')), (NAME_T, text('Upgraded'))])]).data,
        3, expect_ok(N[23], 'Upgraded', '', '1.0.2', holds='-u-'))
    add('good', 'Twin.nup',Nup([base(N[20], [(VERSION_T, text('1.0.0')), (NAME_T, text('Twin Base'))])]).data, 3, expect_ok(N[20], 'Twin Base', '', '1.0.0'))
    add('good', 'source-name.nup', Nup([base(N[10], [(SOURCE_T, text('Dumped Name [v0].nsp'))])]).data, 3, expect_ok(N[10], 'Dumped Name [v0]'))
    add('good', 'loc-only.nup',
        Nup([base(N[11], [(TITLES_T, localized([('en-us', 'Loc EN'), ('ja', 'ロック')])),
                          (ICONS_T, localized([('en-us', pic('LEN', lines=['NUP', 'en-us'])), ('ja', pic('LJA', 'png', (200, 40, 60), lines=['NUP', 'ja']))]))])]).data,
        3, per(N[11], dict(langs=2, icon_langs=2), es=dict(name='Loc EN', icon='jpeg:LEN', icon_lang=ENGLISH),
               ja=dict(name='ロック', icon='png:LJA', icon_lang=JAPANESE), it=dict(name='Loc EN', icon='jpeg:LEN', icon_lang=ENGLISH)))
    # A tag without a region stands for its regions ("en" for en-us and en-gb); "es-419" is not
    # Spain's Spanish, which takes the default; tags match in any case.
    add('good', 'tags.nup',
        Nup([base(N[12], [(NAME_T, text('Default T')), (TITLES_T, localized([('en', 'English Any'), ('es-419', 'Latino'), ('JA', '大文字')]))])]).data,
        3, per(N[12], dict(langs=16), es=dict(name='Default T'), ja=dict(name='大文字'), it=dict(name='Default T')))
    # A record that says it is longer than what is left: what came before it is kept.
    over = Nup([base(N[13], None)], raw_meta={0: tlv(NAME_T, text('Kept Name')) + struct.pack('<HHI', PUBLISHER_T, 0, 0xffff) + b'cut'})
    add('good', 'overrun.nup', over.data, 3, expect_ok(N[13], 'Kept Name'))
    # No title id at all (0): read, but there is no icon file to write it to.
    add('good', 'id-zero.nup', Nup([base(0, [(ICON_T, pic('ZERO', lines=['NUP', 'id 0'])), (NAME_T, text('Zero Id'))])]).data, 3,
        expect_ok(0, 'Zero Id', icon='jpeg:ZERO'))

    # ---- NUP, damaged
    b = full.data
    toc_off, toc_size = full.toc
    add('bad', 'toc-hash.nup', patch(b, toc_off + toc_size - 3, b'\xff'), 3, 'BAD_FORMAT')
    add('bad', 'cut.nup', b[:-10], 3, 'BAD_FORMAT')
    add('bad', 'flags.nup', patch(b, 0x4c, struct.pack('<I', 4)), 3, 'UNSUPPORTED')
    add('bad', 'version-2.nup', patch(b, 3, b'\x02'), 3, 'UNSUPPORTED')
    add('bad', 'no-packages.nup', patch(b, 0x48, struct.pack('<I', 0)), 3, 'BAD_FORMAT')
    add('bad', 'many-packages.nup', patch(b, 0x48, struct.pack('<I', 0xffffffff)), 3, 'UNSUPPORTED')
    add('bad', 'toc-past-end.nup', patch(b, 0x10, struct.pack('<Q', 0x7fffffffffffff00)), 3, 'BAD_FORMAT')
    add('bad', 'blob-unaligned.nup', patch(b, 0x38, struct.pack('<Q', struct.unpack_from('<Q', b, 0x38)[0] + 1)), 3, 'BAD_FORMAT')
    add('bad', 'toc-magic.nup', nup_fix(patch(b, toc_off, b'COT\x01')), 3, 'BAD_FORMAT')
    # The metadata block pointed past the end, or said to be huge (the hash put right): no metadata, still a game.
    add('bad', 'meta-past-end.nup', nup_fix(patch(b, toc_off + 0x30 + 0x20, struct.pack('<Q', len(b) - 4))), 3, expect_ok(N[1]))
    add('bad', 'meta-huge.nup', nup_fix(patch(b, toc_off + 0x30 + 0x28, struct.pack('<I', 0xffffffff))), 3, expect_ok(N[1]))
    # An icon that claims to be 60000 pixels a side, and one that is no picture: left out.
    add('bad', 'icon-claims-huge.nup', Nup([base(N[14], [(ICON_T, pic('BOMB', 'png', claim=(60000, 60000))), (NAME_T, text('Bomb'))])]).data, 3,
        expect_ok(N[14], 'Bomb'))
    add('bad', 'icon-not-a-picture.nup', Nup([base(N[15], [(ICON_T, b'GIF89a' + bytes(64)), (NAME_T, text('Gif'))])]).data, 3, expect_ok(N[15], 'Gif'))
    # Only a package of a kind this version of the format reserves: nothing counted, the id kept.
    add('bad', 'reserved-kind.nup', Nup([dict(kind=4, tid=N[16], version=0, meta=[(NAME_T, text('System'))])]).data, 3,
        expect_ok(N[16], 'System', holds='---', pkgs=0))
    add('bad', 'four-bytes.nup', b'NUP\x01', 3, 'BAD_FORMAT')
    add('bad', 'empty.nup', b'', 0, 'BAD_FORMAT')

    # ---- NX, readable
    def nx_app(tid, **kw):
        a = dict(tid=tid, platform=2, title=None, publisher=None, icon=None, nacp=None, npdm=None, loc=[],
                 snaps=[dict(type=NX_BASE, version=0, display='1.0.0')], shown=0)
        a.update(kw)
        return a

    def nx_full(tid, label, title='Full NX'):
        return nx_app(tid, title=title, publisher='Pub NX', icon=pic(label + 'DEF', colour=(20, 110, 130), lines=['NX', 'default']),
                      nacp=nacp({'en-us': ('Unused', 'Unused')}, '9.9.9'), npdm=NPDM,
                      loc=[('ja', 'フルNX', pic(label + 'JA', colour=(200, 40, 60), lines=['NX', 'ja'])), ('es', 'NX Completo', None)])

    def nx_full_expect(tid, label, title='Full NX', es='NX Completo', ja='フルNX'):
        common = dict(pub='Pub NX', ver='1.0.0', plat=2, langs=16, icon_langs=16)
        return per(tid, common, es=dict(name=es, icon='jpeg:%sDEF' % label, icon_lang=SPANISH),
                   ja=dict(name=ja, icon='jpeg:%sJA' % label, icon_lang=JAPANESE),
                   it=dict(name=title, icon='jpeg:%sDEF' % label, icon_lang=ITALIAN))

    xfull = Nx([nx_full(X[1], 'XF')])
    add('good', 'full.nx', xfull.data, 4, nx_full_expect(X[1], 'XF'))
    xbundle = Nx([nx_app(X[2], title='Bundle NX', publisher='Pub XB', icon=pic('XBUN', colour=(120, 50, 160), lines=['NX', 'bundle']),
                         snaps=[dict(type=NX_BASE, version=0, display='1.0.0'), dict(type=NX_UPDATE, version=0x10000, display='1.1.0'),
                                dict(type=NX_DLC, version=0, tid=X[2] + 0x1001), dict(type=NX_DLC, version=0, tid=X[2] + 0x1002)], shown=1)])
    add('good', 'bundle.nx', xbundle.data, 4, expect_ok(X[2], 'Bundle NX', 'Pub XB', '1.1.0', plat=2, holds='bud', icon='jpeg:XBUN', pkgs=4))
    # Issue #27: an NX of updates alone (every snapshot is a complete view, its §8), as Lichii boots it.
    add('good', 'Mario Kart World + Update 1.8.0.nx', Nx([nx_app(X[13], title='Mario Kart World', snaps=[dict(type=NX_UPDATE, version=0x80000, display='1.8.0')])]).data,
        4, expect_ok(X[13], 'Mario Kart World', '', '1.8.0', plat=2, holds='-U-'))
    add('good', 'Twin NX + Update 1.0.1.nx', Nx([nx_app(X[15], title='Twin NX Update', snaps=[dict(type=NX_UPDATE, version=0x10000, display='1.0.1')])]).data,
        4, expect_ok(X[15], 'Twin NX Update', '', '1.0.1', plat=2, holds='-U-'))
    add('good', 'Twin NX.nx', Nx([nx_app(X[15], title='Twin NX Base')]).data, 4, expect_ok(X[15], 'Twin NX Base', '', '1.0.0', plat=2))
    add('good', 'standalone.nx', Nx([nx_app(X[14], title='Standalone NX', snaps=[dict(type=3, version=0x10000, display='1.0.1'), dict(type=NX_DLC, version=0, tid=X[14] + 0x1001)])]).data,
        4, expect_ok(X[14], 'Standalone NX', '', '1.0.1', plat=2, holds='-Ud', pkgs=2))
    add('good', 'bare.nx', Nx([nx_app(X[3], snaps=[dict(type=NX_BASE, version=0)], shown=None)]).data, 4, expect_ok(X[3], plat=2))
    add('good', 'nacp-only.nx', Nx([nx_app(X[4], nacp=nacp(nacp_titles, '4.5.6'), snaps=[dict(type=NX_BASE, version=0)])]).data, 4,
        per(X[4], dict(ver='4.5.6', plat=2, langs=4), es=dict(name='Nacp ES', pub='Pub ES'), ja=dict(name='ナカプ', pub='Pub JA'),
            it=dict(name='Nacp IT', pub='Pub EN')))
    # One header page damaged: the other one counts.
    d = Nx([nx_full(X[5], 'XA')]).data
    add('good', 'page-a-blank.nx', patch(d, 0, bytes(4096)), 4, nx_full_expect(X[5], 'XA'))
    d = Nx([nx_full(X[6], 'XC')]).data
    add('good', 'page-a-check.nx', patch(d, 16, struct.pack('<Q', len(d) - 16)), 4, nx_full_expect(X[6], 'XC'))
    d = Nx([nx_full(X[7], 'XB')]).data
    add('good', 'page-b-noise.nx', patch(d, 4096, bytes((i * 37 + 11) & 0xff for i in range(4096))), 4, nx_full_expect(X[7], 'XB'))
    # An edited file: the first generation's tail and header page stay, a new tail is appended
    # and the other header page points at it (§8). The newer one counts...
    old = Nx([nx_full(X[8], 'XE', title='Edited Old')])
    new = Nx([nx_full(X[8], 'XE', title='Edited New')], tail_at=al(len(old.data), 16), generation=1)
    edited = old.data + bytes(new.tail_at - len(old.data)) + new.tail
    edited = patch(edited, 4096, new.header)
    add('good', 'edited.nx', edited, 4, nx_full_expect(X[8], 'XE', title='Edited New'))
    # ...unless its Catalog is damaged: then the older generation is still good.
    add('good', 'edited-newer-damaged.nx', patch(edited, new.cat[0] + new.cat[1] - 2, b'\xff'), 4, nx_full_expect(X[8], 'XE', title='Edited Old'))
    add('good', 'png.nx', Nx([nx_app(0x0100f10000090000, platform=1, title='Png NX', icon=pic('XPNG', 'png', (30, 120, 60), lines=['NX', 'png']))]).data, 4,
        expect_ok(0x0100f10000090000, 'Png NX', '', '1.0.0', plat=1, icon='png:XPNG'))
    # Two applications, the first with nothing but a DLC: the one with a game in it is shown.
    add('good', 'two-apps.nx',
        Nx([nx_app(X[10], snaps=[dict(type=NX_DLC, version=0, tid=X[10] + 0x1001)], shown=None), nx_app(X[11], title='Second App')]).data, 4,
        expect_ok(X[11], 'Second App', '', '1.0.0', plat=2))
    # The snapshot that carries the metadata has no version text: the newest that has one.
    add('good', 'version-of-update.nx',
        Nx([nx_app(X[12], title='Later', snaps=[dict(type=NX_BASE, version=0), dict(type=NX_UPDATE, version=0x30000, display='2.0.0')], shown=0)]).data, 4,
        expect_ok(X[12], 'Later', '', '2.0.0', plat=2, holds='bu-', pkgs=2))

    # ---- NX, damaged
    d = xfull.data
    cat_off, cat_size = xfull.cat
    media_off = xfull.media[0]
    add('bad', 'both-pages.nx', patch(patch(d, 20, b'\xff'), 4096 + 20, b'\xff'), 4, 'BAD_FORMAT')
    add('bad', 'pages-differ.nx', nx_header_fix(patch(d, 4096 + 64, struct.pack('<Q', 1)), slots=(4096,), catalog=False), 4, 'BAD_FORMAT')
    add('bad', 'catalog-hash.nx', patch(d, cat_off + cat_size - 2, b'\xff'), 4, 'BAD_FORMAT')
    add('bad', 'minor-9.nx', nx_header_fix(patch(patch(d, 6, struct.pack('<H', 9)), 4096 + 6, struct.pack('<H', 9)), catalog=False), 4, 'UNSUPPORTED')
    add('bad', 'features.nx', nx_header_fix(patch(patch(d, 12, struct.pack('<H', 3)), 4096 + 12, struct.pack('<H', 3)), catalog=False), 4, 'UNSUPPORTED')
    add('bad', 'reserved.nx', nx_header_fix(patch(patch(d, 230, b'\x01'), 4096 + 230, b'\x01'), catalog=False), 4, 'BAD_FORMAT')
    add('bad', 'cut.nx', d[:-40], 4, 'BAD_FORMAT')
    add('bad', 'app-table.nx', nx_header_fix(patch(d, cat_off + 48, struct.pack('<Q', cat_size - 8))), 4, 'BAD_FORMAT')
    add('bad', 'catalog-magic.nx', nx_header_fix(patch(d, cat_off, b'NXCX')), 4, 'BAD_FORMAT')
    app_at = cat_off + struct.unpack_from('<Q', d, cat_off + 48)[0]
    add('bad', 'title-past-pool.nx', nx_header_fix(patch(d, app_at + 28, struct.pack('<I', 0x7fffffff))), 4, 'BAD_FORMAT')
    add('bad', 'snapshots-past-end.nx', nx_header_fix(patch(d, app_at + 24, struct.pack('<I', 0x7fffffff))), 4, 'BAD_FORMAT')
    # Faults in the Media region cost the icon, not the game: a record pointing past the region,
    # a payload that no longer matches its hash, a region whose header is not one.
    icon_index = struct.unpack_from('<I', d, app_at + 44)[0]
    rec = media_off + 32 + icon_index * 64
    no_def = dict(icon='none', icon_lang=-1, icon_langs=0)
    lost = per(X[1], dict(pub='Pub NX', ver='1.0.0', plat=2, langs=16, icon_langs=16),
               es=dict(name='NX Completo', **no_def), ja=dict(name='フルNX', icon='jpeg:XFJA', icon_lang=JAPANESE), it=dict(name='Full NX', **no_def))
    # (Without a default icon the one language that has an icon is all there is: its icon for everyone.)
    add('bad', 'icon-past-region.nx', patch(d, rec + 20, struct.pack('<Q', 0x7ffffffffffffff0)), 4,
        per(X[1], dict(pub='Pub NX', ver='1.0.0', plat=2, langs=16, icon='jpeg:XFJA', icon_lang=JAPANESE, icon_langs=1),
            es=dict(name='NX Completo'), it=dict(name='Full NX'), ja=dict(name='フルNX')))
    add('bad', 'icon-hash.nx', patch(d, media_off + struct.unpack_from('<Q', d, rec + 20)[0] + 40, b'\xff\xff'), 4, lost)
    add('bad', 'media-magic.nx', patch(d, media_off, b'NXMX'), 4,
        per(X[1], dict(pub='Pub NX', ver='1.0.0', plat=2, langs=16), es=dict(name='NX Completo'), ja=dict(name='フルNX'), it=dict(name='Full NX')))
    add('bad', 'four-bytes.nx', b'NXAR', 4, 'BAD_FORMAT')

    # ---- the wrong content under the right name, and the reverse
    add('names', 'not-a-nup.nup', bytes((i * 131 + 7) & 0xff for i in range(5000)), 0, 'BAD_FORMAT')
    add('names', 'notes.nx', b'Notes kept in a file that happens to end in .nx\r\n' * 200, 0, 'BAD_FORMAT')
    add('names', 'nup-inside.nsp', Nup([base(N[20], [(NAME_T, text('Inside Nsp'))])]).data, 3, expect_ok(N[20], 'Inside Nsp'))
    add('names', 'nx-inside.xci', Nx([nx_app(X[20], title='Inside Xci')]).data, 4, expect_ok(X[20], 'Inside Xci', '', '1.0.0', plat=2))

    # ---- dup/: the game of plain.nsp (tools/make_fake_nsz.py: the first console, id 0100f00000010000)
    # once more as each container, with an update inside
    plain = 0x0100f00000010000
    put('dup', 'boxed.nup', Nup([base(plain, [(NAME_T, text('Boxed Nup')), (VERSION_T, text('1.0.0'))]),
                                 dict(kind=UPDATE, tid=plain, version=0x90000, meta=[(VERSION_T, text('9.0.0'))])]).data)
    put('dup', 'boxed.nx', Nx([nx_app(plain, platform=1, title='Boxed Nx',
                                      snaps=[dict(type=NX_BASE, version=0, display='1.0.0'), dict(type=NX_UPDATE, version=0x90000, display='9.0.0')],
                                      shown=1)]).data)

    with open(os.path.join(out, 'expect.txt'), 'w', encoding='utf-8', newline='\n') as f:
        f.write('\n'.join(sorted(expect)) + '\n')

    # ---- big/: valid files whose fields ask for a lot (nupnx_test big reads each in a process
    # of its own and says how long it took and how much memory it held). big/expect.txt:
    # "<file> | <what Read gives in Spanish>".
    big = []
    # Metadata blocks of 15 MiB, each nearly two million empty records of a type no one reads
    # after the ones that count; three packages, two blocks read.
    junk = struct.pack('<HHI', 0x0100, 0, 0) * ((15 << 20) // 8)

    def block(*recs):
        return b''.join(tlv(k, v) for k, v in recs) + junk

    many = Nup([base(N[21], None), dict(kind=UPDATE, tid=N[21], version=0x10000, meta=None), dict(kind=UPDATE, tid=N[21], version=0x20000, meta=None)],
               raw_meta={0: block((NAME_T, text('Many Records')), (VERSION_T, text('1.0.0'))), 1: block((VERSION_T, text('1.1.0'))),
                         2: block((VERSION_T, text('1.2.0')))})
    put('big', 'many-records.nup', many.data)
    big.append('many-records.nup | ' + expect_ok(N[21], 'Many Records', '', '1.2.0', holds='bu-', pkgs=3))
    # A game and six updates whose records all name the game's one block (regions must not
    # overlap, its §6.1.2): read once; the version is the game's.
    shared = Nup([base(N[22], None)] + [dict(kind=UPDATE, tid=N[22], version=(k + 1) << 16, meta=None) for k in range(6)],
                 raw_meta={0: block((NAME_T, text('Shared Meta')), (VERSION_T, text('1.0.0')))})
    sb = bytearray(shared.data)
    for k in range(1, 7):
        struct.pack_into('<QI', sb, shared.toc[0] + 0x30 + k * 0x40 + 0x20, shared.metas[0][0], shared.metas[0][1])
    put('big', 'shared-meta.nup', nup_fix(bytes(sb)))
    big.append('shared-meta.nup | ' + expect_ok(N[22], 'Shared Meta', '', '1.0.0', holds='bu-', pkgs=7))
    # A table of contents of half a gigabyte (the file is that long, all zeros past its head):
    # refused without being read through.
    size = 512 << 20
    head = bytearray(0x80 + 0x70)
    struct.pack_into('<4sHHQQ32sQQII', head, 0, b'NUP\x01', 0x80, 1, 0x80, size - 0x80, bytes(32), size, size, 1, 0)
    struct.pack_into('<4sI', head, 0x80, b'TOC\x01', 1)
    with open(os.path.join(out, 'big', 'huge-toc.nup'), 'wb') as f:
        f.write(head)
        f.truncate(size)
    big.append('huge-toc.nup | UNSUPPORTED')
    with open(os.path.join(out, 'big', 'expect.txt'), 'w', encoding='utf-8', newline='\n') as f:
        f.write('\n'.join(big) + '\n')

    # ---- fuzz: good files with small pictures, a few places changed, cut or grown
    small = lambda label, kind='jpeg': picture(label, kind, side=40)  # noqa: E731
    fm = [(NPDM_T, NPDM), (NACP_T, nacp(nacp_titles, '1.0.0')), (ICON_T, small('A')), (VERSION_T, text('1.0.0')), (NAME_T, text('Fuzz')),
          (PUBLISHER_T, text('Pub')), (BUILD_T, bytes(32)), (SOURCE_T, text('f.nsp')), (TITLES_T, localized([('ja', 'ファズ'), ('es', 'Fuzz ES')])),
          (ICONS_T, localized([('ja', small('B', 'png')), ('es', small('C'))]))]
    seeds = []
    for shift in (False, True):
        n = Nup([base(N[30], fm), dict(kind=UPDATE, tid=N[30], version=0x10000, meta=[(VERSION_T, text('1.1.0'))]),
                 dict(kind=ADDON, tid=N[30] + 0x1001, version=0, meta=None)], shift=shift)
        zones = [(0, 0x80), (0x80, 0x30 + 3 * 0x40), n.toc] + [m for m in n.metas if m[1]]
        seeds.append(('nup', n.data, zones))
    xa = dict(nx_app(X[30], title='Fuzz NX', publisher='Pub', icon=small('D'), nacp=nacp(nacp_titles, '1.0.0'), npdm=NPDM,
                     loc=[('ja', 'ファズ', small('E', 'png')), ('es', 'Fuzz ES', small('F'))],
                     snaps=[dict(type=NX_BASE, version=0, display='1.0.0'), dict(type=NX_UPDATE, version=0x10000, display='1.1.0'),
                            dict(type=NX_DLC, version=0, tid=X[30] + 0x1001)], shown=1))
    x0 = Nx([xa])
    x1 = Nx([dict(xa, title='Fuzz NX 2')], tail_at=al(len(x0.data), 16), generation=1)
    two = patch(x0.data + bytes(x1.tail_at - len(x0.data)) + x1.tail, 4096, x1.header)
    seeds.append(('nx', x0.data, [(0, 256), (4096, 256), x0.cat, x0.media, (x0.media[0], 32 + 64 * 6)]))
    seeds.append(('nx', two, [(0, 256), (4096, 256), x0.cat, x1.cat, x1.media, (x1.media[0], 32 + 64 * 6)]))

    rng = random.Random(seed)
    values = (0, 1, 0xff, 0x7f, 0x80, 0xffff, 0x10000, 0x7fffffff, 0x80000000, 0xffffffff, 0x100000000, 0x7fffffffffffffff, 0xffffffffffffffff)
    for i in range(fuzz):
        ext, good, zones = seeds[i % len(seeds)]
        b = bytearray(good)
        for _ in range(rng.randint(1, 5)):
            start, length = zones[rng.randrange(len(zones))]
            at = start + rng.randrange(max(1, length))
            how = rng.randrange(4)
            if how == 0:  # a few bytes
                for k in range(rng.choice((1, 1, 2, 4))):
                    if at + k < len(b):
                        b[at + k] = rng.choice((0, 0xff, 0x7f, 0x80, rng.randrange(256)))
            elif how == 1:  # a field of four or eight bytes, at its alignment
                width = rng.choice((4, 8))
                at -= at % 4
                v = rng.choice(values + (len(b), len(b) - 1, len(b) + 1, rng.randrange(len(b) + 1)))
                b[at:at + width] = struct.pack('<Q', v & 0xffffffffffffffff)[:width]
            elif how == 2:  # a run of one value
                b[at:at + rng.randrange(1, 64)] = bytes([rng.choice((0, 0xff))]) * rng.randrange(1, 64)
            else:  # a piece of the file copied over another
                src = rng.randrange(len(b))
                b[at:at + 32] = b[src:src + 32]
        r = rng.random()
        if r < 0.12:
            b = b[:rng.randrange(len(b) + 1)]
        elif r < 0.17:
            b += bytes(rng.randrange(256) for _ in range(rng.randrange(1, 300)))
        b = bytes(b)
        if rng.random() < 0.5:
            b = nup_fix(b) if ext == 'nup' else nx_header_fix(b)
        put('fuzz', 'f%05d.%s' % (i, ext), b)


if __name__ == '__main__':
    main()
