#!/usr/bin/env python3
# TTT characters with BT3's effect textures (twice the size): mods/<mod>/Packfile/Characters, from the user's own BT3 disc
#   --iso BT3.iso [--mod BT3_Effects] [--report efectos.txt]
import argparse, collections, hashlib, os, shutil, struct, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bt3_open as b3
import char_ref_bt3 as crb
import bt3_tournament as tn

BASE = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
CHARA, CHARAS, US_FILES = 0x590, 161, 0xD47   # US disc: 10 files per character from this id (base 1), the last one its effects
report = []


def say(s):
    print('efectos: ' + s)
    report.append(s)


def pak(d, end):
    if len(d) < 8:
        return None
    n = struct.unpack_from(end + 'I', d, 0)[0]
    if not 1 <= n <= 1024 or 8 + 4 * n > len(d):
        return None
    o = struct.unpack_from(end + '%dI' % (n + 1), d, 4)
    if o[0] < 8 + 4 * n or any(a > b for a, b in zip(o, o[1:])) or o[n] > len(d):
        return None
    return [d[a:b] for a, b in zip(o, o[1:])]


def sheet(x):   # texture sheets of both games start {count, 8}
    if len(x) < 0x60:
        return 0
    n, k = struct.unpack_from('<2I', x, 0)
    return n if k == 8 and 1 <= n <= 64 else 0


def key(parts):   # everything but the textures is the same byte by byte in both games
    h = hashlib.sha1()
    for x in parts:
        x = bytes(x)
        n = sheet(x)
        h.update(b'T%d' % n if n else b'D' + x.rstrip(b'\0'))
        h.update(b'|')
    return h.digest()


def atex(x):   # TTT sheet: average colour of each image
    out = []
    for k in range(sheet(x)):
        e = 0x20 + 0x60 * k
        px, pl, n, m = struct.unpack_from('<4I', x, e)
        px, pl, fmt = px * 4, pl * 4, x[e + 0x2B]
        idx = x[px:px + n]
        if fmt == 8:
            idx = bytes(v for b in idx for v in (b & 15, b >> 4))
        out.append(mean(collections.Counter(idx), x[pl:pl + m]))
    return out


def dbt(x):
    r = b3.texturas_dbt(x)
    if r is None or any(t[2] is None for t in r):
        return None
    return [mean(collections.Counter(t[2]), t[3]) for t in r]


def mean(c, pal):   # light of the image: colour by alpha, and alpha
    s, n = [0.0] * 4, sum(c.values()) or 1
    for i, k in c.items():
        p = pal[4 * i:4 * i + 4]
        if len(p) == 4:
            a = min(p[3], 128) / 128
            for j in range(3):
                s[j] += p[j] * a * k
            s[3] += a * 255 * k
    return [v / n for v in s]


def distance(ttt, bt3):
    worst = 0.0
    for a, b in zip(ttt, bt3):
        if not sheet(bytes(a)):
            continue
        p, q = atex(bytes(a)), dbt(bytes(b))
        if q is None or len(p) != len(q):
            return 999.0
        for u, v in zip(p, q):
            worst = max(worst, max(abs(i - j) for i, j in zip(u, v)))
    return worst


def packs(iso):
    f, ents = crb.afs(iso, 'PZS3US1.AFS')
    ids = [CHARA + 10 * n + 8 for n in range(CHARAS)] if len(ents) == US_FILES else range(len(ents))
    out, chars = collections.defaultdict(dict), 0
    for i in ids:
        if i >= len(ents) or not 0x1000 < ents[i][1] < 0x800000:
            continue
        f.seek(ents[i][0])
        h = f.read(16)
        if not b3.es_eff(h) and not crb.es_cmp1(h, ents[i][1]):
            continue
        try:
            d = tn.expand(crb.leer(f, ents[i]))
        except (struct.error, IndexError):
            continue
        if not b3.es_eff(d):
            continue
        top = pak(d, '<')
        if not top:
            continue
        chars += 1
        for x in top[:5] + (pak(top[5], '<') or []):
            p = pak(x, '<')
            if p and any(sheet(q) for q in p):
                out[key(p)][hashlib.sha1(x).digest()] = (x, p)
    say('%s: efectos de %d personajes, %d paks distintos' % (os.path.basename(iso), chars, len(out)))
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--iso', required=True)
    ap.add_argument('--mods', default=os.path.join(BASE, 'mods'))
    ap.add_argument('--assets', default=os.path.join(BASE, 'assets', 'Packfile'))
    ap.add_argument('--mod', default='BT3_Effects')
    ap.add_argument('--report', default='efectos.txt')
    ap.add_argument('--limit', type=float, default=16.0)
    a = ap.parse_args()
    bt3 = packs(a.iso)
    if not bt3:
        sys.exit('efectos: no hay personajes en ese disco')
    src, root = os.path.join(a.assets, 'Characters'), os.path.join(a.mods, a.mod)
    to = os.path.join(root, 'Packfile', 'Characters')
    if os.path.isdir(to):
        shutil.rmtree(to)
    st, seen, chars, size, new = collections.Counter(), {}, set(), 0, 0
    for r, _, fs in sorted(os.walk(src)):
        rel = os.path.relpath(r, src).replace(os.sep, '/')
        if '/3_effects' not in '/' + rel:
            continue
        for n in sorted(fs):
            if not n.endswith('.pak'):
                continue
            with open(os.path.join(r, n), 'rb') as g:
                d = g.read()
            p = pak(d, '>')
            if not p or not any(sheet(x) for x in p):
                st['sin texturas'] += 1
                continue
            h = hashlib.sha1(d).digest()
            if h not in seen:
                best = None
                for x, q in bt3.get(key(p), {}).values():
                    m = distance(p, q)
                    if best is None or m < best[0]:
                        best = (m, x)
                seen[h] = [best, None]
                if best is None or best[0] > a.limit:
                    say('%s/%s: %s' % (rel, n, 'sin igual en BT3' if best is None else 'colores propios de TTT (%.0f)' % best[0]))
            best, done = seen[h]
            if best is None:
                st['sin igual en BT3'] += 1
                continue
            if best[0] > a.limit:
                st['colores propios de TTT'] += 1
                continue
            dst = os.path.join(to, rel, n)
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            size += len(best[1])
            try:
                if not done:
                    raise OSError
                os.link(done, dst)
            except OSError:
                with open(dst, 'wb') as g:
                    g.write(best[1])
                new += len(best[1])
            seen[h][1] = seen[h][1] or dst
            st['a tamano BT3'] += 1
            chars.add(rel.split('/color_')[0])
    with open(os.path.join(root, 'mod.txt'), 'w', encoding='utf-8', newline='\n') as g:
        g.write('id=bt3_effects\nnombre=BT3 Effects\nversion=1\netiquetas=vfx\ndescripcion=Budokai Tenkaichi 3 full size effect textures for the TTT characters.\n')
    say('%d personajes y formas; ' % len(chars) + ', '.join('%s %d' % (k, v) for k, v in st.most_common()))
    say('mod en %s: %.1f MB (%.1f MB en disco)' % (os.path.relpath(root, os.path.abspath(BASE)), size / 1048576, new / 1048576))
    with open(a.report, 'w', encoding='utf-8', newline='\n') as h:
        h.write('\n'.join(report) + '\n')


if __name__ == '__main__':
    main()
