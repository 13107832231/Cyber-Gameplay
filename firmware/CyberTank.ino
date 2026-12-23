/*
 * OttoAquarium v2 · 生态养成版
 * 板子：OttoRobot 摄像头版（ESP32-S3 N16R8，240x240 ST7789）
 *
 * 内容：8 种像素生物、连续成长、饥饿/病倒/死亡、四类植物、BOOT 投喂、NVS 存档。
 * 一切运动连续，无瞬移；所有状态变化平滑。
 *
 * 烧录：esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,CDCOnBoot=cdc
 */

#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <math.h>
#include <Preferences.h>
#include <WiFi.h>
#include <WebServer.h>
#include <WiFiUdp.h>
#include "sprites.h"

// ---------------- 板级引脚 ----------------
static constexpr int8_t PIN_SCLK = 48, PIN_MOSI = 45, PIN_DC = 47, PIN_RST = 1;
static constexpr int8_t PIN_CS = -1, PIN_BL = 38, PIN_BOOT = 0;
static constexpr int W = 240, H = 240;

Adafruit_ST7789 tft(&SPI, PIN_CS, PIN_DC, PIN_RST);
GFXcanvas16 canvas(W, H);
Preferences prefs;
const SpeciesDef* SPC = SPECIES;

// ---------------- 常量 ----------------
static constexpr float FULL_GROW_HOURS = 24.0f;    // 累计通电 24 小时长满
static constexpr float MAX_GP = 0.88f;
static constexpr float CHASE_SPEED[4] = {24.0f, 16.0f, 10.0f, 16.0f};
static constexpr int MAX_FISH = 5, MAX_PLANT = 28, MAX_DECOR = 12, MAX_PELLET = 12;

enum { MOT_SWIM = 0, MOT_FLOAT, MOT_BOTTOM, MOT_HOVER };
enum { CARE_FED, CARE_OK, CARE_HUNGRY, CARE_WEAK, CARE_DEAD };
enum { EAT_NONE = 0, EAT_CHASE, EAT_RETURN, EAT_NIBBLE };
enum { PLANT_KELP = 0, PLANT_GRASS, PLANT_BROAD, PLANT_RED };
enum { DEC_ROCK = 0, DEC_SHELL, DEC_CORAL };

struct Fish {
  uint8_t species, palIdx;
  float gp, sinceMeal, weak, kVis;
  float phaseX, swayPhase;
  float x0, y0, xLo, xHi, speed, phase;
  int8_t moveDir, faceDir;
  float offX, offY;
  uint8_t eatMode;
  int8_t eatPellet;
  bool reactRoll;
  uint32_t reactAt, chaseStart, nextBite;
  uint16_t pal[8];
};

struct Plant { uint8_t type, count, tone; float x, born, maxH, width, seed; };
struct Decor { uint8_t type, tone; float x, w, born; };
struct Pellet { float x, y, vy, sway, restT; bool active; uint8_t targets; };

struct SavedFish { uint8_t species, palIdx; float gp, sinceMeal; };
struct SavedWorld {
  uint32_t magic, seed;
  uint16_t version;
  float simHours;
  uint64_t syncEpoch;
  float poweredHours;
  float powerHoursAtSync;
  uint8_t nFish, nPlant, nDecor;
  SavedFish fish[MAX_FISH];
  Plant plants[MAX_PLANT];
  Decor decor[MAX_DECOR];
};

Fish fish[MAX_FISH];
Plant plants[MAX_PLANT];
Decor decor[MAX_DECOR];
Pellet pellets[MAX_PELLET];

uint8_t nFish = 0, nPlant = 0, nDecor = 0;
uint32_t worldSeed = 0;
float simHours = 0.0f;
uint32_t lastMs = 0, lastSave = 0, lastLog = 0, frames = 0;
uint32_t lastLoopMs = 0, maxGapMs = 0, maxDrawMs = 0;
static const char* AP_SSID = "CyberTank";
// 开放热点：不设密码，手机连上即可
WebServer server(80);
WiFiUDP dnsServer;
uint8_t dnsPacket[512];
bool wifiReady = false;
uint64_t syncEpoch = 0;
float poweredHours = 0, powerHoursAtSync = 0;
float tAnim = 0.0f;

uint16_t C_BLACK = 0, C_SAND = 0, C_GRAVEL = 0, C_BUBBLE = 0, C_PELLET = 0, C_XEYE = 0;

// ---------------- 基础工具 ----------------
static uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b) {
  return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
}
static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
static float lerpf(float a, float b, float t) { return a + (b - a) * t; }

static uint32_t rngState = 1;
static uint32_t rngNext() {
  rngState = rngState * 1664525u + 1013904223u;
  return rngState;
}
static float rngF() { return (rngNext() >> 8) / 16777216.0f; }
static float rngRange(float a, float b) { return a + (b - a) * rngF(); }
static int rngInt(int a, int b) { return a + (int)(rngNext() % (uint32_t)(b - a + 1)); }

// ---------------- 调色板 ----------------
static void buildPaletteFromBase(uint16_t base, uint16_t out[8]) {
  uint8_t r = (base >> 11) & 0x1F, g = (base >> 5) & 0x3F, b = base & 0x1F;
  r = (r << 3) | (r >> 2); g = (g << 2) | (g >> 4); b = (b << 3) | (b >> 2);
  auto cl = [](float v) { return (uint8_t)clampf(v, 0, 255); };
  out[1] = rgb565(cl(r * 0.22f), cl(g * 0.20f), cl(b * 0.18f));  // outline
  out[2] = rgb565(cl(r * 0.68f), cl(g * 0.52f), cl(b * 0.42f));  // dark
  out[3] = rgb565(r, g, b);                                      // base
  out[4] = rgb565(cl(r * 1.06f + 38), cl(g * 1.06f + 30), cl(b * 1.06f + 22));  // light
  out[5] = rgb565(cl(r * 0.92f + 55), cl(g * 0.85f + 50), cl(b * 0.80f + 45));  // fin
  out[6] = rgb565(252, 250, 244);                                // eye white
  out[7] = rgb565(24, 20, 20);                                   // pupil
}
// ---------------- 饥饿/成长 ----------------
static uint8_t careKeyOf(float sinceMeal, float hard) {
  float e = sinceMeal / hard;
  if (e < 8.0f) return CARE_FED;
  if (e < 24.0f) return CARE_OK;
  if (e < 48.0f) return CARE_HUNGRY;
  return CARE_WEAK;   // 不会死亡：最多趴底 ✕ 眼
}
static float careMult(uint8_t k) {
  switch (k) {
    case CARE_FED: return 1.5f;
    case CARE_OK: return 1.0f;
    case CARE_HUNGRY: return 0.5f;
    case CARE_WEAK: return 0.25f;
    default: return 0.0f;
  }
}
static float careSpeed(uint8_t k) {
  switch (k) {
    case CARE_FED: return 1.10f;
    case CARE_OK: return 1.00f;
    case CARE_HUNGRY: return 0.45f;
    case CARE_WEAK: return 0.22f;
    default: return 0.0f;
  }
}
static float weakTargetOf(float sinceMeal, float hard) {
  float e = sinceMeal / hard;
  if (e <= 24.0f) return 0.0f;
  return clampf((e - 24.0f) / 24.0f, 0.0f, 1.0f);
}
static float spriteKOf(int i) {
  float t = fish[i].gp / MAX_GP;
  return SPC[fish[i].species].kmin + (SPC[fish[i].species].kmax - SPC[fish[i].species].kmin) * t;
}
static float seabedY(float x) { return 222.0f; }

