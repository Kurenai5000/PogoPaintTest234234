#include "raylib.h"
#include "raymath.h"
#include <stdlib.h>
#include <stdio.h>
#include <math.h>

#define GRID_W 12
#define GRID_H 12
#define TILE_SIZE 2.0f
#define NUM_PLAYERS 4
#define MAX_PARTICLES 256

typedef struct {
    Vector3 pos;       // interpolated world position (for rendering)
    Vector3 vel;
    float height;      // current height above ground
    float vy;          // vertical velocity
    bool onGround;
    int colorIdx;      // 0..3
    int tilesPainted;
    bool active;
    float bounceTimer;
    int gridX;         // logical tile position
    int gridY;
    int targetX;       // tile we're moving toward
    int targetY;
    float moveT;       // 0..1 interpolation between tiles
} Player;

typedef struct {
    Vector3 pos;
    Vector3 vel;
    float life;
    Color color;
} Particle;

static Color playerColors[NUM_PLAYERS] = {
    { 230, 60, 60, 255 },   // red
    { 60, 120, 230, 255 },  // blue
    { 60, 200, 80, 255 },   // green
    { 230, 200, 60, 255 },  // yellow
};

static const char *playerNames[NUM_PLAYERS] = { "P1", "P2", "P3", "P4" };

// tile owner: -1 = unpainted, 0..3 = player
static int tileOwner[GRID_H][GRID_W];
static Player players[NUM_PLAYERS];
static Particle particles[MAX_PARTICLES];
static int particleCount = 0;

static float gameTime = 0.0f;
static float roundTime = 60.0f;
static bool gameOver = false;
static int winner = -1;

typedef enum { STATE_MENU, STATE_PLAYING } GameState;
static GameState gameState = STATE_MENU;
static int numHumanPlayers = 1; // 1 or 2
static int menuSelection = 0;   // 0 = 1 player, 1 = 2 players

static Vector3 TileToWorld(int gx, int gy) {
    float ox = -(GRID_W * TILE_SIZE) * 0.5f + TILE_SIZE * 0.5f;
    float oz = -(GRID_H * TILE_SIZE) * 0.5f + TILE_SIZE * 0.5f;
    return (Vector3){ ox + gx * TILE_SIZE, 0.0f, oz + gy * TILE_SIZE };
}


static void SpawnParticles(Vector3 pos, Color c, int n) {
    for (int i = 0; i < n && particleCount < MAX_PARTICLES; i++) {
        Particle *p = &particles[particleCount++];
        p->pos = pos;
        p->vel = (Vector3){
            (float)(rand() % 200 - 100) / 100.0f * 3.0f,
            (float)(rand() % 100) / 100.0f * 4.0f + 2.0f,
            (float)(rand() % 200 - 100) / 100.0f * 3.0f
        };
        p->life = 0.6f + (float)(rand() % 40) / 100.0f;
        p->color = c;
    }
}

static void ResetGame(void) {
    for (int y = 0; y < GRID_H; y++)
        for (int x = 0; x < GRID_W; x++)
            tileOwner[y][x] = -1;

    // place players in corners
    int corners[NUM_PLAYERS][2] = {
        { 1, 1 }, { GRID_W - 2, 1 }, { 1, GRID_H - 2 }, { GRID_W - 2, GRID_H - 2 }
    };
    for (int i = 0; i < NUM_PLAYERS; i++) {
        players[i].gridX = corners[i][0];
        players[i].gridY = corners[i][1];
        players[i].targetX = corners[i][0];
        players[i].targetY = corners[i][1];
        players[i].moveT = 1.0f;
        players[i].pos = TileToWorld(corners[i][0], corners[i][1]);
        players[i].vel = (Vector3){ 0, 0, 0 };
        players[i].height = 0.0f;
        players[i].vy = 0.0f;
        players[i].onGround = true;
        players[i].colorIdx = i;
        players[i].tilesPainted = 0;
        players[i].active = true;
        players[i].bounceTimer = 0.0f;
    }
    particleCount = 0;
    gameTime = 0.0f;
    gameOver = false;
    winner = -1;
}

