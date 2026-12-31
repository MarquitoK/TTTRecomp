# Art of the screen controls: python3 arte.py <out dir>
import numpy as np, sys, os
from PIL import Image, ImageFilter
from scipy.ndimage import gaussian_filter, zoom
O = sys.argv[1] if len(sys.argv) > 1 else 'out'; os.makedirs(O, exist_ok=True)
N = 768; y, x = np.mgrid[0:N, 0:N]; X = (x + .5) / N * 2 - 1; Y = (y + .5) / N * 2 - 1; R = np.hypot(X, Y); T = np.arctan2(Y, X)
rng = np.random.default_rng(7)
def ss(a, b, v): t = np.clip((v - a) / (b - a), 0, 1); return t * t * (3 - 2 * t)
def noise(f, seed, oct=4):
    r = np.random.default_rng(seed); o = np.zeros((N, N)); a = 1
    for i in range(oct):
        n = f * 2 ** i + 3; g = r.random((n, n)); z = zoom(g, N / (n - 3) , order=3)[:N, :N]; o += a * z; a *= .5
    o -= o.min(); return o / o.max()
def samp(img, u, v): iu = np.clip(((u + 1) / 2 * N).astype(int), 0, N - 1); iv = np.clip(((v + 1) / 2 * N).astype(int), 0, N - 1); return img[iv, iu]
class L:
    def __init__(s): s.c = np.zeros((N, N, 3)); s.a = np.zeros((N, N))
    def over(s, col, a):
        a = np.clip(a, 0, 1); col = np.asarray(col, float); col = np.broadcast_to(col, (N, N, 3)); na = a + s.a * (1 - a); m = na > 1e-6
        s.c[m] = ((col * a[..., None] + s.c * (s.a * (1 - a))[..., None])[m]) / na[m][:, None]; s.a = na; return s
    def save(s, n, size=256):
        im = np.dstack([s.c * 255, s.a * 255]); pm = im.copy(); pm[..., :3] *= s.a[..., None]; k = N // size; pm = pm[:k * size, :k * size].reshape(size, k, size, k, 4).mean((1, 3)); a = pm[..., 3:4] / 255; rgb = np.where(a > 1e-4, pm[..., :3] / np.maximum(a, 1e-4), 255)
        Image.fromarray(np.dstack([np.clip(rgb, 0, 255), pm[..., 3]]).astype('uint8'), 'RGBA').save(f'{O}/{n}.webp', lossless=True, method=6, exact=True)
def ramp(v, st):
    ks = [k for k, _ in st]; return np.dstack([np.interp(v, ks, [c[i] for _, c in st]) for i in range(3)])
W = (1, 1, 1); NAVY = (.03, .06, .14)
def ring(l, r, w, a, col=W, arcs=None, soft=.006):
    m = ss(r - w / 2 - soft, r - w / 2, R) * (1 - ss(r + w / 2, r + w / 2 + soft, R))
    if arcs is not None: m = m * arcs
    return l.over(col, m * a)
def arc(c, w, soft=.35):   # around angle c (degrees), w wide, fading to the ends
    d = np.abs((np.degrees(T) - c + 180) % 360 - 180); return 1 - ss(w / 2 * (1 - soft), w / 2, d)
def glass(tint, r=.80, dark=.50):   # smoked glass: clear in the middle, denser at the edge, lit from below by its own energy
    l = L(); l.over((0, 0, 0), .30 * np.exp(-((R - r) / .09) ** 2) * (R > r)); m = 1 - ss(r - .006, r + .006, R)
    l.over(ramp(R / r, [(0, NAVY), (1, (.02, .03, .08))]), m * (dark * (.55 + .45 * (R / r) ** 2)))
    l.over(tint, m * .55 * np.clip((Y + .15) / .95, 0, 1) ** 1.6 * (R / r) ** 2)
    ring(l, r, .010, .34); ring(l, r, .022, .95, W, arc(-125, 95)); ring(l, r, .022, .95, tint, arc(55, 110)); ring(l, r + .085, .010, .55, W, arc(-125, 44, .1)); ring(l, r + .085, .010, .55, W, arc(55, 44, .1))
    return l
def glow(m, s): g = gaussian_filter(m, s * N / 2); return g / max(g.max(), 1e-6)
def shape(l, m, tint, g=.10, ga=.8, top=(1, 1, 1), low=None):   # a bright sign with its light around
    l.over(tint, glow(m, g) * ga * (R < .80)); low = low or tuple(.72 + .28 * c for c in tint); return l.over(ramp((Y + .5), [(0, top), (1, low)]), m)