// ---------------- 生成新鱼缸 ----------------
static void layoutFish(int i) {
  const SpeciesDef& sp = SPC[fish[i].species];
  int swimOrder = 0, floatOrder = 0, bottomOrder = 0, floatTotal = 0, bottomTotal = 0;
  for (int j = 0; j < nFish; j++) {
    if (SPC[fish[j].species].motion == MOT_FLOAT) floatTotal++;
    if (SPC[fish[j].species].motion == MOT_BOTTOM) bottomTotal++;
  }
  for (int j = 0; j < i; j++) {
    uint8_t m = SPC[fish[j].species].motion;
    if (m == MOT_SWIM) swimOrder++;
    if (m == MOT_FLOAT) floatOrder++;
    if (m == MOT_BOTTOM) bottomOrder++;
  }
  if (sp.motion == MOT_SWIM) {
    float lanes[3] = {52.0f, 112.0f, 172.0f};
    fish[i].y0 = lanes[swimOrder % 3];
    fish[i].x0 = rngRange(24, W - 70);
    fish[i].xLo = -50; fish[i].xHi = W + 50;
  } else if (sp.motion == MOT_FLOAT) {
    float frac = (floatTotal <= 1) ? rngRange(0.30f, 0.70f) : (floatOrder == 0 ? 0.28f : 0.72f);
    fish[i].x0 = W * frac;
    fish[i].y0 = rngRange(62, 138);
    fish[i].xLo = fish[i].x0 - 12; fish[i].xHi = fish[i].x0 + 12;
  } else if (sp.motion == MOT_BOTTOM) {
    float anchor = (bottomTotal <= 1) ? 120.0f : (bottomOrder == 0 ? 70.0f : 170.0f);
    fish[i].x0 = anchor;
    fish[i].y0 = seabedY(anchor);
    float half = (bottomTotal <= 1) ? 56.0f : 44.0f;
    fish[i].xLo = anchor - half; fish[i].xHi = anchor + half;
  } else {
    fish[i].x0 = 120.0f + rngRange(-30, 30);
    fish[i].y0 = 170.0f + rngRange(-8, 8);
    fish[i].xLo = fish[i].x0 - 30; fish[i].xHi = fish[i].x0 + 30;
  }
  fish[i].speed = rngRange(8, 18);
  fish[i].phase = rngF() * 6.2831853f;
  fish[i].moveDir = (rngF() < 0.5f) ? -1 : 1;
  fish[i].faceDir = fish[i].moveDir;
  fish[i].phaseX = rngRange(0, 120);
  fish[i].swayPhase = rngF() * 6.2831853f;
  fish[i].eatMode = EAT_NONE;
  fish[i].eatPellet = -1;
  fish[i].offX = fish[i].offY = 0;
  fish[i].reactAt = 0;
  fish[i].reactRoll = false;
  fish[i].chaseStart = 0;
  fish[i].nextBite = 0;
}

static void addPlant(uint8_t type, float bornLo, float bornHi) {
  if (nPlant >= MAX_PLANT) return;
  Plant& p = plants[nPlant++];
  p.type = type;
  p.x = rngRange(10, W - 10);
  p.born = rngRange(bornLo, bornHi);
  p.tone = (uint8_t)rngInt(0, 255);
  p.seed = rngF() * 6.2831853f;
  if (type == PLANT_KELP) { p.maxH = rngRange(64, 112); p.width = rngRange(1.5f, 2.6f); p.count = 0; }
  else if (type == PLANT_GRASS) { p.maxH = rngRange(40, 70); p.width = 1; p.count = rngInt(4, 6); }
  else if (type == PLANT_BROAD) { p.maxH = rngRange(32, 56); p.width = 1; p.count = rngInt(2, 4); }
  else { p.maxH = rngRange(40, 70); p.width = 1; p.count = rngInt(2, 4); }
}

static void addDecor(uint8_t type, float born, float w) {
  if (nDecor >= MAX_DECOR) return;
  Decor& d = decor[nDecor++];
  d.type = type; d.born = born; d.w = w;
  d.x = rngRange(12, W - 12);
  d.tone = (uint8_t)rngInt(0, 255);
}

static void makeTank() {
  rngState = esp_random() | 1u;
  worldSeed = rngNext();
  simHours = 0;
  nFish = 0; nPlant = 0; nDecor = 0;

  uint8_t pool[8] = {0, 1, 2, 3, 4, 5, 6, 7};
  for (int i = 7; i > 0; i--) { int j = rngInt(0, i); uint8_t t = pool[i]; pool[i] = pool[j]; pool[j] = t; }
  int count = rngInt(4, 5);
  uint8_t chosen[MAX_FISH];
  for (int i = 0; i < count; i++) chosen[i] = pool[i];
  // 趴底最多 2 只
  int bottomCount = 0;
  for (int i = 0; i < count; i++) if (SPC[chosen[i]].motion == MOT_BOTTOM) bottomCount++;
  if (bottomCount > 2) {
    uint8_t swaps[3] = {0, 1, 4};
    int n = 0;
    for (int i = 0; i < count && n < 2; i++) {
      if (SPC[chosen[i]].motion == MOT_BOTTOM) {
        if (++n > 2) chosen[i] = swaps[rngInt(0, 2)];
      }
    }
  }
  // 45% 概率两条同种鱼
  if (rngF() < 0.45f) {
    uint8_t dup = (rngF() < 0.5f) ? 0 : 1;
    for (int i = 0; i < count; i++) {
      if (SPC[chosen[i]].motion == MOT_SWIM) { chosen[i] = dup; break; }
    }
  }
  nFish = count;
  for (int i = 0; i < nFish; i++) {
    fish[i].species = chosen[i];
    fish[i].palIdx = rngInt(0, 3);
    fish[i].gp = 0; fish[i].sinceMeal = 0; fish[i].weak = 0; fish[i].kVis = -1;
    layoutFish(i);
    buildPaletteFromBase(SPC[fish[i].species].pal[fish[i].palIdx], fish[i].pal);
  }

  // 植物：开局 6 丛细长的 + 后续陆续冒出的
  static const uint8_t early[6] = {PLANT_GRASS, PLANT_KELP, PLANT_GRASS, PLANT_BROAD, PLANT_GRASS, PLANT_KELP};
  for (int i = 0; i < 6; i++) {
    int before = nPlant;
    addPlant(early[i], -95, -40);      // 开局前就长了一段时间
    if (nPlant > before) {
      Plant& ep = plants[nPlant - 1];
      ep.x = 16 + i * ((W - 32) / 5.0f) + rngRange(-8, 8);
      // 开局就有又高又细的水草：最长的能到屏幕中间
      if (ep.type == PLANT_KELP) ep.maxH = rngRange(104, 142);
      else if (ep.type == PLANT_GRASS) ep.maxH = rngRange(68, 98);
      else ep.maxH = rngRange(58, 88);
    }
  }
  for (int i = 0; i < 4; i++) addPlant(PLANT_KELP, 1, 9);
  for (int i = 0; i < 5; i++) addPlant(PLANT_GRASS, 0.5f, 15);
  for (int i = 0; i < 4; i++) addPlant(PLANT_BROAD, 2, 20);
  for (int i = 0; i < 3; i++) addPlant(PLANT_RED, 4, 24);
  for (int i = 0; i < 7; i++) addPlant((uint8_t)rngInt(0, 3), 15, 42);

  addDecor(DEC_ROCK, 0, rngRange(9, 20));
  addDecor(DEC_ROCK, rngRange(0, 3), rngRange(9, 20));
  if (rngF() < 0.6f) addDecor(DEC_ROCK, rngRange(2, 8), rngRange(9, 20));
  int shells = rngInt(1, 2);
  for (int i = 0; i < shells; i++) addDecor(DEC_SHELL, rngRange(3, 24), rngRange(3, 6));
  if (rngF() < 0.7f) addDecor(DEC_CORAL, rngRange(17, 34), rngRange(9, 18));

  for (int i = 0; i < MAX_PELLET; i++) pellets[i].active = false;
  if (logReady()) Serial.printf("TANK new seed=%lu fish=%u plants=%u decor=%u\n",
                (unsigned long)worldSeed, nFish, nPlant, nDecor);
}

// ---------------- 姿态 / 弱化 ----------------
struct Pose { float x, y, w, h, k, weak, tilt, angle; int8_t face; uint8_t care; float bottomY; };
Pose gP;

