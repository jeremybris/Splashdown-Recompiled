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
#include <utility>
#include <vector>

#include "app/app.h"
#include "kernel/kernel.h"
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
void OnOptionsCheatButton();
void BeginProgress();
void EndProgress();
void ResetCheats();
void BeginCodeEntry();
void EndCodeEntry();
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

// the menus' manager (vtable 001DDFDC) while they are up, 0 in a race
static uint32_t g_menu_manager = 0;
static bool WidescreenRace() { return app::Widescreen() && !g_menu_manager; }

// Where the camera builds its projection (000208F8, eax the new matrix, before the camera copies it and derives its view
// frustum and the matrix races draw with from it): the game always builds it for a 4:3 picture, or for half of one in
// split screen. For a 16:9 picture the horizontal scale becomes 3/4 of that, so the 640x480 frame holds a wider view
// squeezed sideways, and showing that frame at 16:9 gives it its shape back.
void WidescreenProjection(X86Context& ctx, uint8_t* base) {
    if (!WidescreenRace()) return;
    float m0;
    std::memcpy(&m0, base + ctx.eax, 4);
    m0 *= 0.75f;
    std::memcpy(base + ctx.eax, &m0, 4);
}

// The menus' backdrop is a 3D object just as wide as a 4:3 picture: a wider view leaves bars beside it. There only the
// projection the camera (esi) hands to Direct3D is narrowed (0003613E), which the backdrop is not drawn with.
void WidescreenMenuProjection(X86Context& ctx, uint8_t* base) {
    if (!app::Widescreen() || !g_menu_manager) return;
    float m5;
    std::memcpy(&m5, base + ctx.esi + 0x70 + 5 * 4, 4);
    float m0 = m5 * (9.0f / 16.0f);
    std::memcpy(base + ctx.esi + 0x70, &m0, 4);
}

// The water is a grid of rays from the camera (001230F0), laid out from the camera's field of view and not from its
// projection. Two vectors go from the middle of the picture to its side: at the near plane (esp+68 at 00123253), which
// spaces the rays, and at the far plane (esp+40 at 00123548), which with the first bounds the part of the grid that is
// filled in. A wider picture needs both a third longer, or the water ends short of its sides.
static void WidenVector(uint8_t* at) {
    if (!WidescreenRace()) return;
    float side[3];
    std::memcpy(side, at, sizeof side);
    for (float& v : side) v *= 4.0f / 3.0f;
    std::memcpy(at, side, sizeof side);
}
void WidescreenWaterNear(X86Context& ctx, uint8_t* base) { WidenVector(base + ctx.esp + 0x68); }
void WidescreenWaterFar(X86Context& ctx, uint8_t* base) { WidenVector(base + ctx.esp + 0x40); }

// The game's text loader (0006DD70, its argument the language: 0 English, 1 French, 2 German, 3 Italian, 4 Spanish,
// 5 British, each a folder of AppStart\Loc) is called once at startup with English: this disc never asks the console
// for its language. That first call takes the language setting instead; a language the disc has no text for stays
// English.
void GameLanguage(X86Context& ctx, uint8_t*) {
    static bool done = false;
    if (std::exchange(done, true) || ctx.edi != 0) return;
    switch (app::XboxLanguage()) {
        case 4: ctx.edi = 1; break;  // French
        case 5: ctx.edi = 4; break;  // Spanish
        default: break;
    }
}

// The loader then opens the language's font, AppStart\Loc\<folder>\f_IG_<XXX>.res (the name is in the buffer at
// esp+80 here), and crashes drawing text without it. This disc has the font for English only, so a language without
// its own uses that one.
void GameLanguageFont(X86Context& ctx, uint8_t* base) {
    char* path = reinterpret_cast<char*>(base + ctx.esp + 0x80);
    std::vector<uint8_t> data;
    if (kernel::ReadGameFile(path, data)) return;
    if (char* loc = std::strstr(path, "Loc\\")) std::strcpy(loc, "Loc\\English\\f_IG_ENG.res");
}

