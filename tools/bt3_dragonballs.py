#!/usr/bin/env python3
# BT3 dragon balls (wish screen, dragons, voices) as a TTT mod. First stage: raw material into mods/<mod>/_src and the wish lists into a report
#   --iso BT3_US.iso --iso BT3_EU.iso [--mod bt3_dragonballs] [--report esferas.txt]
import argparse, os, shutil, struct, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import char_ref_bt3 as crb
import bt3_tournament as tn

BASE = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
# file ids of the US disc (entry = id, base 1): backdrops 0x194 + dragon, dragons and balls. The EU disc has another order
US_FILES = 0xD47
RAW = {'stage_0': 0x194, 'stage_1': 0x195, 'stage_2': 0x196, 'dragon_0': 0xD3C, 'dragon_1': 0xD3D, 'dragon_2': 0xD45, 'balls': 0xD46, 'balls_gt': 0xD47}
VOICE, LINES = 0x85B7, 16
LISTS = ((0, 4, 1), (4, 7, 3), (11, 4, 1))   # first wish, count, granted
KIND = ('objeto', 'escenario', 'personaje', 'dinero')


def text(x):
    return ' '.join(x.decode('utf-16-le', 'replace').lstrip('\ufeff').split('\0')[0].split())


def lines(d):
    p = tn.split(d) if d else None
    return [text(x) for x in p] if p and all(x[:2] == b'\xff\xfe' for x in p if x) else None


def find(f, ents):
    for e in list(range(440, 500)) + list(range(400, 440)):
        try:
            top = tn.split(crb.leer(f, ents[e]))
            for k, s in enumerate(top or []):
                p = tn.sections(s)
                if len(p) > 13 and p[2] and len(p[2]) >= 0x78 and p[3] and b'mc_menu_plate_' in p[3] and b'mc_icon_play' in p[3]:
                    return e, k, p
        except (struct.error, IndexError, ValueError, TypeError):
            continue
    sys.exit('esferas: no encuentro la pantalla de deseos')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--iso', action='append', default=[])
    ap.add_argument('--mod', default='bt3_dragonballs')
    ap.add_argument('--mods', default=os.path.join(BASE, 'mods'))
    ap.add_argument('--report', default=os.path.join(BASE, 'esferas.txt'))
    a = ap.parse_args()
    if not a.iso:
        ap.print_help()
        return
    out, rep, models = os.path.join(a.mods, a.mod, '_src'), [], 0
    if os.path.isdir(out):
        shutil.rmtree(out)

    def say(s):
        print(s)
        rep.append(s)

    def write(rel, d):
        p = os.path.join(out, rel)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, 'wb') as g:
            g.write(d)

    for iso in a.iso:
        f, ents = crb.afs(iso, 'PZS3US1.AFS')
        hud = tn.split(crb.leer(f, ents[5]))
        lang = tn.hud.IDIOMA.get(tn.hashlib.sha1(hud[3]).hexdigest()[:16]) if hud and len(hud) > 3 else None
        lang = lang or os.path.splitext(os.path.basename(iso))[0].replace(' ', '_')
        e, k, p = find(f, ents)
        say('== %s (%s): pantalla en la entrada %d (base 1), seccion %d, %d entradas' % (os.path.basename(iso), lang, e + 1, k + 1, len(ents)))
        for i, d in enumerate(p):
            if d:
                write('%s/screen/%02d.bin' % (lang, i), d)
        say('secciones: ' + ' '.join('%d=%d' % (i, len(d)) for i, d in enumerate(p) if d))
        get = tn.sections(p[11])
        names = {'pantalla 1': lines(p[1]), 'pantalla 13': lines(p[13])}
        for i, d in enumerate(get):
            if d:
                names['premio %d' % i] = lines(d)
        names = {n: v for n, v in names.items() if v}
        say('textos: ' + ' '.join('%s=%d' % (n, len(v)) for n, v in names.items()))
        w = [struct.unpack_from('<iI', p[2], 8 * i) for i in range(15)]
        for n, (first, count, grant) in enumerate(LISTS):
            say('-- dragon %d, concede %d' % (n, grant))
            for i, kind in w[first:first + count]:
                t = ' | '.join('%s: %s' % (s, v[i - 1]) for s, v in names.items() if kind < 3 and 0 < i <= len(v) and v[i - 1])
                say('%s %d  %s' % (KIND[kind] if kind < 4 else kind, i, t[:400]))
        for n in ('pantalla 1', 'pantalla 13'):
            for i, s in enumerate(names.get(n, [])):
                say('%s.%d=%s' % (n, i, s))
        if len(ents) == US_FILES:
            for n, i in RAW.items():
                d = crb.leer(f, ents[i - 1])
                write('models/%s.bin' % n, d)
                x = tn.expand(d)
                s = tn.split(x)
                bad = s and any(q[:4] == b'IECS' for q in s)
                models += not bad
                say('modelo %s: entrada %d (base 1), %d bytes, partes %s%s' % (n, i, len(d), [len(q) for q in s] if s else x[:16].hex(), ' ES UN BANCO DE SONIDO' if bad else ''))
        g, voc = crb.afs(iso, 'PZS3US2.AFS')
        n = 0
        for alt in (0, tn.ALT):
            for i in range(LINES):
                r = tn.adx_wav(crb.leer(g, voc[VOICE + alt + i - tn.AFS2]))
                if r:
                    write('%s/voice_%d/%02d.wav' % (lang, 1 if alt else 0, i), r[0])
                    n += 1
        say('voces: %d de %d' % (n, 2 * LINES))
    say('modelos y fondos: %d de %d' % (models, len(RAW)))
    with open(a.report, 'w', encoding='utf-8', newline='\n') as h:
        h.write('\n'.join(rep) + '\n')


if __name__ == '__main__':
    main()
