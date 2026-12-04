// Reef Run - a Chrome-Dino-style shark game in C++ using raylib.
// Build (Linux/macOS): g++ reef_run.cpp -o reef_run -lraylib -lm -std=c++17
//   (on Linux you may also need: -lGL -lpthread -ldl -lrt -lX11)
// Build (Windows/MinGW): g++ reef_run.cpp -o reef_run.exe -lraylib -lopengl32 -lgdi32 -lwinmm
// Controls: Up/Down arrows to swim, Space/Enter (or click) to start/restart.
// Eat the orange fish for bonus points. They hide near the top/bottom edges and beside coral tips.
// Watch for the flashing red "!" on the right: a rival shark is about to charge at you. Dodge it!

#include "raylib.h"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <vector>

static const int W = 760;
static const int H = 360;
static const int FLOOR_H = 40;
static const int FISH_POINTS = 25;   // bonus for each fish you eat

enum State { READY, PLAY, OVER };
enum Kind { FLOOR_CORAL, CEIL_CORAL, URCHIN };

struct Shark { float x, y, vy, w, h; };
struct Obstacle { float x, y, w, h; Kind kind; float hue; };
struct Bubble { float x, y, r, s; };
struct Fish { float x, y, phase; };
struct Popup { float x, y, life; };
struct Enemy { float x, y, warn; };   // warn > 0 means it is still telegraphing offscreen

static float Rand01() { return GetRandomValue(0, 10000) / 10000.0f; }

// raylib wants triangles in counter-clockwise order, so fix the winding if needed.
static void Tri(Vector2 a, Vector2 b, Vector2 c, Color col) {
    float cross = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    if (cross > 0) std::swap(b, c);
    DrawTriangle(a, b, c, col);
}

static int LoadBest() {
    std::ifstream f("reef_best.txt");
    int v = 0;
    if (f >> v) return v;
    return 0;
}
static void SaveBest(int v) {
    std::ofstream f("reef_best.txt");
    f << v;
}

static void DrawCentered(const char* text, int y, int size, Color col) {
    DrawText(text, (W - MeasureText(text, size)) / 2, y, size, col);
}

struct Game {
    State state = READY;
    float score = 0, speed = 280, spawnIn = 0.9f, t = 0;
    int best = 0;
    Shark shark{};
    std::vector<Obstacle> obs;
    std::vector<Bubble> bubbles;
    std::vector<Fish> fish;
    std::vector<Popup> popups;
    float fishIn = 3.0f;
    std::vector<Enemy> enemies;
    float enemyIn = 8.0f;

    void Reset() {
        score = 0; speed = 280; spawnIn = 0.9f;
        shark = { 110, H / 2.0f, 0, 74, 30 };
        obs.clear();
        fish.clear();
        popups.clear();
        fishIn = 3.0f;
        enemies.clear();
        enemyIn = 8.0f;
        bubbles.clear();
        for (int i = 0; i < 18; i++)
            bubbles.push_back({ Rand01() * W, Rand01() * H, 1 + Rand01() * 3, 15 + Rand01() * 30 });
    }

    void Start() { Reset(); state = PLAY; }

    void SpawnFish(float x, float y) { fish.push_back({ x, y, Rand01() * 6.28f }); }

    void Spawn() {
        float type = Rand01();
        const float floorY = H - FLOOR_H;
        Obstacle o{};
        if (type < 0.40f) {
            float h = 90 + Rand01() * 110;
            o = { W + 20.0f, floorY - h, 46 + Rand01() * 30, h, FLOOR_CORAL, Rand01() < 0.5f ? 345.0f : 18.0f };
        } else if (type < 0.75f) {
            float h = 80 + Rand01() * 110;
            o = { W + 20.0f, 0.0f, 40 + Rand01() * 26, h + 20, CEIL_CORAL, 280.0f };
        } else {
            float r = 20 + Rand01() * 10;
            o = { W + 20.0f, 60 + Rand01() * (H - 180), r * 2, r * 2, URCHIN, 0.0f };
        }

        // Never let a new obstacle land on top of a fish that is already waiting offscreen.
        float cx = o.x + o.w / 2;
        fish.erase(std::remove_if(fish.begin(), fish.end(),
                   [&](const Fish& f) { return std::fabs(f.x - cx) < o.w / 2 + 35; }), fish.end());
        obs.push_back(o);

        // Sometimes tuck a fish right next to a coral tip: tempting, but you have to skim the coral.
        if (o.kind == FLOOR_CORAL && Rand01() < 0.35f) SpawnFish(cx, o.y - 30);
        else if (o.kind == CEIL_CORAL && Rand01() < 0.35f) SpawnFish(cx, o.y + o.h + 30);
    }