static void computePose(int i) {
  Fish& f = fish[i];
  const SpeciesDef& sp = SPC[f.species];
  const uint8_t* spr = sp.spr;
  float k = (f.kVis > 0) ? f.kVis : spriteKOf(i);
  float pw = spr[0] * k, ph = spr[1] * k;
  float bottomY = seabedY(0) - ph + 2;
  float weak = f.weak;
  // 躺倒位置槽
  float slotX = clampf(8 + (W - 16) * (i + 0.5f) / (float)nFish - pw / 2, 4, W - pw - 4);

  float x = 0, y = 0, face = f.faceDir;
  if (sp.motion == MOT_SWIM) {
    const float margin = 12;
    float travel = fmaxf(24, W - pw - margin * 2);
    float span2 = travel * 2;
    float u = (f.x0 - margin) + f.phaseX;
    float m = fmodf(u, span2); if (m < 0) m += span2;
    bool forward = m < travel;
    x = margin + (forward ? m : span2 - m);
    float movingFace = f.moveDir * (forward ? 1 : -1);
    face = (f.eatMode == EAT_CHASE) ? f.faceDir : (int8_t)movingFace;
    y = f.y0 + sinf(tAnim * 0.7f + f.phase) * 4 + sinf(tAnim * 1.4f + f.phase * 1.3f) * 1.2f;
  } else if (sp.motion == MOT_BOTTOM) {
    float lo = f.xLo, hi = fmaxf(lo + 8, f.xHi - pw);
    float u = (sinf(f.swayPhase + f.phase) + 1) * 0.5f;
    x = lo + u * (hi - lo);
    y = seabedY(x + pw / 2) - ph + 2;
    float v = cosf(f.swayPhase + f.phase);
    face = (f.eatMode == EAT_CHASE) ? f.faceDir : (v >= 0 ? 1 : -1);
  } else if (sp.motion == MOT_FLOAT) {
    x = f.x0 + sinf(tAnim * 0.32f + f.phase) * 10 - pw / 2;
    y = f.y0 + sinf(tAnim * 0.5f + f.phase) * 8;
  } else {
    x = f.x0 + sinf(tAnim * 0.25f + f.phase) * 16 - pw / 2;
    y = f.y0 + sinf(tAnim * 0.6f + f.phase) * 5 - ph;
  }
  // 用体力平滑沉底/瘫倒
  y = y + (bottomY - y) * weak;
  x = x + (slotX - x) * fminf(1, weak * 1.3f);
  y = fminf(y, bottomY);
  x = clampf(x, 2, W - pw - 2);
  float tilt = clampf((weak - 0.5f) / 0.5f, 0, 1);
  float angle = tilt * 0.42f * ((i % 2) ? 1 : -1);

  gP.x = x; gP.y = y; gP.w = pw; gP.h = ph; gP.k = k; gP.weak = weak;
  gP.tilt = tilt; gP.angle = angle; gP.face = face;
  gP.care = careKeyOf(f.sinceMeal, sp.hard);
  gP.bottomY = bottomY;
}

// ---------------- 像素精灵绘制 ----------------
static void drawFishSprite(int i, bool rotated) {
  Fish& f = fish[i];
  const SpeciesDef& sp = SPC[f.species];
  const uint8_t* spr = sp.spr;
  uint8_t sw = spr[0], sh = spr[1];
  const uint8_t* pix = spr + 2;
  float k = gP.k;
  float x = gP.x, y = gP.y;
  bool showX = gP.weak > 0.72f;
  uint16_t* pal = f.pal;
  int8_t dir = gP.face;
  bool noWave = rotated || gP.tilt > 0.3f;
  bool swim = (sp.motion == MOT_SWIM) && !noWave;

  float ca = cosf(gP.angle), sa = sinf(gP.angle);
  float pivotX = x + gP.w * 0.5f, pivotY = y + gP.h - 1;

  for (int px = 0; px < sw; px++) {
    int col = (dir > 0) ? px : (sw - 1 - px);
    float sx0f = x + px * k, sx1f = x + (px + 1) * k;
    int sx0 = (int)lroundf(sx0f), sx1 = (int)lroundf(sx1f);
    if (sx1 <= sx0) continue;
    int fromTail = (dir > 0) ? col : (sw - 1 - col);
    float amp = swim ? (0.42f * (1 - fromTail / (float)(sw - 1))) : 0;
    float dy = swim ? sinf(tAnim * 7 + fromTail * 0.75f + f.phase) * amp * k : 0;
    for (int py = 0; py < sh; py++) {
      uint8_t role = pix[py * sw + col];
      if (role == 0) continue;
      if (showX && (role == 6 || role == 7)) continue;
      float sy0f = y + py * k + dy, sy1f = y + (py + 1) * k + dy;
      int sy0 = (int)lroundf(sy0f), sy1 = (int)lroundf(sy1f);
      if (sy1 <= sy0) continue;
      if (!rotated) {
        canvas.fillRect(sx0, sy0, sx1 - sx0, sy1 - sy0, pal[role]);
      } else {
        float cxArt = (px + 0.5f) * k, cyArt = (py + 0.5f) * k + dy;
        float rx = cxArt - gP.w * 0.5f, ry = cyArt - gP.h + 1;
        float tx = pivotX + rx * ca - ry * sa;
        float ty = pivotY + rx * sa + ry * ca;
        int s = (int)lroundf(k); if (s < 1) s = 1;
        canvas.fillRect((int)lroundf(tx) - s / 2, (int)lroundf(ty) - s / 2, s, s, pal[role]);
      }
    }
  }
  // ✕ 眼
  if (showX) {
    for (int e = 0; e < sp.eyeCount; e++) {
      uint8_t ex = sp.eyes[e].x, ey = sp.eyes[e].y, big = sp.eyes[e].big;
      float cxArt = ex + (big ? 1.0f : 0.5f);
      float cyArt = ey + (big ? 1.0f : 0.5f);
      float mc = (dir > 0) ? cxArt : (sw - cxArt);
      float scx = x + mc * k, scy = y + cyArt * k;
      float r = fmaxf(1.4f, k * 1.15f);
      if (rotated) {
        float rx = (mc - sw / 2.0f) * k, ry = (cyArt - sh) * k;
        float tx = pivotX + rx * ca - ry * sa;
        float ty = pivotY + rx * sa + ry * ca;
        scx = tx; scy = ty;
      }
      // 简单 ✕（不做二次旋转，短边视觉可接受）
      canvas.drawLine((int16_t)(scx - r), (int16_t)(scy - r), (int16_t)(scx + r), (int16_t)(scy + r), C_XEYE);
      canvas.drawLine((int16_t)(scx + r), (int16_t)(scy - r), (int16_t)(scx - r), (int16_t)(scy + r), C_XEYE);
    }
  }
  // 水母/章鱼触手
  if ((f.species == 2 || f.species == 5) && gP.tilt < 0.3f) {
    uint16_t ink = pal[2];
    int nT = (f.species == 2) ? 3 : 5;
    float baseX = x + gP.w / 2, baseY = y + gP.h * 0.86f;
    for (int kk = 0; kk < nT; kk++) {
      float off = (kk - (nT - 1) / 2.0f) * k * 3.4f;
      int16_t lx = 0, ly = 0;
      for (int s = 0; s <= 7; s++) {
        float yy = baseY + s * k * 1.5f;
        float xx = baseX + off + sinf(tAnim * 2.4f + s * 0.75f + kk * 1.3f + f.phase) * (0.8f + s * 0.55f) * k * 0.5f;
        if (s > 0) canvas.drawLine(lx, ly, (int16_t)xx, (int16_t)yy, ink);
        lx = (int16_t)xx; ly = (int16_t)yy;
      }
    }
  }
}