// A text object lays out its string (00130D60: ecx the object, +0 the string in Windows-1252, +40 its font, +50 the
// length; the font's 256 glyph pointers start at +8, and a character without one draws as a box). This disc's menu
// fonts have no accented letters, so in a font without the glyph an accented letter becomes its plain letter, and
// the Spanish opening marks the closing ones.
void TextWithoutAccents(X86Context& ctx, uint8_t* base) {
    //                           0xC0: À Á Â Ã Ä Å Æ Ç È É Ê Ë Ì Í Î Ï Ð Ñ Ò Ó Ô Õ Ö × Ø Ù Ú Û Ü Ý Þ ß, then lower case
    static const char kPlain[] = "AAAAAA\0CEEEEIIII\0NOOOOO\0OUUUUY\0\0aaaaaa\0ceeeeiiii\0nooooo\0ouuuuy\0y";
    uint32_t text, font;
    std::memcpy(&text, base + ctx.ecx, 4);
    std::memcpy(&font, base + ctx.ecx + 0x40, 4);
    uint32_t length = base[ctx.ecx + 0x50];
    if (!text || !font) return;
    auto glyph = [&](uint8_t c) {
        uint32_t g;
        std::memcpy(&g, base + font + 8 + c * 4, 4);
        return g != 0;
    };
    for (uint32_t i = 0; i < length; i++) {
        uint8_t& c = base[text + i];
        if (c < 0xA1 || glyph(c)) continue;
        uint8_t plain = c >= 0xC0 ? uint8_t(kPlain[c - 0xC0]) : c == 0xA1 ? '!' : c == 0xBF ? '?' : 0;
        // a font of capitals only has the capital
        if (plain && !glyph(plain)) plain = uint8_t(std::toupper(plain));
        if (plain && glyph(plain)) c = plain;
    }
}

// JetskiUIPageOptions is entered (000B2680, ecx the page, its UI manager at +124): the Recomp Settings hint shows
// while the manager's current page is this one.
void OptionsPageEnter(X86Context& ctx, uint8_t* base) {
    uint32_t manager;
    std::memcpy(&manager, base + ctx.ecx + 0x124, 4);
    recomp::OnOptionsEnter(manager);
}

// JetskiUIPageOptions' action handler (000B73C0, the action its second argument): action 7 is the Y button, which the
// page does not use, and opens the Recomp Settings menu. Action 5 is X, unused too, and opens Cheat Codes.
void OptionsPageAction(X86Context& ctx, uint8_t* base) {
    uint32_t action;
    std::memcpy(&action, base + ctx.esp + 8, 4);
    if (action == 7) recomp::OnOptionsMenuButton();
    if (action == 5) recomp::OnOptionsCheatButton();
}

// ---- cheats ----
// An unlock cheat shows the game full lists of courses, riders, wetsuits and endings in place of the player's progress
// (src/common/cheats.cpp). The functions that write the progress, or copy it to and from the save, get the real lists.
#define WITH_PROGRESS(name)                        \
    X86_EXTERN_FUNC(__imp__##name);                \
    X86_FUNC(name) {                               \
        recomp::BeginProgress();                   \
        __imp__##name(ctx, base);                  \
        recomp::EndProgress();                     \
    }
WITH_PROGRESS(sub_0006EFA0)  // copies the options to the save's image
WITH_PROGRESS(sub_0007BA20)  // reads the save and copies it to the options
WITH_PROGRESS(sub_0005ECD0)  // championship race won: the next course, the hard championship's last rider
WITH_PROGRESS(sub_0005E6F0)  // that race started over: takes them back
WITH_PROGRESS(sub_0005F110)  // that race left: the ending seen
WITH_PROGRESS(sub_000B4DB0)  // the page that announces a new course
WITH_PROGRESS(sub_0005F4D0)  // challenge won: the rider
WITH_PROGRESS(sub_0005F780)  // challenge started over: takes the rider back
WITH_PROGRESS(sub_00065F30)  // a wetsuit pickup appears only while its wetsuit is missing
WITH_PROGRESS(sub_000653A0)  // wetsuit picked up
#undef WITH_PROGRESS

// JetskiGameOptions' constructor
X86_EXTERN_FUNC(__imp__sub_0007C130);
X86_FUNC(sub_0007C130) {
    recomp::ResetCheats();
    __imp__sub_0007C130(ctx, base);
}

// the text entry page's Done, which compares the text with the codes
X86_EXTERN_FUNC(__imp__sub_000A9800);
X86_FUNC(sub_000A9800) {
    recomp::BeginCodeEntry();
    __imp__sub_000A9800(ctx, base);
    recomp::EndCodeEntry();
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
