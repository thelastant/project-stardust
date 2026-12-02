#include "audio/sdl_output.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <format>
#include <thread>
#include <vector>

#include "core/log.h"

namespace sshd {
namespace {

// What the stream keeps queued at most: 40 ms, like the CoreAudio FIFO.
constexpr std::uint32_t kBufferFrames = 1920;
constexpr std::uint32_t kFrameBytes = kAudioOutputChannels * sizeof(float);

bool ensureAudioSubsystem(std::string& error) {
    if ((SDL_WasInit(SDL_INIT_AUDIO) & SDL_INIT_AUDIO) != 0) return true;
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        error = std::format("SDL audio initialisation failed: {}", SDL_GetError());
        return false;
    }
    return true;
}

class SdlAudioStream final : public RenderStream {
public:
    static std::unique_ptr<RenderStream> open(std::string& error) {
        if (!ensureAudioSubsystem(error)) return nullptr;
        SDL_AudioSpec spec{};
        spec.format = SDL_AUDIO_F32;
        spec.channels = static_cast<int>(kAudioOutputChannels);
        spec.freq = static_cast<int>(kAudioSampleRate);
        SDL_AudioStream* stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
        if (stream == nullptr) {
            error = std::format("no render device: {}", SDL_GetError());
            return nullptr;
        }
        // The sound server takes a while (about 200 ms with PipeWire) before it pulls the first data. The
        // stream is started here on a little silence and open() returns once that is being consumed: the
        // audio engine produces nothing until open() returns, whereas blocks produced while the device is
        // not yet pulling would pile up in the ring and keep the latency high until the clock steers it
        // back, which takes over a minute.
        {
            std::vector<float> silence(std::size_t{kAudioBlockFrames} * kAudioOutputChannels, 0.0f);
            SDL_PutAudioStreamData(stream, silence.data(), static_cast<int>(silence.size() * sizeof(float)));
            SDL_ResumeAudioStreamDevice(stream);
            const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(1);
            while (SDL_GetAudioStreamQueued(stream) > 0 && std::chrono::steady_clock::now() < until) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            SDL_ClearAudioStream(stream);
        }
        SDL_AudioSpec device_spec{};
        int device_frames = 0;
        SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(stream), &device_spec, &device_frames);
        const char* driver = SDL_GetCurrentAudioDriver();
        const char* device_name = SDL_GetAudioDeviceName(SDL_GetAudioStreamDevice(stream));
        std::string description =
                std::format("{} device \"{}\", {} Hz {} ch, device buffer {} frames", driver != nullptr ? driver : "?",
                            device_name != nullptr ? device_name : "default", device_spec.freq, device_spec.channels,
                            device_frames);
        return std::unique_ptr<RenderStream>(new SdlAudioStream(
                stream, static_cast<std::uint32_t>(std::max(device_frames, 0)), std::move(description)));
    }

    ~SdlAudioStream() override { SDL_DestroyAudioStream(stream_); }

    std::string description() const override { return description_; }
    std::uint32_t bufferFrames() const override { return kBufferFrames; }
    std::uint32_t periodFrames() const override { return period_frames_ != 0 ? period_frames_ : kAudioBlockFrames; }

    bool waitForBuffer(std::chrono::milliseconds timeout) override {
        // SDL has no "room" event; the queue is polled at a fraction of a block.
        const auto until = std::chrono::steady_clock::now() + timeout;
        for (;;) {
            std::uint32_t pending = 0;
            if (pendingFrames(pending) < 0) return false;
            if (pending + periodFrames() <= kBufferFrames) return true;
            if (std::chrono::steady_clock::now() >= until) return false;
            std::this_thread::sleep_for(std::chrono::microseconds(500));
        }
    }

    RenderStatus pendingFrames(std::uint32_t& frames) override {
        const int queued = SDL_GetAudioStreamQueued(stream_);
        if (queued < 0) {
            logOnceError();
            return -1;
        }
        frames = static_cast<std::uint32_t>(queued) / kFrameBytes;
        return 0;
    }

    RenderStatus write(std::span<const float> samples) override {
        if (!SDL_PutAudioStreamData(stream_, samples.data(), static_cast<int>(samples.size_bytes()))) {
            logOnceError();
            return -1;
        }
        return 0;
    }

    RenderStatus start() override {
        if (!SDL_ResumeAudioStreamDevice(stream_)) {
            logOnceError();
            return -1;
        }
        return 0;
    }

private:
    SdlAudioStream(SDL_AudioStream* stream, std::uint32_t period_frames, std::string description)
        : stream_(stream),
          period_frames_(std::min(period_frames, kBufferFrames / 2)),
          description_(std::move(description)) {}

    void logOnceError() {
        if (logged_) return;
        logged_ = true;
        logWarn("sshd: audio: sdl: {}", SDL_GetError());
    }

    SDL_AudioStream* stream_;
    std::uint32_t period_frames_;
    std::string description_;
    bool logged_ = false;
};

}  // namespace

RenderStreamFactory makeSdlAudioStreamFactory() {
    return [](std::string& error) -> std::unique_ptr<RenderStream> { return SdlAudioStream::open(error); };
}

std::unique_ptr<AudioOutput> makeSdlAudioOutput() {
    // Connecting to the sound server is slow (tens of ms); done here, before the engine starts producing,
    // so the blocks made while the device thread opens its stream do not pile up past the high-water mark.
    std::string error;
    if (!ensureAudioSubsystem(error)) logWarn("sshd: audio: sdl: {}", error);
    StreamOutputOptions options;
    options.name = "sdl";
    options.status_text = [](RenderStatus status) {
        return status < 0 ? std::string("SDL error") : std::to_string(status);
    };
    return makeStreamOutput(makeSdlAudioStreamFactory(), std::move(options));
}

std::expected<std::vector<RenderDeviceInfo>, std::string> listRenderDevices() {
    std::string error;
    if (!ensureAudioSubsystem(error)) return std::unexpected(error);
    int count = 0;
    SDL_AudioDeviceID* ids = SDL_GetAudioPlaybackDevices(&count);
    if (ids == nullptr) return std::unexpected(std::format("SDL_GetAudioPlaybackDevices failed: {}", SDL_GetError()));
    std::vector<RenderDeviceInfo> out;
    for (int i = 0; i < count; i++) {
        RenderDeviceInfo info;
        const char* name = SDL_GetAudioDeviceName(ids[i]);
        info.name = name != nullptr ? name : "";
        SDL_AudioSpec spec{};
        int frames = 0;
        if (SDL_GetAudioDeviceFormat(ids[i], &spec, &frames)) {
            info.mix_rate = static_cast<std::uint32_t>(spec.freq);
            info.mix_channels = static_cast<std::uint32_t>(spec.channels);
            info.mix_bits = SDL_AUDIO_BITSIZE(spec.format);
            info.mix_float = SDL_AUDIO_ISFLOAT(spec.format);
            if (spec.freq > 0) info.default_period_ms = 1000.0 * frames / spec.freq;
        }
        out.push_back(std::move(info));
    }
    SDL_free(ids);
    if (!out.empty()) out.front().is_default = true;
    return out;
}

}  // namespace sshd