// ---------------- 植物 / 装饰 ----------------
static void drawPlant(int pi) {
  Plant& p = plants[pi];
  float age = simHours - p.born;
  if (age < 0) return;
  float growH = fminf(1, age / 5.4f);
  float growW = fminf(1, age / 11.0f);
  float baseY = seabedY(p.x);
  float tone = p.tone / 255.0f;
  uint16_t ink = (p.type == PLANT_RED)
                 ? (tone < 0.5f ? rgb565(152, 82, 98) : rgb565(190, 104, 128))
                 : (tone < 0.5f ? rgb565(30, 104, 78) : (tone < 0.8f ? rgb565(24, 86, 64) : rgb565(40, 122, 92)));
  switch (p.type) {
    case PLANT_KELP: {
      float hgt = fmaxf(6, p.maxH * growH);
      float wid = fmaxf(1.0f, p.width * (0.10f + 0.90f * powf(growW, 1.5f)));
      int half = (int)(wid * 0.5f); if (half < 0) half = 0;
      for (float h = 3; h <= hgt; h += 2) {
        float sw = sinf(h * 0.075f + tAnim * 0.85f + p.x * 0.05f + p.seed) * (0.8f + h * 0.13f);
        int xx = (int)lroundf(p.x + sw);
        int yy = (int)lroundf(baseY - h);
        canvas.fillRect(xx - half, yy, half * 2 + 1, 2, ink);
      }
      uint16_t hi = rgb565(150, 210, 170);
      for (float h = 3; h <= hgt; h += 3) {
        float sw = sinf(h * 0.075f + tAnim * 0.85f + p.x * 0.05f + p.seed) * (0.8f + h * 0.13f);
        canvas.drawPixel((int)lroundf(p.x + sw + wid * 0.35f), (int)lroundf(baseY - h), hi);
      }
      break;
    }
    case PLANT_GRASS: {
      int blades = (int)fminf(p.count, floorf(p.count * growW) + 1);
      for (int b = 0; b < blades; b++) {
        float bx = p.x + (b - (blades - 1) / 2.0f) * 2.8f * (0.55f + 0.45f * growW) + sinf(p.seed + b) * 1.2f;
        float hgt = fmaxf(4, p.maxH * growH * (0.62f + 0.38f * fabsf(sinf(b * 2.3f + p.seed))));
        float px = bx, py = baseY;
        for (int s = 1; s <= 5; s++) {
          float yy = baseY - hgt * s / 5.0f;
          float xx = bx + sinf(tAnim * 1.15f + s * 0.7f + b + p.seed) * (s * 0.75f + 0.5f);
          canvas.drawLine((int16_t)px, (int16_t)py, (int16_t)xx, (int16_t)yy, ink);
          px = xx; py = yy;
        }
      }
      break;
    }
    case PLANT_BROAD: {
      float hgt = fmaxf(6, p.maxH * growH);
      float px = p.x, py = baseY;
      for (int s = 1; s <= 6; s++) {
        float yy = baseY - hgt * s / 6.0f;
        float xx = p.x + sinf(tAnim * 0.8f + s * 0.6f + p.seed) * (s * 1.2f);
        canvas.drawLine((int16_t)px, (int16_t)py, (int16_t)xx, (int16_t)yy, ink);
        px = xx; py = yy;
      }
      int leaves = (int)fminf(p.count, floorf(p.count * growW) + 1);
      for (int l = 0; l < leaves; l++) {
        float fr = (l + 1) / (float)(p.count + 1);
        float yy = baseY - hgt * fr;
        float xx = p.x + sinf(tAnim * 0.8f + fr * 5.5f + p.seed) * (fr * 7);
        int lr = 1 + (int)(2.6f * growW);
        int lane = (l % 2) ? 1 : -1;
        canvas.fillCircle((int)(xx + lane * 3.0f * (0.6f + 0.4f * growW)), (int)yy, lr, ink);
      }
      break;
    }
    default: {  // PLANT_RED 羽毛藻
      float hgt = fmaxf(5, p.maxH * growH);
      int branches = (int)fminf(p.count, floorf(p.count * growW) + 1);
      for (int b = 0; b < branches; b++) {
        float bx0 = p.x + (b - (branches - 1) / 2.0f) * 3.4f;
        float px = bx0, py = baseY;
        for (int s = 1; s <= 4; s++) {
          float yy = baseY - hgt * s / 4.0f;
          float xx = bx0 + sinf(tAnim * 1.2f + s + b + p.seed) * (s * 0.9f);
          canvas.drawLine((int16_t)px, (int16_t)py, (int16_t)xx, (int16_t)yy, ink);
          canvas.drawLine((int16_t)xx, (int16_t)yy, (int16_t)(xx + (s % 2 ? 2.6f : -2.6f)), (int16_t)(yy - 1.6f), ink);
          px = xx; py = yy;
        }
      }
      break;
    }
  }
}

static void drawDecor(int di) {
  Decor& d = decor[di];
  float age = simHours - d.born;
  if (age < 0) return;
  float baseY = seabedY(d.x);
  float tone = d.tone / 255.0f;
  if (d.type == DEC_ROCK) {
    for (int kk = 0; kk < 3; kk++) {
      float px = d.x + (kk - 1) * d.w * 0.34f;
      float pr = fmaxf(1.6f, d.w * (0.16f + 0.05f * (kk % 2)));
      int shade = (int)(62 + tone * 130 + kk * 9);
      uint16_t ink = rgb565(shade, shade + 12, shade + 8);
      for (int yy = -(int)pr; yy <= 0; yy++) {
        float t = 1.0f - (float)(yy * yy) / (pr * pr);
        if (t <= 0) continue;
        float hw = pr * sqrtf(t);
        canvas.drawLine((int16_t)(px - hw), (int16_t)(baseY + yy), (int16_t)(px + hw), (int16_t)(baseY + yy), ink);
      }
    }
  } else if (d.type == DEC_SHELL) {
    float r = d.w * fminf(1, age / 3.6f);
    uint16_t ink = (tone < 0.5f) ? rgb565(196, 178, 150) : rgb565(178, 196, 196);
    for (int yy = -(int)r; yy <= 0; yy++) {
      float t = 1.0f - (float)(yy * yy) / (r * r + 0.001f);
      if (t <= 0) continue;
      float hw = r * sqrtf(t);
      canvas.drawLine((int16_t)(d.x - hw), (int16_t)(baseY + yy), (int16_t)(d.x + hw), (int16_t)(baseY + yy), ink);
    }
    for (int kk = -2; kk <= 2; kk++) {
      canvas.drawLine((int16_t)d.x, (int16_t)baseY,
                      (int16_t)(d.x + kk * r * 0.32f), (int16_t)(baseY - r * 0.9f), rgb565(70, 90, 88));
    }
  } else {
    float hh = d.w * fminf(1, age / 8.5f);
    uint16_t ink = (tone < 0.5f) ? rgb565(210, 110, 120) : rgb565(150, 110, 200);
    for (int b = -1; b <= 1; b++) {
      float px = d.x, py = baseY;
      for (int s = 1; s <= 6; s++) {
        float fr = s / 6.0f;
        float xx = d.x + b * hh * 0.55f * fr * fr;
        float yy = baseY - hh * fr;
        canvas.drawLine((int16_t)px, (int16_t)py, (int16_t)xx, (int16_t)yy, ink);
        px = xx; py = yy;
      }
    }
  }
}

// ---------------- 场景绘制 ----------------

static void drawSandAndGravel() {
  canvas.fillRect(0, 224, W, H - 224, C_SAND);
  uint32_t s = worldSeed + 21;
  for (int i = 0; i < 46; i++) {
    s = s * 1664525u + 1013904223u;
    float sx = (s >> 8) / 16777216.0f * W;
    s = s * 1664525u + 1013904223u;
    float sy = 226 + (s >> 8) / 16777216.0f * 12;
    s = s * 1664525u + 1013904223u;
    int shade = 38 + (int)((s >> 8) / 16777216.0f * 42);
    canvas.drawPixel((int)sx, (int)sy, rgb565(shade, shade + 9, shade + 6));
  }
  // 海底线 + 碎石
  uint16_t line = rgb565(18, 30, 28);
  for (int x = 6; x <= W - 6; x += 4) canvas.drawPixel(x, (int)seabedY(x), line);
  s = worldSeed + 7;
  for (int i = 0; i < 34; i++) {
    s = s * 1664525u + 1013904223u;
    float gx = 8 + (s >> 8) / 16777216.0f * 224;
    s = s * 1664525u + 1013904223u;
    float gy = seabedY(gx) + (s >> 8) / 16777216.0f * 3;
    s = s * 1664525u + 1013904223u;
    int shade = 30 + (int)((s >> 8) / 16777216.0f * 34);
    canvas.drawPixel((int)gx, (int)gy, rgb565(shade, shade + 8, shade + 5));
  }
}

static void drawBubbles() {
  for (int i = 0; i < 6; i++) {
    int bx = 16 + ((i * 47 + 11) % 208);
    float by = 226 - fmodf(tAnim * (8 + i * 2.5f) + i * 37.0f, 190.0f);
    int r = 1 + (i % 2);
    uint16_t ink = (i % 3) ? rgb565(48, 86, 84) : rgb565(64, 104, 100);
    canvas.drawCircle((int)(bx + sinf(tAnim * 1.4f + i) * 2.5f), (int)by, r, ink);
  }
}

static void drawPellets() {
  for (int i = 0; i < MAX_PELLET; i++) {
    if (!pellets[i].active) continue;
    int px = (int)lroundf(pellets[i].x + sinf(tAnim * 1.6f + pellets[i].sway) * 2.2f);
    int py = (int)lroundf(pellets[i].y);
    canvas.fillRect(px, py, 2, 2, C_PELLET);
  }
}

// ---------------- 更新 ----------------
static void updateWeakness(float dt) {
  for (int i = 0; i < nFish; i++) {
    Fish& f = fish[i];
    const SpeciesDef& sp = SPC[f.species];
    uint8_t ck = careKeyOf(f.sinceMeal, sp.hard);
    // 体型平滑
    float tk = spriteKOf(i);
    if (f.kVis <= 0) f.kVis = tk;
    else f.kVis += (tk - f.kVis) * fminf(1, dt * 2.2f);
    // 运动累计
    if (sp.motion == MOT_SWIM) f.phaseX += f.moveDir * f.speed * careSpeed(ck) * dt;
    if (sp.motion == MOT_BOTTOM) f.swayPhase += 0.28f * careSpeed(ck) * dt;
    // 体力平滑
    float target = weakTargetOf(f.sinceMeal, sp.hard);
    float rate = (target > f.weak) ? 0.30f : 0.085f;
    f.weak += (target - f.weak) * fminf(1, rate * dt);
    f.weak = clampf(f.weak, 0, 1);
  }
}

