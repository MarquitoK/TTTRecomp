#!/usr/bin/env python3
# Makes the data file that the Android app loads: game files, assets (sound left as in the disc) and an optional saved game.
#   python3 tools/android_data.py --iso game/game_original.iso --out ttt_datos.bin [--save generated/src/guardado_prueba]
# File: "TTTD1\n", then a gzip stream of records: u16 name length, u32 size, name, bytes; a name ending in / is an empty folder (a pak whose files are all shared); a record without a name ends it and carries the number of files
import argparse, os, shutil, struct, subprocess, sys, tempfile, time, zlib

REPO = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--iso', required=True)
    ap.add_argument('--out', required=True)
    ap.add_argument('--save')
    ap.add_argument('--root', help='folder already prepared (skips the ISO)')
    a = ap.parse_args()
    t0 = time.time()
    tmp = None
    root = a.root
    if not root:
        tmp = root = tempfile.mkdtemp(prefix='ttt_android_')
        for d in ('recompiler', 'patchers', 'games', 'tools'):
            shutil.copytree(os.path.join(REPO, d), os.path.join(root, d), ignore=shutil.ignore_patterns('__pycache__', 'applied.json', '*.exe'))
        os.makedirs(os.path.join(root, 'runtime'))
        run = lambda *c: subprocess.run([sys.executable, os.path.join(root, 'tools', c[0]), *c[1:]], cwd=root, check=True, stdout=subprocess.DEVNULL)
        print('1/3 juego', flush=True)
        run('build_from_iso.py', '--iso', os.path.abspath(a.iso), '--root', root, '--until', 'parches')
        print('2/3 recursos', flush=True)
        run('port_assets.py', '--colors', 'all', '--no-audio', '--iso', os.path.abspath(a.iso))
    print('3/3 archivo', flush=True)
    items = []
    def add(top, skip=()):
        for dp, dn, fn in os.walk(os.path.join(root, top)):
            rel = os.path.relpath(dp, root).replace('\\', '/')
            dn[:] = sorted(d for d in dn if rel + '/' + d not in skip and d != '__pycache__')
            items.extend((rel + '/' + f, os.path.join(dp, f)) for f in sorted(fn))
            if not fn and not dn:
                items.append((rel + '/', None))
    items.append(('game/EBOOT.OLD', os.path.join(root, 'game', 'EBOOT.OLD')))
    add('game/overlays')
    add('games', ('games/ttt/asset_patches',))
    add('assets', ('assets/cache',))
    if a.save:
        for dp, dn, fn in os.walk(a.save):
            rel = os.path.relpath(dp, a.save).replace('\\', '/')
            items.extend(('generated/src/save/' + ('' if rel == '.' else rel + '/') + f, os.path.join(dp, f)) for f in fn)
    z = zlib.compressobj(5, zlib.DEFLATED, 31)
    total = 0
    with open(a.out, 'wb') as o:
        o.write(b'TTTD1\n')
        for name, path in items:
            d = open(path, 'rb').read() if path else b''
            n = name.encode()
            o.write(z.compress(struct.pack('<HI', len(n), len(d)) + n + d))
            total += len(d)
        o.write(z.compress(struct.pack('<HI', 0, len(items))) + z.flush())
    if tmp:
        shutil.rmtree(tmp, ignore_errors=True)
    print('listo: %s, %d archivos, %.0f MB (%.0f sin comprimir), %d s' % (a.out, len(items), os.path.getsize(a.out) / 1e6, total / 1e6, time.time() - t0))


main()
