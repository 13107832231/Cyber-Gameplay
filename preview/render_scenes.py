"""Offline renderer for the 6 CyberTank scenes (stdlib only).
Reuses sprites/pose/fish drawing from render_shows.py, adds scene backdrops & FX.
"""
import math, os

BASE = os.path.dirname(os.path.abspath(__file__))
src = open(os.path.join(BASE, "render_shows.py"), encoding="utf-8").read()
exec(src.split("def draw_scene(")[0], globals())

SCENES = [
    dict(name="STREAM",   top=(2,10,14),   bot=(6,30,34),   sand=(15,21,20), gravel=(45,55,50),  bubble=(54,94,90)),
    dict(name="REEF",     top=(4,18,42),   bot=(8,48,82),   sand=(42,38,30), gravel=(70,60,45),  bubble=(86,158,190)),
    dict(name="WRECK",    top=(4,16,18),   bot=(10,34,32),  sand=(24,30,26), gravel=(44,54,46),  bubble=(64,110,100)),
    dict(name="VOLCANO",  top=(18,6,8),    bot=(48,14,12),  sand=(30,16,14), gravel=(64,32,24),  bubble=(150,70,42)),
    dict(name="ICE CAVE", top=(8,22,46),   bot=(22,62,102), sand=(34,54,74), gravel=(68,100,132),bubble=(140,206,238)),
    dict(name="TEMPLE",   top=(14,10,34),  bot=(34,26,66),  sand=(38,34,52), gravel=(72,64,92),  bubble=(130,120,190)),
]

FONT = {
  '0':["01110","10001","10011","10101","11001","10001","01110"],
  '1':["00100","01100","00100","00100","00100","00100","01110"],
  '2':["01110","10001","00001","00110","01000","10000","11111"],
  '3':["11110","00001","00001","01110","00001","00001","11110"],
  '4':["00010","00110","01010","10010","11111","00010","00010"],
  '5':["11111","10000","11110","00001","00001","10001","01110"],
  '6':["00110","01000","10000","11110","10001","10001","01110"],
  'A':["01110","10001","10001","11111","10001","10001","10001"],
  'B':["11110","10001","10001","11110","10001","10001","11110"],
  'C':["01111","10000","10000","10000","10000","10000","01111"],
  'D':["11110","10001","10001","10001","10001","10001","11110"],
  'E':["11111","10000","10000","11110","10000","10000","11111"],
  'F':["11111","10000","10000","11110","10000","10000","10000"],
  'G':["01111","10000","10000","10111","10001","10001","01111"],
  'H':["10001","10001","10001","11111","10001","10001","10001"],
  'I':["11111","00100","00100","00100","00100","00100","11111"],
  'K':["10001","10010","10100","11000","10100","10010","10001"],
  'L':["10000","10000","10000","10000","10000","10000","11111"],
  'M':["10001","11011","10101","10101","10001","10001","10001"],
  'N':["10001","11001","10101","10011","10001","10001","10001"],
  'O':["01110","10001","10001","10001","10001","10001","01110"],
  'P':["11110","10001","10001","11110","10000","10000","10000"],
  'R':["11110","10001","10001","11110","10100","10010","10001"],
  'S':["01111","10000","10000","01110","00001","00001","11110"],
  'T':["11111","00100","00100","00100","00100","00100","00100"],
  'U':["10001","10001","10001","10001","10001","10001","01110"],
  'V':["10001","10001","10001","10001","01010","01010","00100"],
  'W':["10001","10001","10001","10101","10101","11011","10001"],
  'Y':["10001","10001","01010","00100","00100","00100","00100"],
  ' ':["00000"]*7,
}