static void addPellets() {
  int spawned = 0;
  for (int i = 0; i < MAX_PELLET && spawned < 5; i++) {
    if (pellets[i].active) continue;
    pellets[i].active = true;
    pellets[i].x = rngRange(24, W - 24);
    pellets[i].y = rngRange(-34, -4);
    pellets[i].vy = rngRange(9, 13);
    pellets[i].sway = rngF() * 6.2831853f;
    pellets[i].restT = 0;
    pellets[i].targets = 0;
    spawned++;
  }
  if (spawned == 0) return;
}

static void feedAll() {
  addPellets();
  uint32_t now = millis();
  for (int i = 0; i < nFish; i++) {
    Fish& f = fish[i];
    const SpeciesDef& sp = SPC[f.species];
    uint8_t ck = careKeyOf(f.sinceMeal, sp.hard);
    f.eatMode = EAT_NONE;
    f.eatPellet = -1;
    bool hungry = (ck == CARE_HUNGRY || ck == CARE_WEAK);
    float lazy = (i * 0.37f + 0.2f) - floorf(i * 0.37f + 0.2f);
    float chance = (hungry ? 0.92f : 0.60f) * (1 - lazy * 0.35f);
    f.reactRoll = (rngF() < chance);
    f.reactAt = now + (uint32_t)((420 + rngF() * (1300 + lazy * 1600)) * (hungry ? 0.5f : 1));
  }
  if (logReady()) Serial.printf("FEED pellets added\n");
}

static int pickPelletNear(float cx, uint8_t maxTargets, float minY, float maxDX) {
  int best = -1; float bestD = 1e9f;
  for (int i = 0; i < MAX_PELLET; i++) {
    if (!pellets[i].active) continue;
    if (pellets[i].targets >= maxTargets) continue;
    if (pellets[i].y < minY) continue;
    float d = fabsf(pellets[i].x - cx);
    if (d > maxDX) continue;
    if (d < bestD) { bestD = d; best = i; }
  }
  return best;
}

static void handleNibble(int i, uint32_t now, float dt) {
  Fish& f = fish[i];
  if (f.eatMode == EAT_CHASE) { f.eatMode = EAT_RETURN; f.eatPellet = -1; }
  if (f.eatMode == EAT_NIBBLE) {
    int pi = f.eatPellet;
    if (pi < 0 || !pellets[pi].active) { f.eatMode = EAT_RETURN; f.eatPellet = -1; return; }
    float cx = gP.x + gP.w / 2;
    float dx = pellets[pi].x - cx;
    float step = fminf(fabsf(dx), 12 * dt) * (dx >= 0 ? 1 : -1);
    f.offX = clampf(f.offX + step, -70, 70);
    float mx = gP.x + f.offX + (gP.face > 0 ? gP.w * 0.85f : gP.w * 0.15f);
    float my = gP.y + gP.h * 0.52f + f.offY;
    if (hypotf(mx - pellets[pi].x, my - pellets[pi].y) < 22) {
      pellets[pi].active = false;
      f.sinceMeal = 0;
      f.eatMode = EAT_RETURN;
      f.eatPellet = -1;
      f.nextBite = now + 2200;
    }
    return;
  }
  if (f.eatMode == EAT_RETURN) {
    float d = hypotf(f.offX, f.offY);
    if (d < 0.6f) { f.offX = f.offY = 0; f.eatMode = EAT_NONE; }
    else {
      float step = fminf(d, 8 * dt);
      f.offX -= f.offX / d * step;
      f.offY -= f.offY / d * step;
    }
    return;
  }
  if (now < f.nextBite) return;
  int pi = pickPelletNear(gP.x + gP.w / 2, 2, 196, 140);
  if (pi >= 0) {
    pellets[pi].targets++;
    f.eatMode = EAT_NIBBLE;
    f.eatPellet = (int8_t)pi;
  }
}

static void updateFeeding(uint32_t nowMs, float dt) {
  for (int i = 0; i < nFish; i++) {
    computePose(i);
    Fish& f = fish[i];
    const SpeciesDef& sp = SPC[f.species];
    uint8_t ck = careKeyOf(f.sinceMeal, sp.hard);
    if (f.weak >= 0.6f) { handleNibble(i, nowMs, dt); continue; }

    if (f.eatMode == EAT_CHASE) {
      int pi = f.eatPellet;
      if (pi < 0 || !pellets[pi].active) {
        f.eatMode = EAT_RETURN;
        continue;
      }
      uint32_t limit = (sp.motion == MOT_BOTTOM) ? 26000 : 14000;
      if (nowMs - f.chaseStart > limit) {
        if (pellets[pi].targets > 0) pellets[pi].targets--;
        f.eatMode = EAT_RETURN;
        continue;
      }
      bool isBottom = (sp.motion == MOT_BOTTOM);
      int8_t fd = f.faceDir;
      float tx = isBottom ? pellets[pi].x - gP.w / 2
                          : pellets[pi].x - (fd > 0 ? gP.w * 0.78f : gP.w * 0.22f);
      float ty = isBottom ? gP.y : pellets[pi].y - gP.h * 0.55f;
      float desX = tx - gP.x, desY = ty - gP.y;
      float mx = desX - f.offX, my = desY - f.offY;
      float dist = hypotf(mx, my);
      float speed = CHASE_SPEED[sp.motion] * (1 - 0.55f * f.weak);
      float ramp = fminf(1, (nowMs - f.chaseStart) / 1500.0f);
      if (dist > 0.01f) {
        float step = fminf(dist, speed * ramp * dt);
        f.offX += mx / dist * step;
        f.offY += my / dist * step;
      }
      if (fabsf(mx) > 6) f.faceDir = (mx > 0) ? 1 : -1;
      // 吃到判定
      float mouthX = gP.x + f.offX + (f.faceDir > 0 ? gP.w * 0.85f : gP.w * 0.15f);
      float mouthY = gP.y + f.offY + gP.h * 0.52f;
      if (isBottom) { mouthX = gP.x + f.offX + gP.w / 2; mouthY = gP.y + f.offY + gP.h * 0.6f; }
      float reach = isBottom ? 20 : 14;
      if (hypotf(mouthX - pellets[pi].x, mouthY - pellets[pi].y) < reach &&
          (!isBottom || pellets[pi].y > 185)) {
        pellets[pi].active = false;
        if (pellets[pi].targets > 0) pellets[pi].targets--;
        f.sinceMeal = 0;
        f.eatMode = EAT_RETURN;
        f.eatPellet = -1;
        f.nextBite = nowMs + 2600;
        if (logReady()) Serial.printf("EAT fish=%i\n", i);
      }
      continue;
    }

    if (f.eatMode == EAT_RETURN) {
      float d = hypotf(f.offX, f.offY);
      if (d < 0.6f) { f.offX = f.offY = 0; f.eatMode = EAT_NONE; }
      else {
        float step = fminf(d, 15 * dt);
        f.offX -= f.offX / d * step;
        f.offY -= f.offY / d * step;
      }
      continue;
    }

    // 空闲：反应时间到了去挑食物
    if (f.reactAt && nowMs >= f.reactAt && f.reactRoll && nowMs > f.nextBite) {
      f.reactAt = 0;
      float cx = gP.x + gP.w / 2;
      int pi = pickPelletNear(cx, 2, 0, 999);
      if (pi >= 0) {
        if (sp.motion == MOT_BOTTOM && pellets[pi].y < 120) {
          f.reactAt = nowMs + 900;
        } else {
          pellets[pi].targets++;
          f.eatMode = EAT_CHASE;
          f.eatPellet = (int8_t)pi;
          f.chaseStart = nowMs;
          if (fabsf(pellets[pi].x - cx) > 3) f.faceDir = (pellets[pi].x > cx) ? 1 : -1;
        }
      }
    }
  }
}

static void updatePellets(float dt) {
  for (int i = 0; i < MAX_PELLET; i++) {
    if (!pellets[i].active) continue;
    if (pellets[i].y < 220) pellets[i].y += pellets[i].vy * dt;
    else {
      pellets[i].restT += dt;
      if (pellets[i].restT > 16) pellets[i].active = false;
    }
  }
}

