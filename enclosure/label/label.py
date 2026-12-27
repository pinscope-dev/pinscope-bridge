"""Sticker for the lid: writes label-*.svg (label-plain: without the Pinscope name and logo), print.html (1:1, A4) and mockup.html.
Millimetres, same axes as enclosure.py but y down."""
import os
os.chdir(os.path.dirname(os.path.abspath(__file__)))
F = '../../docs/fonts/ibm-plex-'
CSS = f"""@font-face{{font-family:S;font-weight:600;src:url({F}sans-latin-600-normal.woff2)}}
@font-face{{font-family:M;font-weight:600;src:url({F}mono-latin-600-normal.woff2)}}
@font-face{{font-family:M;font-weight:500;src:url({F}mono-latin-500-normal.woff2)}}"""
PINS = ['GND', '5V', 'PWR', 'TX', 'RX', 'RST', 'BOOT', '3V3']
THEMES = {'light': ('#f7f6f1', '#17191c', '#5b6066', '#0a7183'), 'dark': ('#17191c', '#f1f1ec', '#a9afb3', '#3cc6d6')}
# outline: the whole lid, 1 mm from its edge; openings for the button and the J2 and J3 pins; the screws come from below.
# KEY is a second sticker, on the button's tongue. The light shines through a window without ink.
OUT = ('M2-1.5H62a3.5 3.5 0 0 1 3.5 3.5V46a3.5 3.5 0 0 1-3.5 3.5H49.2a.8.8 0 0 1-.8-.8V47.2a.8.8 0 0 0-.8-.8H15a.8.8 0 0 0-.8.8V48.7'
       'a.8.8 0 0 1-.8.8H2a3.5 3.5 0 0 1-3.5-3.5V2a3.5 3.5 0 0 1 3.5-3.5z')
HOLES = ('M23.4 30.2h21a.8.8 0 0 1 .8.8v3.2a.8.8 0 0 1-.8.8h-21a.8.8 0 0 1-.8-.8v-3.2a.8.8 0 0 1 .8-.8z'
         'M59 26.1h2.8a.8.8 0 0 1 .8.8v11a.8.8 0 0 1-.8.8h-2.8a.8.8 0 0 1-.8-.8v-11a.8.8 0 0 1 .8-.8z'
         'M36.9 6h21.1a1 1 0 0 1 1 1v7a1 1 0 0 1-1 1h-21.1a1 1 0 0 1-1-1v-7a1 1 0 0 1 1-1z')
KEY = 'M37.7 7.8h18.7a.8.8 0 0 1 .8.8v3.8a.8.8 0 0 1-.8.8h-18.7a.8.8 0 0 1-.8-.8v-3.8a.8.8 0 0 1 .8-.8z'
KEYS = {'light': '#dcdad1', 'dark': '#3d4247'}

def t(x, y, s, size, fill, a='start', rot=None, fam='M', w=600, sp=0):
    r = f' transform="rotate({rot} {x} {y})"' if rot else ''
    if fam == 'M' and size < 3.5:     # the printer's thinnest line is 0.25 mm
        r += f' stroke="{fill}" stroke-width="{.05 if w == 600 else .08}" stroke-linejoin="round"'
    return f'<text x="{x}" y="{y}" font-family="{fam}" font-weight="{w}" font-size="{size}" letter-spacing="{sp}" fill="{fill}" text-anchor="{a}" dominant-baseline="central"{r}>{s}</text>'

def label(theme, cut=False, lit=False, brand=True):
    bg, ink, dim, teal = THEMES[theme]
    o = f'<path d="{OUT}{HOLES}" fill="{bg}" fill-rule="evenodd"' + (' stroke="#e3007b" stroke-width=".1"/>' if cut else '/>')
    o += f'<circle cx="28.5" cy="8.5" r="2" fill="{"#ffffff" if not lit else "#5ee896"}" stroke="{dim}" stroke-width=".25"/>'
    o += t(25, 8.5, 'STATUS', 2.4, dim, 'end', w=500, sp=.15)
    o_cut = ' stroke="#e3007b" stroke-width=".1"' if cut else ''
    o += f'<path d="{KEY}" fill="{KEYS[theme]}"{o_cut}/>' + t(47.05, 10.6, 'RESET', 2.6, ink, 'middle', sp=.3)
    if brand:
        o += f'<g transform="translate(.4 14.1) scale(.36)" fill="none" stroke-linecap="round" stroke-linejoin="round"><g stroke="{ink}" stroke-width="2.2"><path d="M3.5 11H7M3.5 16H7M3.5 21H7M25 11h3.5M25 16h3.5M25 21h3.5"/><rect x="7" y="7" width="18" height="18" rx="3.5"/></g><path stroke="{teal}" stroke-width="2.4" d="M10.5 18h2.5l2-6.5 3 9.5 2-5.5h1.5"/></g>'
        o += t(12.3, 19.7, 'Pinscope', 6, ink, fam='S', sp=-.09) + t(39, 20.3, 'Bridge', 3.4, dim, w=500)
    else:        # your own name goes here
        o += t(1.5, 19.7, 'Serial bridge', 5, ink, fam='S', sp=-.05)
    # the header and the terminal have the same order
    for i, p in enumerate(PINS):
        o += t(round(25 + 2.54 * i, 2), 29.3, p, 2.15, ink, rot=-90)
        o += t(round(18 + 3.81 * i, 2), 45.4, p, 2.9, ink, rot=-90)
    for i, p in enumerate(('3V3', 'IO1', 'IO0', 'GND')):
        o += t(57.4, round(28.6 + 2.54 * i, 2), p, 2.1, ink, 'end')
    o += t(53.1, 44, 'LOGIC', 2.1, dim, 'middle', w=500) + t(53.1, 47.1, '3V3 5V', 2.3, ink, 'middle')
    return o

