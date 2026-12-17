// the settings file beside the exe
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <sstream>

#include <toml++/toml.hpp>

#include "app/app.h"
#include "audio/audio.h"
#include "core/log.h"
#include "gpu/backend.h"

namespace app {

namespace {

const char* kModes[] = {"fullscreen", "borderless", "windowed"};
// by Renderer
const char* kRenderers[] = {"d3d11", "d3d12", "vulkan"};

// settings files before the renderer key had direct3d = 11 or 12
Renderer ParseRenderer(const toml::table& t, Renderer fallback) {
    std::string name = t["renderer"].value_or(std::string());
    for (uint32_t i = 0; i < std::size(kRenderers); i++) {
        if (name == kRenderers[i]) return Renderer(i);
    }
    if (auto old = t["direct3d"].value<int64_t>()) return *old == 11 ? Renderer::D3D11 : Renderer::D3D12;
    return fallback;
}

std::filesystem::path File() { return DataDir() / kGame.settings; }

}  // namespace

// Wine and Proton run Vulkan natively and Direct3D through a translation layer
Renderer DefaultRenderer() {
#ifndef _WIN32
    return Renderer::Vulkan;
#else
    if (GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version")) return Renderer::Vulkan;
    return gpu::D3D12Supported() ? Renderer::D3D12 : Renderer::D3D11;
#endif
}

const char* SystemLanguage() {
    std::string code;
#ifdef _WIN32
    // the language Windows shows its own menus in
    switch (GetUserDefaultUILanguage() & 0x3FF) {
        case LANG_CHINESE: code = "zh"; break;
        case LANG_HINDI: code = "hi"; break;
        case LANG_SPANISH: code = "es"; break;
        case LANG_FRENCH: code = "fr"; break;
        case LANG_ARABIC: code = "ar"; break;
        case LANG_BENGALI: code = "bn"; break;
        case LANG_PORTUGUESE: code = "pt"; break;
        case LANG_RUSSIAN: code = "ru"; break;
        case LANG_URDU: code = "ur"; break;
        default: break;
    }
#else
    // fr_FR.UTF-8, or a list as fr:en in LANGUAGE
    for (const char* name : {"LANGUAGE", "LC_ALL", "LC_MESSAGES", "LANG"}) {
        const char* v = std::getenv(name);
        if (!v || !v[0] || !v[1]) continue;
        code.assign(v, 2);
        break;
    }
#endif
    for (const Language& l : kLanguages)
        if (code == l.code) return l.code;
    return kLanguages[0].code;
}

uint32_t XboxLanguage() {
    for (const Language& l : kLanguages)
        if (Get().language == l.code && l.xbox) return l.xbox;
    return 1;  // English
}

Settings& Get() {
    static Settings s;
    return s;
}

void Load() {
    Settings& s = Get();
    toml::table t;
    bool have = true;
    try {
        t = toml::parse_file(File().string());
    } catch (...) {
        have = false;
    }
    // the first start, and the first after an update that brought the setting, take the computer's language and keep
    // it in the file, so that the choice from then on is the player's
    std::string language = t["language"].value_or(std::string());
    for (const Language& l : kLanguages)
        if (language == l.code) s.language = l.code;
    bool first = s.language.empty();
    if (first) s.language = SystemLanguage();
    if (!have) {
        Save();
        return;
    }
    std::string mode = t["display_mode"].value_or(std::string(kModes[uint32_t(s.display_mode)]));
    for (uint32_t i = 0; i < 3; i++)
        if (mode == kModes[i]) s.display_mode = DisplayMode(i);
    s.width = t["width"].value_or(s.width);
    s.height = t["height"].value_or(s.height);
    s.render_percent = t["render_percent"].value_or(s.render_percent);
    s.aspect = std::min(t["aspect"].value_or(s.aspect), 2u);
    s.fps_cap = t["fps_cap"].value_or(s.fps_cap);
    s.vsync = t["vsync"].value_or(s.vsync);
    s.aniso = t["anisotropic_filtering"].value_or(s.aniso);
    s.renderer = ParseRenderer(t, s.renderer);
    s.custom_textures = t["custom_textures"].value_or(s.custom_textures);
    s.dump_textures = t["dump_textures"].value_or(s.dump_textures);
    s.texture_dump_format = std::min(t["texture_dump_format"].value_or(s.texture_dump_format), 1u);
    s.join_ip = t["join_ip"].value_or(s.join_ip);
    s.audio_output = std::min(t["audio_output"].value_or(s.audio_output), audio::kOutputMono);
    for (const Option& o : kGame.options) {
        if (o.flag) *o.flag = t[o.key].value_or(*o.flag);
        else *o.value = t[o.key].value_or(*o.value);
    }
    if (kGame.load) kGame.load(&t);
    audio::SetOutputMode(s.audio_output);
    if (first) Save();
}

namespace {

toml::table Table() {
    const Settings& s = Get();
    toml::table t{{"display_mode", kModes[uint32_t(s.display_mode)]},
                  {"width", int64_t(s.width)},
                  {"height", int64_t(s.height)},
                  {"render_percent", int64_t(s.render_percent)},
                  {"aspect", int64_t(s.aspect)},
                  {"fps_cap", int64_t(s.fps_cap)},
                  {"vsync", s.vsync},
                  {"anisotropic_filtering", int64_t(s.aniso)},
                  {"renderer", kRenderers[uint32_t(s.renderer)]},
                  {"custom_textures", s.custom_textures},
                  {"dump_textures", s.dump_textures},
                  {"texture_dump_format", int64_t(s.texture_dump_format)},
                  {"language", s.language},
                  {"join_ip", s.join_ip},
                  {"audio_output", int64_t(s.audio_output)}};
    for (const Option& o : kGame.options) {
        if (o.flag) t.insert(o.key, *o.flag);
        else t.insert(o.key, int64_t(*o.value));
    }
    if (kGame.save) kGame.save(&t);
    return t;
}

}  // namespace

// written beside the real file and renamed over it, so a crash mid save keeps the old settings
void Save() {
    std::filesystem::path tmp = File();
    tmp += ".tmp";
    std::ofstream f(tmp);
    // strings in double quotes, the form launchers that edit this file write and compare
    f << toml::toml_formatter{Table(), toml::toml_formatter::default_flags & ~toml::format_flags::allow_literal_strings}
      << "\n";
    f.close();
#ifdef _WIN32
    if (f) MoveFileExW(tmp.c_str(), File().c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
#else
    std::error_code ec;
    if (f) std::filesystem::rename(tmp, File(), ec);
#endif
}

void LogSettings() {
    std::ostringstream text;
    text << Table();
    std::istringstream lines(text.str());
    LOGR("Settings:");
    for (std::string line; std::getline(lines, line);)
        if (!line.empty()) LOGR("  %s", line.c_str());
}

#ifndef _WIN32
uintptr_t MonitorId();  // app/linux.cpp, with Desktop()
#else
static uintptr_t MonitorId() {
    return reinterpret_cast<uintptr_t>(MonitorFromWindow(static_cast<HWND>(Window()), MONITOR_DEFAULTTOPRIMARY));
}

Mode Desktop() {
    HMONITOR mon = MonitorFromWindow(static_cast<HWND>(Window()), MONITOR_DEFAULTTOPRIMARY);
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    if (GetMonitorInfoW(mon, &mi) && EnumDisplaySettingsW(mi.szDevice, ENUM_REGISTRY_SETTINGS, &dm))
        return {dm.dmPelsWidth, dm.dmPelsHeight};
    return {uint32_t(GetSystemMetrics(SM_CXSCREEN)), uint32_t(GetSystemMetrics(SM_CYSCREEN))};
}
#endif

Mode Output() {
    const Settings& s = Get();
    if (s.width && s.height) return {s.width, s.height};
    return Desktop();
}

// Output for every frame: the desktop mode lookup reads the registry, so it runs again only when the resolution
// setting or the window's monitor changes
Mode CachedOutput() {
    struct Key {
        uint32_t width;
        uint32_t height;
        uintptr_t monitor;
        bool operator==(const Key&) const = default;
    };
    static std::mutex lock;
    static Key key{};
    static Mode mode{};
    const Settings& s = Get();
    Key now{s.width, s.height, MonitorId()};
    std::lock_guard<std::mutex> guard(lock);
    if (!(now == key) || !mode.height) {
        key = now;
        mode = Output();
    }
    return mode;
}

// asked per frame and per HUD quad: CachedOutput costs a monitor lookup, the registry only on a change
bool Widescreen() {
    if (uint32_t a = Get().aspect) return a == 2;
    Mode m = CachedOutput();
    return m.width * 2 >= m.height * 3;  // 3:2 or wider
}

float RenderScale(uint32_t guest_height) {
    float h = CachedOutput().height * (Get().render_percent / 100.0f);
    return guest_height ? std::max(h / guest_height, 0.1f) : 1.0f;
}

}  // namespace app
