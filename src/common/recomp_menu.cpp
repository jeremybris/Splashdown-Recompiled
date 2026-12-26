// The Recomp Settings and Cheat Codes menus: overlays opened with Y and X on the game's Options page (the game hooks
// call OnOptionsEnter, OnOptionsMenuButton and OnOptionsCheatButton), driven by controller 1 or the keyboard, drawn with ImGui over the game's frame. While it is
// open the game gets no input. Changes apply at once and are saved to the settings file when it closes.
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <imgui.h>

#include "app/app.h"
#include "cheats.h"
#include "core/input.h"
#include "core/log.h"
#include "gpu/backend.h"
#include "kernel/kernel.h"

namespace recomp {

bool g_skip_intros = true;  // settings file: skip_intros

namespace {

using Clock = std::chrono::steady_clock;

double Now() {
    static const Clock::time_point start = Clock::now();
    return std::chrono::duration<double>(Clock::now() - start).count();
}

enum Row { kDisplay, kResolution, kWidescreen, kRenderScale, kVsync, kFpsCap, kAniso, kSkipIntros, kLanguage, kQuit, kDefault, kRows };
const char* const kRowNames[kRows] = {"Display Mode", "Resolution", "Widescreen", "Render Scale",
                                      "VSync",        "FPS Cap",    "Texture Filtering", "Skip Intros",
                                      "Language",     "Quit Game",  "Default"};
const char* const kRowHelp[kRows] = {
    "Windowed, borderless (fills the screen at the desktop's mode) or fullscreen.",
    "The size of the window, or of the picture in borderless and fullscreen.",
    "16:9 shows more of the course to the sides. The HUD and menus keep their shape. Auto follows the resolution.",
    "The resolution the game is drawn at, as a share of the output's height.",
    "Waits for the display before showing each frame, which stops tearing.",
    "The most frames shown each second. The game plays at the same speed at any setting. VSync also limits it.",
    "Anisotropic filtering sharpens textures seen at a slant.",
    "Skips the logo videos, the legal and music screens and the intro movie at startup.",
    "The console language the game follows. A opens the list. A change shows the next time the game starts.",
    "Closes the game. Progress the game has not saved yet is lost.",
    "Puts every setting in this menu back to what it is when the game is first installed.",
};

const char* const kCheatNames[kCheats] = {
    "Unlock All Stages",        "Unlock All Characters",   "Unlock All Wetsuits",     "Unlock All Ending Movies",
    "Hard Tracks, Normal AI",   "Expert AI",               "Max Performance Meter",   "Can't Be Knocked Off",
    "Time Trial: Race a UFO",   "Time Trial: Race an F-18", "Time Trial: Race the Ghost"};
const char* const kCheatHelp[kCheats] = {
    "Every course can be chosen. Your own progress is kept and comes back when this is off.",
    "Every rider can be chosen. Your own progress is kept and comes back when this is off.",
    "Every rider has every wetsuit. Your own progress is kept and comes back when this is off.",
    "Every rider's ending movie can be watched. Your own progress is kept and comes back when this is off.",
    "The hard tracks are raced against riders of normal skill.",
    "The other riders race at their best.",
    "The performance meter stays full.",
    "Other riders cannot knock you off your Sea-Doo. Hitting a wall hard still can, as in the original game.",
    "The ghost in Time Trials is a UFO. Turns the other two Time Trial cheats off.",
    "The ghost in Time Trials is an F-18 jet. Turns the other two Time Trial cheats off.",
    "The ghost in Time Trials is the rider you chose, as it is with no cheat on. Turns the other two off.",
};

const uint32_t kScales[] = {50, 75, 100, 150, 200, 300};
const uint32_t kAnisos[] = {0, 2, 4, 8, 16};
// 0 is unlimited and app::kFpsCapRefresh the display's rate: kept in this order, not by value. Nothing under 60:
// at 30 the game takes a minute to load a race instead of 15 seconds
const uint32_t kFpsCaps[] = {60, 90, 120, 144, 165, 240, app::kFpsCapRefresh, 0};
const app::Mode kModes[] = {{640, 480},   {800, 600},   {1024, 768},  {1280, 720},  {1280, 960},  {1366, 768},
                            {1440, 1080}, {1600, 900},  {1600, 1200}, {1920, 1080}, {1920, 1200}, {2560, 1440},
                            {2560, 1600}, {3440, 1440}, {3840, 2160}};

// the languages on this game's disc; the others are told to the game as English
bool GameHas(const app::Language& l) {
    for (const char* code : {"en", "es", "fr"})
        if (!std::strcmp(l.code, code)) return true;
    return false;
}
constexpr int kLanguageCount = int(std::size(app::kLanguages));
int LanguageIndex() {
    for (int i = 0; i < kLanguageCount; i++)
        if (app::Get().language == app::kLanguages[i].code) return i;
    return 0;
}
std::string LanguageLabel(int i) {
    const app::Language& l = app::kLanguages[i];
    return GameHas(l) ? std::string(l.name) : std::string(l.name) + " (not in this game)";
}

std::mutex g_lock;  // everything below
bool g_list = false;  // the Language row's list is open
int g_list_sel = 0;
bool g_open = false;
bool g_cheat_page = false;  // the open menu is Cheat Codes
bool g_right_trigger = false;  // held at the last poll
bool g_wait_release = false;  // the game gets no input until every button is up
int g_sel = 0;
bool g_armed = false;  // Quit Game or Default got A once and asks for it again
uint32_t g_prev = 0;  // buttons held at the last poll
double g_repeat_at = 0;
double g_apply_at = 0;  // a display change waits for the presses to stop, so stepping through a list switches once
std::vector<app::Mode> g_modes;  // {0, 0} is the desktop's
// the game's UI manager and its vtable as the Options page last saw them; the manager's +148 is the current page
std::atomic<uint32_t> g_ui_manager{0}, g_ui_manager_vtable{0};
constexpr uint32_t kManagerPage = 0x148, kOptionsPage = 5;

bool OnOptionsPage() {
    uint32_t mgr = g_ui_manager.load();
    // +14C and +150 are zero once a page change has finished
    return mgr && kernel::R32(mgr) == g_ui_manager_vtable.load() && kernel::R32(mgr + kManagerPage) == kOptionsPage &&
           !kernel::R32(mgr + 0x14C) && !kernel::R32(mgr + 0x150);
}

enum : uint32_t { kUp = 1, kDown = 2, kLeft = 4, kRight = 8, kAccept = 16, kCancel = 32, kMenu = 64, kCheatMenu = 128 };

uint32_t Held(const input::Pad& p) {
    uint32_t h = 0;
    if ((p.buttons & 1) || p.ly > 16000) h |= kUp;
    if ((p.buttons & 2) || p.ly < -16000) h |= kDown;
    if ((p.buttons & 4) || p.lx < -16000) h |= kLeft;
    if ((p.buttons & 8) || p.lx > 16000) h |= kRight;
    if (p.analog[0] > 0x40) h |= kAccept;                           // A
    if (p.analog[1] > 0x40 || (p.buttons & 0x20)) h |= kCancel;      // B, Back
    if (p.analog[3] > 0x40 || (p.buttons & 0x10)) h |= kMenu;        // Y, Start
    if (p.analog[2] > 0x40) h |= kCheatMenu;                        // X
    return h;
}

void BuildModes() {
    app::Mode desk = app::Desktop();
    const app::Settings& s = app::Get();
    g_modes.clear();
    g_modes.push_back({0, 0});
    bool have = !s.width || !s.height;
    for (const app::Mode& m : kModes) {
        if (m.width > desk.width || m.height > desk.height) continue;
        g_modes.push_back(m);
        have |= m.width == s.width && m.height == s.height;
    }
    if (std::none_of(g_modes.begin(), g_modes.end(),
                     [&](const app::Mode& m) { return m.width == desk.width && m.height == desk.height; }))
        g_modes.push_back(desk);
    if (!have) g_modes.push_back({s.width, s.height});
    std::sort(g_modes.begin() + 1, g_modes.end(), [](const app::Mode& a, const app::Mode& b) {
        return a.width != b.width ? a.width < b.width : a.height < b.height;
    });
}

template <typename T, size_t N>
T Step(const T (&list)[N], T cur, int dir) {
    int i = 0;
    for (int k = 0; k < int(N); k++)
        if (list[k] <= cur) i = k;
    return list[(i + dir + int(N)) % int(N)];
}

void Change(int row, int dir) {
    app::Settings& s = app::Get();
    switch (row) {
        case kDisplay:
            s.display_mode = app::DisplayMode((uint32_t(s.display_mode) + 3 + dir) % 3);
            g_apply_at = Now() + 0.6;
            break;
        case kResolution: {
            int n = int(g_modes.size()), i = 0;
            for (int k = 0; k < n; k++)
                if (g_modes[k].width == s.width && g_modes[k].height == s.height) i = k;
            i = (i + dir + n) % n;
            s.width = g_modes[i].width;
            s.height = g_modes[i].height;
            g_apply_at = Now() + 0.6;
            break;
        }
        case kWidescreen: s.aspect = (s.aspect + 3 + dir) % 3; break;
        case kRenderScale: s.render_percent = Step(kScales, s.render_percent, dir); break;
        case kVsync: s.vsync = !s.vsync; break;
        case kFpsCap: {
            int n = int(std::size(kFpsCaps)), i = 0;  // an unlisted value in the file steps from 60
            for (int k = 0; k < n; k++)
                if (kFpsCaps[k] == s.fps_cap) i = k;
            s.fps_cap = kFpsCaps[(i + dir + n) % n];
            break;
        }
        case kAniso: s.aniso = Step(kAnisos, s.aniso, dir); break;
        case kSkipIntros: g_skip_intros = !g_skip_intros; break;
        case kLanguage:
            s.language = app::kLanguages[(LanguageIndex() + dir + kLanguageCount) % kLanguageCount].code;
            break;
    }
}

std::string Value(int row) {
    const app::Settings& s = app::Get();
    char b[64];
    switch (row) {
        case kDisplay: {
            const char* names[] = {"Fullscreen", "Borderless", "Windowed"};
            return names[uint32_t(s.display_mode) % 3];
        }
        case kResolution:
            if (!s.width || !s.height) {
                app::Mode d = app::Desktop();
                std::snprintf(b, sizeof b, "Desktop (%u x %u)", d.width, d.height);
            } else {
                std::snprintf(b, sizeof b, "%u x %u", s.width, s.height);
            }
            return b;
        case kWidescreen: {
            if (s.aspect == 1) return "Off (4:3)";
            if (s.aspect == 2) return "On (16:9)";
            return app::Widescreen() ? "Auto (16:9)" : "Auto (4:3)";
        }
        case kRenderScale: std::snprintf(b, sizeof b, "%u%%", s.render_percent); return b;
        case kVsync: return s.vsync ? "On" : "Off";
        case kFpsCap:
            if (!s.fps_cap) return "Unlimited";
            if (s.fps_cap == app::kFpsCapRefresh) return "Display refresh rate";
            std::snprintf(b, sizeof b, "%u fps", s.fps_cap);
            return b;
        case kAniso:
            if (!s.aniso) return "Game default";
            std::snprintf(b, sizeof b, "%ux anisotropic", s.aniso);
            return b;
        case kSkipIntros: return g_skip_intros ? "On" : "Off";
        case kLanguage: return LanguageLabel(LanguageIndex());
        case kQuit: return g_armed && g_sel == kQuit ? "Press A again to quit" : "";
        case kDefault: return g_armed && g_sel == kDefault ? "Press A again to reset" : "";
    }
    return "";
}

// every setting the menu shows, as a new install has it
void ResetLocked() {
    app::Settings& s = app::Get();
    const app::Settings fresh;
    s.display_mode = fresh.display_mode;
    s.width = fresh.width;
    s.height = fresh.height;
    s.aspect = fresh.aspect;
    s.render_percent = fresh.render_percent;
    s.vsync = fresh.vsync;
    s.fps_cap = fresh.fps_cap;
    s.aniso = fresh.aniso;
    g_skip_intros = true;
    std::fill(std::begin(g_cheats), std::end(g_cheats), false);
    s.language = app::SystemLanguage();
    g_apply_at = Now() + 0.3;
    LOGI("recomp: settings reset to their defaults");
}

void CloseLocked() {
    g_open = false;
    g_wait_release = true;
    if (g_apply_at) {
        g_apply_at = 0;
        app::ApplyDisplay();
    }
    app::Save();
    LOGI("recomp: %s menu closed", g_cheat_page ? "cheat codes" : "settings");
    app::LogSettings();
}

// tests: SPLASHDOWN_SHOT=seconds,seconds asks the renderer for the window's picture at those times (shot_<n>.bmp
// beside the exe), which unlike the frame capture includes this overlay
void StartShots() {
    const char* spec = std::getenv("SPLASHDOWN_SHOT");
    if (!spec) return;
    std::vector<double> times;
    for (const char* p = spec; *p;) {
        char* end = nullptr;
        double t = std::strtod(p, &end);
        if (end == p) break;
        times.push_back(t);
        p = *end ? end + 1 : end;
    }
    std::thread([times] {
        int n = 0;
        for (double t : times) {
            while (Now() < t) std::this_thread::sleep_for(std::chrono::milliseconds(20));
            gpu::g_window_shot = n++;
        }
    }).detach();
}

ImFont* g_font = nullptr;

}  // namespace

// the game window is up, before the renderer builds ImGui's font texture
void Window(void* hwnd) {
#ifndef _WIN32
    // a bold sans-serif most systems have, else ImGui's own font scaled up
    for (const char* file : {"/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf", "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf",
                             "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans-Bold.ttf", "/usr/share/fonts/dejavu/DejaVuSans-Bold.ttf",
                             "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf",
                             "/usr/share/fonts/liberation-sans/LiberationSans-Bold.ttf", "/usr/share/fonts/liberation/LiberationSans-Bold.ttf",
                             "/usr/share/fonts/truetype/noto/NotoSans-Bold.ttf", "/usr/share/fonts/noto/NotoSans-Bold.ttf",
                             "/usr/share/fonts/google-noto/NotoSans-Bold.ttf", "/usr/share/fonts/truetype/freefont/FreeSansBold.ttf"}) {
        if (access(file, R_OK) != 0) continue;
        ImGuiIO& io = ImGui::GetIO();
        io.Fonts->AddFontDefault();  // stays the default for anything else
        g_font = io.Fonts->AddFontFromFileTTF(file, 40.0f);
        break;
    }
#else
    wchar_t dir[MAX_PATH] = {};
    GetWindowsDirectoryW(dir, MAX_PATH);
    for (const wchar_t* file : {L"\\Fonts\\segoeuib.ttf", L"\\Fonts\\arialbd.ttf"}) {
        std::wstring path = std::wstring(dir) + file;
        if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) continue;
        char utf8[MAX_PATH * 3] = {};
        WideCharToMultiByte(CP_UTF8, 0, path.c_str(), -1, utf8, sizeof utf8, nullptr, nullptr);
        ImGuiIO& io = ImGui::GetIO();
        io.Fonts->AddFontDefault();  // stays the default for anything else
        g_font = io.Fonts->AddFontFromFileTTF(utf8, 40.0f);
        break;
    }
#endif
    (void)hwnd;
    StartShots();
}