static void PaintTile(Player *p) {
    int gx = p->gridX;
    int gy = p->gridY;
    if (gx < 0 || gx >= GRID_W || gy < 0 || gy >= GRID_H) return;
    if (tileOwner[gy][gx] != p->colorIdx) {
        tileOwner[gy][gx] = p->colorIdx;
        p->tilesPainted++;
        SpawnParticles((Vector3){ p->pos.x, 0.2f, p->pos.z }, playerColors[p->colorIdx], 8);
    }
}

// Try to start a step in direction (dx, dy). Only allowed when not already moving.
static void TryStep(Player *p, int dx, int dy) {
    if (p->moveT < 1.0f) return; // already moving
    int nx = p->gridX + dx;
    int ny = p->gridY + dy;
    if (nx < 0 || nx >= GRID_W || ny < 0 || ny >= GRID_H) return;
    p->targetX = nx;
    p->targetY = ny;
    p->moveT = 0.0f;
}

static void UpdatePlayer(Player *p, float dt) {
    if (!p->active) return;

    // Discrete input: one tile per key press
    if (p->colorIdx == 0) {
        if (IsKeyPressed(KEY_W)) TryStep(p, 0, -1);
        if (IsKeyPressed(KEY_S)) TryStep(p, 0, 1);
        if (IsKeyPressed(KEY_A)) TryStep(p, -1, 0);
        if (IsKeyPressed(KEY_D)) TryStep(p, 1, 0);
    } else if (p->colorIdx == 1 && numHumanPlayers >= 2) {
        if (IsKeyPressed(KEY_UP)) TryStep(p, 0, -1);
        if (IsKeyPressed(KEY_DOWN)) TryStep(p, 0, 1);
        if (IsKeyPressed(KEY_LEFT)) TryStep(p, -1, 0);
        if (IsKeyPressed(KEY_RIGHT)) TryStep(p, 1, 0);
    } else {
        // Simple AI: step toward an unpainted tile
        static float aiTimer[NUM_PLAYERS] = { 0 };
        aiTimer[p->colorIdx] -= dt;
        if (aiTimer[p->colorIdx] <= 0.0f && p->moveT >= 1.0f) {
            aiTimer[p->colorIdx] = 0.15f + (float)(rand() % 30) / 100.0f;
            // pick a random unpainted tile
            int tx = -1, ty = -1;
            for (int tries = 0; tries < 20; tries++) {
                int rx = rand() % GRID_W;
                int ry = rand() % GRID_H;
                if (tileOwner[ry][rx] != p->colorIdx) { tx = rx; ty = ry; break; }
            }
            if (tx >= 0) {
                int dx = 0, dy = 0;
                if (tx > p->gridX) dx = 1;
                else if (tx < p->gridX) dx = -1;
                else if (ty > p->gridY) dy = 1;
                else if (ty < p->gridY) dy = -1;
                if (dx != 0 || dy != 0) TryStep(p, dx, dy);
            }
        }
    }

    // Advance interpolation toward target tile
    const float stepDuration = 0.18f;
    if (p->moveT < 1.0f) {
        p->moveT += dt / stepDuration;
        if (p->moveT >= 1.0f) {
            p->moveT = 1.0f;
            p->gridX = p->targetX;
            p->gridY = p->targetY;
        }
    }

    // Interpolated world position
    Vector3 from = TileToWorld(p->gridX, p->gridY);
    Vector3 to   = TileToWorld(p->targetX, p->targetY);
    p->pos = Vector3Lerp(from, to, p->moveT);

    // pogo bounce physics
    const float gravity = -30.0f;
    const float bounceVel = 9.0f;
    p->vy += gravity * dt;
    p->height += p->vy * dt;
    if (p->height <= 0.0f) {
        p->height = 0.0f;
        p->vy = bounceVel;
        PaintTile(p);
        SpawnParticles((Vector3){ p->pos.x, 0.1f, p->pos.z }, playerColors[p->colorIdx], 4);
    }
}

static void UpdateParticles(float dt) {
    for (int i = 0; i < particleCount; i++) {
        Particle *p = &particles[i];
        p->vel.y -= 20.0f * dt;
        p->pos = Vector3Add(p->pos, Vector3Scale(p->vel, dt));
        p->life -= dt;
        if (p->life <= 0.0f || p->pos.y < 0.0f) {
            particles[i] = particles[particleCount - 1];
            particleCount--;
            i--;
        }
    }
}

