// controllers through SDL: Xbox, PlayStation and Switch pads read into the console controller's report
#include "core/input.h"

#include <algorithm>
#include <iterator>
#include <mutex>
#include <utility>

#include <SDL3/SDL.h>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <xinput.h>
#pragma comment(lib, "xinput.lib")
#endif

#include "app/app.h"
#include "core/log.h"

namespace input {

namespace {

// a controller takes the lowest free port when it is plugged in and keeps it until it is unplugged
std::mutex g_lock;
bool g_sdl = false;
SDL_Gamepad* g_pads[4] = {};

void AddPad(SDL_JoystickID id) {
    for (SDL_Gamepad* pad : g_pads)
        if (pad && SDL_GetGamepadID(pad) == id) return;
    SDL_Gamepad** slot = std::find(std::begin(g_pads), std::end(g_pads), nullptr);
    if (slot == std::end(g_pads)) return;
    *slot = SDL_OpenGamepad(id);
    const char* name = *slot ? SDL_GetGamepadName(*slot) : SDL_GetError();
    LOGI("input: controller %d %s: %s", int(slot - g_pads) + 1, *slot ? "plugged in" : "failed to open", name ? name : "");
}

void RemovePad(SDL_JoystickID id) {
    for (int i = 0; i < 4; i++) {
        if (!g_pads[i] || SDL_GetGamepadID(g_pads[i]) != id) continue;
        SDL_CloseGamepad(g_pads[i]);
        g_pads[i] = nullptr;
        LOGI("input: controller %d unplugged", i + 1);
    }
}

// once a millisecond at most, however many ports and threads read
void UpdatePads() {
    static uint64_t last = 0;
    uint64_t now = SDL_GetTicks();
    if (!g_sdl || now == last) return;
    last = now;
    SDL_Event e;
#ifdef _WIN32
    SDL_PumpEvents();
    constexpr uint32_t kFirst = SDL_EVENT_FIRST, kLast = SDL_EVENT_LAST;
#else
    // the window thread pumps and keeps the window's events (app/linux.cpp); the controllers' are taken here
    constexpr uint32_t kFirst = SDL_EVENT_JOYSTICK_AXIS_MOTION, kLast = SDL_EVENT_FINGER_DOWN - 1;
#endif
    while (SDL_PeepEvents(&e, 1, SDL_GETEVENT, kFirst, kLast) == 1) {
        if (e.type == SDL_EVENT_GAMEPAD_ADDED) AddPad(e.gdevice.which);
        else if (e.type == SDL_EVENT_GAMEPAD_REMOVED) RemovePad(e.gdevice.which);
    }
}

#ifdef _WIN32
// Windows' own controller interface, used while SDL has found no controller at all: a pad SDL's drivers miss still
// works, and one SDL does see is never read twice. An empty slot is asked again once a second, as asking is slow.
bool NoSdlPads() { return std::none_of(std::begin(g_pads), std::end(g_pads), [](SDL_Gamepad* p) { return p != nullptr; }); }

bool g_xinput[4] = {};
uint64_t g_xinput_asked[4] = {};

bool PollXInput(int port, Pad& p) {
    if (port < 0 || port > 3) return false;
    uint64_t now = GetTickCount64();
    if (!g_xinput[port] && g_xinput_asked[port] && now - g_xinput_asked[port] < 1000) return false;
    g_xinput_asked[port] = now ? now : 1;
    XINPUT_STATE st = {};
    bool on = XInputGetState(DWORD(port), &st) == ERROR_SUCCESS;
    if (on != g_xinput[port]) LOGI("input: controller %d %s (XInput)", port + 1, on ? "plugged in" : "unplugged");
    g_xinput[port] = on;
    if (!on) return false;
    const XINPUT_GAMEPAD& g = st.Gamepad;
    p.connected = true;
    p.buttons = g.wButtons & 0xFF;  // the d-pad, start, back and the stick clicks have the console's bits
    p.analog[0] = g.wButtons & XINPUT_GAMEPAD_A ? 0xFF : 0;
    p.analog[1] = g.wButtons & XINPUT_GAMEPAD_B ? 0xFF : 0;
    p.analog[2] = g.wButtons & XINPUT_GAMEPAD_X ? 0xFF : 0;
    p.analog[3] = g.wButtons & XINPUT_GAMEPAD_Y ? 0xFF : 0;
    p.analog[4] = g.wButtons & XINPUT_GAMEPAD_RIGHT_SHOULDER ? 0xFF : 0;  // black
    p.analog[5] = g.wButtons & XINPUT_GAMEPAD_LEFT_SHOULDER ? 0xFF : 0;   // white
    p.analog[6] = g.bLeftTrigger;
    p.analog[7] = g.bRightTrigger;
    p.lx = g.sThumbLX;
    p.ly = g.sThumbLY;
    p.rx = g.sThumbRX;
    p.ry = g.sThumbRY;
    return true;
}
#endif

}  // namespace

void Init() {
    if (g_sdl) return;  // started already for the game code window
    // WGI reads the triggers apart and HIDAPI takes PlayStation and Switch pads. Reads come from the guest's threads,
    // so SDL's own thread takes the device notices.
    SDL_SetHint(SDL_HINT_JOYSTICK_THREAD, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_WGI, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_RAWINPUT, "0");
    SDL_SetHint(SDL_HINT_XINPUT_ENABLED, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_DIRECTINPUT, "0");
    if (!SDL_Init(SDL_INIT_GAMEPAD)) {
        LOGE("input: SDL failed to start, no controllers: %s", SDL_GetError());
        return;
    }
    int v = SDL_GetVersion();
    LOGI("input: SDL %d.%d.%d", SDL_VERSIONNUM_MAJOR(v), SDL_VERSIONNUM_MINOR(v), SDL_VERSIONNUM_MICRO(v));
    std::lock_guard lock(g_lock);
    g_sdl = true;
    int count = 0;
    if (SDL_JoystickID* ids = SDL_GetGamepads(&count)) {
        for (int i = 0; i < count; i++) AddPad(ids[i]);
        SDL_free(ids);
    }
}

Pad Poll(int port) {
    Pad p;
    {
        std::lock_guard lock(g_lock);
        UpdatePads();
        if (SDL_Gamepad* pad = port >= 0 && port < 4 ? g_pads[port] : nullptr) {
            p.connected = true;
            constexpr SDL_GamepadButton kButtons[] = {
                SDL_GAMEPAD_BUTTON_DPAD_UP,   SDL_GAMEPAD_BUTTON_DPAD_DOWN,  SDL_GAMEPAD_BUTTON_DPAD_LEFT,
                SDL_GAMEPAD_BUTTON_DPAD_RIGHT, SDL_GAMEPAD_BUTTON_START,     SDL_GAMEPAD_BUTTON_BACK,
                SDL_GAMEPAD_BUTTON_LEFT_STICK, SDL_GAMEPAD_BUTTON_RIGHT_STICK};
            for (int i = 0; i < 8; i++) p.buttons |= uint16_t(SDL_GetGamepadButton(pad, kButtons[i]) << i);
            // A B X Y black white
            constexpr SDL_GamepadButton kAnalog[] = {SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST,
                                                     SDL_GAMEPAD_BUTTON_WEST,  SDL_GAMEPAD_BUTTON_NORTH,
                                                     SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER};
            for (int i = 0; i < 6; i++) p.analog[i] = SDL_GetGamepadButton(pad, kAnalog[i]) ? 0xFF : 0;
            auto axis = [&](SDL_GamepadAxis a) { return int(SDL_GetGamepadAxis(pad, a)); };
            // 0 to 32767 into 0 to 255
            p.analog[6] = uint8_t(std::max(axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER), 0) >> 7);
            p.analog[7] = uint8_t(std::max(axis(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER), 0) >> 7);
            // SDL's sticks have y down
            // not plain negation: -32768 has no positive
            p.lx = int16_t(axis(SDL_GAMEPAD_AXIS_LEFTX));
            p.ly = int16_t(-1 - axis(SDL_GAMEPAD_AXIS_LEFTY));
            p.rx = int16_t(axis(SDL_GAMEPAD_AXIS_RIGHTX));
            p.ry = int16_t(-1 - axis(SDL_GAMEPAD_AXIS_RIGHTY));
        }
#ifdef _WIN32
        else if (NoSdlPads()) PollXInput(port, p);
#endif
    }
    if (app::kGame.pad) app::kGame.pad(port, p);
    return p;
}

