// SDL3 gamepads as a GamepadBackend (Linux). The header holds no SDL types.
#pragma once

#include <expected>
#include <memory>
#include <string>

#include "input/gamepad_backend.h"

namespace sshd {

std::expected<std::shared_ptr<GamepadBackend>, std::string> makeSdlGamepadBackend();

// The Steam environment variables and the process id; the overlay is never reported as loaded.
SteamContext detectSteamContext();

// Whether the game window has keyboard focus (always true without a window).
bool processOwnsForegroundWindow();

}  // namespace sshd
