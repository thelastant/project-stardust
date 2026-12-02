# Linux

An unofficial native Linux port. It uses the same generated code as the Windows and macOS builds, with
SDL3 for the window, sound and gamepads, OpenSSL for host crypto, and the distribution's FFmpeg and
shaderc.

## Requirements

clang and lld, CMake 3.29+, Ninja, Python 3.10+, and the development packages of SDL3, OpenSSL 3,
FFmpeg, shaderc and the Vulkan loader and headers. On Arch or Manjaro:

```sh
sudo pacman -S clang lld cmake ninja python sdl3 openssl ffmpeg shaderc vulkan-icd-loader vulkan-headers
```

## Inputs

The same inputs as on the other platforms; see [Getting your files](getting-files.md). The game
directory is the folder that holds `PS3_GAME`.

## Build

`tools/build.sh` (see [Building](building.md#toolsbuildsh)) defaults to the `linux-release` preset on
Linux. Paths may be relative to the current directory and may contain spaces; quote them.

```sh
tools/build.sh --eboot-elf "path/to/EBOOT.ELF" --pup "path/to/PS3UPDAT.PUP"
ninja -C build/linux-release sshd_inputs        # libsre and the system font from the PUP

python3 tools/ps3tool.py emit "path/to/EBOOT.ELF" --chunks 256 --out generated/ppu
python3 tools/ps3tool.py emit generated/inputs/libsre.reloc.elf --db config/libsre_functions.json \
    --symbol-prefix libsre --chunks 4 --out generated/ppu/libsre --max-unhandled 0
python3 tools/ps3tool.py spu-emit --eboot "path/to/EBOOT.ELF" --libsre generated/inputs/libsre.reloc.elf \
    --out generated/ppu/spu --max-unhandled 0

tools/build.sh --eboot-elf "path/to/EBOOT.ELF" --pup "path/to/PS3UPDAT.PUP" \
    --generated-dir generated/ppu --game-dir "path/to/game dir"
```

Plain `cmake --preset linux-release -D...` works as well; CMake makes relative `SSHD_*` paths absolute
against the directory it is run from.

## Play

```sh
cd build/linux-release/bin
./sshd_game                                  # sdl audio, keyboard + gamepad, from config.json
./sshd_game --audio none --pad keyboard      # without sound or gamepads
```

- **Fullscreen:** F11 or Alt+Enter, or `--fullscreen on`.
- **Sound:** `--audio sdl` (the default device of PipeWire, PulseAudio or ALSA).
- **Gamepads:** any controller SDL3 knows; buttons are mapped by position (see [Input](input.md)).

## Where data goes

Everything stays next to the build, so the folder is portable: saves and game data in
`build/linux-release/hdd/`, settings in `bin/config.json`, and the shader cache in `bin/cache/shaders/`
(the starter `config.json` sets `shader_cache`, as the packaged Windows build does). `--hdd-dir`,
`--shader-cache` and `--config` move them. Deleting or cleaning `build/linux-release` deletes the saves too.

## Differences from the other platforms

- **Thread priorities:** the audio and SPU threads ask for a negative nice value. Without
  `CAP_SYS_NICE` (or an `RLIMIT_NICE` allowance) Linux refuses; the log warns once and the threads run
  at normal priority. The two `spu_runtime` priority checks fail for the same reason.
- **Sound start-up:** the SDL output waits until the sound server pulls data before the audio engine
  starts, about 200 ms with PipeWire. The game prints a few `LIBAUDIO DROPOUT` lines during that time,
  once per boot.
- **RSX write watch:** a Windows-only optimisation (`SSHD_RSX_WRITE_WATCH`); textures are re-hashed
  as on macOS.
- **DLAA:** NVIDIA Streamline ships Windows binaries only, so `--aa-mode dlaa` is unavailable.
