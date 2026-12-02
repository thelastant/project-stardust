// The overlay's window-system seam on Linux. Mouse and keyboard reach ImGui through imgui_impl_sdl3,
// fed from the SDL events the window dispatches on the main thread; the overlay itself only reads F1 and
// Tab through the key the window decoded.

#include "overlay/overlay_platform.h"

#include <SDL3/SDL.h>

#include <functional>

#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include "overlay/imgui_context.h"

namespace sshd::overlay_platform {

namespace {

// True between a successful initBackend and shutdownBackend. Main thread only.
bool g_backend_active = false;

void runOnMain(const std::function<void()>& fn) {
    if (SDL_IsMainThread()) {
        fn();
        return;
    }
    SDL_RunOnMainThread([](void* user) { (*static_cast<const std::function<void()>*>(user))(); },
                        const_cast<std::function<void()>*>(&fn), true);
}

}  // namespace

float windowScale(void* native_window) {
    if (native_window == nullptr) return 1.0f;
    float scale = 1.0f;
    runOnMain([&] {
        const float factor = SDL_GetWindowPixelDensity(static_cast<SDL_Window*>(native_window));
        if (factor >= 1.0f) scale = factor;
    });
    return scale;
}

// SDL mouse coordinates are in window coordinates, like points on macOS.
bool usesPointCoordinates() { return true; }

bool initBackend(void* native_window) {
    bool started = false;
    runOnMain([&] {
        started = ImGui_ImplSDL3_InitForVulkan(static_cast<SDL_Window*>(native_window));
        g_backend_active = started;
    });
    return started;
}

void shutdownBackend(ImGuiContext* context) {
    runOnMain([&] {
        if (!g_backend_active) return;
        g_backend_active = false;
        ImGuiContextScope scope(context);
        ImGui_ImplSDL3_Shutdown();
    });
}

std::optional<KeyMessage> keyOf(const WindowMessage& message) {
    return message.kind == WindowEventKind::Key ? message.key : std::nullopt;
}

bool isFocusLoss(const WindowMessage& message) { return message.kind == WindowEventKind::FocusLost; }

bool isKeyDown(const WindowMessage& message) {
    return message.kind == WindowEventKind::Key && message.key.has_value() && message.key->down;
}

void forwardMessage(const WindowMessage& message, MessageRoute& route) {
    if (!g_backend_active || message.event == nullptr) return;
    const auto* event = static_cast<const SDL_Event*>(message.event);
    ImGui_ImplSDL3_ProcessEvent(event);
    // Mouse events that ImGui wants do not reach the game. Keys always go on: the pad has to see key-ups,
    // and the overlay withholds the key-downs through isKeyDown instead.
    switch (event->type) {
        case SDL_EVENT_MOUSE_MOTION:
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP:
        case SDL_EVENT_MOUSE_WHEEL:
            if (ImGui::GetIO().WantCaptureMouse) route.handled = true;
            break;
        default: break;
    }
}

}  // namespace sshd::overlay_platform