def poly(p, k=4):
    from PIL import ImageDraw
    im = Image.new('L', (N * 2, N * 2)); d = ImageDraw.Draw(im); d.polygon([((a + 1) * N, (b + 1) * N) for a, b in p], fill=255); return np.asarray(im.resize((N, N), Image.LANCZOS)) / 255.
def both(*m):
    m = [np.broadcast_to(np.asarray(k, float), (N, N)) for k in m]; return np.clip(np.max(m, 0), 0, 1)
BLUE, GOLD, TEAL, EMB, VIO = (.22, .66, 1), (1, .72, .16), (.35, .86, .95), (1, .42, .10), (.62, .52, 1)
def ki():
    l = glass(BLUE); r0 = .40; n1, n2 = noise(5, 1), noise(9, 2)
    a = T + 2.4 * np.exp(-R * 2.2); u, v = np.cos(a) * R, np.sin(a) * R; f = samp(n1, u * 1.1 + .25 * (n2 - .5), v * 1.1 + .25 * (n2 - .5)); fil = np.clip(1 - np.abs(f - .5) * 9, 0, 1) ** 1.6
    l.over(BLUE, np.exp(-(np.maximum(R - r0 * .9, 0) / .13) ** 2) * .75 * (R < .80)); e = R / r0; m = 1 - ss(.97, 1.03, e)
    l.over(ramp(e, [(0, W), (.38, (.80, .95, 1)), (.72, (.22, .66, 1)), (1, (.05, .30, .85))]), m); l.over(W, m * fil * .75 * ss(.15, .5, e)); l.over(W, m * ss(.86, .98, e) * .8 * np.clip(.55 - Y * 1.3, 0, 1))
    for c, ln in ((-38, .26), (142, .26), (52, .13), (-128, .13)):   # a crossed gleam
        d = np.radians(c); p, q = X * np.cos(d) + Y * np.sin(d), -X * np.sin(d) + Y * np.cos(d); l.over(W, (p > 0) * np.exp(-(q / .012) ** 2) * (1 - ss(r0 * .6, r0 + ln, p)) * .9)
    return l
def flame(cx, cy, w, h, seed, bend=.22):
    n = noise(4, seed, 3); t = np.clip((cy - Y) / h, -.4, 1.2); dx = (X - cx) + (n - .5) * bend * np.clip(t, 0, 1) * 2 - .05 * np.sin(t * 5 + seed) * np.clip(t, 0, 1)
    wd = w * np.sqrt(np.clip(1 - np.clip(-t / .28, 0, 1) ** 2, 0, 1)) * np.where(t > 0, np.clip(1 - t, 0, 1) ** .72, 1); return (1 - ss(.80, 1.02, np.abs(dx) / np.maximum(wd, 1e-3))) * (t < 1) * (t > -.28)
def carga():
    l = glass(GOLD); o = both(flame(0, .30, .33, 1.02, 3, .30), flame(-.27, .24, .13, .66, 5, .30), flame(.27, .26, .13, .58, 9, .30)); i = both(flame(0, .29, .22, .80, 3, .26), flame(-.25, .22, .06, .36, 5), flame(.25, .24, .06, .32, 9)); k = flame(0, .27, .14, .58, 3, .20)
    l.over(GOLD, glow(o, .13) * .95 * (R < .80)); l.over(ramp(Y + .70, [(0, (1, .62, .08)), (1, (1, .86, .30))]), gaussian_filter(o, 5) * .90); l.over((1, .94, .60), gaussian_filter(i, 7)); l.over(W, gaussian_filter(k, 9)); return l
