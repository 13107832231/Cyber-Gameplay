"""Offline renderer for CyberTank show previews.
Replicates sprites.h + CyberTank.ino palette / pose / show formulas with stdlib only.
"""
import math, re, struct, zlib, os

BASE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(os.path.dirname(BASE), "CyberTank", "sprites.h")
W = H = 240
PI = math.pi

def clamp(v, lo, hi): return lo if v < lo else (hi if v > hi else v)
def lerp(a, b, t): return a + (b - a) * t
def rgb565(r, g, b): return ((int(r) & 0xF8) << 8) | ((int(g) & 0xFC) << 3) | (int(b) >> 3)
def c565(v):
    return (((v >> 11) & 0x1F) * 255 // 31,
            ((v >> 5) & 0x3F) * 255 // 63,
            (v & 0x1F) * 255 // 31)

# ---------------- parse sprites.h ----------------
txt = open(SRC, encoding="utf-8").read()
SPR = {}
for m in re.finditer(r"static const uint8_t\s+SPR_(\w+)\[\]\s*=\s*\{([^}]+)\}", txt):
    vals = [int(x) for x in m.group(2).split(",") if x.strip()]
    SPR[m.group(1)] = (vals[0], vals[1], vals[2:])

SPECIES = []
for m in re.finditer(r'\{\s*"(\w+)",\s*(\d+),\s*([\d.]+)f,\s*([\d.]+)f,\s*([\d.]+)f,\s*SPR_(\w+),\s*EYES_\w+,\s*(\d+),\s*\{([^}]+)\}', txt):
    pal = [int(x.strip(), 16) for x in m.group(8).split(",")]
    SPECIES.append(dict(name=m.group(1), motion=int(m.group(2)), kmin=float(m.group(3)),
                        kmax=float(m.group(4)), hard=float(m.group(5)), spr=SPR[m.group(6)],
                        eyeCount=int(m.group(7)), pal=pal))

def build_palette(base):
    r, g, b = c565(base)
    cl = lambda v: int(clamp(v, 0, 255))
    return [0,
        rgb565(cl(r*0.22), cl(g*0.20), cl(b*0.18)),
        rgb565(cl(r*0.68), cl(g*0.52), cl(b*0.42)),
        rgb565(r, g, b),
        rgb565(cl(r*1.06+38), cl(g*1.06+30), cl(b*1.06+22)),
        rgb565(cl(r*0.92+55), cl(g*0.85+50), cl(b*0.80+45)),
        rgb565(252, 250, 244),
        rgb565(24, 20, 20)]

# ---------------- minimal canvas ----------------
class Canvas:
    def __init__(self, w, h):
        self.w, self.h = w, h
        self.buf = bytearray(w * h * 3)
    def px(self, x, y, c):
        x, y = int(x), int(y)
        if 0 <= x < self.w and 0 <= y < self.h:
            i = (y * self.w + x) * 3
            self.buf[i:i+3] = c565(c)
    def rect(self, x, y, w, h, c):
        x0, y0 = int(round(x)), int(round(y))
        for yy in range(y0, y0 + int(round(h))):
            for xx in range(x0, x0 + int(round(w))):
                self.px(xx, yy, c)
    def circle(self, cx, cy, r, c):
        cx, cy, r = int(round(cx)), int(round(cy)), int(round(r))
        for a in range(0, 360, 15):
            th = a * PI / 180
            self.px(cx + r * math.cos(th), cy + r * math.sin(th), c)
    def line(self, x0, y0, x1, y1, c):
        x0, y0, x1, y1 = map(lambda v: int(round(v)), (x0, y0, x1, y1))
        dx, dy = abs(x1-x0), abs(y1-y0)
        sx, sy = (1 if x0 < x1 else -1), (1 if y0 < y1 else -1)
        err = dx - dy
        while True:
            self.px(x0, y0, c)
            if x0 == x1 and y0 == y1: break
            e2 = 2 * err
            if e2 > -dy: err -= dy; x0 += sx
            if e2 < dx: err += dx; y0 += sy

def write_png(path, w, h, rgb):
    raw = b"".join(b"\x00" + rgb[y*w*3:(y+1)*w*3] for y in range(h))
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag+data) & 0xffffffff)
    ihdr = struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))

