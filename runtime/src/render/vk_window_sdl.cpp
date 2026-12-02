// SDL3 window with a Vulkan surface, and the host event loop (Linux). SDL video may only be used on the
// process main thread, so every SDL window call below runs there (SDL_RunOnMainThread from other threads);
// the size and the minimized state are published in atomics for the thread that owns the renderer.

#include "render/vk_window.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <exception>
#include <format>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>

#include "core/log.h"
#include "core/threads.h"

namespace sshd {
namespace {

constexpr char kWindowTitle[] = "Super Stardust HD";

// SDL_Scancode (USB HID usage) to PC/AT set 1 make code; 0xE000 | code for extended keys, 0 for none.
std::uint32_t set1FromSdl(SDL_Scancode sc) {
    switch (sc) {
        case SDL_SCANCODE_ESCAPE: return 0x01;
        case SDL_SCANCODE_1: return 0x02;
        case SDL_SCANCODE_2: return 0x03;
        case SDL_SCANCODE_3: return 0x04;
        case SDL_SCANCODE_4: return 0x05;
        case SDL_SCANCODE_5: return 0x06;
        case SDL_SCANCODE_6: return 0x07;
        case SDL_SCANCODE_7: return 0x08;
        case SDL_SCANCODE_8: return 0x09;
        case SDL_SCANCODE_9: return 0x0A;
        case SDL_SCANCODE_0: return 0x0B;
        case SDL_SCANCODE_MINUS: return 0x0C;
        case SDL_SCANCODE_EQUALS: return 0x0D;
        case SDL_SCANCODE_BACKSPACE: return 0x0E;
        case SDL_SCANCODE_TAB: return 0x0F;
        case SDL_SCANCODE_Q: return 0x10;
        case SDL_SCANCODE_W: return 0x11;
        case SDL_SCANCODE_E: return 0x12;
        case SDL_SCANCODE_R: return 0x13;
        case SDL_SCANCODE_T: return 0x14;
        case SDL_SCANCODE_Y: return 0x15;
        case SDL_SCANCODE_U: return 0x16;
        case SDL_SCANCODE_I: return 0x17;
        case SDL_SCANCODE_O: return 0x18;
        case SDL_SCANCODE_P: return 0x19;
        case SDL_SCANCODE_LEFTBRACKET: return 0x1A;
        case SDL_SCANCODE_RIGHTBRACKET: return 0x1B;
        case SDL_SCANCODE_RETURN: return 0x1C;
        case SDL_SCANCODE_LCTRL: return 0x1D;
        case SDL_SCANCODE_A: return 0x1E;
        case SDL_SCANCODE_S: return 0x1F;
        case SDL_SCANCODE_D: return 0x20;
        case SDL_SCANCODE_F: return 0x21;
        case SDL_SCANCODE_G: return 0x22;
        case SDL_SCANCODE_H: return 0x23;
        case SDL_SCANCODE_J: return 0x24;
        case SDL_SCANCODE_K: return 0x25;
        case SDL_SCANCODE_L: return 0x26;
        case SDL_SCANCODE_SEMICOLON: return 0x27;
        case SDL_SCANCODE_APOSTROPHE: return 0x28;
        case SDL_SCANCODE_GRAVE: return 0x29;
        case SDL_SCANCODE_LSHIFT: return 0x2A;
        case SDL_SCANCODE_BACKSLASH: return 0x2B;
        case SDL_SCANCODE_Z: return 0x2C;
        case SDL_SCANCODE_X: return 0x2D;
        case SDL_SCANCODE_C: return 0x2E;
        case SDL_SCANCODE_V: return 0x2F;
        case SDL_SCANCODE_B: return 0x30;
        case SDL_SCANCODE_N: return 0x31;
        case SDL_SCANCODE_M: return 0x32;
        case SDL_SCANCODE_COMMA: return 0x33;
        case SDL_SCANCODE_PERIOD: return 0x34;
        case SDL_SCANCODE_SLASH: return 0x35;
        case SDL_SCANCODE_RSHIFT: return 0x36;
        case SDL_SCANCODE_KP_MULTIPLY: return 0x37;
        case SDL_SCANCODE_LALT: return 0x38;
        case SDL_SCANCODE_SPACE: return 0x39;
        case SDL_SCANCODE_CAPSLOCK: return 0x3A;
        case SDL_SCANCODE_F1: return 0x3B;
        case SDL_SCANCODE_F2: return 0x3C;
        case SDL_SCANCODE_F3: return 0x3D;
        case SDL_SCANCODE_F4: return 0x3E;
        case SDL_SCANCODE_F5: return 0x3F;
        case SDL_SCANCODE_F6: return 0x40;
        case SDL_SCANCODE_F7: return 0x41;
        case SDL_SCANCODE_F8: return 0x42;
        case SDL_SCANCODE_F9: return 0x43;
        case SDL_SCANCODE_F10: return 0x44;
        case SDL_SCANCODE_NUMLOCKCLEAR: return 0x45;
        case SDL_SCANCODE_SCROLLLOCK: return 0x46;
        case SDL_SCANCODE_KP_7: return 0x47;
        case SDL_SCANCODE_KP_8: return 0x48;
        case SDL_SCANCODE_KP_9: return 0x49;
        case SDL_SCANCODE_KP_MINUS: return 0x4A;
        case SDL_SCANCODE_KP_4: return 0x4B;
        case SDL_SCANCODE_KP_5: return 0x4C;
        case SDL_SCANCODE_KP_6: return 0x4D;
        case SDL_SCANCODE_KP_PLUS: return 0x4E;
        case SDL_SCANCODE_KP_1: return 0x4F;
        case SDL_SCANCODE_KP_2: return 0x50;
        case SDL_SCANCODE_KP_3: return 0x51;
        case SDL_SCANCODE_KP_0: return 0x52;
        case SDL_SCANCODE_KP_PERIOD: return 0x53;
        case SDL_SCANCODE_NONUSBACKSLASH: return 0x56;
        case SDL_SCANCODE_F11: return 0x57;
        case SDL_SCANCODE_F12: return 0x58;
        case SDL_SCANCODE_KP_ENTER: return 0xE01C;
        case SDL_SCANCODE_RCTRL: return 0xE01D;
        case SDL_SCANCODE_KP_DIVIDE: return 0xE035;
        case SDL_SCANCODE_PRINTSCREEN: return 0xE037;
        case SDL_SCANCODE_RALT: return 0xE038;
        case SDL_SCANCODE_HOME: return 0xE047;
        case SDL_SCANCODE_UP: return 0xE048;
        case SDL_SCANCODE_PAGEUP: return 0xE049;
        case SDL_SCANCODE_LEFT: return 0xE04B;
        case SDL_SCANCODE_RIGHT: return 0xE04D;
        case SDL_SCANCODE_END: return 0xE04F;
        case SDL_SCANCODE_DOWN: return 0xE050;
        case SDL_SCANCODE_PAGEDOWN: return 0xE051;
        case SDL_SCANCODE_INSERT: return 0xE052;
        case SDL_SCANCODE_DELETE: return 0xE053;
        case SDL_SCANCODE_LGUI: return 0xE05B;
        case SDL_SCANCODE_RGUI: return 0xE05C;
        case SDL_SCANCODE_APPLICATION: return 0xE05D;
        default: return 0;
    }
}

// Main thread only.
bool g_video_ready = false;

// Initialises SDL video and the Vulkan library. Main thread only; the first successful call does the work.
bool ensureVideo(std::string& error) {
    if (g_video_ready) return true;
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
        error = std::format("SDL video initialisation failed: {}", SDL_GetError());
        return false;
    }
    if (!SDL_Vulkan_LoadLibrary(nullptr)) {
        error = std::format("SDL could not load Vulkan: {}", SDL_GetError());
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
        return false;
    }
    g_video_ready = true;
    return true;
}

// Runs `fn` on the main thread and waits for it.
void runOnMain(const std::function<void()>& fn) {
    if (SDL_IsMainThread()) {
        fn();
        return;
    }
    SDL_RunOnMainThread([](void* user) { (*static_cast<const std::function<void()>*>(user))(); },
                        const_cast<std::function<void()>*>(&fn), true);
}

// What the event loop calls into; implemented by Presenter::Window::Impl. Main thread only.
struct WindowEvents {
    virtual ~WindowEvents() = default;
    virtual SDL_WindowID id() const = 0;
    virtual void onEvent(const SDL_Event& event) = 0;
};

// The open window. Main thread only.
WindowEvents* g_open_window = nullptr;

void dispatchEvent(const SDL_Event& event) {
    if (g_open_window == nullptr) return;
    if (event.type == SDL_EVENT_QUIT) {
        g_open_window->onEvent(event);
        return;
    }
    if (SDL_GetWindowFromEvent(&event) != nullptr &&
        SDL_GetWindowID(SDL_GetWindowFromEvent(&event)) != g_open_window->id()) {
        return;
    }
    g_open_window->onEvent(event);
}

}  // namespace

