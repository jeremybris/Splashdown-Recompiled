// Linux: mixer output through SDL audio. The stream asks for frames as the device needs them; a 5.1 mix goes out as
// 5.1 when the default device has the speakers, else folded to stereo as the console does.
#include <atomic>
#include <chrono>
#include <future>
#include <memory>
#include <thread>
#include <vector>

#include <SDL3/SDL.h>

#include "audio/audio.h"
#include "core/log.h"

namespace audio {

namespace {

// the console's stereo downmix in the DOLBY image: centre and back pair at -3 dB, no sub
constexpr float kCentreFold = 0.707f;
constexpr float kBackFold = 0.707f;
constexpr uint32_t kFrames = kRate / 100;  // 10 ms, the block the mixer is asked for

std::atomic<bool> g_surround{false};
std::atomic<bool> g_mono{false};
std::atomic<uint32_t> g_mode{kOutputAuto};
std::atomic<bool> g_mode_changed{false};

struct Output {
    std::function<void(float*, uint32_t)> render;
    uint32_t channels = 2;  // the stream's: 2, or kChannels in the bins' order (SDL's 5.1 order is the same)
    std::vector<float> mix, out;
};

// SDL's audio thread: whole blocks, at least what the device is short of
void Feed(void* user, SDL_AudioStream* stream, int additional, int) {
    Output& o = *static_cast<Output*>(user);
    int frame_bytes = int(o.channels * sizeof(float));
    for (int need = additional; need > 0; need -= int(kFrames) * frame_bytes) {
        o.render(o.mix.data(), kFrames);
        const float* data = o.mix.data();
        if (o.channels == 2) {
            bool mono = g_mono;
            for (uint32_t i = 0; i < kFrames; i++) {
                const float* s = &o.mix[i * kChannels];
                float left = s[0] + kCentreFold * s[2] + kBackFold * s[4];
                float right = s[1] + kCentreFold * s[2] + kBackFold * s[5];
                if (mono) left = right = (left + right) * 0.5f;
                o.out[i * 2] = left;
                o.out[i * 2 + 1] = right;
            }
            data = o.out.data();
        }
        SDL_PutAudioStreamData(stream, data, int(kFrames) * frame_bytes);
    }
}

SDL_AudioStream* Open(Output& o) {
    SDL_AudioSpec device{};
    int device_channels = 2;
    if (SDL_GetAudioDeviceFormat(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &device, nullptr)) device_channels = device.channels;
    uint32_t mode = g_mode;
    g_surround = mode == kOutputSurround || (mode == kOutputAuto && device_channels >= int(kChannels));
    g_mono = mode == kOutputMono;
    // a 5.1 mix on a device without the speakers is folded to stereo
    o.channels = g_surround && device_channels >= int(kChannels) ? kChannels : 2;
    SDL_AudioSpec spec{SDL_AUDIO_F32, int(o.channels), int(kRate)};
    SDL_AudioStream* stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, Feed, &o);
    if (!stream) return nullptr;
    SDL_ResumeAudioStreamDevice(stream);
    const char* name = g_mono ? "mono" : g_surround ? "5.1" : "stereo";
    LOGR("audio: %s output, %d device channels (%s)", name, device_channels, SDL_GetCurrentAudioDriver());
    return stream;
}

}  // namespace

bool IsSurround() { return g_surround; }

bool IsMono() { return g_mono; }

void SetOutputMode(uint32_t mode) {
    if (g_mode.exchange(mode) != mode) g_mode_changed = true;
}

void StartOutput(std::function<void(float*, uint32_t)> render) {
    static Output o;
    o.render = std::move(render);
    o.mix.resize(kFrames * kChannels);
    o.out.resize(kFrames * 2);
    SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, "512");
    auto opened = std::make_shared<std::promise<void>>();
    std::future<void> known = opened->get_future();
    std::thread([opened] {
        SDL_AudioStream* stream = SDL_InitSubSystem(SDL_INIT_AUDIO) ? Open(o) : nullptr;
        if (!stream) LOGE("audio: no output device, no sound: %s", SDL_GetError());
        opened->set_value();
        auto start = std::chrono::steady_clock::now();
        for (uint64_t done = 0;;) {
            std::this_thread::sleep_for(std::chrono::milliseconds(stream ? 100 : 5));
            if (stream) {
                if (!g_mode_changed.exchange(false)) continue;
                SDL_DestroyAudioStream(stream);
                stream = Open(o);
                start = std::chrono::steady_clock::now();
                done = 0;
                continue;
            }
            // with no device the mix still runs at its rate, so the title's sounds play out and end
            auto due = std::chrono::steady_clock::now() - start;
            for (; done * std::chrono::milliseconds(10) < due; done++) o.render(o.mix.data(), kFrames);
            if (done % 100 == 0 && SDL_WasInit(SDL_INIT_AUDIO)) stream = Open(o);  // a device may have appeared
        }
    }).detach();
    // a sound server that does not answer must not hold the game up: it starts without, and is heard once open
    if (known.wait_for(std::chrono::seconds(3)) != std::future_status::ready)
        LOGR("audio: the output device is slow to open, starting without waiting for it");
}

}  // namespace audio
