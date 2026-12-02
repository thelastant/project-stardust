// SDL3 audio output (Linux): the default playback device through an SDL audio stream (PipeWire,
// PulseAudio or ALSA, whichever SDL picks). The header holds no SDL types.
#pragma once

#include <memory>

#include "audio/audio_output.h"
#include "audio/stream_output.h"

namespace sshd {

// float32 48 kHz stereo; SDL converts to the device's format. Status codes are 0 for success and -1
// for an SDL failure (its message goes to the log).
RenderStreamFactory makeSdlAudioStreamFactory();
std::unique_ptr<AudioOutput> makeSdlAudioOutput();

}  // namespace sshd