def hexd(X, Y): q = np.abs(X); p = np.abs(Y); return np.maximum(q * .866 + p * .5, p)
def guardia():
    l = glass(TEAL); H = hexd(Y, X); r = .50; m = 1 - ss(r - .006, r + .006, H); s = .155; gx, gy = X / s, Y / s; best = np.full((N, N), 9.)
    for ox, oy in ((0, 0), (.866, 1.5)): best = np.minimum(best, hexd(((gy - oy + 1.5) % 3 - 1.5), ((gx - ox + .866) % 1.732 - .866)))
    cell = ss(.76, .84, best); fade = np.clip((H / r) ** 1.4 * (1.15 - .75 * (Y + .5)), 0, 1)
    l.over(TEAL, glow(ss(r - .03, r, H) * m, .07) * .75 * (R < .80)); l.over(ramp(Y + .5, [(0, (.62, .95, 1)), (1, (.10, .42, .75))]), m * (.16 + .42 * fade)); l.over((.90, 1, 1), m * cell * fade * .75)
    e = ss(r - .045, r - .038, H) * m; l.over(ramp(Y + .5, [(0, W), (1, (.55, .92, 1))]), e); l.over(W, m * np.exp(-((X * .8 + Y + .28) / .05) ** 2) * .35); return l
def star(l, x0, y0, s, a=1):
    p, q = X - x0, Y - y0; return l.over(W, a * np.clip(np.exp(-(q / (.012 * s)) ** 2) * np.exp(-(p / (.13 * s)) ** 2) + np.exp(-(p / (.012 * s)) ** 2) * np.exp(-(q / (.13 * s)) ** 2) + np.exp(-(np.hypot(p, q) / (.035 * s)) ** 2), 0, 1))
def swirl(r, w, c0, span, head=.17):   # curved arrow
    d = (np.degrees(T) - c0) % 360; m = (np.abs(R - r) < w * (.35 + .65 * np.clip(d / span, 0, 1)) / 2) & (d < span); a = np.radians(c0 + span); px, py = np.cos(a) * r, np.sin(a) * r; tx, ty = -np.sin(a), np.cos(a); nx, ny = np.cos(a), np.sin(a)
    return both(gaussian_filter(m.astype(float), 1.2), poly([(px + tx * head, py + ty * head), (px + nx * head * .72, py + ny * head * .72), (px - nx * head * .72, py - ny * head * .72)]))
def contra(): l = glass(EMB, dark=.30); l.over((1, .36, .05), (R < .80) * .60 * (.4 + .6 * (R / .8) ** 2)); return shape(l, both(swirl(.40, .13, -160, 118), swirl(.40, .13, 20, 118)), (1, .75, .3), .08, .9)
def bolt(): return poly([(.10, -.52), (-.30, .08), (-.04, .08), (-.12, .52), (.32, -.12), (.05, -.12)])
def fist(k=1.0, cx=0, cy=0):
    p = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'golpe.png'); p = p if os.path.exists(p) else p.replace('golpe.png', 'arte_golpe.png'); m = np.asarray(Image.open(p).convert('RGBA').resize((N, N), Image.LANCZOS))[..., 3] / 255.
    return samp(m, (X - cx) / k, (Y - cy) / k) * (np.abs(X - cx) < k) * (np.abs(Y - cy) < k)
def fuerte():   # ki blast during a combo: one more blow
    l = glass(EMB, dark=.45); r = np.random.default_rng(11)
    for i in range(16): d = i * np.pi / 8 + r.uniform(-.1, .1); p, q = X * np.cos(d) + Y * np.sin(d), -X * np.sin(d) + Y * np.cos(d); a, b = .46, r.uniform(.64, .76); l.over((1, .72, .25), (p > a) * (p < b) * (np.abs(q) < .035 * (1 - (p - a) / (b - a))))
    return shape(l, fist(.50), EMB, .10, 1)
def burla():
    l = L(); l.over(NAVY, .50 * (1 - ss(.80, .81, R))); ring(l, .80, .025, .55); b = both((np.abs(X) < .40) * (np.abs(Y + .07) < .20), (np.abs(X) < .30) * (np.abs(Y + .07) < .30), *[np.hypot(np.abs(X) - .30, np.abs(Y + .07) - .20) < .10], poly([(-.22, .15), (.02, .15), (-.24, .48)]))
    h = both(poly([(-.055, -.28), (.055, -.28), (.035, .00), (-.035, .00)]), np.hypot(X, Y - .085) < .05); return l.over(W, gaussian_filter(np.clip(b - h, 0, 1), 1.2))
def sentir():
    l = glass(VIO); m = 1 - ss(.10, .115, R)
    for i, r in enumerate((.24, .38, .52)): m = both(m, (np.abs(R - r) < .026) * both(arc(0, 100 - i * 8, .06), arc(180, 100 - i * 8, .06)))
    return shape(l, gaussian_filter(m.astype(float), 1.2), VIO)