    bool Hits(const Obstacle& o) const {
        // Slightly shrunk hitboxes so collisions feel fair.
        float ax = shark.x + 8, ay = shark.y - shark.h / 2 + 5;
        float aw = shark.w - 16, ah = shark.h - 8;
        return ax < o.x + o.w - 4 && ax + aw > o.x + 4 &&
               ay < o.y + o.h - 4 && ay + ah > o.y + 4;
    }

    void Update(float dt) {
        t += dt;
        for (auto& b : bubbles) {
            b.y -= b.s * dt;
            if (b.y < -5) { b.y = H + 5; b.x = Rand01() * W; }
        }

        bool startPressed = IsKeyPressed(KEY_SPACE) || IsKeyPressed(KEY_ENTER) ||
                            IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
        if (state != PLAY) {
            if (startPressed) Start();
            return;
        }

        const float accel = 1900, maxV = 330;
        int dir = (IsKeyDown(KEY_DOWN) ? 1 : 0) - (IsKeyDown(KEY_UP) ? 1 : 0);
        shark.vy += dir * accel * dt;
        if (dir == 0) shark.vy *= std::pow(0.0008f, dt);
        shark.vy = std::max(-maxV, std::min(maxV, shark.vy));
        shark.y += shark.vy * dt;

        float minY = 24 + shark.h / 2, maxY = H - 44 - shark.h / 2;
        if (shark.y < minY) { shark.y = minY; shark.vy = 0; }
        if (shark.y > maxY) { shark.y = maxY; shark.vy = 0; }

        speed += 6 * dt;
        score += speed * dt * 0.05f;

        spawnIn -= dt;
        if (spawnIn <= 0) {
            Spawn();
            spawnIn = std::max(0.55f, 1.35f - speed / 900) + Rand01() * 0.5f;
        }

        // --- Fish: scroll, spawn in hard-to-reach lanes, and get eaten ---
        for (auto& f : fish) f.x -= speed * dt;
        fish.erase(std::remove_if(fish.begin(), fish.end(),
                   [](const Fish& f) { return f.x < -30; }), fish.end());

        fishIn -= dt;
        if (fishIn <= 0) {
            // Top lane or bottom lane: near the edges, but still reachable.
            float fx = W + 40;
            float fy = Rand01() < 0.5f ? 48 + Rand01() * 25 : 268 + Rand01() * 22;
            bool clear = true;
            for (const auto& o : obs)
                if (o.x + o.w > fx - 90 && o.x < fx + 90) clear = false;
            if (clear) { SpawnFish(fx, fy); fishIn = 4 + Rand01() * 3; }
            else fishIn = 0.3f;   // try again shortly
        }

        Rectangle sharkBody = { shark.x + 4, shark.y - shark.h / 2, shark.w - 8, shark.h };
        for (size_t i = 0; i < fish.size();) {
            Vector2 c = { fish[i].x, fish[i].y + std::sin(t * 4 + fish[i].phase) * 4 };
            if (CheckCollisionCircleRec(c, 14, sharkBody)) {
                score += FISH_POINTS;
                popups.push_back({ c.x, c.y, 1.0f });
                fish.erase(fish.begin() + i);
            } else {
                ++i;
            }
        }
        for (auto& p : popups) { p.life -= dt * 1.2f; p.y -= 40 * dt; }
        popups.erase(std::remove_if(popups.begin(), popups.end(),
                     [](const Popup& p) { return p.life <= 0; }), popups.end());

        // --- Rival sharks: warn first, then charge in from the right, faster than the reef scrolls ---
        enemyIn -= dt;
        if (enemyIn <= 0) {
            float ey = shark.y + (Rand01() - 0.5f) * 80;          // aimed near you, so you must dodge
            ey = std::max(45.0f, std::min(ey, H - 65.0f));
            enemies.push_back({ W + 120.0f, ey, 1.2f });
            enemyIn = 6 + Rand01() * 5;
        }
        for (auto& e : enemies) {
            if (e.warn > 0) e.warn -= dt;
            else e.x -= (speed + 260) * dt;
        }
        enemies.erase(std::remove_if(enemies.begin(), enemies.end(),
                      [](const Enemy& e) { return e.x < -120; }), enemies.end());
        for (const auto& e : enemies) {
            if (e.warn <= 0 && Hits({ e.x + 6, e.y - 12, 62, 24, URCHIN, 0.0f })) {
                state = OVER;
                if ((int)score > best) { best = (int)score; SaveBest(best); }
                break;
            }
        }

        for (auto& o : obs) o.x -= speed * dt;
        obs.erase(std::remove_if(obs.begin(), obs.end(),
                  [](const Obstacle& o) { return o.x + o.w < -10; }), obs.end());

        for (const auto& o : obs) {
            if (Hits(o)) {
                state = OVER;
                if ((int)score > best) { best = (int)score; SaveBest(best); }
                break;
            }
        }
    }

