# Pictures of the screen controls: white glyphs (Phosphor Icons, MIT) for the app, and the small ones for the game's own texts and bars.
import asyncio, os, re, shutil, sys
from playwright.async_api import async_playwright
P='/home/claude/w/arte2/node_modules/@phosphor-icons/core/assets/'
def ph(n,k='fill'): return re.search(r'<svg[^>]*>(.*)</svg>',open(P+k+'/'+n+('-fill' if k=='fill' else '-'+k if k!='regular' else '')+'.svg').read(),re.S).group(1)
hair='<path d="M128 236c-46 0-70-34-71-76L18 132l38-8L34 62l50 28L108 18l32 48 44-34-2 56 52-14-36 52 36 28-44 12c-2 40-24 70-62 70z"/>'   # own drawing
G={'golpe':ph('hand-fist'),'ki':ph('meteor'),'guardia':ph('shield-chevron'),'dash':ph('caret-double-up'),'carga':ph('fire'),'rival':ph('crosshair-simple','bold'),'contra':ph('arrows-clockwise','bold'),'transformar':hair,'aliado':ph('users'),
 'pausa':ph('pause'),'volver':ph('arrow-u-up-left','bold'),'aceptar':ph('check','bold'),'volar':ph('caret-double-up'),'sentir':ph('broadcast','bold'),'habilidad':ph('lightning'),'mapa':ph('map-trifold'),'azar':ph('shuffle','bold'),'cambiar':ph('swap'),
 'izq':ph('caret-left','bold'),'der':ph('caret-right','bold'),'sube':ph('caret-up','bold'),'baja':ph('caret-down','bold'),'saltar':ph('fast-forward')}
grab=ph('hand-grabbing'); face=ph('smiley'); fuse=ph('unite'); move=ph('arrows-out-cardinal','bold'); rot=ph('arrows-clockwise','bold'); pin=ph('arrows-out','bold')
two=lambda a,b,v: f'<g transform="translate({"0 -52" if v else "-52 0"})">{a}</g><g transform="translate({"0 52" if v else "52 0"})">{b}</g>'
ud=two(G['sube'],G['baja'],1); lr=two(G['izq'],G['der'],0)
S=lambda b,w,h,vb: f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="{vb}" width="{w}" height="{h}" fill="#fff" color="#fff">{b}</svg>'
out={}
for k,v in G.items(): out['drawable-nodpi/i_'+k]=(S(v,192,192,'0 0 256 256'),192,192)
def small(g): return S(f'<circle cx="128" cy="128" r="124" fill="#fff"/><circle cx="128" cy="128" r="111" fill="#0d1a33"/><g transform="translate(50 50) scale(.61)">{g}</g>',112,112,'0 0 256 256')
def text(t): return S(f'<circle cx="128" cy="128" r="124"/><circle cx="128" cy="128" r="111" fill="#0d1a33"/><text x="124" y="172" text-anchor="middle" font-family="tx" font-size="128" fill="#fff">{t}</text>',112,112,'0 0 256 256')
M={}
def m(ids,g):
    for i in ids.split(): M['touch_'+i]=small(g)
m('menu_accept menu_accept_start story_next',G['aceptar']); m('menu_back story_back',G['volver']); m('menu_random',G['azar']); m('menu_switch',G['cambiar']); m('menu_page_left',G['izq']); m('menu_page_right story_page_right',G['der'])
for p in ('menu','battle','story'): m(p+'_up',G['sube']); m(p+'_down',G['baja']); m(p+'_left',G['izq']); m(p+'_right',G['der'])
m('story_menu_up battle_rise battle_rise_fast',G['sube']); m('story_menu_down battle_fall battle_fall_fast',G['baja']); m('battle_hit',G['golpe']); m('battle_blast',G['ki']); m('battle_guard',G['guardia']); m('battle_dash story_fly',G['dash']); m('battle_charge',G['carga']); m('battle_target',G['rival'])
m('battle_grab',grab); m('battle_emote',face); m('battle_transform special_transform1 special_transform2 special_transform3 special_detransform',hair); m('battle_fusion special_fusion1 special_fusion2 special_fusion3',fuse); m('battle_partner_left battle_partner_right story_partner_left story_partner_right',G['aliado'])
m('camera_left',G['izq']); m('camera_right',G['der']); m('camera_distance pinch',pin); m('story_concentration',G['sentir']); m('story_ability',G['habilidad']); m('story_map',G['mapa']); m('ud',ud); m('lr',lr); m('move',move); m('rotate',rot)
for k,t in (('skill1','H1'),('skill2','H2'),('dexplosion','EX'),('attack1','A1'),('attack2','A2'),('attack3','D')): M['touch_special_'+k]=text(t)
for k,v in M.items(): out['iconos/'+k]=(v,112,112)
pill=S('<rect x="2" y="2" width="236" height="84" rx="42"/><rect x="10" y="10" width="220" height="68" rx="34" fill="#0d1a33"/><g transform="translate(88 12) scale(.25)">'+G['saltar']+'</g>',240,88,'0 0 240 88')
for k in ('menu_start','battle_pause','story_skip'): out['iconos/touch_'+k]=(pill,240,88)
async def go(d):
    for x in ('drawable-nodpi','iconos'): shutil.rmtree(d+'/'+x,ignore_errors=True); os.makedirs(d+'/'+x)
    async with async_playwright() as p:
        b=await p.chromium.launch(); g=await b.new_page(); await g.goto('file:///home/claude/w/arte2/texto.html')
        for k,(s,w,h) in out.items():
            await g.set_viewport_size({'width':w,'height':h}); await g.evaluate('s=>{document.body.innerHTML=s; return document.fonts.ready.then(()=>1)}',s); await g.screenshot(path=f'{d}/{k}.png',omit_background=True)
        await b.close()
open('/home/claude/w/arte2/texto.html','w').write('<style>@font-face{font-family:tx;src:url(texto.ttf)}*{margin:0}svg{display:block}</style><span style="font-family:tx">.</span>')
asyncio.run(go('/home/claude/w/arte2/out'))
