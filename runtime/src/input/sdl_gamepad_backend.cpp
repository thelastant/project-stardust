#include "input/sdl_gamepad_backend.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <format>
#include <mutex>
#include <unordered_map>

#include <unistd.h>

namespace sshd {
namespace {

float axis(SDL_Gamepad* pad, SDL_GamepadAxis which) {
    const float value = static_cast<float>(SDL_GetGamepadAxis(pad, which));
    return std::clamp(value / 32767.0f, -1.0f, 1.0f);
}

class SdlGamepadBackend final : public GamepadBackend {
public:
    ~SdlGamepadBackend() override {
        std::lock_guard lock(mutex_);
        for (auto& [id, pad] : open_) SDL_CloseGamepad(pad);
    }

    std::string description() const override {
        const char* driver = SDL_GetCurrentVideoDriver();
        return std::format("SDL {}.{}.{} gamepads{}", SDL_VERSIONNUM_MAJOR(SDL_GetVersion()),
                           SDL_VERSIONNUM_MINOR(SDL_GetVersion()), SDL_VERSIONNUM_MICRO(SDL_GetVersion()),
                           driver != nullptr ? std::format(" (video {})", driver) : std::string());
    }

    std::uint64_t deviceGeneration() const override {
        const_cast<SdlGamepadBackend*>(this)->refresh();
        return generation_.load(std::memory_order_relaxed);
    }

    std::vector<GamepadDeviceInfo> devices() override {
        refresh();
        std::lock_guard lock(mutex_);
        std::vector<GamepadDeviceInfo> out;
        for (const SDL_JoystickID id : order_) {
            GamepadDeviceInfo info;
            info.id = id;
            info.vendor_id = SDL_GetGamepadVendorForID(id);
            info.product_id = SDL_GetGamepadProductForID(id);
            info.kinds = kGamepadKindGamepad;
            const char* path = SDL_GetGamepadPathForID(id);
            info.pnp_path = path != nullptr ? path : "";
            const char* name = SDL_GetGamepadNameForID(id);
            info.display_name = name != nullptr ? name : "";
            if (auto it = open_.find(id); it != open_.end()) {
                const SDL_PropertiesID props = SDL_GetGamepadProperties(it->second);
                info.rumble = SDL_GetBooleanProperty(props, SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN, false);
            }
            out.push_back(std::move(info));
        }
        return out;
    }

    std::optional<GamepadReading> read(std::uint64_t id) override {
        // Without a window nothing else pumps SDL; with one this only adds a cheap extra poll.
        SDL_UpdateGamepads();
        std::lock_guard lock(mutex_);
        const auto it = open_.find(static_cast<SDL_JoystickID>(id));
        if (it == open_.end() || !SDL_GamepadConnected(it->second)) return std::nullopt;
        SDL_Gamepad* pad = it->second;
        GamepadReading r;
        const auto set = [&](GamepadButton button, SDL_GamepadButton sdl) {
            if (SDL_GetGamepadButton(pad, sdl)) r.buttons |= gamepadButtonBit(button);
        };
        set(GamepadButton::Menu, SDL_GAMEPAD_BUTTON_START);
        set(GamepadButton::View, SDL_GAMEPAD_BUTTON_BACK);
        set(GamepadButton::A, SDL_GAMEPAD_BUTTON_SOUTH);
        set(GamepadButton::B, SDL_GAMEPAD_BUTTON_EAST);
        set(GamepadButton::X, SDL_GAMEPAD_BUTTON_WEST);
        set(GamepadButton::Y, SDL_GAMEPAD_BUTTON_NORTH);
        set(GamepadButton::DPadUp, SDL_GAMEPAD_BUTTON_DPAD_UP);
        set(GamepadButton::DPadDown, SDL_GAMEPAD_BUTTON_DPAD_DOWN);
        set(GamepadButton::DPadLeft, SDL_GAMEPAD_BUTTON_DPAD_LEFT);
        set(GamepadButton::DPadRight, SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
        set(GamepadButton::LeftShoulder, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);
        set(GamepadButton::RightShoulder, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
        set(GamepadButton::LeftThumbstick, SDL_GAMEPAD_BUTTON_LEFT_STICK);
        set(GamepadButton::RightThumbstick, SDL_GAMEPAD_BUTTON_RIGHT_STICK);
        r.left_trigger = std::max(0.0f, axis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER));
        r.right_trigger = std::max(0.0f, axis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER));
        // SDL's y axes grow downwards; the reading has +y up.
        r.left_x = axis(pad, SDL_GAMEPAD_AXIS_LEFTX);
        r.left_y = -axis(pad, SDL_GAMEPAD_AXIS_LEFTY);
        r.right_x = axis(pad, SDL_GAMEPAD_AXIS_RIGHTX);
        r.right_y = -axis(pad, SDL_GAMEPAD_AXIS_RIGHTY);
        return r;
    }