static void DrawArena(void) {
    for (int y = 0; y < GRID_H; y++) {
        for (int x = 0; x < GRID_W; x++) {
            Vector3 c = TileToWorld(x, y);
            Color col;
            int owner = tileOwner[y][x];
            if (owner < 0) {
                col = ((x + y) & 1) ? (Color){ 200, 200, 200, 255 } : (Color){ 170, 170, 170, 255 };
            } else {
                col = playerColors[owner];
                // checker shade
                if ((x + y) & 1) col = ColorBrightness(col, -0.15f);
            }
            DrawCube((Vector3){ c.x, -0.1f, c.z }, TILE_SIZE * 0.96f, 0.2f, TILE_SIZE * 0.96f, col);
            DrawCubeWires((Vector3){ c.x, -0.1f, c.z }, TILE_SIZE * 0.96f, 0.2f, TILE_SIZE * 0.96f, (Color){ 40, 40, 40, 120 });
        }
    }
    // arena border
    float w = GRID_W * TILE_SIZE;
    float h = GRID_H * TILE_SIZE;
    DrawCubeWires((Vector3){ 0, 0.0f, 0 }, w, 0.4f, h, DARKGRAY);
}

static void DrawPlayer(Player *p) {
    Color c = playerColors[p->colorIdx];
    float baseY = p->height;

    // shadow
    DrawCircle3D((Vector3){ p->pos.x, 0.02f, p->pos.z }, 0.6f,
                 (Vector3){ 1, 0, 0 }, 90.0f, Fade(BLACK, 0.35f));

    // pogo stick pole
    DrawCylinder((Vector3){ p->pos.x, baseY + 0.6f, p->pos.z }, 0.08f, 0.08f, 1.2f, 8, DARKGRAY);
    // spring
    DrawCylinder((Vector3){ p->pos.x, baseY + 0.15f, p->pos.z }, 0.12f, 0.12f, 0.3f, 8, LIGHTGRAY);
    // body
    DrawCube((Vector3){ p->pos.x, baseY + 1.4f, p->pos.z }, 0.7f, 0.9f, 0.7f, c);
    // head
    DrawSphere((Vector3){ p->pos.x, baseY + 2.1f, p->pos.z }, 0.35f, (Color){ 255, 220, 180, 255 });
    // hat
    DrawCylinder((Vector3){ p->pos.x, baseY + 2.45f, p->pos.z }, 0.4f, 0.3f, 0.25f, 8, c);
}

static void DrawParticles(void) {
    for (int i = 0; i < particleCount; i++) {
        Particle *p = &particles[i];
        float a = p->life / 0.8f;
        if (a > 1.0f) a = 1.0f;
        Color c = Fade(p->color, a);
        DrawCube(p->pos, 0.15f, 0.15f, 0.15f, c);
    }
}

static void DrawMenu(void) {
    int sw = GetScreenWidth();
    int sh = GetScreenHeight();

    const char *title = "POGO PAINTER";
    int tw = MeasureText(title, 80);
    DrawText(title, sw / 2 - tw / 2, sh / 4, 80, WHITE);

    const char *sub = "Select number of players";
    int sw2 = MeasureText(sub, 28);
    DrawText(sub, sw / 2 - sw2 / 2, sh / 4 + 110, 28, LIGHTGRAY);

    const char *options[2] = { "1 Player (vs NPC)", "2 Players" };
    for (int i = 0; i < 2; i++) {
        int y = sh / 2 + i * 70;
        int ow = MeasureText(options[i], 36);
        Color col = (i == menuSelection) ? YELLOW : WHITE;
        if (i == menuSelection) {
            DrawRectangle(sw / 2 - ow / 2 - 20, y - 10, ow + 40, 56, Fade(YELLOW, 0.2f));
        }
        DrawText(options[i], sw / 2 - ow / 2, y, 36, col);
    }

    const char *hint = "Up/Down to choose, Enter to start";
    int hw = MeasureText(hint, 20);
    DrawText(hint, sw / 2 - hw / 2, sh - 80, 20, GRAY);
}