std::vector<const char*> hostSurfaceExtensions(std::string& error) {
    std::vector<const char*> names;
    bool ok = false;
    runOnMain([&] {
        if (!ensureVideo(error)) return;
        Uint32 count = 0;
        const char* const* list = SDL_Vulkan_GetInstanceExtensions(&count);
        if (list == nullptr) {
            error = std::format("SDL_Vulkan_GetInstanceExtensions failed: {}", SDL_GetError());
            return;
        }
        names.assign(list, list + count);
        ok = true;
    });
    if (!ok) names.clear();
    return names;
}

class Presenter::Window::Impl final : public WindowEvents {
public:
    static std::unique_ptr<Impl> create(const PresenterOptions& options, std::string& error) {
        std::unique_ptr<Impl> window(new Impl(options));
        bool opened = false;
        runOnMain([&] { opened = window->open(error); });
        if (!opened) return nullptr;
        return window;
    }

    ~Impl() override {
        closing_.store(true);
        runOnMain([this] { close(); });
    }

    void* handle() const { return window_; }
    SDL_WindowID id() const override { return window_id_; }
    bool minimized() const {
        return width_.load(std::memory_order_relaxed) == 0 || height_.load(std::memory_order_relaxed) == 0;
    }
    VkExtent2D clientSize() const {
        return {width_.load(std::memory_order_relaxed), height_.load(std::memory_order_relaxed)};
    }
    WindowStatus status() const {
        WindowStatus status;
        status.preset = static_cast<WindowSizePreset>(preset_.load(std::memory_order_relaxed));
        status.client = {width_.load(std::memory_order_relaxed), height_.load(std::memory_order_relaxed)};
        status.available = {available_width_.load(std::memory_order_relaxed),
                            available_height_.load(std::memory_order_relaxed)};
        status.fullscreen = fullscreen_.load(std::memory_order_relaxed);
        status.refresh_hz = refresh_hz_.load(std::memory_order_relaxed);
        return status;
    }
    // Asynchronous: the renderer thread must not wait for the main thread.
    void requestSize(WindowSizePreset preset) {
        preset_.store(static_cast<std::uint8_t>(preset));
        auto* alive = new std::shared_ptr<Impl*>(alive_);
        SDL_RunOnMainThread(
                [](void* user) {
                    std::unique_ptr<std::shared_ptr<Impl*>> holder(static_cast<std::shared_ptr<Impl*>*>(user));
                    if (**holder != nullptr) (**holder)->applyPreset();
                },
                alive, false);
    }

