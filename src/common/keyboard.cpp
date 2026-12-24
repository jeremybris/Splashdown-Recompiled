// Keyboard as controller 1, and a scripted controller for automated test runs.
//
// Keyboard (only while the game window has the focus; a real controller on port 1 is merged with it):
//   arrows        left stick and d-pad          Enter      Start         Backspace  Back
//   Z or Space    A (accelerate / select)       X or Esc   B (back)      A          X          S   Y
//   Q / W         left / right trigger          1 / 2      white / black
//   I J K L       right stick
//
// SPLASHDOWN_INPUT="12.0:start 14.5:a 16:down 16.5:a" in the environment presses each named button for 0.2 s (or at:button:seconds) at
// that many seconds after the first poll (names: up down left right start back a b x y lt rt white black).
// SPLASHDOWN_INPUT2 does the same for a second controller, which is connected while the variable is set.
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <SDL3/SDL.h>
#endif

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "core/input.h"

namespace {

#ifdef _WIN32
HWND g_window = nullptr;

bool Down(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }
bool Focused() { return g_window && GetForegroundWindow() == g_window; }
#else
// the same key names on SDL's scancodes, which the window thread keeps current
SDL_Window* g_window = nullptr;
constexpr int VK_UP = SDL_SCANCODE_UP, VK_DOWN = SDL_SCANCODE_DOWN, VK_LEFT = SDL_SCANCODE_LEFT, VK_RIGHT = SDL_SCANCODE_RIGHT;
constexpr int VK_RETURN = SDL_SCANCODE_RETURN, VK_BACK = SDL_SCANCODE_BACKSPACE, VK_SPACE = SDL_SCANCODE_SPACE;
constexpr int VK_ESCAPE = SDL_SCANCODE_ESCAPE;

bool Down(int key) {
    if (key >= 'A' && key <= 'Z') key = SDL_SCANCODE_A + (key - 'A');
    else if (key >= '1' && key <= '9') key = SDL_SCANCODE_1 + (key - '1');
    const bool* keys = SDL_GetKeyboardState(nullptr);
    return keys && keys[key];
}
bool Focused() { return g_window && (SDL_GetWindowFlags(g_window) & SDL_WINDOW_INPUT_FOCUS) != 0; }
#endif

enum Button { kUp, kDown, kLeft, kRight, kStart, kBack, kA, kB, kX, kY, kLt, kRt, kWhite, kBlack, kPadUp, kPadDown, kStickUp, kStickDown, kCount };
const char* const kNames[kCount] = {"up", "down", "left", "right", "start", "back", "a",
                                    "b",  "x",    "y",    "lt",    "rt",    "white", "black",
                                    "padup", "paddown", "stickup", "stickdown"};

void Press(input::Pad& p, int b) {
    switch (b) {
        case kUp: p.buttons |= 1; p.ly = 32767; break;
        case kDown: p.buttons |= 2; p.ly = -32768; break;
        case kLeft: p.buttons |= 4; p.lx = -32768; break;
        case kRight: p.buttons |= 8; p.lx = 32767; break;
        case kPadUp: p.buttons |= 1; break;
        case kPadDown: p.buttons |= 2; break;
        case kStickUp: p.ly = 32767; break;
        case kStickDown: p.ly = -32768; break;
        case kStart: p.buttons |= 0x10; break;
        case kBack: p.buttons |= 0x20; break;
        case kA: p.analog[0] = 0xFF; break;
        case kB: p.analog[1] = 0xFF; break;
        case kX: p.analog[2] = 0xFF; break;
        case kY: p.analog[3] = 0xFF; break;
        case kBlack: p.analog[4] = 0xFF; break;
        case kWhite: p.analog[5] = 0xFF; break;
        case kLt: p.analog[6] = 0xFF; break;
        case kRt: p.analog[7] = 0xFF; break;
    }
}

struct Step {
    double at;
    int button;
    double hold;
};

const std::vector<Step>& Script(int port) {
    static const auto read = [](const char* variable) {
        std::vector<Step> v;
        const char* s = std::getenv(variable);
        if (!s) return v;
        std::string text(s);
        size_t i = 0;
        while (i < text.size()) {
            size_t end = text.find(' ', i);
            if (end == std::string::npos) end = text.size();
            std::string item = text.substr(i, end - i);
            size_t colon = item.find(':');
            if (colon != std::string::npos) {
                std::string name = item.substr(colon + 1);
                double hold = 0.2;
                size_t second = name.find(':');  // at:button:seconds holds it that long
                if (second != std::string::npos) {
                    hold = std::atof(name.c_str() + second + 1);
                    name.resize(second);
                }
                for (int b = 0; b < kCount; b++)
                    if (name == kNames[b]) v.push_back({std::atof(item.c_str()), b, hold});
            }
            i = end + 1;
        }
        return v;
    };
    static const std::vector<Step> steps[2] = {read("SPLASHDOWN_INPUT"), read("SPLASHDOWN_INPUT2")};
    return steps[port];
}

}  // namespace

namespace keyboard {

void Window(void* hwnd) { g_window = static_cast<decltype(g_window)>(hwnd); }

void Pad(int port, input::Pad& p) {
    if (port > 1) return;
    // a controller is always present on port 1: the keyboard
    if (port == 0 || !Script(port).empty()) p.connected = true;

    if (!Script(port).empty()) {
        using clock = std::chrono::steady_clock;
        static const clock::time_point start = clock::now();
        double t = std::chrono::duration<double>(clock::now() - start).count();
        for (const Step& s : Script(port))
            if (t >= s.at && t < s.at + s.hold) Press(p, s.button);
    }

    if (port != 0 || !Focused()) return;
    constexpr struct {
        int vk, button;
    } kKeys[] = {{VK_UP, kUp},       {VK_DOWN, kDown},  {VK_LEFT, kLeft}, {VK_RIGHT, kRight}, {VK_RETURN, kStart},
                 {VK_BACK, kBack},   {'Z', kA},         {VK_SPACE, kA},   {'X', kB},          {VK_ESCAPE, kB},
                 {'A', kX},          {'S', kY},         {'Q', kLt},       {'W', kRt},         {'1', kWhite},
                 {'2', kBlack}};
    for (auto& k : kKeys)
        if (Down(k.vk)) Press(p, k.button);
    if (Down('J')) p.rx = -32768;
    if (Down('L')) p.rx = 32767;
    if (Down('I')) p.ry = 32767;
    if (Down('K')) p.ry = -32768;
}

}  // namespace keyboard