// game thread: the Options page is being entered, its UI manager at that guest address
void OnOptionsEnter(uint32_t manager) {
    g_ui_manager_vtable = kernel::R32(manager);
    g_ui_manager = manager;
}

namespace {
void OpenMenu(bool cheats) {
    std::lock_guard lock(g_lock);
    if (g_open) return;
    BuildModes();
    g_open = true;
    g_cheat_page = cheats;
    g_list = false;
    g_sel = 0;
    g_armed = false;
    g_prev = ~0u;  // what is held now is no press
    g_apply_at = 0;
    LOGI("recomp: %s menu opened", cheats ? "cheat codes" : "settings");
}
}  // namespace

// game thread: the Options page got Y
void OnOptionsMenuButton() { OpenMenu(false); }

// game thread: the Options page got X. With the right trigger held it is part of the game's own cheat sequence.
void OnOptionsCheatButton() {
    bool sequence;
    {
        std::lock_guard lock(g_lock);
        sequence = g_right_trigger;
    }
    if (!sequence) OpenMenu(true);
}

bool Open() {
    std::lock_guard lock(g_lock);
    return g_open;
}

// after the keyboard: controller 1 drives the menu while it is open, and the game sees an idle pad
void Pad(int port, input::Pad& p) {
    if (port == 0) SyncCheats();
    std::lock_guard lock(g_lock);
    if (port == 0) g_right_trigger = p.analog[7] > 0x40;
    if (!g_open && !g_wait_release) return;
    bool connected = p.connected;
    if (port == 0) {
        uint32_t held = Held(p);
        if (!g_open) {
            if (!held) g_wait_release = false;
        } else {
            double now = Now();
            uint32_t pressed = held & ~g_prev;
            uint32_t dirs = held & (kUp | kDown | kLeft | kRight);
            if (pressed & dirs) g_repeat_at = now + 0.4;
            else if (dirs && now >= g_repeat_at) {
                pressed |= dirs;
                g_repeat_at = now + 0.12;
            }
            g_prev = held;
            if (g_cheat_page) {
                if (pressed & kUp) g_sel = (g_sel + kCheats - 1) % kCheats;
                if (pressed & kDown) g_sel = (g_sel + 1) % kCheats;
                if (pressed & (kLeft | kRight | kAccept)) {
                    SetCheat(g_sel, !g_cheats[g_sel]);
                    LOGI("recomp: cheat \"%s\" %s", kCheatNames[g_sel], g_cheats[g_sel] ? "on" : "off");
                }
                if (pressed & (kCancel | kCheatMenu)) CloseLocked();
                pressed = 0;
            } else if (g_list) {
                // the list takes the presses: up and down move, A takes the language, B leaves it as it was
                if (pressed & kUp) g_list_sel = (g_list_sel + kLanguageCount - 1) % kLanguageCount;
                if (pressed & kDown) g_list_sel = (g_list_sel + 1) % kLanguageCount;
                if (pressed & kAccept) app::Get().language = app::kLanguages[g_list_sel].code;
                if (pressed & (kAccept | kCancel | kMenu)) g_list = false;
                pressed = 0;
            } else if (g_sel == kLanguage && (pressed & kAccept)) {
                g_list = true;
                g_list_sel = LanguageIndex();
                pressed = 0;
            }
            if (pressed & kUp) g_sel = (g_sel + kRows - 1) % kRows;
            if (pressed & kDown) g_sel = (g_sel + 1) % kRows;
            if (g_sel < kQuit || (pressed & ~kAccept)) g_armed &= !pressed;
            if (g_cheat_page) {
                // done above
            } else if (g_sel >= kQuit) {
                // A twice. Quit: the settings are saved and the window closes as from its close button
                if ((pressed & kAccept) && !std::exchange(g_armed, true)) pressed &= ~kAccept;
                if (pressed & kAccept) {
                    g_armed = false;
                    if (g_sel == kDefault) {
                        ResetLocked();
                    } else {
                        LOGI("recomp: quit from the settings menu");
                        CloseLocked();
                        app::Quit();
                    }
                    pressed = 0;
                }
            } else {
                if (pressed & kLeft) Change(g_sel, -1);
                if (pressed & (kRight | kAccept)) Change(g_sel, 1);
            }
            if (g_apply_at && now >= g_apply_at) {
                g_apply_at = 0;
                app::ApplyDisplay();
            }
            if (pressed & (kCancel | kMenu)) CloseLocked();
        }
    }
    p = {};
    p.connected = connected;
}