static void updateGrowth(float dt) {
  for (int i = 0; i < nFish; i++) {
    Fish& f = fish[i];
    const SpeciesDef& sp = SPC[f.species];
    uint8_t ck = careKeyOf(f.sinceMeal, sp.hard);
    f.sinceMeal += dt / 3600.0f;
    float mult = careMult(ck);
    if (mult > 0) f.gp = fminf(MAX_GP, f.gp + (dt / 3600.0f) * mult / FULL_GROW_HOURS);
  }
  simHours += dt / 3600.0f;
}

// ---------------- 渲染一帧 ----------------
static void drawFrame() {
  canvas.fillScreen(C_BLACK);
  drawSandAndGravel();
  for (int i = 0; i < nPlant; i++) drawPlant(i);
  for (int i = 0; i < nDecor; i++) drawDecor(i);
  drawBubbles();
  drawPellets();

  for (int i = 0; i < nFish; i++) {
    computePose(i);
    bool rotated = gP.tilt > 0.02f;
    drawFishSprite(i, rotated);
  }
  tft.drawRGBBitmap(0, 0, canvas.getBuffer(), W, H);
}

// ---------------- 存档 ----------------
static void saveWorld() {
  SavedWorld s;
  s.magic = 0x4F544F41u;  // 'OTOA'
  s.version = 5;
  s.seed = worldSeed;
  s.simHours = simHours;
  s.syncEpoch = syncEpoch;
  s.poweredHours = poweredHours;
  s.powerHoursAtSync = powerHoursAtSync;
  s.nFish = nFish; s.nPlant = nPlant; s.nDecor = nDecor;
  for (int i = 0; i < nFish; i++) {
    s.fish[i].species = fish[i].species;
    s.fish[i].palIdx = fish[i].palIdx;
    s.fish[i].gp = fish[i].gp;
    s.fish[i].sinceMeal = fish[i].sinceMeal;
  }
  for (int i = 0; i < nPlant; i++) s.plants[i] = plants[i];
  for (int i = 0; i < nDecor; i++) s.decor[i] = decor[i];
  prefs.putBytes("world", &s, sizeof(s));
}

static bool loadWorld() {
  size_t len = prefs.getBytesLength("world");
  if (len != sizeof(SavedWorld)) return false;
  SavedWorld s;
  if (prefs.getBytes("world", &s, sizeof(s)) != sizeof(s)) return false;
  if (s.magic != 0x4F544F41u || s.version != 5) return false;
  worldSeed = s.seed;
  simHours = s.simHours;
  syncEpoch = s.syncEpoch;
  poweredHours = s.poweredHours;
  powerHoursAtSync = s.powerHoursAtSync;
  nFish = s.nFish; nPlant = s.nPlant; nDecor = s.nDecor;
  if (nFish > MAX_FISH || nPlant > MAX_PLANT || nDecor > MAX_DECOR) return false;
  rngState = worldSeed | 1u;
  for (int i = 0; i < nFish; i++) {
    fish[i].species = s.fish[i].species;
    fish[i].palIdx = s.fish[i].palIdx;
    fish[i].gp = s.fish[i].gp;
    fish[i].sinceMeal = s.fish[i].sinceMeal;
    fish[i].weak = 0; fish[i].kVis = -1;
    layoutFish(i);
    buildPaletteFromBase(SPC[fish[i].species].pal[fish[i].palIdx], fish[i].pal);
    fish[i].weak = weakTargetOf(fish[i].sinceMeal, SPC[fish[i].species].hard);
    fish[i].kVis = spriteKOf(i);
  }
  for (int i = 0; i < nPlant; i++) plants[i] = s.plants[i];
  for (int i = 0; i < nDecor; i++) decor[i] = s.decor[i];
  for (int i = 0; i < MAX_PELLET; i++) pellets[i].active = false;
  if (logReady()) Serial.printf("TANK loaded day=%.1f fish=%u\n", simHours / 24.0f, nFish);
  return true;
}

// ---------------- 日志（只在串口缓冲空闲时写，避免阻塞画面） ----------------
static bool logReady() { return Serial.availableForWrite() >= 120; }

// ---------------- 按键 ----------------
String serialCmd = "";
static bool btnPrev = false;
static uint32_t btnDownAt = 0;
static bool longFired = false;
static void handleButton(uint32_t now) {
  bool pressed = (digitalRead(PIN_BOOT) == LOW);
  if (pressed && !btnPrev) { btnDownAt = now; longFired = false; }
  if (pressed && !longFired && now - btnDownAt > 5000) {
    longFired = true;
    Serial.println("TANK reset (long press)");
    makeTank();
    saveWorld();
    lastSave = now;
  }
  if (!pressed && btnPrev) {
    uint32_t held = now - btnDownAt;
    if (!longFired && held < 900) feedAll();
  }
  btnPrev = pressed;
}


// ---------------- 手机控制台网页 ----------------
static const char PAGE_TANK[] PROGMEM = R"RAWHTML(<!DOCTYPE html><html lang="zh-CN"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>CyberTank · 赛博鱼缸</title><style>*{box-sizing:border-box}body{margin:0;background:#050708;color:#dfe9e6;font-family:-apple-system,"PingFang SC",system-ui,sans-serif;padding:18px 16px 40px}.top{display:flex;justify-content:space-between;align-items:baseline;margin-bottom:14px}h1{font-size:19px;margin:0;font-weight:650}h1 span{color:#6fe3cf;font-size:13px;font-weight:500;margin-left:8px}#conn{font-size:12px;color:#6fe3cf}.card{background:linear-gradient(180deg,#0e1517,#0b1113);border:1px solid #1b2a2b;border-radius:16px;padding:14px;margin-bottom:12px}.stats{font:600 12.5px ui-monospace,monospace;color:#9fd3c8;line-height:1.9}.fish{display:flex;align-items:flex-start;gap:10px;padding:11px 0;border-bottom:1px dashed #16252a}.fish:last-child{border-bottom:0}.fish.dead{opacity:.62}.dot{width:14px;height:14px;border-radius:5px;flex:0 0 14px;margin-top:2px}.fmain{flex:1;min-width:0}.name{font-size:13.5px;font-weight:600;display:flex;align-items:center;gap:6px}.stage{font-size:10px;font-weight:500;color:#9fd3c8;border:1px solid #234043;border-radius:999px;padding:1px 7px}.sub{font-size:11px;color:#7f9490;margin-top:4px}.mood{color:#f0c46a}.bar{height:4px;border-radius:3px;background:#16252a;margin-top:5px;overflow:hidden}.bar i{display:block;height:100%;background:linear-gradient(90deg,#2f8f80,#6fe3cf)}.bar.hp i{background:#6fe3cf}.right{margin-left:6px;text-align:right}.chip{font-size:10.5px;padding:3px 8px;border-radius:999px;border:1px solid #234043;color:#9fd3c8;display:inline-block;white-space:nowrap}.chip.bad{color:#ffc0a8;border-color:#4a2c26;background:rgba(255,138,107,.08)}.chip.dead{color:#9aa5a1;border-color:#333d3c;background:rgba(140,150,146,.08)}.btns{display:flex;gap:10px;margin-top:6px}button{flex:1;border-radius:12px;padding:13px;font:600 14px -apple-system,system-ui;color:#dffaf3;background:linear-gradient(180deg,#1e5c53,#14453f);border:1px solid #2b7d70}button.ghost{background:#101a1c;color:#c8d4d0;border:1px solid #2a3b3c;font-weight:500}.note{font-size:11.5px;color:#7f9490;line-height:1.7;margin-top:10px}</style></head><body><div class="top"><h1>CyberTank<span>赛博鱼缸</span></h1><div id="conn">● 已连接</div></div><div class="card"><div class="stats" id="stats">读取中…</div></div><div class="card" id="list"></div><div class="btns"><button id="feed">投喂全体</button><button class="ghost" id="reset">重置鱼缸</button></div><div class="note">状态每 2 秒自动刷新 · 手机连接热点 CyberTank 打开 192.168.4.1 即可查看</div><script>const NAME={clownfish:'小丑鱼',shrimp:'小虾',jelly:'水母',crab:'小蟹',seahorse:'海马',octopus:'章鱼',snail:'小蜗牛',star:'海星'};function stage(n){return n<0.10?'幼体':n<0.24?'小苗':n<0.40?'亚成':n<0.56?'半大':n<0.72?'成体':n<0.88?'壮年':'完全体'}function hpColor(h){return h>=60?'#6fe3cf':h>=30?'#f0c46a':'#ff8a6b'}async function syncPhone(){try{await fetch('/api/time?epoch='+Math.floor(Date.now()/1000),{method:'POST'})}catch(e){}}async function load(){try{const r=await fetch('/api/state');const j=await r.json();document.getElementById('stats').textContent='第 '+j.day.toFixed(1)+' 天 · 生物 '+j.fish.length+' 只 · 植物 '+j.plants+' 株 · 上次喂食 '+j.feedAgo.toFixed(1)+' 小时';let h='';for(const f of j.fish){const dead=!f.alive;const hp=dead?0:f.health;const col=hpColor(hp);const sz=Math.round(f.size*100);h+='<div class="fish'+(dead?' dead':'')+'"><span class="dot" style="background:'+(dead?'#6b7472':f.color)+'"></span><div class="fmain"><div class="name">'+NAME[f.sp]+'<span class="stage">'+f.stage+'</span></div><div class="sub">心情 <span class="mood">'+f.mood+'</span> · 体型 '+sz+'% · 体质 '+f.vitality.toFixed(2)+'×</div><div class="bar"><i style="width:'+sz+'%"></i></div><div class="sub">生命值 <b style="color:'+col+'">'+hp+'%</b> · 距上次进食 '+f.mealH.toFixed(1)+' 小时</div><div class="bar hp"><i style="width:'+hp+'%;background:'+col+'"></i></div></div><div class="right"><span class="chip '+(dead?'dead':(f.hungerBad?'bad':''))+'">'+f.hunger+'</span></div></div>';}document.getElementById('list').innerHTML=h;}catch(e){document.getElementById('stats').textContent='连接鱼缸失败，请重新连接热点'}}document.getElementById('feed').onclick=async()=>{await fetch('/api/feed',{method:'POST'});setTimeout(load,600)};document.getElementById('reset').onclick=async()=>{if(confirm('重置鱼缸？会清空当前生态，重新随机')){await fetch('/api/reset',{method:'POST'});setTimeout(load,900)}};syncPhone();load();setInterval(load,2000);</script></body></html>)RAWHTML";