def upscale(rgb, w, h, s):
    out = bytearray(w * s * h * s * 3)
    for y in range(h):
        row = rgb[y*w*3:(y+1)*w*3]
        for sy in range(s):
            dst = ((y*s + sy) * w * s) * 3
            for x in range(w):
                pix = row[x*3:x*3+3]
                for sx in range(s):
                    i = dst + (x*s + sx) * 3
                    out[i:i+3] = pix
    return out

# ---------------- scene setup (5 fish, matching makeTank) ----------------
FISH = [
    dict(species=0, palIdx=0, k=2.65, x0=62,  y0=56,  phaseX=78,  phase=0.4, moveDir=1,  motion=0, xLo=-50, xHi=290, swayPhase=0.0),
    dict(species=2, palIdx=1, k=2.25, x0=72,  y0=96,  phaseX=0,   phase=1.5, moveDir=1,  motion=1, xLo=60,  xHi=84,  swayPhase=0.0),
    dict(species=3, palIdx=2, k=2.15, x0=120, y0=222, phaseX=0,   phase=2.1, moveDir=-1, motion=2, xLo=64,  xHi=176, swayPhase=0.6),
    dict(species=4, palIdx=1, k=2.20, x0=168, y0=112, phaseX=0,   phase=3.2, moveDir=-1, motion=1, xLo=156, xHi=180, swayPhase=0.0),
    dict(species=5, palIdx=0, k=2.20, x0=120, y0=170, phaseX=0,   phase=4.4, moveDir=1,  motion=3, xLo=90,  xHi=150, swayPhase=0.0),
]
NFISH = len(FISH)

def compute_pose(i, t):
    f = FISH[i]
    sp = SPECIES[f["species"]]
    sw, sh, _ = sp["spr"]
    k = f["k"]
    pw, ph = sw * k, sh * k
    bottomY = 222.0 - ph + 2
    slotX = clamp(8 + (W - 16) * (i + 0.5) / NFISH - pw / 2, 4, W - pw - 4)
    face = f["moveDir"]
    if f["motion"] == 0:
        margin = 12
        travel = max(24, W - pw - margin * 2)
        span2 = travel * 2
        u = (f["x0"] - margin) + f["phaseX"]
        m = u % span2
        forward = m < travel
        x = margin + (m if forward else span2 - m)
        face = f["moveDir"] * (1 if forward else -1)
        y = f["y0"] + math.sin(t * 0.7 + f["phase"]) * 4 + math.sin(t * 1.4 + f["phase"] * 1.3) * 1.2
    elif f["motion"] == 2:
        lo = f["xLo"]
        hi = max(lo + 8, f["xHi"] - pw)
        u = (math.sin(f["swayPhase"] + f["phase"]) + 1) * 0.5
        x = lo + u * (hi - lo)
        y = 222.0 - ph + 2
        face = 1 if math.cos(f["swayPhase"] + f["phase"]) >= 0 else -1
    elif f["motion"] == 1:
        x = f["x0"] + math.sin(t * 0.32 + f["phase"]) * 10 - pw / 2
        y = f["y0"] + math.sin(t * 0.5 + f["phase"]) * 8
    else:
        x = f["x0"] + math.sin(t * 0.25 + f["phase"]) * 16 - pw / 2
        y = f["y0"] + math.sin(t * 0.6 + f["phase"]) * 5 - ph
    y = min(y, bottomY)
    x = clamp(x, 2, W - pw - 2)
    return dict(x=x, y=y, w=pw, h=ph, k=k, weak=0.0, tilt=0.0, angle=0.0,
                face=face, bottomY=bottomY, phase=f["phase"], motion=f["motion"])