// each frame inside the ImGui frame
void Ui(double) {
    bool open, list, cheats;
    int sel, list_sel;
    {
        std::lock_guard lock(g_lock);
        open = g_open;
        cheats = g_cheat_page;
        sel = g_sel;
        list = g_list;
        list_sel = g_list_sel;
    }
    bool on_options = OnOptionsPage();
    if (!open && !on_options) return;

    ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    ImFont* font = g_font ? g_font : ImGui::GetFont();
    // the game's picture inside the window: 4:3 or 16:9, centred
    float w = io.DisplaySize.x, h = io.DisplaySize.y;
    float aspect = app::Widescreen() ? 16.0f / 9.0f : 4.0f / 3.0f;
    float vw = std::min(w, h * aspect), vh = vw / aspect;
    float x0 = (w - vw) / 2, y0 = (h - vh) / 2;
    float u = vh / 480.0f;  // one line of the console's picture

    const ImU32 kYellow = IM_COL32(236, 208, 24, 255), kWhite = IM_COL32(255, 255, 255, 255);
    const ImU32 kShadow = IM_COL32(0, 0, 0, 200), kBlue = IM_COL32(40, 110, 220, 235);
    auto text = [&](float x, float y, float size, ImU32 col, const char* s, float wrap = 0.0f) {
        dl->AddText(font, size, {x + size * 0.07f, y + size * 0.07f}, kShadow, s, nullptr, wrap);
        dl->AddText(font, size, {x, y}, col, s, nullptr, wrap);
    };

    if (!open) {
        // beside the game's own button legends at the bottom of the Options page
        // the game's 640 wide 2D layer sits in the middle of the picture; its Back legend starts at x 392, y 437
        const float kLegendsLeft = 378, kLegendsY = 436.5f;
        float size = 17 * u, gx = x0 + (vw - 640 * u) / 2;
        float cy = y0 + kLegendsY * u;
        // a button and what it opens, ending at that x; returns where it starts
        auto legend = [&](float right, const char* button, ImU32 fill, ImU32 ink, const char* what) {
            float cx = right - font->CalcTextSizeA(size, FLT_MAX, 0, what).x - 15 * u;
            dl->AddCircleFilled({cx, cy}, 10.5f * u, IM_COL32(20, 20, 20, 255), 24);
            dl->AddCircleFilled({cx, cy}, 9 * u, fill, 24);
            ImVec2 bs = font->CalcTextSizeA(size, FLT_MAX, 0, button);
            dl->AddText(font, size, {cx - bs.x / 2, cy - bs.y / 2}, ink, button);
            text(cx + 15 * u, cy - size * 0.6f, size, kWhite, what);
            return cx - 10.5f * u;
        };
        float left = legend(gx + kLegendsLeft * u, "Y", IM_COL32(232, 190, 20, 255), IM_COL32(40, 30, 0, 255),
                            "Recomp Settings");
        legend(left - 12 * u, "X", IM_COL32(40, 90, 220, 255), kWhite, "Cheat Codes");
        return;
    }

    dl->AddRectFilled({0, 0}, {w, h}, IM_COL32(0, 8, 40, 170));
    float pw = std::min(vw * 0.9f, 560 * u), px = x0 + (vw - pw) / 2, py = y0 + 40 * u, ph = 400 * u;
    dl->AddRectFilled({px, py}, {px + pw, py + ph}, IM_COL32(8, 30, 110, 235), 14 * u);
    dl->AddRect({px, py}, {px + pw, py + ph}, IM_COL32(90, 170, 255, 255), 14 * u, 0, 2.5f * u);
    text(px + 22 * u, py + 12 * u, 30 * u, kWhite, cheats ? "Cheat Codes" : "Recomp Settings");

    float row_h = 24 * u, ry = py + 58 * u, size = 18 * u, language_y = 0;
    for (int i = 0; i < (cheats ? int(kCheats) : int(kRows)); i++, ry += row_h) {
        bool cur = i == sel;
        if (!cheats && i == kLanguage) language_y = ry;
        ImVec2 a{px + 16 * u, ry}, b{px + pw - 16 * u, ry + row_h - 5 * u};
        dl->AddRectFilled(a, b, cur ? kYellow : kBlue, 7 * u);
        ImU32 col = cur ? IM_COL32(20, 20, 20, 255) : kWhite;
        float ty = ry + (row_h - 5 * u - size) / 2 - size * 0.08f;
        dl->AddText(font, size, {a.x + 12 * u, ty}, col, cheats ? kCheatNames[i] : kRowNames[i]);
        std::string v = cheats ? (g_cheats[i] ? "On" : "Off") : Value(i);
        if (cur && (cheats || i < kQuit)) v = "<  " + v + "  >";
        ImVec2 vs = font->CalcTextSizeA(size, FLT_MAX, 0, v.c_str());
        dl->AddText(font, size, {b.x - 12 * u - vs.x, ty}, col, v.c_str());
    }
    text(px + 22 * u, ry + 8 * u, 15 * u, IM_COL32(200, 225, 255, 255), cheats ? kCheatHelp[sel] : kRowHelp[sel], pw - 44 * u);
    text(px + 22 * u, py + ph - 30 * u, 15 * u, kWhite,
         cheats ? "Up/Down: select     A: turn on or off     B: back"
                : "Up/Down: select     Left/Right: change     A: choose     B: back");

    if (list) {
        // the list drops from the Language row's value, kept inside the panel
        float lw = 250 * u, lh = kLanguageCount * 21 * u + 10 * u, lx = px + pw - 16 * u - lw;
        float ly = std::min(language_y + row_h - 5 * u, py + ph - 8 * u - lh);
        dl->AddRectFilled({lx, ly}, {lx + lw, ly + lh}, IM_COL32(4, 16, 64, 250), 7 * u);
        dl->AddRect({lx, ly}, {lx + lw, ly + lh}, IM_COL32(90, 170, 255, 255), 7 * u, 0, 2 * u);
        float iy = ly + 5 * u, isize = 16 * u;
        for (int i = 0; i < kLanguageCount; i++, iy += 21 * u) {
            bool cur = i == list_sel;
            if (cur) dl->AddRectFilled({lx + 5 * u, iy}, {lx + lw - 5 * u, iy + 20 * u}, kYellow, 5 * u);
            ImU32 col = cur ? IM_COL32(20, 20, 20, 255)
                            : GameHas(app::kLanguages[i]) ? kWhite : IM_COL32(150, 170, 210, 255);
            dl->AddText(font, isize, {lx + 13 * u, iy + 1.5f * u}, col, LanguageLabel(i).c_str());
        }
    }
}

}  // namespace recomp
