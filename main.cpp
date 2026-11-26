// ============================================================================
//  FLAPPY BIRD  -  pure C++17 + raylib. No image or audio assets: every
//  graphic is drawn in code and every sound is synthesized at startup.
//
//  Controls:  SPACE / UP / W / Left-click = flap     P = pause     ESC = quit
// ============================================================================
#include "raylib.h"
#include "raymath.h"
#include "rlgl.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

// ------------------------------- constants ----------------------------------
constexpr int   W = 480, H = 800;
constexpr int   GROUND_H = 110, GROUND_Y = H - GROUND_H;
constexpr float BIRD_X = 150.f, BIRD_R = 13.f;
constexpr float GRAVITY = 1650.f, FLAP_V = -470.f, MAX_FALL = 900.f;
constexpr float PIPE_W = 80.f, PIPE_GAP = 180.f, PIPE_SPACING = 270.f, CAP_H = 36.f;
constexpr float BASE_SPEED = 175.f;
constexpr float PI_F = 3.14159265f;

static const Color OUTLINE = {84, 56, 71, 255};

// -------------------------------- helpers -----------------------------------
static float Rnd(float a, float b) { return a + (b - a) * (GetRandomValue(0, 10000) / 10000.f); }

static Color MixC(Color a, Color b, float t) {
    t = Clamp(t, 0.f, 1.f);
    return Color{(unsigned char)(a.r + (b.r - a.r) * t), (unsigned char)(a.g + (b.g - a.g) * t),
                 (unsigned char)(a.b + (b.b - a.b) * t), (unsigned char)(a.a + (b.a - a.a) * t)};
}

// raylib wants counter-clockwise triangles; this fixes winding automatically.
static void Tri(Vector2 a, Vector2 b, Vector2 c, Color col) {
    float cr = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    if (cr > 0) DrawTriangle(a, c, b, col); else DrawTriangle(a, b, c, col);
}

