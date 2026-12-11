// Hooks for default.xbe. A strong definition replaces the recompiled function at that address, for example:
//
// #include "xdk/hle.h"
//
// X86_EXTERN_FUNC(__imp__sub_00012345);
// X86_FUNC(sub_00012345) {
//     __imp__sub_00012345(ctx, base);  // the original
// }

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>

#include "app/app.h"
#include "kernel/memory.h"
#include "xdk/hle.h"

// After the game's movie player opens a Bink file (the call at 0012E68B, eax the HBINK): the publisher and developer
// logos and the intro movie are given a length of three frames, so the player finishes them after its first advance.
// Skip Intros off in the Recomp Settings menu, or SPLASHDOWN_INTRO=1 in the environment, plays them.
static bool KeepIntro();
void SkipIntroMovies(X86Context& ctx, uint8_t* base) {
    uint32_t bink = ctx.eax;
    if (KeepIntro() || !bink) return;
    uint32_t path_va;
    std::memcpy(&path_va, base + ctx.esp + 0x20, 4);  // the function's path argument
    if (!path_va) return;
    char path[260] = {};
    for (size_t i = 0; i + 1 < sizeof path; i++) {
        char ch = static_cast<char>(base[path_va + i]);
        if (!ch) break;
        path[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    constexpr const char* kIntro[] = {"\\atari.bik", "\\rainbow.bik", "\\intro.bik"};
    constexpr uint32_t kBinkFrames = 8;
    for (const char* name : kIntro) {
        if (std::strstr(path, name)) {
            // the player stops when the frame number reaches Frames - 1 after an advance, and a movie starts at 1
            uint32_t frames = 3;
            std::memcpy(base + bink + kBinkFrames, &frames, 4);
            return;
        }
    }
}

namespace recomp {
extern bool g_skip_intros;  // the Recomp Settings menu's Skip Intros, kept in the settings file
void OnOptionsEnter(uint32_t manager);
void OnOptionsMenuButton();
}  // namespace recomp

static bool KeepIntro() {
    static const bool env = [] {
        const char* v = std::getenv("SPLASHDOWN_INTRO");
        return v && *v && *v != '0';
    }();
    return env || !recomp::g_skip_intros;
}

// Before JetskiScreenLegal's update (0008FBF0, ecx the screen): its timer at +2C counts up to 5 seconds, then the
// screen leaves. The timer starts past that.
void SkipLegalScreen(X86Context& ctx, uint8_t* base) {
    if (KeepIntro()) return;
    float done = 100.0f;
    std::memcpy(base + ctx.ecx + 0x2C, &done, 4);
}

// After JetskiUIPageCovers ("Featuring Music By") sets its 2.2 second timer at +290 on entry (000B54F5, edi the page):
// the page leaves on its first update.
void SkipCoversPage(X86Context& ctx, uint8_t* base) {
    if (KeepIntro()) return;
    float left = 0.01f;
    std::memcpy(base + ctx.edi + 0x290, &left, 4);
}

// Before the wait at 00091E86: after loading the menus the game spins until 5 seconds have passed since the load
// began, so the screen before them stays up that long. True skips the wait.
bool SkipLoadWait(X86Context&, uint8_t*) { return !KeepIntro(); }

// In the camera's apply (0003613E, esi the camera, its projection at +70): the game always builds a 4:3 projection.
// For a 16:9 picture the horizontal scale becomes 9/16 of the vertical one, so the 640x480 frame holds a wider view
// squeezed sideways, and showing that frame at 16:9 gives it its shape back.
void WidescreenProjection(X86Context& ctx, uint8_t* base) {
    if (!app::Widescreen()) return;
    float m0, m5;
    std::memcpy(&m5, base + ctx.esi + 0x70 + 5 * 4, 4);
    m0 = m5 * (9.0f / 16.0f);
    std::memcpy(base + ctx.esi + 0x70, &m0, 4);
}

// JetskiUIPageOptions is entered (000B2680, ecx the page, its UI manager at +124): the Recomp Settings hint shows
// while the manager's current page is this one.
void OptionsPageEnter(X86Context& ctx, uint8_t* base) {
    uint32_t manager;
    std::memcpy(&manager, base + ctx.ecx + 0x124, 4);
    recomp::OnOptionsEnter(manager);
}

// JetskiUIPageOptions' action handler (000B73C0, the action its second argument): action 7 is the Y button, which the
// page does not use, and opens the Recomp Settings menu.
void OptionsPageAction(X86Context& ctx, uint8_t* base) {
    uint32_t action;
    std::memcpy(&action, base + ctx.esp + 8, 4);
    if (action == 7) recomp::OnOptionsMenuButton();
}

// ---- widescreen: the 2D layer ----
// The HUD, menus and text are screen objects in 640x480 pixels, each with its own vertex buffer and a 4 row matrix
// that 00130320 (ecx the object: +C vertex count, +14 vertex buffer, +18 matrix) uploads to constants -63..-60
// before drawing. A 16:9 picture stretches them by a third, so the x row of the matrix is narrowed to 3/4 for the
// upload (ScreenObjectMatrix before the call at 0013032B, ScreenObjectMatrixDone after it puts the row back):
// - with the menus up (their manager, vtable 001DDFDC, exists) everything moves toward the middle, where it stays
//   lined up with the 3D parts the wider projection squeezes the same way; pieces that touch a screen edge keep
//   touching it, so backgrounds and bars still fill the picture
// - in a race a piece wholly in the left or right third keeps to that side, the rest stay in the middle; while
//   paused (the flag at 002B25D4) the pause menu overlaps the corners, so everything goes to the middle as in menus
// Objects spanning the whole width (fades, bars) are left alone.
static uint32_t g_menu_manager = 0;
void MenuManagerCreated(X86Context& ctx, uint8_t*) { g_menu_manager = ctx.esi; }
void MenuManagerDestroyed(X86Context& ctx, uint8_t*) {
    if (g_menu_manager == ctx.edi) g_menu_manager = 0;
}

static uint32_t g_row_at = 0;
static float g_row[4];

void ScreenObjectMatrix(X86Context& ctx, uint8_t* base) {
    constexpr float kWidth = 640.0f, kNarrow = 0.75f, kEdge = 0.5f, kPretransformedZ = 1e7f;
    constexpr uint32_t kStride = 24, kMaxVertices = 16384;
    constexpr uint32_t kPausedFlag = 0x2B25D4;  // 1 while the pause menu is up
    g_row_at = 0;
    if (!app::Widescreen()) return;
    uint32_t count, vb, matrix, data;
    std::memcpy(&count, base + ctx.esi + 0xC, 4);
    std::memcpy(&vb, base + ctx.esi + 0x14, 4);
    std::memcpy(&matrix, base + ctx.esi + 0x18, 4);
    if (!count || count > kMaxVertices || !vb || !matrix) return;
    std::memcpy(&data, base + vb + 4, 4);
    if (!data) return;
    const uint8_t* v = base + mem::VirtualFromPhysical(data);
    float row[4];
    std::memcpy(row, base + matrix, 16);
    float x0 = 1e30f, x1 = -1e30f;
    for (uint32_t i = 0; i < count; i++) {
        float p[3];
        std::memcpy(p, v + i * kStride, 12);
        if (p[2] < kPretransformedZ) return;  // not a screen-space object
        float x = p[0] * row[0] + p[1] * row[1] + row[3];
        x0 = std::min(x0, x);
        x1 = std::max(x1, x);
    }
    if (x0 <= kEdge && x1 >= kWidth - kEdge) return;
    // parked off screen (all or most of it): moving it inward would show it
    if (std::min(x1, kWidth) - std::max(x0, 0.0f) < (x1 - x0) / 2) return;
    bool at_left = g_menu_manager && x0 <= kEdge, at_right = g_menu_manager && x1 >= kWidth - kEdge;
    float left, right;
    uint32_t paused;
    std::memcpy(&paused, base + kPausedFlag, 4);
    if (g_menu_manager || paused) {
        float middle = kWidth * (1 - kNarrow) / 2;
        left = at_left ? x0 : x0 * kNarrow + middle;
        right = at_right ? x1 : x1 * kNarrow + middle;
    } else {
        float room = kWidth * (1 - kNarrow);
        float shift = x1 <= kWidth / 3 ? 0 : x0 >= kWidth * 2 / 3 ? room : room / 2;
        left = x0 * kNarrow + shift;
        right = x1 * kNarrow + shift;
    }
    float scale = x1 - x0 > 1e-3f ? (right - left) / (x1 - x0) : kNarrow, offset = left - scale * x0;
    std::memcpy(g_row, row, 16);
    g_row_at = matrix;
    float narrow[4] = {row[0] * scale, row[1] * scale, row[2] * scale, row[3] * scale + offset};
    std::memcpy(base + matrix, narrow, 16);
}

void ScreenObjectMatrixDone(X86Context&, uint8_t* base) {
    if (g_row_at) std::memcpy(base + g_row_at, g_row, 16);
    g_row_at = 0;
}
