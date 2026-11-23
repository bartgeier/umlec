/* Smoke test: amalgamated raylib + raygui. Pass a frame count to auto-quit. */
#include "../amalgam/raylib_amalgam.h"
#define RAYGUI_IMPLEMENTATION
#include "../amalgam/raygui.h"
#include <stdlib.h>

int main(int argc, char **argv)
{
    int max_frames = (argc > 1) ? atoi(argv[1]) : 0, frames = 0, clicks = 0;
    Camera2D cam = { .offset = {400, 300}, .target = {0, 0}, .rotation = 0, .zoom = 1.0f };

    InitWindow(800, 600, "cUmlet smoke test");
    SetTargetFPS(60);
    while (!WindowShouldClose()) {
        cam.zoom += GetMouseWheelMove()*0.1f;
        BeginDrawing();
        ClearBackground(RAYWHITE);
        BeginMode2D(cam);
        DrawRectangleLines(-100, -60, 200, 120, BLACK);
        DrawText("Class", -20, -50, 20, BLACK);
        DrawLine(-100, -20, 100, -20, BLACK);
        EndMode2D();
        if (GuiButton((Rectangle){10, 10, 120, 30}, "Click me")) clicks++;
        DrawText(TextFormat("clicks: %d  fps: %d", clicks, GetFPS()), 10, 50, 20, DARKGRAY);
        EndDrawing();
        if (max_frames && ++frames >= max_frames) break;
    }
    CloseWindow();
    return 0;
}