def apply_show_pose(g, i, show, t, amp):
    if amp <= 0.001: return
    s = t * 6.2 + i * 1.6
    maxX = W - g["w"] - 4
    if show == "DANCE":
        hop = abs(math.sin(s)) * 30.0 * amp
        g["y"] = clamp(g["y"] - hop, 6.0, g["bottomY"])
        g["x"] = clamp(g["x"] + math.sin(s * 0.5) * 10.0 * amp, 4.0, maxX)
        g["angle"] = math.sin(s) * 0.38 * amp
        g["tilt"] = max(g["tilt"], 0.05 * amp)
        g["face"] = 1 if math.sin(s * 0.5) >= 0 else -1
    elif show == "HEART":
        th = (i / NFISH) * 2 * PI + t * 0.5
        hx = 16.0 * (math.sin(th) ** 3)
        hy = 13*math.cos(th) - 5*math.cos(2*th) - 2*math.cos(3*th) - math.cos(4*th)
        tx = 120.0 + hx * 4.0 - g["w"] * 0.5
        ty = 112.0 - hy * 4.0 - g["h"] * 0.5
        g["x"] = lerp(g["x"], clamp(tx, 4, maxX), amp)
        g["y"] = lerp(g["y"], clamp(ty, 8, g["bottomY"]), amp)
        g["angle"] = math.sin(t * 2 + i) * 0.10 * amp
        g["tilt"] = max(g["tilt"], 0.04 * amp)
        g["face"] = 1 if math.cos(th) >= 0 else -1
    elif show == "PARADE":
        th = t * 1.25 + i * (2 * PI / NFISH)
        tx = 120.0 + math.cos(th) * 80.0 - g["w"] * 0.5
        ty = 112.0 + math.sin(th) * 58.0 - g["h"] * 0.5
        g["x"] = lerp(g["x"], clamp(tx, 4, maxX), amp)
        g["y"] = lerp(g["y"], clamp(ty, 8, g["bottomY"]), amp)
        g["face"] = 1 if -math.sin(th) >= 0 else -1
        g["angle"] = math.cos(th) * 0.20 * amp
        g["tilt"] = max(g["tilt"], 0.04 * amp)
    elif show == "FIREWORK":
        tx = 24.0 + (W - 48.0) * (i + 0.5) / NFISH - g["w"] * 0.5
        ty = 58.0 + math.sin(t * 2.2 + i * 1.1) * 10.0
        g["x"] = lerp(g["x"], clamp(tx, 4, maxX), amp)
        g["y"] = lerp(g["y"], clamp(ty, 8, g["bottomY"]), amp)
        g["angle"] = math.sin(t * 3.0 + i) * 0.14 * amp
        g["tilt"] = max(g["tilt"], 0.04 * amp)