def volar():
    c = lambda b, h, w: [(0, b - h), (w, b), (w, b + .17), (0, b - h + .19), (-w, b + .17), (-w, b)]; m = both(poly(c(-.10, .38, .40)), poly(c(.20, .30, .30)) * .85); t = np.clip((Y - .18) / .36, 0, 1); m = both(m, (np.abs(X) < .035 * (1 - t)) * (Y > .16) * (Y < .54))
    return shape(glass(BLUE), gaussian_filter(m, 1.0), BLUE)
def fole(a, b, up): return [(a, -.34 + up), (b, -.34 - up), (b, .34 - up), (a, .34 + up)]
def mapa(): return shape(glass(TEAL, dark=.5), both(poly(fole(-.46, -.17, .07)), poly(fole(-.13, .13, -.07)), poly(fole(.17, .46, .07))), TEAL, .08, .5)
def sigue(): return shape(glass(GOLD), both(poly([(-.30, -.36), (.16, 0), (-.30, .36), (-.14, 0)]), poly([(.04, -.36), (.50, 0), (.04, .36), (.20, 0)])), GOLD, .08, .6)
def rival():
    l = L(); l.over((0, 0, 0), .35 * np.exp(-((R - .62) / .10) ** 2)); q = both(arc(45, 62, .05), arc(135, 62, .05), arc(-45, 62, .05), arc(-135, 62, .05)); ring(l, .62, .055, 1, W, q)
    for c in range(4): d = np.radians(90 * c); p, s = X * np.cos(d) + Y * np.sin(d), -X * np.sin(d) + Y * np.cos(d); l.over(W, ss(.44, .45, p) * (1 - ss(.80, .81, p)) * (1 - ss(.022, .028, np.abs(s))))
    return l.over(EMB, 1 - ss(.10, .115, R))
def aliado(): l = L(); l.over(NAVY, .55 * (1 - ss(.80, .81, R))); ring(l, .80, .03, .7); return shape(l, both(swirl(.40, .15, -165, 112, .2), swirl(.40, .15, 15, 112, .2)), BLUE, .06, .5)
def pausa(): l = L(); l.over(NAVY, .45 * (1 - ss(.80, .81, R))); ring(l, .80, .025, .5); return l.over(W, both(poly([(-.26, -.32), (-.08, -.32), (-.08, .32), (-.26, .32)]), poly([(.08, -.32), (.26, -.32), (.26, .32), (.08, .32)])))
def empuja():
    l = L(); n = noise(6, 21); k = R * (1 + .10 * (n - .5)); l.over((1, .45, .08), np.exp(-(np.maximum(R - .55, 0) / .16) ** 2) * .85); l.over(ramp(k / .62, [(0, W), (.40, (1, .95, .72)), (.75, (1, .66, .14)), (1, (.95, .30, .04))]), 1 - ss(.60, .63, R)); ring(l, .62, .02, .95)
    for i in range(18): d = rng.uniform(0, 2 * np.pi); p, q = X * np.cos(d) + Y * np.sin(d), -X * np.sin(d) + Y * np.cos(d); l.over(W, (p > .66) * np.exp(-(q / .007) ** 2) * (1 - ss(.70, rng.uniform(.80, .98), p)) * .8)
    return l
def impacto():   # where a finger hits: rays of a comic impact
    l = L(); r = np.random.default_rng(4)
    for i in range(22): d = i * 2 * np.pi / 22 + r.uniform(-.09, .09); p, q = X * np.cos(d) + Y * np.sin(d), -X * np.sin(d) + Y * np.cos(d); a, b = r.uniform(.26, .40), r.uniform(.62, .98); l.over(W, (p > a) * (p < b) * (np.abs(q) < .020 * (1 - (p - a) / (b - a)) * 1.6))
    l.a = gaussian_filter(l.a, 1.2); return l
G = dict(ki=ki, carga=carga, guardia=guardia, contra=contra, habilidad=lambda: shape(glass(GOLD), bolt(), GOLD), sentir=sentir, volar=volar, mapa=mapa, sigue=sigue, rival=rival, aliado=aliado, pausa=pausa, empuja=empuja, impacto=impacto, fuerte=fuerte, burla=burla)
for n, f in G.items():
    if len(sys.argv) < 3 or n in sys.argv[2:]: f().save('c_' + n, 384 if n in ('empuja', 'impacto') else 256)