def case(dark, theme):
    b, hi, ed, side = ('#1d1e20', '#2b2d30', '#0c0d0e', '#131416') if dark else ('#f2f1ee', '#ffffff', '#c9c8c4', '#d9d8d4')
    o = '<rect x="-2.5" y="-2.5" width="69" height="53" rx="4.5" fill="%s"/>' % side
    # plug under the cut lid
    o += '<rect x="16" y="44.6" width="30.6" height="11.4" rx=".5" fill="#2d9355"/><rect x="16" y="52.6" width="30.6" height="3.4" fill="#237544"/>'
    for i in range(8):
        x = 18 + 3.81 * i
        o += f'<circle cx="{x}" cy="50" r="1.35" fill="#c9cdd0"/><path d="M{x-.9} 50.6l1.8-1.2" stroke="#5e6468" stroke-width=".45"/>'
    o += f'<path d="M2-2.5H62a4.5 4.5 0 0 1 4.5 4.5V46a4.5 4.5 0 0 1-4.5 4.5H47.6V47.4H15V50.5H2A4.5 4.5 0 0 1-2.5 46V2A4.5 4.5 0 0 1 2-2.5z" fill="{b}" stroke="{ed}" stroke-width=".25"/>'
    o += f'<path d="M2-2H62a4 4 0 0 1 4 4" fill="none" stroke="{hi}" stroke-width=".4"/>'
    o += f'<path d="M36.5 7H58V14H36.5" fill="none" stroke="{"#000" if dark else "#8b8a88"}" stroke-width=".6"/>'
    o += '<rect x="23.1" y="30.85" width="21.6" height="3.5" fill="#08090a"/><rect x="58.65" y="26.7" width="3.5" height="11.4" fill="#08090a"/>'
    for i in range(8): o += f'<rect x="{25+2.54*i-.32}" y="32.28" width=".64" height=".64" fill="#d9b75a"/>'
    for i in range(4): o += f'<rect x="60.08" y="{28.6+2.54*i-.32}" width=".64" height=".64" fill="#d9b75a"/>'
    return o + f'<g filter="url(#s)">{label(theme, lit=True)}</g><circle cx="28.5" cy="8.5" r="5" fill="url(#g)"/>'

DEFS = '<defs><radialGradient id="g"><stop offset="0" stop-color="#7dffb0" stop-opacity=".75"/><stop offset="1" stop-color="#37d071" stop-opacity="0"/></radialGradient><filter id="s" x="-5%" y="-5%" width="110%" height="110%"><feDropShadow dx=".1" dy=".15" stdDeviation=".15" flood-opacity=".35"/></filter></defs>'
for n in THEMES:
    open(f'label-{n}.svg', 'w').write(f'<svg xmlns="http://www.w3.org/2000/svg" width="68mm" height="52mm" viewBox="-2 -2 68 52"><style>{CSS}</style>{label(n, True)}</svg>')
open('label-plain.svg', 'w').write(f'<svg xmlns="http://www.w3.org/2000/svg" width="68mm" height="52mm" viewBox="-2 -2 68 52"><style>{CSS}</style>{label("dark", True, brand=False)}</svg>')
big, small = (f'<svg viewBox="-6 -6 76 66">{DEFS}{case(d, 'dark')}</svg>' for d in (True, False))
open('mockup.html', 'w').write(f'<!doctype html><meta charset="utf-8"><style>{CSS} body{{margin:0;background:#b9b4a9}}svg{{width:100%;display:block;filter:drop-shadow(0 14px 16px #0007)}}div{{width:1400px;margin:20px auto}}</style><div>{big}</div>')
open('mockup-white.html', 'w').write(open('mockup.html').read().replace(big, small))
HEAD = f'<!doctype html><meta charset="utf-8"><title>Pinscope Bridge sticker</title><style>{CSS} body{{margin:0;font:600 10pt S}}'
svg = lambda n, brand=True: f'<svg width="68mm" height="52mm" viewBox="-2 -2 68 52">{label(n, True, brand=brand)}</svg>'
open('print.html', 'w').write(HEAD + '@page{size:A4;margin:15mm}svg{margin:0 8mm 8mm 0}.r{width:50mm;height:2mm;background:#000}</style><p>Print at 100%. This bar is exactly 50 mm:</p><div class="r"></div><br>' + (svg('dark') + svg('light')) * 2)
open('shop.html', 'w').write(HEAD + '@page{size:72mm 56mm;margin:2mm}svg{display:block}</style>' + svg('dark'))
open('shop-plain.html', 'w').write(open('shop.html').read().replace(svg('dark'), svg('dark', False)))