// ---------------- 手机控制台：状态/校时/接口 ----------------
static const char* careLabel(uint8_t k) {
  switch (k) {
    case CARE_FED: return "饱食";
    case CARE_OK: return "正常";
    case CARE_HUNGRY: return "饿了·沉底";
    case CARE_WEAK: return "虚弱·✕眼";   // 永远死不了
    default: return "虚弱·✕眼";
  }
}
static const char* stageLabel(float norm) {
  if (norm < 0.10f) return "幼体";
  if (norm < 0.24f) return "小苗";
  if (norm < 0.40f) return "亚成";
  if (norm < 0.56f) return "半大";
  if (norm < 0.72f) return "成体";
  if (norm < 0.88f) return "壮年";
  return "完全体";
}
static void colorHexOf(int i, char out[8]) {
  uint16_t c = SPC[fish[i].species].pal[fish[i].palIdx];
  uint8_t r5 = (c >> 11) & 0x1F, g6 = (c >> 5) & 0x3F, b5 = c & 0x1F;
  uint8_t r = (r5 << 3) | (r5 >> 2), g = (g6 << 2) | (g6 >> 4), b = (b5 << 3) | (b5 >> 2);
  snprintf(out, 8, "#%02X%02X%02X", r, g, b);
}
static const char* moodOf(int i, uint8_t ck) {
  switch (ck) {
    case CARE_FED: return "满足";
    case CARE_OK: {
      static const char* idle[] = {"悠闲", "游来游去", "发呆", "好奇"};
      return idle[(millis() / 8000 + (uint32_t)i) % 4];
    }
    case CARE_HUNGRY: return "饿得慌";
    case CARE_WEAK: return "奄奄一息";
    default: return "奄奄一息";
  }
}

static void buildStateJson(String& j) {
  j = "{\"day\":"; j += String(simHours / 24.0f, 2);
  int alive = nFish; float mealSum = 0;
  for (int i = 0; i < nFish; i++) mealSum += fish[i].sinceMeal;
  j += ",\"alive\":"; j += alive;
  j += ",\"plants\":"; j += nPlant;
  j += ",\"feedAgo\":"; j += String(alive ? mealSum / alive : 0, 1);
  j += ",\"fish\":[";
  for (int i = 0; i < nFish; i++) {
    uint8_t ck = careKeyOf(fish[i].sinceMeal, SPC[fish[i].species].hard);
    char hex[8]; colorHexOf(i, hex);
    float norm = fish[i].gp / MAX_GP;
    if (i) j += ",";
    j += "{\"sp\":\""; j += SPC[fish[i].species].name; j += "\"";
    j += ",\"color\":\""; j += hex; j += "\"";
    j += ",\"size\":"; j += String(norm, 2);
    j += ",\"stage\":\""; j += stageLabel(norm); j += "\"";
    j += ",\"hunger\":\""; j += careLabel(ck); j += "\"";
    j += ",\"hungerBad\":"; j += (ck == CARE_HUNGRY || ck == CARE_WEAK) ? "true" : "false";
    j += ",\"alive\":"; j += "true";
    j += ",\"mood\":\""; j += moodOf(i, ck); j += "\"";
    {
      float eff = fish[i].sinceMeal / SPC[fish[i].species].hard;
      int hp = (eff < 24.0f) ? 100 : (int)fmaxf(8.0f, 100.0f - (eff - 24.0f) * 1.35f);  // 最低 8%，死不了
      j += ",\"health\":"; j += hp;
    }
    j += ",\"mealH\":"; j += String(fish[i].sinceMeal, 1);
    j += ",\"vitality\":"; j += String(SPC[fish[i].species].hard, 2);
    j += "}";
  }
  j += "]}";
}

// 校时：补算关机期间（没喂食、按体质推演）
static float creditOffline(uint64_t nowEpoch) {
  if (nowEpoch < 1000000000ULL) return 0;
  float credited = 0;
  if (syncEpoch > 0 && nowEpoch > syncEpoch) {
    float elapsedH = (nowEpoch - syncEpoch) / 3600.0f;
    float poweredSince = poweredHours - powerHoursAtSync;
    float offline = elapsedH - poweredSince;
    if (offline < 0) offline = 0;
    if (offline > 720) offline = 720;
    if (offline > 0.05f) {
      for (int i = 0; i < nFish; i++) {
        Fish& f = fish[i];
        float hard = SPC[f.species].hard;
        float mealMid = f.sinceMeal + offline * 0.5f;
        uint8_t ck = careKeyOf(mealMid, hard);
        float mult = careMult(ck);
        if (mult > 0) f.gp = fminf(MAX_GP, f.gp + offline * mult / FULL_GROW_HOURS);
        f.sinceMeal += offline;
      }
      simHours += offline;
      credited = offline;
      Serial.printf("TIME_SYNC offline=%.2fh\n", offline);
    }
  }
  syncEpoch = nowEpoch;
  powerHoursAtSync = poweredHours;
  saveWorld();
  return credited;
}

static void handleRoot() { server.send_P(200, "text/html; charset=utf-8", PAGE_TANK); }
static void handleState() { String j; buildStateJson(j); server.send(200, "application/json", j); }
static void handleFeed() { feedAll(); server.send(200, "application/json", "{\"ok\":true}"); }
static void handleReset() { makeTank(); saveWorld(); server.send(200, "application/json", "{\"ok\":true}"); }
static void handleTime() {
  uint64_t e = strtoull(server.arg("epoch").c_str(), nullptr, 10);
  float c = creditOffline(e);
  String j = "{\"ok\":true,\"credited\":"; j += String(c, 2); j += "}";
  server.send(200, "application/json", j);
}