static unsigned Hash(unsigned a, unsigned b, unsigned c) {
    unsigned h = a * 374761393u + b * 668265263u + c * 2147483647u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

// Pixel-font text with outline + drop shadow. align: 0 left, 1 center, 2 right
static void TextAt(const char* s, float x, float y, float size, Color fill, float ol = 3,
                   int align = 1, Color oc = OUTLINE) {
    Font f = GetFontDefault();
    float sp = size / 10.f;
    Vector2 m = MeasureTextEx(f, s, size, sp);
    if (align == 1) x -= m.x / 2; else if (align == 2) x -= m.x;
    DrawTextEx(f, s, {x, y + ol + 2}, size, sp, oc);
    for (int dx = -1; dx <= 1; dx++)
        for (int dy = -1; dy <= 1; dy++)
            if (dx || dy) DrawTextEx(f, s, {x + dx * ol, y + dy * ol}, size, sp, oc);
    DrawTextEx(f, s, {x, y}, size, sp, fill);
}

// ------------------------------- day/night ----------------------------------
struct Theme {
    Color top, bot, hillFar, hillNear, city, cloud, body, glow, window;
    float stars, bodyY, dim, winOn;
};
static const Theme THEMES[3] = {
    // day
    {{78, 192, 238, 255}, {196, 238, 250, 255}, {150, 214, 200, 255}, {112, 198, 128, 255},
     {136, 196, 206, 255}, {255, 255, 255, 255}, {255, 240, 150, 255}, {255, 240, 170, 255},
     {255, 255, 200, 255}, 0.f, 170.f, 0.f, 0.f},
    // sunset
    {{88, 66, 150, 255}, {255, 172, 112, 255}, {206, 124, 152, 255}, {150, 98, 140, 255},
     {122, 72, 122, 255}, {255, 208, 192, 255}, {255, 170, 90, 255}, {255, 130, 70, 255},
     {255, 222, 140, 255}, 0.15f, 380.f, 0.12f, 0.6f},
    // night
    {{10, 14, 48, 255}, {54, 60, 124, 255}, {42, 52, 112, 255}, {28, 38, 92, 255},
     {26, 30, 78, 255}, {112, 122, 192, 255}, {236, 240, 255, 255}, {150, 165, 255, 255},
     {255, 226, 130, 255}, 1.f, 150.f, 0.38f, 1.f},
};

static Theme Blend(const Theme& a, const Theme& b, float t) {
    Theme r;
    r.top = MixC(a.top, b.top, t);       r.bot = MixC(a.bot, b.bot, t);
    r.hillFar = MixC(a.hillFar, b.hillFar, t); r.hillNear = MixC(a.hillNear, b.hillNear, t);
    r.city = MixC(a.city, b.city, t);    r.cloud = MixC(a.cloud, b.cloud, t);
    r.body = MixC(a.body, b.body, t);    r.glow = MixC(a.glow, b.glow, t);
    r.window = MixC(a.window, b.window, t);
    r.stars = Lerp(a.stars, b.stars, t); r.bodyY = Lerp(a.bodyY, b.bodyY, t);
    r.dim = Lerp(a.dim, b.dim, t);       r.winOn = Lerp(a.winOn, b.winOn, t);
    return r;
}
static Theme CurrentTheme(float phase) {
    int i = (int)floorf(phase);
    float t = phase - i;
    t = t * t * (3 - 2 * t);
    return Blend(THEMES[i % 3], THEMES[(i + 1) % 3], t);
}

// ------------------------------- game types ---------------------------------
enum State { MENU, READY, PLAYING, DYING, OVER };
struct Pipe { float x, gapTop, phase; bool scored; };
struct Particle { Vector2 p, v; float life, max, size, rot, vr; Color c; int kind; };
struct Cloud { float x, y, s, v; };
struct Building { float x, w, h; unsigned seed; };
struct Star { float x, y, r, ph; };

static State state = MENU;
static float t = 0, birdY = H * 0.42f, birdV = 0, birdRot = 0, wingT = 0, flapKick = 0;
static std::vector<Pipe> pipes;
static std::vector<Particle> parts;
static std::vector<Cloud> clouds;
static std::vector<Building> buildings;
static std::vector<Star> stars;
static float cityW = 1000;
static int score = 0, best = 0;
static bool newBest = false, paused = false;
static float groundScroll = 0, hillScroll = 0, cityScroll = 0, themePhase = 0;
static float shake = 0, flash = 0, overT = 0, scoreShown = 0, menuT = 0;
static Sound sFlap, sScore, sHit, sDie;
static bool audioOK = false;
static float viewScale = 1, viewOX = 0, viewOY = 0;

static void Play(Sound s) { if (audioOK) PlaySound(s); }

// --------------------------------- audio ------------------------------------
static Sound Synth(float dur, std::function<float(float, float)> f) {
    int n = (int)(44100 * dur);
    short* d = (short*)std::malloc(n * sizeof(short));
    for (int i = 0; i < n; i++) {
        float v = Clamp(f(i / 44100.f, (float)i / n), -1.f, 1.f);
        d[i] = (short)(v * 30000);
    }
    Wave w;
    w.frameCount = n; w.sampleRate = 44100; w.sampleSize = 16; w.channels = 1; w.data = d;
    Sound s = LoadSoundFromWave(w);
    UnloadWave(w);
    return s;
}
static float Noise() { return (rand() / (float)RAND_MAX) * 2.f - 1.f; }

static void BuildSounds() {
    constexpr float TP = 2.f * PI_F / 44100.f;
    sFlap = Synth(0.13f, [ph = 0.f](float, float p) mutable {
        ph += TP * (380.f + 520.f * p);
        return (sinf(ph) * 0.6f + sinf(ph * 2) * 0.2f) * powf(1 - p, 1.5f) * 0.55f;
    });
    sScore = Synth(0.2f, [ph = 0.f](float tt, float) mutable {
        float f = tt < 0.07f ? 988.f : 1319.f;
        float lt = tt < 0.07f ? tt : tt - 0.07f;
        ph += TP * f;
        float env = expf(-lt * 18.f);
        return (sinf(ph) * 0.6f + sinf(ph * 2) * 0.15f) * env * 0.6f;
    });
    sHit = Synth(0.28f, [ph = 0.f](float, float p) mutable {
        ph += TP * (170.f - 100.f * p);
        float e = powf(1 - p, 2.f);
        return (Noise() * 0.55f + sinf(ph) * 0.6f) * e;
    });
    sDie = Synth(0.5f, [ph = 0.f](float, float p) mutable {
        ph += TP * (520.f - 430.f * p);
        float tri = asinf(sinf(ph)) * (2.f / PI_F);
        return tri * (1 - p) * 0.5f;
    });
}

// ------------------------------- world setup --------------------------------
static void BuildWorld() {
    for (int i = 0; i < 9; i++)
        clouds.push_back({Rnd(0, W), Rnd(60, 380), Rnd(0.6f, 1.5f), Rnd(6, 20)});
    for (int i = 0; i < 70; i++)
        stars.push_back({Rnd(0, W), Rnd(0, GROUND_Y - 220), Rnd(0.8f, 2.2f), Rnd(0, 6.28f)});
    float x = 0;
    int idx = 0;
    while (x < 1000) {
        float w = Rnd(48, 86);
        buildings.push_back({x, w, Rnd(90, 230), (unsigned)(idx++ * 7919 + 13)});
        x += w + Rnd(-4, 10);
    }
    cityW = x;
}

static void ResetRun() {
    pipes.clear();
    birdY = H * 0.42f; birdV = 0; birdRot = 0; flapKick = 0;
    score = 0; newBest = false; scoreShown = 0; overT = 0;
}

static void SaveBest() {
    SaveFileData("flappy_best.dat", &best, sizeof(int));
}

static void Emit(Vector2 p, Vector2 v, float life, float size, Color c, int kind) {
    parts.push_back({p, v, life, life, size, Rnd(0, 360), Rnd(-400, 400), c, kind});
}

static void Flap() {
    birdV = FLAP_V;
    flapKick = 1.f;
    Play(sFlap);
    for (int i = 0; i < 4; i++)
        Emit({BIRD_X - 14 + Rnd(-3, 3), birdY + 8 + Rnd(-3, 3)}, {Rnd(-90, -30), Rnd(20, 90)},
             Rnd(0.3f, 0.5f), Rnd(3, 6), {255, 255, 255, 255}, 0);
    for (int i = 0; i < 2; i++)
        Emit({BIRD_X - 10, birdY}, {Rnd(-120, -40), Rnd(-30, 60)}, Rnd(0.5f, 0.8f), Rnd(3, 4.5f),
             {255, 220, 90, 255}, 1);
}

static void Hit(bool ground) {
    Play(sHit);
    shake = 1.f; flash = 1.f;
    for (int i = 0; i < 14; i++)
        Emit({BIRD_X, birdY}, {Rnd(-260, 260), Rnd(-320, 80)}, Rnd(0.6f, 1.1f), Rnd(3, 6),
             i % 2 ? Color{255, 214, 58, 255} : Color{255, 255, 255, 255}, 1);
    if (score > best) { best = score; newBest = true; SaveBest(); }
    if (ground) {
        birdY = GROUND_Y - BIRD_R;
        Play(sDie);
        for (int i = 0; i < 12; i++)
            Emit({BIRD_X + Rnd(-12, 12), GROUND_Y - 4}, {Rnd(-150, 150), Rnd(-120, -20)},
                 Rnd(0.4f, 0.8f), Rnd(4, 8), {222, 190, 120, 255}, 0);
        state = OVER; overT = 0;
    } else {
        state = DYING;
        if (birdV < 0) birdV = 0;
    }
}

static float PipeTop(const Pipe& p) {
    float amp = Clamp((score - 10) * 3.f, 0.f, 45.f);
    return Clamp(p.gapTop + amp * sinf(t * 1.7f + p.phase), 60.f, GROUND_Y - PIPE_GAP - 60.f);
}

// -------------------------------- drawing -----------------------------------
static void DrawCloud(float x, float y, float s, Color c, Color shade) {
    auto shape = [&](float ox, float oy, Color col) {
        DrawCircle((int)(x + ox), (int)(y + oy), 22 * s, col);
        DrawCircle((int)(x - 26 * s + ox), (int)(y + 8 * s + oy), 16 * s, col);
        DrawCircle((int)(x + 28 * s + ox), (int)(y + 6 * s + oy), 18 * s, col);
        DrawCircle((int)(x + 50 * s + ox), (int)(y + 12 * s + oy), 12 * s, col);
        DrawCircle((int)(x - 46 * s + ox), (int)(y + 14 * s + oy), 11 * s, col);
        DrawRectangle((int)(x - 46 * s + ox), (int)(y + 8 * s + oy), (int)(108 * s), (int)(18 * s), col);
    };
    shape(0, 5, shade);
    shape(0, 0, c);
}

static void DrawHills(float base, float amp, float freq, float scroll, Color col) {
    for (int x = 0; x < W; x += 3) {
        float u = (x + scroll) * freq;
        float y = base + sinf(u) * amp + sinf(u * 2.3f + 1.7f) * amp * 0.4f;
        DrawRectangleRec({(float)x, y, 4, GROUND_Y - y + 2}, col);
    }
}

static void DrawStar(Vector2 c, float r, Color col) {
    Vector2 p[10];
    for (int i = 0; i < 10; i++) {
        float a = -PI_F / 2 + i * PI_F / 5;
        float rr = (i % 2 == 0) ? r : r * 0.45f;
        p[i] = {c.x + cosf(a) * rr, c.y + sinf(a) * rr};
    }
    for (int i = 0; i < 10; i++) Tri(c, p[i], p[(i + 1) % 10], col);
}

static void DrawBackground(const Theme& th) {
    DrawRectangleGradientV(0, 0, W, GROUND_Y, th.top, th.bot);

    // stars
    if (th.stars > 0.01f)
        for (auto& s : stars) {
            float a = th.stars * (0.55f + 0.45f * sinf(t * 2.f + s.ph));
            DrawCircleV({s.x, s.y}, s.r, Fade(WHITE, a));
        }

    // sun / moon
    float bx = 372, by = th.bodyY;
    DrawCircleGradient((int)bx, (int)by, 120, Fade(th.glow, 0.5f), Fade(th.glow, 0.f));
    DrawCircle((int)bx, (int)by, 34, th.body);
    if (th.stars > 0.5f) {
        float a = (th.stars - 0.5f) * 2;
        DrawCircle((int)bx - 10, (int)by - 6, 6, Fade({180, 188, 225, 255}, a));
        DrawCircle((int)bx + 11, (int)by + 8, 8, Fade({180, 188, 225, 255}, a));
        DrawCircle((int)bx + 6, (int)by - 15, 3.5f, Fade({180, 188, 225, 255}, a));
    }

    // clouds (far)
    Color shade = MixC(th.cloud, th.bot, 0.35f);
    for (auto& c : clouds)
        if (c.s < 1.0f) DrawCloud(c.x, c.y, c.s, Fade(th.cloud, 0.75f), Fade(shade, 0.75f));

    DrawHills(GROUND_Y - 150, 30, 0.012f, hillScroll * 0.4f, th.hillFar);

    // city skyline
    float off = fmodf(cityScroll, cityW);
    Color side = MixC(th.city, BLACK, 0.18f);
    Color roof = MixC(th.city, WHITE, 0.12f);
    Color dark = MixC(th.city, BLACK, 0.22f);
    for (int rep = 0; rep < 2; rep++)
        for (auto& b : buildings) {
            float bx2 = b.x - off + rep * cityW;
            if (bx2 > W || bx2 + b.w < 0) continue;
            float top = GROUND_Y - b.h;
            DrawRectangleRec({bx2, top, b.w, b.h + 2}, th.city);
            DrawRectangleRec({bx2 + b.w - 9, top, 9, b.h + 2}, side);
            DrawRectangleRec({bx2 - 2, top, b.w + 4, 4}, roof);
            if (b.seed % 3 == 0) DrawRectangleRec({bx2 + b.w / 2 - 1, top - 16, 2, 16}, side);
            int cols = (int)((b.w - 14) / 12), rows = (int)((b.h - 20) / 16);
            for (int r = 0; r < rows; r++)
                for (int c = 0; c < cols; c++) {
                    bool lit = Hash(b.seed, r, c) % 3 == 0;
                    Rectangle wr = {bx2 + 7 + c * 12.f, top + 12 + r * 16.f, 6, 8};
                    if (lit && th.winOn > 0.02f) DrawRectangleRec(wr, Fade(th.window, th.winOn * 0.9f));
                    else DrawRectangleRec(wr, dark);
                }
        }

    DrawHills(GROUND_Y - 70, 18, 0.02f, hillScroll, th.hillNear);

    // clouds (near)
    for (auto& c : clouds)
        if (c.s >= 1.0f) DrawCloud(c.x, c.y, c.s, Fade(th.cloud, 0.92f), Fade(shade, 0.92f));
}

static void PipeBlock(float x, float y, float w, float h, float dim) {
    Color night = {15, 25, 60, 255};
    Color mid = MixC({116, 191, 46, 255}, night, dim), hl = MixC({215, 250, 150, 255}, night, dim),
          lt = MixC({170, 230, 80, 255}, night, dim), dk = MixC({76, 150, 30, 255}, night, dim);
    int ix = (int)x, iy = (int)y, iw = (int)w, ih = (int)h;
    DrawRectangleGradientH(ix, iy, (int)(w * 0.28f), ih, mid, hl);
    DrawRectangleGradientH(ix + (int)(w * 0.28f), iy, (int)(w * 0.22f), ih, hl, lt);
    DrawRectangleGradientH(ix + (int)(w * 0.5f), iy, iw - (int)(w * 0.5f), ih, lt, dk);
    DrawRectangleRec({x + w * 0.12f, y, 5, h}, Fade(WHITE, 0.18f));
    DrawRectangleLinesEx({x, y, w, h}, 3, OUTLINE);
}

static void DrawPipePair(const Pipe& p, float dim) {
    float top = PipeTop(p), bt = top + PIPE_GAP;
    // top pipe: body then cap
    PipeBlock(p.x, -6, PIPE_W, top - CAP_H + 6, dim);
    DrawRectangle((int)p.x + 3, (int)(top - CAP_H - 9), (int)PIPE_W - 6, 9, Fade(BLACK, 0.14f));
    PipeBlock(p.x - 6, top - CAP_H, PIPE_W + 12, CAP_H, dim);
    // bottom pipe
    PipeBlock(p.x, bt + CAP_H, PIPE_W, GROUND_Y - bt - CAP_H + 6, dim);
    DrawRectangle((int)p.x + 3, (int)(bt + CAP_H), (int)PIPE_W - 6, 9, Fade(BLACK, 0.14f));
    PipeBlock(p.x - 6, bt, PIPE_W + 12, CAP_H, dim);
}

static void DrawGround(const Theme& th) {
    Color dirtA = {222, 190, 108, 255}, dirtB = {196, 158, 80, 255};
    DrawRectangle(0, GROUND_Y, W, GROUND_H, dirtA);
    DrawRectangleGradientV(0, GROUND_Y + 24, W, GROUND_H - 24, dirtA, dirtB);
    // pebbles
    float off = fmodf(groundScroll, 60.f);
    for (int i = -1; i < W / 60 + 2; i++) {
        float x = i * 60.f - off;
        DrawRectangleRec({x + 12, GROUND_Y + 48, 12, 5}, Fade(dirtB, 0.8f));
        DrawRectangleRec({x + 40, GROUND_Y + 68, 9, 4}, Fade(dirtB, 0.8f));
        DrawRectangleRec({x + 26, GROUND_Y + 88, 14, 5}, Fade(dirtB, 0.8f));
    }
    // grass strip with slanted stripes
    float gy = GROUND_Y;
    DrawRectangle(0, (int)gy, W, 22, {118, 210, 62, 255});
    float so = fmodf(groundScroll, 40.f);
    for (int i = -2; i < W / 40 + 3; i++) {
        float x0 = i * 40.f - so;
        Vector2 a = {x0, gy}, b = {x0 + 20, gy}, c = {x0 + 8, gy + 22}, d = {x0 - 12, gy + 22};
        Tri(a, b, c, {96, 188, 50, 255});
        Tri(a, c, d, {96, 188, 50, 255});
    }
    DrawRectangle(0, (int)gy, W, 3, {176, 244, 104, 255});
    DrawRectangle(0, (int)gy + 22, W, 3, {64, 140, 40, 255});
    DrawRectangle(0, (int)gy - 2, W, 2, OUTLINE);
    DrawRectangle(0, GROUND_Y, W, GROUND_H, Fade({10, 15, 50, 255}, th.dim));
}

static void DrawBird(float x, float y, float rot, float wingAng, float sc = 1.f) {
    rlPushMatrix();
    rlTranslatef(x, y, 0);
    rlRotatef(rot, 0, 0, 1);
    rlScalef(sc, sc, 1);
    Color dark = {196, 80, 40, 255};
    // tail
    DrawEllipse(-19, 3, 8.f, 5.5f, OUTLINE);
    DrawEllipse(-19, 3, 6.f, 3.5f, {236, 110, 60, 255});
    // body
    DrawEllipse(0, 0, 21.f, 17.f, OUTLINE);
    DrawEllipse(0, 0, 18.5f, 14.5f, {243, 170, 24, 255});
    DrawEllipse(0, -1, 17.f, 13.f, {255, 214, 58, 255});
    DrawEllipse(4, 6, 11.f, 6.f, {255, 247, 215, 255});
    DrawEllipse(-3, -7, 10.f, 4.f, {255, 238, 150, 255});
    DrawCircle(11, 4, 3.6f, {255, 130, 110, 140});
    // eye
    DrawCircle(8, -5, 7.6f, OUTLINE);
    DrawCircle(8, -5, 6.f, WHITE);
    DrawCircle(10, -5, 3.1f, {30, 20, 30, 255});
    DrawCircle(11.2f, -6.3f, 1.1f, WHITE);
    // beak
    Vector2 a = {12, -2.5f}, b = {28, 2.5f}, c = {12, 4.f}, d = {25, 4.5f}, e = {12, 10.f};
    Tri(a, b, c, {252, 112, 40, 255});
    Tri(c, d, e, {230, 70, 50, 255});
    DrawLineEx(a, b, 2, OUTLINE); DrawLineEx(b, d, 2, OUTLINE);
    DrawLineEx(d, e, 2, OUTLINE); DrawLineEx(a, c, 1.5f, OUTLINE);
    DrawLineEx(c, d, 1.5f, OUTLINE);
    // wing
    rlPushMatrix();
    rlTranslatef(-4, 3, 0);
    rlRotatef(wingAng, 0, 0, 1);
    DrawEllipse(-7, 0, 11.5f, 7.f, OUTLINE);
    DrawEllipse(-7, 0, 9.5f, 5.f, {255, 240, 200, 255});
    DrawEllipse(-9, 1, 6.f, 3.f, dark);
    rlPopMatrix();
    rlPopMatrix();
}

static void DrawParticles() {
    for (auto& p : parts) {
        float a = Clamp(p.life / p.max, 0.f, 1.f);
        Color c = Fade(p.c, a);
        if (p.kind == 0) DrawCircleV(p.p, p.size * (0.5f + 0.5f * a), c);
        else if (p.kind == 1)
            DrawRectanglePro({p.p.x, p.p.y, p.size * 2.4f, p.size * 0.9f}, {p.size * 1.2f, p.size * 0.45f}, p.rot, c);
        else {
            float s = p.size * (0.4f + a);
            DrawRectanglePro({p.p.x, p.p.y, s, s}, {s / 2, s / 2}, p.rot + 45, c);
        }
    }
}

// ---- UI widgets ----
static bool Button(Rectangle r, const char* label, Color fill, Vector2 mouse, bool down) {
    bool hover = CheckCollisionPointRec(mouse, r);
    float press = (hover && down) ? 4.f : 0.f;
    Color f = hover ? MixC(fill, WHITE, 0.15f) : fill;
    Rectangle sh = {r.x, r.y + 6, r.width, r.height};
    DrawRectangleRounded(sh, 0.35f, 10, OUTLINE);
    Rectangle o = {r.x - 3, r.y - 3 + press, r.width + 6, r.height + 6};
    DrawRectangleRounded(o, 0.38f, 10, OUTLINE);
    Rectangle b = {r.x, r.y + press, r.width, r.height};
    DrawRectangleRounded(b, 0.35f, 10, f);
    Rectangle hi = {r.x + 6, r.y + 5 + press, r.width - 12, r.height * 0.38f};
    DrawRectangleRounded(hi, 0.5f, 10, Fade(WHITE, 0.25f));
    TextAt(label, r.x + r.width / 2, r.y + r.height / 2 - 14 + press, 30, WHITE, 3);
    return hover;
}

static void DrawMedal(Vector2 c, int sc, float tt) {
    Color base, inner;
    if (sc >= 40) { base = {150, 225, 245, 255}; inner = {215, 250, 255, 255}; }
    else if (sc >= 30) { base = {240, 180, 30, 255}; inner = {255, 225, 90, 255}; }
    else if (sc >= 20) { base = {185, 192, 206, 255}; inner = {235, 240, 248, 255}; }
    else if (sc >= 10) { base = {196, 120, 56, 255}; inner = {232, 164, 96, 255}; }
    else {
        DrawCircle((int)c.x, (int)c.y, 36, OUTLINE);
        DrawCircle((int)c.x, (int)c.y, 32, {182, 170, 110, 255});
        DrawCircle((int)c.x, (int)c.y, 24, {198, 186, 126, 255});
        return;
    }
    // ribbon
    Tri({c.x - 22, c.y + 20}, {c.x - 6, c.y + 20}, {c.x - 20, c.y + 52}, {220, 60, 60, 255});
    Tri({c.x + 6, c.y + 20}, {c.x + 22, c.y + 20}, {c.x + 20, c.y + 52}, {60, 110, 220, 255});
    DrawCircle((int)c.x, (int)c.y, 37, OUTLINE);
    DrawCircle((int)c.x, (int)c.y, 34, base);
    DrawCircle((int)c.x, (int)c.y, 26, inner);
    DrawStar(c, 19, base);
    DrawCircle((int)c.x - 14, (int)c.y - 16, 4, Fade(WHITE, 0.8f));
    float s = 5 + 3 * sinf(tt * 5);
    DrawRectanglePro({c.x + 22, c.y - 22, s, s}, {s / 2, s / 2}, 45, Fade(WHITE, 0.9f));
}

// ============================================================================
int main() {
    SetConfigFlags(FLAG_MSAA_4X_HINT | FLAG_VSYNC_HINT | FLAG_WINDOW_RESIZABLE);
    InitWindow(432, 720, "Flappy Bird");
    SetWindowMinSize(240, 400);
    SetTargetFPS(144);
    SetTextureFilter(GetFontDefault().texture, TEXTURE_FILTER_POINT);

    InitAudioDevice();
    audioOK = IsAudioDeviceReady();
    if (audioOK) { BuildSounds(); SetMasterVolume(0.7f); }

    int sz = 0;
    unsigned char* data = LoadFileData("flappy_best.dat", &sz);
    if (data && sz >= (int)sizeof(int)) std::memcpy(&best, data, sizeof(int));
    if (data) UnloadFileData(data);

    BuildWorld();
    ResetRun();

    while (!WindowShouldClose()) {
        float dt = std::min(GetFrameTime(), 1.f / 30.f);

        // ---- view transform (letterboxed, mouse mapped to game space) ----
        float sw = (float)GetScreenWidth(), sh = (float)GetScreenHeight();
        viewScale = std::min(sw / W, sh / H);
        viewOX = (sw - W * viewScale) / 2;
        viewOY = (sh - H * viewScale) / 2;
        Vector2 mp = GetMousePosition();
        Vector2 mouse = {(mp.x - viewOX) / viewScale, (mp.y - viewOY) / viewScale};
        bool click = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
        bool mouseDown = IsMouseButtonDown(MOUSE_BUTTON_LEFT);
        bool flapIn = click || IsKeyPressed(KEY_SPACE) || IsKeyPressed(KEY_UP) || IsKeyPressed(KEY_W);

        if (IsKeyPressed(KEY_P) && (state == PLAYING || state == READY)) paused = !paused;
        if (paused && flapIn) paused = false;

        if (!paused) {
            t += dt;
            menuT += dt;

            // ---------------- state logic ----------------
            switch (state) {
            case MENU:
                birdY = H * 0.46f + sinf(t * 4.f) * 10.f;
                birdRot = sinf(t * 4.f) * 6.f;
                if (flapIn) { ResetRun(); state = READY; }
                break;
            case READY:
                birdY = H * 0.42f + sinf(t * 5.f) * 8.f;
                birdRot = sinf(t * 5.f) * 5.f;
                if (flapIn) { state = PLAYING; Flap(); }
                break;
            case PLAYING: {
                if (flapIn) Flap();
                birdV = std::min(birdV + GRAVITY * dt, MAX_FALL);
                birdY += birdV * dt;
                if (birdY < BIRD_R) { birdY = BIRD_R; if (birdV < 0) birdV = 0; }
                float target = Clamp(birdV * 0.12f, -28.f, 88.f);
                birdRot += (target - birdRot) * std::min(1.f, dt * 12.f);

                float speed = BASE_SPEED + std::min(score, 30) * 1.5f;
                // spawn
                if (pipes.empty()) pipes.push_back({W + 80.f, Rnd(100, GROUND_Y - PIPE_GAP - 100), Rnd(0, 6.28f), false});
                else if (pipes.back().x < W + 80 - PIPE_SPACING)
                    pipes.push_back({pipes.back().x + PIPE_SPACING, Rnd(100, GROUND_Y - PIPE_GAP - 100), Rnd(0, 6.28f), false});

                bool hit = false;
                for (auto& p : pipes) {
                    p.x -= speed * dt;
                    if (!p.scored && p.x + PIPE_W < BIRD_X - BIRD_R) {
                        p.scored = true; score++;
                        Play(sScore);
                        for (int i = 0; i < 10; i++)
                            Emit({BIRD_X + Rnd(-10, 20), birdY + Rnd(-20, 20)}, {Rnd(-60, 60), Rnd(-90, 30)},
                                 Rnd(0.4f, 0.8f), Rnd(5, 9), {255, 224, 90, 255}, 2);
                    }
                    float top = PipeTop(p), bt = top + PIPE_GAP;
                    Vector2 bc = {BIRD_X, birdY};
                    Rectangle r1 = {p.x, 0, PIPE_W, top - CAP_H}, r2 = {p.x - 6, top - CAP_H, PIPE_W + 12, CAP_H},
                              r3 = {p.x - 6, bt, PIPE_W + 12, CAP_H}, r4 = {p.x, bt + CAP_H, PIPE_W, GROUND_Y};
                    if (CheckCollisionCircleRec(bc, BIRD_R, r1) || CheckCollisionCircleRec(bc, BIRD_R, r2) ||
                        CheckCollisionCircleRec(bc, BIRD_R, r3) || CheckCollisionCircleRec(bc, BIRD_R, r4))
                        hit = true;
                }
                pipes.erase(std::remove_if(pipes.begin(), pipes.end(),
                                           [](const Pipe& p) { return p.x < -PIPE_W - 20; }), pipes.end());
                groundScroll += speed * dt; hillScroll += speed * dt * 0.35f; cityScroll += speed * dt * 0.18f;

                if (birdY + BIRD_R >= GROUND_Y) Hit(true);
                else if (hit) Hit(false);
                break;
            }
            case DYING:
                birdV = std::min(birdV + GRAVITY * dt, MAX_FALL);
                birdY += birdV * dt;
                birdRot += (90.f - birdRot) * std::min(1.f, dt * 8.f);
                if (birdY + BIRD_R >= GROUND_Y) {
                    birdY = GROUND_Y - BIRD_R;
                    Play(sDie);
                    for (int i = 0; i < 10; i++)
                        Emit({BIRD_X + Rnd(-12, 12), GROUND_Y - 4}, {Rnd(-140, 140), Rnd(-110, -20)},
                             Rnd(0.4f, 0.8f), Rnd(4, 8), {222, 190, 120, 255}, 0);
                    state = OVER; overT = 0;
                }
                break;
            case OVER: {
                overT += dt;
                birdRot += (90.f - birdRot) * std::min(1.f, dt * 8.f);
                if (overT > 0.45f && scoreShown < score)
                    scoreShown = std::min((float)score, scoreShown + dt * std::max(18.f, score * 1.6f));
                Rectangle btn = {W / 2 - 120.f, 590, 240, 66};
                bool onBtn = CheckCollisionPointRec(mouse, btn);
                if (overT > 0.7f && ((click && onBtn) || IsKeyPressed(KEY_SPACE) || IsKeyPressed(KEY_UP) ||
                                     IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_W) || (click && !onBtn && overT > 1.2f))) {
                    ResetRun(); state = READY;
                }
                break;
            }
            }

            // ---------------- ambient animation ----------------
            if (state == MENU || state == READY) {
                float sp = BASE_SPEED * 0.55f;
                groundScroll += sp * dt; hillScroll += sp * dt * 0.35f; cityScroll += sp * dt * 0.18f;
            }
            for (auto& c : clouds) {
                c.x -= c.v * c.s * dt;
                if (c.x < -120) { c.x = W + 120; c.y = Rnd(60, 380); }
            }
            float tgt = (state == MENU || state == READY) ? 0.f : score / 7.f;
            themePhase += (tgt - themePhase) * std::min(1.f, dt * 0.9f);

            float wr = (state == DYING || state == OVER) ? 0.f : (state == PLAYING && birdV > 350) ? 2.f : 16.f;
            wingT += dt * wr * (flapKick > 0 ? 1.8f : 1.f);
            flapKick = std::max(0.f, flapKick - dt * 3.f);
            shake = std::max(0.f, shake - dt * 2.4f);
            flash = std::max(0.f, flash - dt * 3.2f);

            for (auto& p : parts) {
                p.p.x += p.v.x * dt; p.p.y += p.v.y * dt;
                if (p.kind == 1) p.v.y += 420 * dt;
                else if (p.kind == 2) p.v.y += 120 * dt;
                p.rot += p.vr * dt; p.life -= dt;
            }
            parts.erase(std::remove_if(parts.begin(), parts.end(), [](const Particle& p) { return p.life <= 0; }), parts.end());
        }

        // ============================ render ============================
        Theme th = CurrentTheme(themePhase);
        float sx = (Rnd(-1, 1)) * shake * 10.f, sy = (Rnd(-1, 1)) * shake * 10.f;
        Camera2D cam = {{viewOX + sx * viewScale, viewOY + sy * viewScale}, {0, 0}, 0, viewScale};

        BeginDrawing();
        ClearBackground({12, 14, 28, 255});
        BeginScissorMode((int)viewOX, (int)viewOY, (int)(W * viewScale + 0.5f), (int)(H * viewScale + 0.5f));
        BeginMode2D(cam);

        DrawBackground(th);
        for (auto& p : pipes) DrawPipePair(p, th.dim);
        DrawGround(th);
        DrawParticles();

        float wingAng = sinf(wingT) * 28.f - flapKick * 14.f;
        if (state == DYING || state == OVER) wingAng = 22.f;
        DrawBird(BIRD_X, birdY, birdRot, wingAng);

        // soft vignette
        DrawRectangleGradientV(0, 0, W, 90, Fade(BLACK, 0.18f), Fade(BLACK, 0.f));

        // ----------------------------- HUD / UI -----------------------------
        Vector2 uiMouse = mouse;
        if (state == MENU) {
            float bob = sinf(menuT * 2.2f) * 6.f;
            // title
            const char* l1 = "FLAPPY"; const char* l2 = "BIRD";
            TextAt(l1, W / 2.f, 110 + bob, 80, {255, 255, 255, 255}, 6, 1, OUTLINE);
            TextAt(l1, W / 2.f, 106 + bob, 80, {255, 170, 40, 255}, 0, 1, Fade(BLACK, 0));
            TextAt(l2, W / 2.f, 200 - bob, 80, {255, 255, 255, 255}, 6, 1, OUTLINE);
            TextAt(l2, W / 2.f, 196 - bob, 80, {255, 120, 40, 255}, 0, 1, Fade(BLACK, 0));

            Rectangle btn = {W / 2 - 110.f, 590, 220, 66};
            Button(btn, "PLAY", {112, 200, 58, 255}, uiMouse, mouseDown);
            if (click && CheckCollisionPointRec(uiMouse, btn)) { ResetRun(); state = READY; }

            char buf[48];
            std::snprintf(buf, sizeof buf, "BEST  %d", best);
            TextAt(buf, W / 2.f, 690, 30, WHITE, 3);
            if (fmodf(menuT, 1.2f) < 0.8f) TextAt("PRESS SPACE OR CLICK", W / 2.f, 735, 20, WHITE, 2);
        }

        if (state == READY) {
            TextAt("GET READY!", W / 2.f, 190, 50, {255, 170, 40, 255}, 4);
            float pulse = fmodf(t * 1.4f, 1.f);
            DrawRing({W / 2.f, 560.f}, 18 + pulse * 30, 22 + pulse * 30, 0, 360, 48, Fade(WHITE, 1.f - pulse));
            DrawCircleV({W / 2.f, 560.f}, 14, Fade(WHITE, 0.9f));
            DrawCircleV({W / 2.f, 560.f}, 10, Fade({255, 170, 40, 255}, 0.95f));
            TextAt("TAP / SPACE / CLICK", W / 2.f, 625, 20, WHITE, 2);
            TextAt("0", W / 2.f, 60, 80, WHITE, 5);
        }

        if (state == PLAYING || state == DYING) {
            char buf[16];
            std::snprintf(buf, sizeof buf, "%d", score);
            TextAt(buf, W / 2.f, 60, 80, WHITE, 5);
        }

        if (state == OVER) {
            float pe = Clamp(overT / 0.5f, 0.f, 1.f);
            float e = 1 - powf(1 - pe, 3);
            float off = (1 - e) * 520.f;
            TextAt("GAME OVER", W / 2.f, 170 - (1 - e) * 80, 60, {255, 140, 40, 255}, 5);

            Rectangle pr = {40, 270 + off, 400, 250};
            DrawRectangleRounded({pr.x, pr.y + 6, pr.width, pr.height}, 0.12f, 10, Fade(BLACK, 0.25f));
            DrawRectangleRounded({pr.x - 4, pr.y - 4, pr.width + 8, pr.height + 8}, 0.12f, 10, OUTLINE);
            DrawRectangleRounded(pr, 0.12f, 10, {222, 214, 150, 255});
            DrawRectangleRounded({pr.x + 8, pr.y + 8, pr.width - 16, pr.height - 16}, 0.1f, 10, {236, 230, 176, 255});

            Color lab = {232, 108, 48, 255};
            TextAt("MEDAL", 118, pr.y + 28, 20, lab, 0, 1, Fade(BLACK, 0));
            int shown = (int)scoreShown;
            DrawMedal({118, pr.y + 130}, scoreShown >= score ? score : 0, overT);

            char buf[32];
            TextAt("SCORE", 400, pr.y + 28, 20, lab, 0, 2, Fade(BLACK, 0));
            std::snprintf(buf, sizeof buf, "%d", shown);
            TextAt(buf, 400, pr.y + 54, 50, WHITE, 3, 2);
            TextAt("BEST", 400, pr.y + 130, 20, lab, 0, 2, Fade(BLACK, 0));
            std::snprintf(buf, sizeof buf, "%d", best);
            TextAt(buf, 400, pr.y + 156, 50, WHITE, 3, 2);
            if (newBest && scoreShown >= score) {
                Rectangle nb = {236, pr.y + 160, 70, 30};
                DrawRectangleRounded(nb, 0.4f, 8, OUTLINE);
                DrawRectangleRounded({nb.x + 2, nb.y + 2, nb.width - 4, nb.height - 4}, 0.4f, 8, {230, 60, 60, 255});
                TextAt("NEW", nb.x + 35, nb.y + 8, 20, WHITE, 0, 1, Fade(BLACK, 0));
            }

            Rectangle btn = {W / 2 - 120.f, 590 + off * 0.4f, 240, 66};
            Button(btn, "PLAY AGAIN", {250, 160, 40, 255}, uiMouse, mouseDown);
        }

        if (paused) {
            DrawRectangle(0, 0, W, H, Fade(BLACK, 0.45f));
            TextAt("PAUSED", W / 2.f, 340, 70, WHITE, 5);
            TextAt("PRESS P OR CLICK TO RESUME", W / 2.f, 430, 20, WHITE, 2);
        }

        if (flash > 0) DrawRectangle(-20, -20, W + 40, H + 40, Fade(WHITE, flash * 0.75f));

        EndMode2D();
        EndScissorMode();
        EndDrawing();
    }

    if (audioOK) {
        UnloadSound(sFlap); UnloadSound(sScore); UnloadSound(sHit); UnloadSound(sDie);
    }
    CloseAudioDevice();
    CloseWindow();
    return 0;
}