    void DrawShark() const {
        float x = shark.x, y = shark.y;
        float wag = std::sin(t * 14) * 4;
        Color dark = { 93, 122, 138, 255 };
        Color mid = { 125, 152, 168, 255 };
        Color belly = { 233, 241, 244, 255 };

        Tri({ x + 6, y }, { x - 14, y - 16 + wag }, { x - 8, y }, dark);        // tail upper
        Tri({ x + 6, y }, { x - 8, y }, { x - 14, y + 16 + wag }, dark);         // tail lower
        DrawEllipse((int)(x + 40), (int)y, 36, 13, mid);                          // body
        DrawEllipse((int)(x + 42), (int)(y + 5), 30, 7, belly);                   // belly
        Tri({ x + 30, y - 11 }, { x + 24, y - 28 }, { x + 46, y - 13 }, dark);   // dorsal fin
        Tri({ x + 40, y + 8 }, { x + 28, y + 22 }, { x + 50, y + 11 }, dark);    // pectoral fin
        for (int g = 0; g < 3; g++)                                                // gills
            DrawLineEx({ x + 46 - g * 4.0f, y - 4 }, { x + 45 - g * 4.0f, y + 3 }, 1.5f, { 77, 104, 119, 255 });
        DrawCircle((int)(x + 60), (int)(y - 3), 3, { 11, 31, 41, 255 });          // eye
        DrawLineEx({ x + 74, y + 4 }, { x + 62, y + 5 }, 1.5f, { 11, 31, 41, 255 }); // mouth
    }

    // A mirrored, angrier shark that faces left.
    void DrawEnemy(const Enemy& e) const {
        float y = e.y, ox = e.x + 74, wag = std::sin(t * 14) * 4;
        auto X = [&](float u) { return ox - u; };
        Color dark = { 110, 60, 70, 255 }, mid = { 150, 85, 95, 255 }, belly = { 240, 225, 225, 255 };

        Tri({ X(6), y }, { X(-14), y - 16 + wag }, { X(-8), y }, dark);
        Tri({ X(6), y }, { X(-8), y }, { X(-14), y + 16 + wag }, dark);
        DrawEllipse((int)X(40), (int)y, 36, 13, mid);
        DrawEllipse((int)X(42), (int)(y + 5), 30, 7, belly);
        Tri({ X(30), y - 11 }, { X(24), y - 28 }, { X(46), y - 13 }, dark);
        Tri({ X(40), y + 8 }, { X(28), y + 22 }, { X(50), y + 11 }, dark);
        DrawCircle((int)X(60), (int)(y - 3), 3, { 255, 230, 80, 255 });
        DrawLineEx({ X(68), y - 10 }, { X(54), y - 5 }, 2, BLACK);               // angry brow
        DrawLineEx({ X(74), y + 4 }, { X(62), y + 5 }, 1.5f, BLACK);              // mouth
    }

    // Flashing lane + "!" at the right edge while a rival is about to charge.
    void DrawWarning(const Enemy& e) const {
        bool on = std::fmod(t, 0.3f) < 0.18f;
        if (!on) return;
        DrawRectangle(0, (int)(e.y - 16), W, 32, Fade(RED, 0.15f));
        DrawText("!", W - 34, (int)(e.y - 20), 40, RED);
    }

    void DrawFish(const Fish& f) const {
        float x = f.x, y = f.y + std::sin(t * 4 + f.phase) * 4;
        float wag = std::sin(t * 12 + f.phase) * 3;
        Color body = { 255, 170, 40, 255 };
        Tri({ x + 8, y }, { x + 22, y - 9 + wag }, { x + 22, y + 9 + wag }, body);   // tail
        DrawEllipse((int)x, (int)y, 14, 9, body);                                     // body
        DrawLineEx({ x + 1, y - 7 }, { x + 1, y + 7 }, 2, { 255, 235, 190, 255 });    // stripe
        DrawCircle((int)(x - 7), (int)(y - 2), 2, { 11, 31, 41, 255 });               // eye
    }