// ---------------- 强制门户（连上热点自动弹控制台） ----------------
// 所有域名都解析到 192.168.4.1，手机探测网络时就会打开控制台
static void dnsTick() {
  int len = dnsServer.parsePacket();
  if (len <= 0) return;
  if (len > (int)sizeof(dnsPacket)) len = sizeof(dnsPacket);
  int n = dnsServer.read(dnsPacket, len);
  if (n < 12) return;
  IPAddress rip = dnsServer.remoteIP();
  if (!(rip[0] == 192 && rip[1] == 168 && rip[2] == 4)) return;   // 只服务热点下的手机
  if ((dnsPacket[2] & 0x80) != 0) return;   // 已经是响应，忽略

  int q = 12;
  while (q < n && dnsPacket[q] != 0) q += dnsPacket[q] + 1;
  if (q >= n) return;
  q++;                                       // 跳过结尾 0
  if (q + 4 > n) return;
  uint16_t qtype = ((uint16_t)dnsPacket[q] << 8) | dnsPacket[q + 1];
  int qEnd = q + 4;

  uint8_t resp[512];
  if (qEnd > (int)sizeof(resp)) return;
  memcpy(resp, dnsPacket, qEnd);
  resp[2] = 0x81;                             // QR=1, RD=1
  resp[3] = 0x80;                             // RA=1, RCODE=0
  resp[6] = 0; resp[7] = 0;                   // ANCOUNT 先清零
  resp[8] = 0; resp[9] = 0; resp[10] = 0; resp[11] = 0;
  int o = qEnd;
  if (qtype == 1) {                           // A 查询 → 192.168.4.1
    resp[o++] = 0xC0; resp[o++] = 0x0C;       // 指向问题里的域名
    resp[o++] = 0x00; resp[o++] = 0x01;       // TYPE A
    resp[o++] = 0x00; resp[o++] = 0x01;       // CLASS IN
    resp[o++] = 0; resp[o++] = 0; resp[o++] = 0; resp[o++] = 30;  // TTL 30
    resp[o++] = 0x00; resp[o++] = 0x04;
    resp[o++] = 192; resp[o++] = 168; resp[o++] = 4; resp[o++] = 1;
    resp[7] = 1;                              // ANCOUNT=1
  }
  // AAAA 之类查询：直接回空答案，让手机快速回退 IPv4
  dnsServer.beginPacket(dnsServer.remoteIP(), dnsServer.remotePort());
  dnsServer.write(resp, o);
  dnsServer.endPacket();
}


static void startNetwork() {
  WiFi.mode(WIFI_AP);
  WiFi.setTxPower(WIFI_POWER_8_5dBm);
  bool ok = WiFi.softAP(AP_SSID, nullptr, 1, 0, 2);
  if (!ok) { Serial.println("WIFI_FAILED"); return; }
  server.on("/", HTTP_GET, handleRoot);
  server.on("/api/state", HTTP_GET, handleState);
  server.on("/api/feed", HTTP_POST, handleFeed);
  server.on("/api/reset", HTTP_POST, handleReset);
  server.on("/api/time", HTTP_POST, handleTime);
  // 手机探测网络时访问任意地址 → 都返回控制台，触发自动弹窗
  server.onNotFound([]() {
    server.sendHeader("Cache-Control", "no-store, no-cache, must-revalidate");
    server.send_P(200, "text/html; charset=utf-8", PAGE_TANK);
  });
  server.begin();
  dnsServer.begin(53);
  wifiReady = true;
  IPAddress ip = WiFi.softAPIP();
  Serial.printf("WIFI_AP ssid=%s (open) ip=%s\n", AP_SSID, ip.toString().c_str());
}

// ---------------- 启动 ----------------
void setup() {
  Serial.begin(115200);
  delay(300);
#if defined(ARDUINO_USB_CDC_ON_BOOT) && ARDUINO_USB_CDC_ON_BOOT
  Serial.setTxTimeoutMs(0);   // USB 串口非阻塞：没人看串口也不会拖慢画面
#endif
  Serial.println("CYBERTANK boot");
  pinMode(PIN_BOOT, INPUT_PULLUP);
  pinMode(PIN_BL, OUTPUT);
  digitalWrite(PIN_BL, HIGH);
  C_BLACK = rgb565(0, 0, 0);
  C_SAND = rgb565(15, 21, 20);
  C_GRAVEL = rgb565(45, 55, 50);
  C_BUBBLE = rgb565(54, 94, 90);
  C_PELLET = rgb565(246, 198, 96);
  C_XEYE = rgb565(238, 232, 214);

  SPI.begin(PIN_SCLK, -1, PIN_MOSI, PIN_CS);
  tft.init(W, H, SPI_MODE3);
  tft.setSPISpeed(40000000);
  tft.setRotation(0);
  tft.invertDisplay(true);
  tft.fillScreen(ST77XX_BLACK);

  if (!canvas.getBuffer()) {
    Serial.println("FRAMEBUFFER FAIL");
    tft.setTextColor(ST77XX_WHITE); tft.setTextSize(2); tft.setCursor(50, 110); tft.print("FB ERR");
    while (true) delay(1000);
  }
  canvas.setTextWrap(false);
  randomSeed(esp_random());

  prefs.begin("aqua", false);
  if (!loadWorld()) {
    makeTank();
    saveWorld();
  }
  startNetwork();

  lastMs = millis();
  lastLoopMs = lastMs;
  lastSave = lastMs;
  lastLog = lastMs;
  if (logReady()) Serial.printf("READY heap=%lu day=%.1f\n", (unsigned long)ESP.getFreeHeap(), simHours / 24.0f);
}

void loop() {
  uint32_t now = millis();
  uint32_t gap = now - lastLoopMs;
  if (gap > maxGapMs) maxGapMs = gap;
  lastLoopMs = now;
  float dt = (now - lastMs) / 1000.0f;
  if (dt > 0.05f) dt = 0.05f;
  lastMs = now;
  tAnim += dt;

  if (wifiReady) { server.handleClient(); dnsTick(); }
  poweredHours += dt / 3600.0f;
  updateGrowth(dt);
  updateWeakness(dt);
  updatePellets(dt);
  updateFeeding(now, dt);
  handleButton(now);
  uint32_t t0 = millis();
  drawFrame();
  uint32_t dms = millis() - t0;
  if (dms > maxDrawMs) maxDrawMs = dms;
  frames++;

  // 串口命令（调试/验证用）
  while (Serial.available()) {
    char ch = (char)Serial.read();
    if (ch == '\n' || ch == '\r') {
      serialCmd.trim();
      if (serialCmd == "FEED") feedAll();
      else if (serialCmd == "RESET") { makeTank(); saveWorld(); lastSave = millis(); }
      else if (serialCmd.startsWith("SIM ")) {
        float h = serialCmd.substring(4).toFloat();
        if (h > 0 && h < 1000) {
          for (int i = 0; i < nFish; i++) {
            float mult = careMult(careKeyOf(fish[i].sinceMeal + h * 0.5f, SPC[fish[i].species].hard));
            fish[i].gp = fminf(MAX_GP, fish[i].gp + h * mult / FULL_GROW_HOURS);
            fish[i].sinceMeal += h;
          }
          simHours += h;
          for (int i = 0; i < nFish; i++) fish[i].weak = weakTargetOf(fish[i].sinceMeal, SPC[fish[i].species].hard);
          saveWorld();
          if (logReady()) Serial.printf("SIM +%.1fh day=%.2f\n", h, simHours / 24.0f);
        }
      }
      else if (serialCmd == "SAVE") { saveWorld(); if (logReady()) Serial.println("SAVED"); }
      else if (serialCmd == "STATE") {
        int act = 0; for (int i = 0; i < MAX_PELLET; i++) if (pellets[i].active) act++;
        if (!logReady()) { serialCmd = ""; continue; }
        Serial.printf("STATE day=%.2f fish=%u pellets=%d", simHours / 24.0f, nFish, act);
        for (int i = 0; i < nFish; i++) {
          uint8_t ck = careKeyOf(fish[i].sinceMeal, SPC[fish[i].species].hard);
          Serial.printf(" | %s gp=%.2f meal=%.1fh weak=%.2f %s",
                        SPC[fish[i].species].name, fish[i].gp, fish[i].sinceMeal, fish[i].weak,
                        ck == CARE_WEAK ? "WEAK" : (ck == CARE_HUNGRY ? "HUNGRY" : "OK"));
        }
        Serial.println();
      }
      serialCmd = "";
    } else if (serialCmd.length() < 40) serialCmd += ch;
  }
  if (now - lastSave > 300000UL) { saveWorld(); lastSave = now; }
  if (now - lastLog > 10000) {
    lastLog = now;
    int dead = 0, weak = 0;
    for (int i = 0; i < nFish; i++) {
      uint8_t ck = careKeyOf(fish[i].sinceMeal, SPC[fish[i].species].hard);
      if (ck == CARE_WEAK) weak++;
    }
    if (logReady()) {
      Serial.printf("ALIVE day=%.2f fish=%u dead=%d weak=%d fps=%.1f gapMax=%lu drawMax=%lu heap=%lu\n",
                    simHours / 24.0f, nFish, dead, weak,
                    frames * 1000.0f / (now - lastLog + 10000.0f),
                    (unsigned long)maxGapMs, (unsigned long)maxDrawMs,
                    (unsigned long)ESP.getFreeHeap());
    }
    maxGapMs = 0; maxDrawMs = 0; frames = 0;
  }
}