    VkResult createSurface(const VkContext& context, VkSurfaceKHR* surface, std::string& error) const {
        bool ok = false;
        runOnMain([&] {
            ok = SDL_Vulkan_CreateSurface(window_, context.instance(), nullptr, surface);
            if (!ok) error = std::format("SDL_Vulkan_CreateSurface failed: {}", SDL_GetError());
        });
        return ok ? VK_SUCCESS : VK_ERROR_INITIALIZATION_FAILED;
    }

private:
    explicit Impl(const PresenterOptions& options)
        : on_close_(options.on_close),
          on_message_(options.on_message),
          on_key_(options.on_key),
          on_focus_lost_(options.on_focus_lost),
          on_fullscreen_changed_(options.on_fullscreen_changed),
          start_fullscreen_(options.fullscreen),
          preset_(static_cast<std::uint8_t>(options.window_size)) {}

    // Main thread.
    bool open(std::string& error) {
        if (!ensureVideo(error)) return false;
        const ClientSize wanted = presetClientSize(static_cast<WindowSizePreset>(preset_.load()));
        window_ = SDL_CreateWindow(
                kWindowTitle, static_cast<int>(wanted.width), static_cast<int>(wanted.height),
                SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN);
        if (window_ == nullptr) {
            error = std::format("SDL_CreateWindow failed: {}", SDL_GetError());
            return false;
        }
        window_id_ = SDL_GetWindowID(window_);
        // No text input: keys are game controls, so no input method opens.
        SDL_StopTextInput(window_);
        applyPreset();
        SDL_SetWindowPosition(window_, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
        g_open_window = this;
        SDL_ShowWindow(window_);
        SDL_RaiseWindow(window_);
        if (start_fullscreen_) {
            starting_fullscreen_ = true;
            SDL_SetWindowFullscreen(window_, true);
        }
        updateSurface();
        return true;
    }

    // Main thread.
    void close() {
        *alive_ = nullptr;
        if (g_open_window == this) g_open_window = nullptr;
        if (window_ == nullptr) return;
        SDL_DestroyWindow(window_);
        window_ = nullptr;
    }

    // Main thread. Sizes the client area for the current preset, fitted to the usable bounds of the display.
    void applyPreset() {
        if (window_ == nullptr) return;
        const SDL_WindowFlags flags = SDL_GetWindowFlags(window_);
        if (fullscreen_.load() || (flags & SDL_WINDOW_MINIMIZED) != 0) {
            preset_pending_ = true;
            return;
        }
        preset_pending_ = false;
        refreshScreen();
        const float scale = std::max(SDL_GetWindowDisplayScale(window_), 1.0f);
        const ClientSize available{available_width_.load(), available_height_.load()};
        ClientSize client = presetClientSize(static_cast<WindowSizePreset>(preset_.load()));
        if (available.width != 0 && available.height != 0) client = fitClientSize(client, available);
        // SDL sizes are in window coordinates; the preset is in pixels.
        SDL_SetWindowSize(window_, static_cast<int>(std::lround(client.width / scale)),
                          static_cast<int>(std::lround(client.height / scale)));
    }

    // Main thread. The usable client pixels and the refresh rate of the window's display.
    void refreshScreen() {
        const SDL_DisplayID display = SDL_GetDisplayForWindow(window_);
        if (display == 0) return;
        if (!fullscreen_.load()) {
            SDL_Rect usable{};
            if (SDL_GetDisplayUsableBounds(display, &usable)) {
                const float scale = std::max(SDL_GetWindowDisplayScale(window_), 1.0f);
                int top = 0, left = 0, bottom = 0, right = 0;
                SDL_GetWindowBordersSize(window_, &top, &left, &bottom, &right);
                available_width_.store(static_cast<std::uint32_t>(
                        std::max(0.0f, static_cast<float>(usable.w - left - right) * scale)));
                available_height_.store(static_cast<std::uint32_t>(
                        std::max(0.0f, static_cast<float>(usable.h - top - bottom) * scale)));
            }
        }
        const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(display);
        refresh_hz_.store(mode != nullptr && mode->refresh_rate > 0
                                  ? static_cast<std::uint32_t>(std::lround(mode->refresh_rate))
                                  : 0);
    }

    // Main thread. Publishes the drawable pixel size.
    void updateSurface() {
        if (window_ == nullptr) return;
        refreshScreen();
        int w = 0, h = 0;
        SDL_GetWindowSizeInPixels(window_, &w, &h);
        const bool hidden = w < 1 || h < 1 || (SDL_GetWindowFlags(window_) & SDL_WINDOW_MINIMIZED) != 0;
        width_.store(hidden ? 0 : static_cast<std::uint32_t>(w));
        height_.store(hidden ? 0 : static_cast<std::uint32_t>(h));
    }

    void deliver(const SDL_Event& event, WindowEventKind kind, std::optional<KeyMessage> key) {
        bool withhold_key = false;
        if (on_message_) {
            WindowMessage message;
            message.view = window_;
            message.event = const_cast<SDL_Event*>(&event);
            message.kind = kind;
            message.key = key;
            const MessageRoute route = on_message_(message);
            if (route.handled) return;
            withhold_key = route.withhold_key;
        }
        if (key && on_key_ && !withhold_key) on_key_(*key);
    }

    // Main thread.
    void onEvent(const SDL_Event& event) override {
        if (closing_.load()) return;
        switch (event.type) {
            case SDL_EVENT_QUIT:
            case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
                if (on_close_) on_close_();  // ends the process
                return;
            case SDL_EVENT_KEY_DOWN:
            case SDL_EVENT_KEY_UP: {
                // Alt+Enter and F11 toggle fullscreen, like the other platforms' system shortcuts.
                const bool down = event.type == SDL_EVENT_KEY_DOWN;
                if (down && !event.key.repeat &&
                    (event.key.scancode == SDL_SCANCODE_F11 ||
                     (event.key.scancode == SDL_SCANCODE_RETURN && (event.key.mod & SDL_KMOD_ALT) != 0))) {
                    SDL_SetWindowFullscreen(window_, !fullscreen_.load());
                    return;
                }
                const std::uint32_t code = set1FromSdl(event.key.scancode);
                std::optional<KeyMessage> key;
                if (code != 0) key = KeyMessage{code, down, down && event.key.repeat};
                deliver(event, key ? WindowEventKind::Key : WindowEventKind::Other, key);
                return;
            }
            case SDL_EVENT_WINDOW_FOCUS_GAINED: deliver(event, WindowEventKind::FocusGained, std::nullopt); return;
            case SDL_EVENT_WINDOW_FOCUS_LOST:
                deliver(event, WindowEventKind::FocusLost, std::nullopt);
                if (on_focus_lost_) on_focus_lost_();
                return;
            case SDL_EVENT_WINDOW_RESIZED:
            case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
            case SDL_EVENT_WINDOW_MINIMIZED:
            case SDL_EVENT_WINDOW_RESTORED:
            case SDL_EVENT_WINDOW_MAXIMIZED:
            case SDL_EVENT_WINDOW_SHOWN:
            case SDL_EVENT_WINDOW_HIDDEN:
            case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
            case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
                updateSurface();
                if (preset_pending_ && (SDL_GetWindowFlags(window_) & SDL_WINDOW_MINIMIZED) == 0 &&
                    !fullscreen_.load()) {
                    applyPreset();
                }
                return;
            case SDL_EVENT_WINDOW_ENTER_FULLSCREEN:
            case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN: {
                const bool fullscreen = event.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN;
                fullscreen_.store(fullscreen);
                updateSurface();
                if (!fullscreen && preset_pending_) applyPreset();
                if (starting_fullscreen_) {
                    starting_fullscreen_ = false;
                    return;
                }
                if (on_fullscreen_changed_) on_fullscreen_changed_(fullscreen);
                return;
            }
            default:
                // Mouse and other input for the overlay.
                deliver(event, WindowEventKind::Other, std::nullopt);
                return;
        }
    }

    std::function<void()> on_close_;
    std::function<MessageRoute(const WindowMessage&)> on_message_;
    std::function<void(const KeyMessage&)> on_key_;
    std::function<void()> on_focus_lost_;
    std::function<void(bool)> on_fullscreen_changed_;
    bool start_fullscreen_;
    SDL_Window* window_ = nullptr;
    SDL_WindowID window_id_ = 0;
    std::atomic<bool> closing_{false};
    std::atomic<std::uint32_t> width_{0};
    std::atomic<std::uint32_t> height_{0};
    std::atomic<std::uint8_t> preset_;
    std::atomic<std::uint32_t> available_width_{0};
    std::atomic<std::uint32_t> available_height_{0};
    std::atomic<bool> fullscreen_{false};
    std::atomic<std::uint32_t> refresh_hz_{0};
    const std::shared_ptr<Impl*> alive_ = std::make_shared<Impl*>(this);
    bool preset_pending_ = false;
    bool starting_fullscreen_ = false;
};

Presenter::Window::Window(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

Presenter::Window::~Window() = default;

std::unique_ptr<Presenter::Window> Presenter::Window::create(const PresenterOptions& options, std::string& error) {
    std::unique_ptr<Impl> impl = Impl::create(options, error);
    if (!impl) return nullptr;
    return std::unique_ptr<Window>(new Window(std::move(impl)));
}

void* Presenter::Window::nativeHandle() const { return impl_->handle(); }

bool Presenter::Window::minimized() const { return impl_->minimized(); }

VkExtent2D Presenter::Window::clientSize() const { return impl_->clientSize(); }

WindowStatus Presenter::Window::status() const { return impl_->status(); }

void Presenter::Window::requestSize(WindowSizePreset preset) { impl_->requestSize(preset); }

VkResult Presenter::Window::createSurface(const VkContext& context, VkSurfaceKHR* surface, std::string& error) const {
    return impl_->createSurface(context, surface, error);
}

void runWithHostEventLoop(std::function<void()> body, bool user_interface) {
    if (!SDL_IsMainThread()) throw std::logic_error("runWithHostEventLoop must be called on the main thread");

    if (!user_interface) {
        body();
        return;
    }
    // The window opens later, from the renderer thread; video is initialised here so that the main thread
    // owns it. A failure is reported again when a window is requested.
    {
        std::string error;
        if (!ensureVideo(error)) logWarn("sshd: window: {}; running without a user interface", error);
    }

    struct Shared {
        std::atomic<bool> done{false};
        std::exception_ptr error;
    };
    const auto shared = std::make_shared<Shared>();
    startHostThread(
            [shared, body = std::move(body)]() mutable {
                try {
                    auto run = std::move(body);
                    run();
                } catch (...) {
                    shared->error = std::current_exception();
                }
                shared->done.store(true);
                SDL_Event wake{};
                wake.type = SDL_EVENT_USER;
                SDL_PushEvent(&wake);
            },
            8u << 20);

    while (!shared->done.load()) {
        SDL_Event event;
        // The timeout also lets SDL_RunOnMainThread callbacks run.
        if (SDL_WaitEventTimeout(&event, 10)) {
            do {
                dispatchEvent(event);
            } while (SDL_PollEvent(&event));
        }
    }
    if (shared->error) std::rethrow_exception(shared->error);
}

void pumpHostEvents() {
    if (!SDL_IsMainThread() || !g_video_ready) return;
    SDL_Event event;
    while (SDL_PollEvent(&event)) dispatchEvent(event);
}

}  // namespace sshd