    void DrawObstacle(const Obstacle& o) const {
        if (o.kind == URCHIN) {
            float cx = o.x + o.w / 2, cy = o.y + o.h / 2, r = o.w / 2;
            for (int a = 0; a < 16; a++) {
                float ang = a / 16.0f * 6.2832f + t * 0.4f;
                DrawLineEx({ cx + std::cos(ang) * r * 0.6f, cy + std::sin(ang) * r * 0.6f },
                           { cx + std::cos(ang) * (r + 8), cy + std::sin(ang) * (r + 8) },
                           2.5f, { 59, 36, 87, 255 });
            }
            DrawCircle((int)cx, (int)cy, r * 0.75f, { 90, 58, 134, 255 });
            return;
        }
        Color col = ColorFromHSV(o.hue, 0.70f, 0.90f);
        Color dk = ColorFromHSV(o.hue, 0.70f, 0.65f);
        bool floorKind = (o.kind == FLOOR_CORAL);
        float tip = floorKind ? o.y : o.y + o.h;

        DrawRectangle((int)(o.x + o.w * 0.3f), (int)o.y, (int)(o.w * 0.4f), (int)o.h, col); // trunk
        for (int i = 0; i < 3; i++) {                                                         // branches
            float by = floorKind ? tip + o.h * (0.2f + i * 0.25f) : tip - o.h * (0.2f + i * 0.25f);
            DrawRectangle((int)o.x, (int)(by - 7), (int)(o.w * 0.45f), 14, dk);
            DrawRectangle((int)(o.x + o.w * 0.55f), (int)(by - 7 + (i % 2 ? 10 : -10)), (int)(o.w * 0.45f), 14, dk);
        }
        DrawCircle((int)(o.x + o.w / 2), (int)tip, o.w * 0.3f, col);                          // tip
    }

    void Draw() const {
        DrawRectangleGradientV(0, 0, W, H, { 89, 198, 214, 255 }, { 15, 111, 140, 255 });

        // Drifting light rays
        for (int r = 0; r < 4; r++) {
            float rx = std::fmod(r * 230.0f - t * 12, (float)(W + 200)) - 100;
            if (rx < -100) rx += W + 200;
            Tri({ rx, 0 }, { rx + 60, 0 }, { rx - 90, (float)H }, Fade(WHITE, 0.07f));
            Tri({ rx + 60, 0 }, { rx + 20, (float)H }, { rx - 90, (float)H }, Fade(WHITE, 0.07f));
        }

        for (const auto& b : bubbles) DrawCircle((int)b.x, (int)b.y, b.r, Fade(WHITE, 0.35f));

        // Sand with scrolling texture
        DrawRectangle(0, H - FLOOR_H, W, FLOOR_H, { 230, 207, 155, 255 });
        float off = (state == PLAY) ? std::fmod(t * speed * 0.9f, 60.0f) : 0;
        for (int s = -1; s < W / 60 + 1; s++)
            DrawRectangle((int)(s * 60 - off), H - 22, 24, 4, { 211, 185, 127, 255 });

        for (const auto& o : obs) DrawObstacle(o);
        for (const auto& f : fish) DrawFish(f);
        for (const auto& e : enemies) if (e.warn > 0) DrawWarning(e);
        for (const auto& e : enemies) if (e.warn <= 0) DrawEnemy(e);
        DrawShark();
        for (const auto& p : popups)
            DrawText(TextFormat("+%d", FISH_POINTS), (int)p.x - 12, (int)p.y, 20,
                     Fade(YELLOW, std::min(1.0f, p.life)));

        const char* hud = TextFormat("Score %d   Best %d", (int)score, best);
        DrawText(hud, W - MeasureText(hud, 20) - 14, 12, 20, WHITE);

        if (state != PLAY) {
            DrawRectangle(0, 0, W, H, Fade({ 6, 32, 43, 255 }, 0.55f));
            DrawCentered(state == OVER ? "Chomped by the reef" : "Reef Run", H / 2 - 40, 36, WHITE);
            DrawCentered(state == OVER ? TextFormat("Score %d. Press Space to swim again.", (int)score)
                                       : "Press Space, Enter or click to start.",
                         H / 2 + 12, 20, WHITE);
        }
    }
};

int main() {
    InitWindow(W, H, "Reef Run");
    SetTargetFPS(60);

    Game game;
    game.best = LoadBest();
    game.Reset();

    while (!WindowShouldClose()) {
        float dt = std::min(0.05f, GetFrameTime());
        game.Update(dt);

        BeginDrawing();
        ClearBackground(BLACK);
        game.Draw();
        EndDrawing();
    }

    CloseWindow();
    return 0;
}