static void DrawHUD(void) {
    int sw = GetScreenWidth();
    DrawRectangle(0, 0, sw, 60, Fade(BLACK, 0.5f));

    // timer
    float remaining = roundTime - gameTime;
    if (remaining < 0) remaining = 0;
    char buf[64];
    snprintf(buf, sizeof(buf), "TIME: %02d", (int)ceilf(remaining));
    DrawText(buf, sw / 2 - MeasureText(buf, 30) / 2, 15, 30, WHITE);

    // scores
    int x = 20;
    for (int i = 0; i < NUM_PLAYERS; i++) {
        snprintf(buf, sizeof(buf), "%s: %d", playerNames[i], players[i].tilesPainted);
        DrawRectangle(x - 5, 10, 130, 40, Fade(playerColors[i], 0.7f));
        DrawText(buf, x, 20, 22, WHITE);
        x += 140;
    }

    if (gameOver) {
        const char *msg;
        if (winner >= 0) {
            snprintf(buf, sizeof(buf), "%s WINS!", playerNames[winner]);
            msg = buf;
        } else {
            msg = "DRAW!";
        }
        int tw = MeasureText(msg, 60);
        DrawRectangle(0, GetScreenHeight() / 2 - 60, sw, 120, Fade(BLACK, 0.7f));
        DrawText(msg, sw / 2 - tw / 2, GetScreenHeight() / 2 - 30, 60, WHITE);
        const char *sub = "Press R to play again";
        int sw2 = MeasureText(sub, 24);
        DrawText(sub, sw / 2 - sw2 / 2, GetScreenHeight() / 2 + 40, 24, LIGHTGRAY);
    }
}

int main(void) {
    const int screenW = 1280;
    const int screenH = 720;
    InitWindow(screenW, screenH, "Pogo Painter - raylib 3D");
    SetTargetFPS(60);

    Camera3D camera = { 0 };
    camera.position = (Vector3){ 0.0f, 22.0f, 18.0f };
    camera.target = (Vector3){ 0.0f, 0.0f, 0.0f };
    camera.up = (Vector3){ 0.0f, 1.0f, 0.0f };
    camera.fovy = 45.0f;
    camera.projection = CAMERA_PERSPECTIVE;

    ResetGame();

    while (!WindowShouldClose()) {
        float dt = GetFrameTime();

        if (gameState == STATE_MENU) {
            if (IsKeyPressed(KEY_UP) || IsKeyPressed(KEY_W)) menuSelection = 0;
            if (IsKeyPressed(KEY_DOWN) || IsKeyPressed(KEY_S)) menuSelection = 1;
            if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER) || IsKeyPressed(KEY_SPACE)) {
                numHumanPlayers = (menuSelection == 0) ? 1 : 2;
                ResetGame();
                gameState = STATE_PLAYING;
            }

            BeginDrawing();
            ClearBackground((Color){ 30, 30, 45, 255 });
            DrawMenu();
            EndDrawing();
            continue;
        }

        if (!gameOver) {
            gameTime += dt;
            for (int i = 0; i < NUM_PLAYERS; i++) UpdatePlayer(&players[i], dt);
            UpdateParticles(dt);

            if (gameTime >= roundTime) {
                gameOver = true;
                int best = -1;
                int bestScore = -1;
                bool tie = false;
                for (int i = 0; i < NUM_PLAYERS; i++) {
                    if (players[i].tilesPainted > bestScore) {
                        bestScore = players[i].tilesPainted;
                        best = i;
                        tie = false;
                    } else if (players[i].tilesPainted == bestScore) {
                        tie = true;
                    }
                }
                winner = tie ? -1 : best;
            }
        } else {
            UpdateParticles(dt);
            if (IsKeyPressed(KEY_R)) ResetGame();
            if (IsKeyPressed(KEY_ESCAPE)) gameState = STATE_MENU;
        }

        BeginDrawing();
        ClearBackground((Color){ 30, 30, 45, 255 });

        BeginMode3D(camera);
        DrawArena();
        for (int i = 0; i < NUM_PLAYERS; i++) DrawPlayer(&players[i]);
        DrawParticles();
        EndMode3D();

        DrawHUD();
        EndDrawing();
    }

    CloseWindow();
    return 0;
}