uint16_t HeldOnAnyController() {
    constexpr std::pair<SDL_GamepadButton, uint16_t> kFaceButtons[] = {
        {SDL_GAMEPAD_BUTTON_SOUTH, 0x1000}, {SDL_GAMEPAD_BUTTON_EAST, 0x2000},
        {SDL_GAMEPAD_BUTTON_WEST, 0x4000},  {SDL_GAMEPAD_BUTTON_NORTH, 0x8000}};
    std::lock_guard lock(g_lock);
    UpdatePads();
    uint16_t held = 0;
    for (SDL_Gamepad* pad : g_pads)
        for (auto [button, mask] : kFaceButtons)
            if (pad && SDL_GetGamepadButton(pad, button)) held |= mask;
    return held;
}

// the motors run until set again
void Rumble(int port, uint16_t left, uint16_t right) {
    if (app::kGame.rumble) app::kGame.rumble(port, left, right);
    std::lock_guard lock(g_lock);
    if (port < 0 || port > 3) return;
    bool done = g_pads[port] && SDL_RumbleGamepad(g_pads[port], left, right, 0);
#ifdef _WIN32
    // XInput is set as well: a pad whose SDL driver has no rumble (one SDL reads as a generic HID pad, say) still
    // has it there, and setting the same motors twice does no harm
    XINPUT_VIBRATION v = {left, right};
    if (XInputSetState(DWORD(port), &v) == ERROR_SUCCESS) done = true;
#endif
    static bool said[4] = {};
    if ((left || right) && !said[port]) {
        said[port] = true;
        LOGI("input: controller %d rumble %s", port + 1, done ? "works" : "is not available");
    }
}

}  // namespace input