    void setRumble(std::uint64_t id, const GamepadRumble& rumble) override {
        std::lock_guard lock(mutex_);
        const auto it = open_.find(static_cast<SDL_JoystickID>(id));
        if (it == open_.end()) return;
        const auto strength = [](float v) { return static_cast<Uint16>(std::clamp(v, 0.0f, 1.0f) * 65535.0f); };
        // Renewed on every change; a long duration so a held strength does not lapse.
        SDL_RumbleGamepad(it->second, strength(rumble.low_frequency), strength(rumble.high_frequency), 5000);
    }

private:
    // Opens new gamepads, closes vanished ones, and bumps the generation on any change.
    void refresh() {
        int count = 0;
        SDL_JoystickID* ids = SDL_GetGamepads(&count);
        std::lock_guard lock(mutex_);
        bool changed = false;
        std::vector<SDL_JoystickID> now(ids, ids + std::max(count, 0));
        SDL_free(ids);
        for (auto it = open_.begin(); it != open_.end();) {
            if (std::find(now.begin(), now.end(), it->first) == now.end()) {
                SDL_CloseGamepad(it->second);
                order_.erase(std::remove(order_.begin(), order_.end(), it->first), order_.end());
                it = open_.erase(it);
                changed = true;
            } else {
                ++it;
            }
        }
        for (const SDL_JoystickID id : now) {
            if (open_.contains(id)) continue;
            SDL_Gamepad* pad = SDL_OpenGamepad(id);
            if (pad == nullptr) continue;
            open_.emplace(id, pad);
            order_.push_back(id);
            changed = true;
        }
        if (changed) generation_.fetch_add(1, std::memory_order_relaxed);
    }

    mutable std::mutex mutex_;
    std::unordered_map<SDL_JoystickID, SDL_Gamepad*> open_;
    std::vector<SDL_JoystickID> order_;  // arrival order
    std::atomic<std::uint64_t> generation_{0};
};

}  // namespace

std::expected<std::shared_ptr<GamepadBackend>, std::string> makeSdlGamepadBackend() {
    if ((SDL_WasInit(SDL_INIT_GAMEPAD) & SDL_INIT_GAMEPAD) == 0) {
        // Gamepads work while the window is in the background, like the other platforms' backends.
        SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
        if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {
            return std::unexpected(std::format("SDL gamepad initialisation failed: {}", SDL_GetError()));
        }
    }
    return std::make_shared<SdlGamepadBackend>();
}

SteamContext detectSteamContext() {
    SteamContext context;
    context.process_id = static_cast<std::uint32_t>(getpid());
    for (const std::string_view name : kSteamEnvVars) {
        const std::string key(name);
        if (const char* value = std::getenv(key.c_str()); value != nullptr) context.env.emplace(key, value);
    }
    return context;
}

bool processOwnsForegroundWindow() {
    if ((SDL_WasInit(SDL_INIT_VIDEO) & SDL_INIT_VIDEO) == 0) return true;
    return SDL_GetKeyboardFocus() != nullptr;
}

}  // namespace sshd