def tri(cv, x0, y0, x1, y1, x2, y2, col):
    area = (x1-x0)*(y2-y0) - (x2-x0)*(y1-y0)
    if area == 0: return
    for y in range(max(0, int(min(y0,y1,y2))), min(H, int(max(y0,y1,y2))+1)):
        for x in range(max(0, int(min(x0,x1,x2))), min(W, int(max(x0,x1,x2))+1)):
            w0 = ((x1-x)*(y2-y) - (x2-x)*(y1-y)) / area
            w1 = ((x2-x)*(y0-y) - (x0-x)*(y2-y)) / area
            w2 = 1 - w0 - w1
            if w0 >= -0.001 and w1 >= -0.001 and w2 >= -0.001:
                cv.px(x, y, col)

def draw_backdrop(cv, sid, t):
    if sid == 1:
        rock = rgb565(26,52,78)
        tri(cv, 0,224, 62,178, 126,224, rock)
        tri(cv, 130,224, 190,188, 240,224, rock)
        cols = [rgb565(218,96,112), rgb565(240,156,72), rgb565(168,100,208)]
        bx = [38,120,198]
        for c in range(3):
            ink = cols[c]; base = 222 - (8 if c == 1 else 0)
            for b in range(-2, 3):
                tx = bx[c] + b*7; ty = base - 26 - ((b+2) % 2)*9
                cv.line(bx[c], base, tx, ty, ink)
                cv.line(tx, ty, tx + b*3, ty - 6, ink)
    elif sid == 2:
        hull = rgb565(32,42,36); plank = rgb565(58,70,56)
        tri(cv, 24,216, 148,194, 132,224, hull)
        cv.line(24,216, 148,194, plank)
        cv.line(30,208, 140,188, plank)
        cv.line(110,196, 142,126, plank)
        cv.line(142,126, 186,142, plank)
        cv.line(142,126, 112,146, plank)
        glow = rgb565(112,196,172) if math.sin(t*1.5) > 0 else rgb565(56,118,104)
        for p in range(3):
            px, py = 58 + p*28, 210 - p*5
            cv.circle(px, py, 4, plank); cv.circle(px, py, 2, glow)
    elif sid == 3:
        tri(cv, 44,224, 120,134, 196,224, rgb565(62,34,28))
        cv.rect(108,132, 24,5, rgb565(232,96,42))
        cv.line(108,132, 100,158, rgb565(224,86,36))
        cv.line(132,132, 142,162, rgb565(224,86,36))
        cv.line(120,138, 118,178, rgb565(196,68,30))
    elif sid == 4:
        ice = rgb565(76,132,178); hi = rgb565(148,214,244)
        tri(cv, 0,0, 48,0, 14,86, ice)
        tri(cv, 192,0, 240,0, 240,96, ice)
        icx = [30,76,122,166,212]; ich = [42,64,36,58,46]
        for k in range(5):
            tri(cv, icx[k]-9,0, icx[k]+9,0, icx[k],ich[k], ice)
            cv.line(icx[k],2, icx[k],ich[k]-6, hi)
    elif sid == 5:
        stone = rgb565(54,48,76); edge = rgb565(92,82,118)
        px = [32,120,208]
        for k in range(3):
            cv.rect(px[k]-10,72, 20,148, stone)
            cv.rect(px[k]-14,66, 28,7, edge)
            cv.rect(px[k]-13,216, 26,6, edge)
            cv.line(px[k]-10,72, px[k]-10,220, edge)
        cv.line(42,72, 198,72, edge)
        cv.line(42,78, 198,78, stone)
        cv.rect(84,214, 72,10, edge)

