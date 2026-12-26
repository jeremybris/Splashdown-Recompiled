#include "app/app.h"
#include "cheats.h"
#include "core/input.h"

namespace keyboard {
void Window(void* hwnd);
void Pad(int port, input::Pad& pad);
}  // namespace keyboard

namespace recomp {
extern bool g_skip_intros;
void Window(void* hwnd);
void Pad(int port, input::Pad& pad);
void Ui(double fps);
}  // namespace recomp

namespace {
void WindowUp(void* hwnd) {
    keyboard::Window(hwnd);
    recomp::Window(hwnd);
}
// the keyboard and scripted input join controller 1, then the Recomp Settings menu takes the pad while it is open
void PolledPad(int port, input::Pad& pad) {
    keyboard::Pad(port, pad);
    recomp::Pad(port, pad);
}
}  // namespace

// what the runtime asks of the game; strings must be set, hooks may stay null
const app::GameInfo app::kGame = {
    .title = L"Splashdown",               // window and splash
    .short_title = L"Splashdown",               // message boxes
    .name = L"Splashdown",                      // window classes, crash dumps, handover event
    .log = "splashdown",                      // log file prefix
    .settings = "settings.toml",          // settings file beside the exe
    .splash = L"splash",                  // optional splash.png or splash.bmp beside the exe
    .missing = L"Put the game in the assets folder: its disc image (.iso), or default.xbe with its folders beside it.",
    .images = {{"default.xbe", "Splashdown"}},  // each recompiled xbe and its exe, for title launches
    // game settings kept in the settings file
    .options = {{"skip_intros", &recomp::g_skip_intros, nullptr},
                {"cheat_all_stages", &recomp::g_cheats[recomp::kCheatAllStages], nullptr},
                {"cheat_all_characters", &recomp::g_cheats[recomp::kCheatAllCharacters], nullptr},
                {"cheat_all_wetsuits", &recomp::g_cheats[recomp::kCheatAllWetsuits], nullptr},
                {"cheat_all_endings", &recomp::g_cheats[recomp::kCheatAllEndings], nullptr},
                {"cheat_hard_tracks_normal_ai", &recomp::g_cheats[recomp::kCheatHardTracksNormalAi], nullptr},
                {"cheat_expert_ai", &recomp::g_cheats[recomp::kCheatExpertAi], nullptr},
                {"cheat_max_performance", &recomp::g_cheats[recomp::kCheatMaxPerformance], nullptr},
                {"cheat_no_knock_off", &recomp::g_cheats[recomp::kCheatNoKnockOff], nullptr},
                {"cheat_race_ufo", &recomp::g_cheats[recomp::kCheatUfo], nullptr},
                {"cheat_race_f18", &recomp::g_cheats[recomp::kCheatF18], nullptr},
                {"cheat_race_ghost", &recomp::g_cheats[recomp::kCheatGhost], nullptr}},
    .load = nullptr,                      // reads more from the settings file's toml::table
    .save = nullptr,                      // writes more into it
    .init = nullptr,                      // after the settings load, before the window and boot
    .loaded = nullptr,                    // image in memory, before its entry point runs
    .window = WindowUp,                    // the game window is up
    .message = nullptr,                   // window messages first; true takes one
    .ui = recomp::Ui,                     // ImGui drawing each frame
    .pad = PolledPad,                          // changes a polled pad
    .rumble = nullptr,                    // changes a rumble before it is set
};