def draw_fish(cv, i, g, t):
    f = FISH[i]
    sp = SPECIES[f["species"]]
    sw, sh, pix = sp["spr"]
    pal = build_palette(sp["pal"][f["palIdx"]])
    k, x, y = g["k"], g["x"], g["y"]
    dir_ = g["face"]
    rotated = g["tilt"] > 0.02
    swim = (g["motion"] == 0) and not rotated
    ca, sa = math.cos(g["angle"]), math.sin(g["angle"])
    pivotX, pivotY = x + g["w"] * 0.5, y + g["h"] - 1
    for px in range(sw):
        col = px if dir_ > 0 else (sw - 1 - px)
        sx0, sx1 = int(round(x + px*k)), int(round(x + (px+1)*k))
        if sx1 <= sx0: continue
        fromTail = col if dir_ > 0 else (sw - 1 - col)
        amp = 0.42 * (1 - fromTail / (sw - 1)) if swim else 0.0
        dy = math.sin(t * 7 + fromTail * 0.75 + g["phase"]) * amp * k if swim else 0.0
        for py in range(sh):
            role = pix[py * sw + col]
            if role == 0: continue
            if not rotated:
                sy0, sy1 = int(round(y + py*k + dy)), int(round(y + (py+1)*k + dy))
                if sy1 > sy0:
                    cv.rect(sx0, sy0, sx1 - sx0, sy1 - sy0, pal[role])
            else:
                cxArt, cyArt = (px + 0.5)*k, (py + 0.5)*k + dy
                rx, ry = cxArt - g["w"]*0.5, cyArt - g["h"] + 1
                tx = pivotX + rx*ca - ry*sa
                ty = pivotY + rx*sa + ry*ca
                s = max(1, int(round(k)))
                cv.rect(int(round(tx)) - s//2, int(round(ty)) - s//2, s, s, pal[role])

# ---------------- show FX (exact formulas from CyberTank.ino) ----------------
HEART_PIX = [[0,1,0,1,0],[1,1,1,1,1],[1,1,1,1,1],[0,1,1,1,0],[0,0,1,0,0]]
def draw_heart(cv, cx, cy, s, col):
    for yy in range(5):
        for xx in range(5):
            if HEART_PIX[yy][xx]:
                cv.rect(cx + (xx-2)*s, cy + (yy-2)*s, s, s, col)

def draw_note(cv, cx, cy, col):
    cv.rect(cx, cy+5, 3, 2, col)
    cv.rect(cx+2, cy, 1, 6, col)
    cv.rect(cx+2, cy, 4, 1, col)

def draw_show_fx(cv, show, t):
    white = rgb565(255,255,255); pink = rgb565(255,145,185)
    gold = rgb565(255,215,110); aqua = rgb565(120,235,215)
    if show == "DANCE":
        for i in range(6):
            nx = 18 + ((i*41+7) % 200) + int(math.sin(t*2+i)*4)
            ny = 215 - int((t*(26+i*4) + i*33) % 200)
            draw_note(cv, nx, ny, white if i % 2 else gold)
        beat = int(t*4) % 4
        for b in range(4):
            cv.rect(10 + b*56, 224, 40, 3, pink if b == beat else rgb565(40,70,75))
    elif show == "HEART":
        for i in range(7):
            hx = 20 + ((i*37+13) % 200) + int(math.sin(t*1.3+i)*6)
            hy = 215 - int((t*(18+i*2.5) + i*29) % 200)
            draw_heart(cv, hx, hy, 2 if i % 3 == 0 else 1, white if i % 2 else pink)
        draw_heart(cv, 120, 34, 4 if math.sin(t*4) > 0 else 3, white)
    elif show == "PARADE":
        for i in range(16):
            th = t*1.6 + i*(2*PI/16)
            col = gold if i % 3 == 0 else (aqua if i % 3 == 1 else pink)
            cv.rect(120 + math.cos(th)*98, 112 + math.sin(th)*72, 2, 2, col)
        for i in range(8):
            th = -t*2.2 + i*(2*PI/8)
            cv.circle(120 + math.cos(th)*28, 112 + math.sin(th)*28, 1, white)
    elif show == "FIREWORK":
        for i in range(8):
            bx = 30 + ((i*29+5) % 180)
            by = 220 - int((t*(45+i*5) + i*21) % 190)
            cv.circle(bx + int(math.sin(t*3+i)*3), by, 1 + i % 2, aqua)
        for f in range(2):
            cyc = (t*0.8 + f*0.5) % 1.0
            fx, fy = (62, 156) if f == 0 else (180, 178)
            rad = int(cyc * 32)
            col = gold if f == 0 else pink
            for kk in range(12):
                a = kk * (2*PI/12)
                cv.rect(fx + int(math.cos(a)*rad), fy + int(math.sin(a)*rad), 2, 2, col)
            if cyc < 0.6: cv.rect(fx, fy, 2, 2, white)

# ---------------- background ----------------
def draw_scene(cv, show, t, amp):
    cv.rect(0, 0, W, H, 0)
    # sand & gravel (simplified from drawSandAndGravel)
    C_SAND, C_GRAVEL = rgb565(15,21,20), rgb565(45,55,50)
    cv.rect(0, 222, W, 18, C_SAND)
    for i in range(90):
        gx = (i * 37 + 11) % W
        gy = 224 + (i * 19) % 15
        cv.rect(gx, gy, 2, 1, C_GRAVEL)
    # kelp / plants
    plant_col = rgb565(30, 95, 78)
    for pi, (px, ph_, sway) in enumerate([(28, 92, 0.4), (52, 62, 1.9), (196, 105, 2.7), (216, 70, 4.1), (144, 48, 5.2)]):
        for s in range(int(ph_)):
            xx = px + math.sin(t * 0.9 + s * 0.11 + sway) * (s * 0.08)
            cv.rect(xx, 222 - s, 2, 1, plant_col)
            if s % 11 == 5:
                cv.rect(xx - 3, 222 - s, 3, 1, rgb565(42, 118, 94))
                cv.rect(xx + 2, 222 - s, 3, 1, rgb565(42, 118, 94))
    # bubbles (exact formula from drawBubbles)
    for i in range(6):
        bx = 16 + ((i*47+11) % 208)
        by = 226 - ((t*(8+i*2.5) + i*37) % 190)
        r = 1 + i % 2
        ink = rgb565(48,86,84) if i % 3 else rgb565(64,104,100)
        cv.circle(bx + math.sin(t*1.4+i)*2.5, by, r, ink)
    # fish
    for i in range(NFISH):
        g = compute_pose(i, t)
        apply_show_pose(g, i, show, t, amp)
        draw_fish(cv, i, g, t)
    draw_show_fx(cv, show, t)
    # toast bar
    names = {"DANCE": "DANCE!", "HEART": "LOVE!", "PARADE": "PARADE!", "FIREWORK": "FIREWORK!"}
    cv.rect(0, H-18, W, 18, 0)
    # simple 5x7 pixel font for toast
    FONT = {
      'A':["01110","10001","10001","11111","10001","10001","10001"],
      'C':["01111","10000","10000","10000","10000","10000","01111"],
      'D':["11110","10001","10001","10001","10001","10001","11110"],
      'E':["11111","10000","10000","11110","10000","10000","11111"],
      'F':["11111","10000","10000","11110","10000","10000","10000"],
      'I':["11111","00100","00100","00100","00100","00100","11111"],
      'K':["10001","10010","10100","11000","10100","10010","10001"],
      'L':["10000","10000","10000","10000","10000","10000","11111"],
      'N':["10001","11001","10101","10011","10001","10001","10001"],
      'O':["01110","10001","10001","10001","10001","10001","01110"],
      'P':["11110","10001","10001","11110","10000","10000","10000"],
      'R':["11110","10001","10001","11110","10100","10010","10001"],
      'V':["10001","10001","10001","10001","01010","01010","00100"],
      'W':["10001","10001","10001","10101","10101","11011","10001"],
      '!':["00100","00100","00100","00100","00100","00000","00100"],
    }
    label = names.get(show, "")
    cx = 6
    pel = rgb565(246,198,96)
    for ch in label:
        rows = FONT.get(ch)
        if rows:
            for yy, row in enumerate(rows):
                for xx, bit in enumerate(row):
                    if bit == '1': cv.rect(cx + xx*2, H-15 + yy*2, 2, 2, pel)
        cx += 14
    return cv

SHOWS = [("DANCE", 2.55), ("HEART", 3.10), ("PARADE", 2.30), ("FIREWORK", 3.69)]
GAP = 8
GW, GH = W * 2 + GAP, H * 2 + GAP
grid = bytearray(GW * GH * 3)

def paste(dst, dw, src, sw, sh, ox, oy):
    for y in range(sh):
        di = ((oy + y) * dw + ox) * 3
        si = y * sw * 3
        dst[di:di + sw * 3] = src[si:si + sw * 3]

for idx, (show, t) in enumerate(SHOWS):
    cv = Canvas(W, H)
    draw_scene(cv, show, t, 1.0)
    out = upscale(cv.buf, W, H, 3)
    path = os.path.join(BASE, "show_%s.png" % show.lower())
    write_png(path, W*3, H*3, out)
    paste(grid, GW, cv.buf, W, H, (idx % 2) * (W + GAP), (idx // 2) * (H + GAP))
    print("wrote", path, os.path.getsize(path), "bytes")

joint = os.path.join(BASE, "四套表演效果汇总.png")
write_png(joint, GW*2, GH*2, upscale(grid, GW, GH, 2))
print("wrote", joint, os.path.getsize(joint), "bytes")