def draw_fx(cv, sid, t):
    if sid == 3:
        for i in range(14):
            ph = (t*(18+i*2.2) + i*23) % 120
            mx = 120 + math.sin(t*1.1 + i*2.3) * (10 + i*1.6)
            my = 132 - ph
            cv.rect(mx, my, 2, 2, rgb565(246,132,52) if i % 3 else rgb565(255,206,96))
    elif sid == 4:
        for i in range(16):
            ph = (t*(7+i*0.9) + i*31) % 224
            sx = 12 + ((i*53 + 17) % 216) + math.sin(t*0.8 + i) * 3
            cv.px(sx, ph, rgb565(190,230,250) if i % 4 else rgb565(240,250,255))
    elif sid == 5:
        rune = rgb565(246,208,110) if math.sin(t*2.0) > 0 else rgb565(126,108,72)
        px = [32,120,208]
        for k in range(3):
            cv.rect(px[k]-2, 100+k*14, 4, 4, rune)
            cv.rect(px[k]-2, 168+k*8, 4, 4, rune)

def draw_label(cv, sid):
    text = "%d %s" % (sid + 1, SCENES[sid]["name"])
    cv.rect(0, 0, W, 18, 0)
    cx = 5
    pel = rgb565(246, 198, 96)
    for ch in text:
        rows = FONT.get(ch, FONT[' '])
        for yy, row in enumerate(rows):
            for xx, bit in enumerate(row):
                if bit == '1': cv.rect(cx + xx*2, 3 + yy*2, 2, 2, pel)
        cx += 13

def render(sid, t=3.69):
    th = SCENES[sid]
    cv = Canvas(W, H)
    # background gradient
    bands, bh = 12, H // 12
    for b in range(bands):
        k = (b + 0.5) / bands
        col = rgb565(*[th['top'][c] + (th['bot'][c]-th['top'][c])*k for c in range(3)])
        cv.rect(0, b*bh, W, bh, col)
    # sand
    cv.rect(0, 222, W, 18, rgb565(*th['sand']))
    for i in range(90):
        cv.rect((i*37+11) % W, 224 + (i*19) % 15, 2, 1, rgb565(*th['gravel']))
    draw_backdrop(cv, sid, t)
    # plants
    pcol = rgb565(30,95,78) if sid != 4 else rgb565(64,128,158)
    for px, ph_, sway in [(28,92,0.4),(52,62,1.9),(196,105,2.7),(216,70,4.1),(144,48,5.2)]:
        for s in range(int(ph_)):
            xx = px + math.sin(t*0.9 + s*0.11 + sway) * (s*0.08)
            cv.rect(xx, 222-s, 2, 1, pcol)
            if s % 11 == 5:
                cv.rect(xx-3, 222-s, 3, 1, pcol)
                cv.rect(xx+2, 222-s, 3, 1, pcol)
    # bubbles
    for i in range(6):
        bx = 16 + ((i*47+11) % 208)
        by = 226 - ((t*(8+i*2.5) + i*37) % 190)
        r = 1 + i % 2
        cv.circle(bx + math.sin(t*1.4+i)*2.5, by, r, rgb565(*th['bubble']))
    # fish
    for i in range(NFISH):
        g = compute_pose(i, t)
        draw_fish(cv, i, g, t)
    draw_fx(cv, sid, t)
    draw_label(cv, sid)
    return cv

GAP = 8
GW, GH = W*3 + GAP*2, H*2 + GAP
grid = bytearray(GW*GH*3)
def paste(dst, dw, src, sw, sh, ox, oy):
    for y in range(sh):
        di = ((oy+y)*dw + ox)*3; si = y*sw*3
        dst[di:di+sw*3] = src[si:si+sw*3]

for sid in range(6):
    cv = render(sid)
    out = upscale(cv.buf, W, H, 2)
    path = os.path.join(BASE, "scene_%d_%s.png" % (sid+1, SCENES[sid]["name"].lower().replace(" ", "_")))
    write_png(path, W*2, H*2, out)
    paste(grid, GW, cv.buf, W, H, (sid % 3)*(W+GAP), (sid // 3)*(H+GAP))
    print("wrote", path, os.path.getsize(path), "bytes")

joint = os.path.join(BASE, "六大场景效果汇总.png")
write_png(joint, GW*2, GH*2, upscale(grid, GW, GH, 2))
print("wrote", joint, os.path.getsize(joint), "bytes")
