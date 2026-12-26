# Splashdown (Xbox, USA) — static recompilation for Windows and Linux

<a href="https://recomplauncher.com"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>

A native Windows and Linux build of Splashdown (title ID 4947001B, XDK 4531) made with
[XboxXBERecomp](https://github.com/TGP482/XboxXBERecomp): the game's x86 code is translated to C++ and linked
against a runtime that replaces the Xbox kernel, Direct3D 8, DirectSound and input.

No game data is part of this project. `assets/` is your own disc image, extracted.

## Status

Verified by scripted runs (see `docs/progress/`):

- Boots through the intro video, logos, legal screen and title screen
- Menus: Arcade, course preview videos, racer select, loading screen
- Racing on Maui: track, water, rider, opponents, HUD, wake and spray, about 60 fps at 1280x960
- Throttle and steering respond; music and sound effects load and the audio device opens

Not yet checked: how the audio actually sounds, other courses and modes, finishing a race, save games,
a real controller, long sessions.

## Run

`play\Splashdown.exe` (it reads the game from `play\assets`, a link to `assets/`). `play\settings.toml` holds the
window size and renderer.

The Atari and Rainbow Studios logo videos, the legal screen, the intro movie and the "Featuring Music By" screen
are skipped, along with a 5 second minimum wait the game enforces while it loads the menus, so the game goes
straight to the main menu. Set `SPLASHDOWN_INTRO=1` in the environment to show them.

Recomp Settings: on the game's Options page press Y (S on the keyboard). The menu changes the display mode,
resolution, widescreen, render scale, VSync, FPS cap, texture filtering and whether the startup videos and screens are
skipped. Changes apply at once and are saved to `settings.toml`. Its last two rows are Quit Game, which closes the game, and Default, which puts the menu's settings back to those of a new install (press A twice for either). Widescreen (16:9) widens the 3D view and keeps the HUD, menus and
text at their proper shape: menus sit in the middle of the picture over a background that still fills it, and in
a race the HUD keeps to its corners (while paused it moves to the middle with the pause menu). Auto turns it on when the resolution is 3:2 or wider.

Cheat Codes: on the game's Options page press X (A on the keyboard). The menu turns each of the game's own cheats on or
off, with no code to type: all stages, characters, wetsuits and ending movies, hard tracks with normal AI, expert AI, a
full performance meter, no knock-offs, and a UFO, an F-18 or the usual ghost in Time Trials (one of the three at a
time; with none on the game shows the usual ghost). All are off by default and are kept in `settings.toml`. The unlock
cheats do not touch the player's own progress: what was earned is what the game saves, and it is back when they are
off. Typing a code on the game's own cheat screen still works and turns its cheat on in this menu.

Language: the menu's Language row (A opens the list) sets the console language the game follows, as `language` in
`settings.toml`. The list is the ten most spoken languages: English, Chinese, Hindi, Spanish, French, Arabic, Bengali,
Portuguese, Russian and Urdu. This disc has text for English, Spanish and French; the others are placeholders and play
in English. The first start takes the computer's language (English when it is none of the ten) and writes it to the
file; after that only the menu or the file changes it. A change shows the next time the game starts. The disc's menu
fonts have no accented letters, so French and Spanish show those as plain letters there.

Controllers: plug one in before or during play. The first is player 1 (together with the keyboard), up to four.
Xbox, PlayStation and Switch pads are read through SDL; if SDL finds none, Windows XInput is used instead.
The buttons keep their positions (A/B/X/Y, or cross/circle/square/triangle), the bumpers are White (left) and
Black (right), the triggers, sticks, d-pad, Start and Back map directly, and rumble is passed through.
Rumble is sent through SDL and through XInput. A controller and its rumble have been confirmed working in a
race.

Keyboard (controller 1, when the game window has focus):

| Key | Button |
| --- | --- |
| Arrows | D-pad |
| Enter | Start |
| Backspace | Back |
| Z or Space | A (throttle, accept) |
| X or Esc | B (back) |
| A / S | X / Y |
| Q / W | Left / right trigger |
| 1 / 2 | White / black |
| I J K L | Right stick |

## Linux

`Splashdown-<version>-Linux-x64.tar.gz` is a native build (x86-64, glibc 2.34 or later): the window, input and sound
go through SDL 3 (X11 or Wayland, PipeWire, PulseAudio or ALSA) and the game is drawn with Vulkan 1.3. Extract it,
put your disc image or the extracted game in its `assets` folder (or pass `--game <path>`), and run `./Splashdown`.

The first start builds the game's code from your copy, as on Windows. On Linux that uses the system's compiler, so
`clang` and a linker (`lld` or binutils' `ld`) must be installed; no other development packages are needed. The
result is `Splashdown.so` beside the executable.

What differs from Windows:

- the renderer is always Vulkan, and the picture goes out as SDR
- replacement textures and texture dumps are not available
- there is no boot splash, and crashes are written to the log instead of a dump file
- controllers are read through SDL alone

It was built and tested on Ubuntu 26.04 under WSL2 with Mesa's software Vulkan driver (llvmpipe): the first-start
build, menus, a race, the Recomp Settings menu, windowed and borderless modes and Quit Game. Not tested: real GPU
drivers, a native desktop session, controllers, rumble, surround sound, the Steam Deck, and distributions with an
older glibc than the build machine's.

`./build.sh` builds it from source (its header lists the packages) and `./release.sh v1.3.0` packs the tarball.

## RecompLauncher

`recomplauncher.json` (at the top of each release zip) lets [RecompLauncher](https://recomplauncher.com) set the
game up: the player picks their disc image or game folder, the launcher builds the game's code from it and starts
the game, and the settings above show on the game's page. For that the executable takes:

- `--game <path>` (or `--game=<path>`): the player's copy, a disc image (.iso) or the folder with `default.xbe`,
  in place of the `assets` folder
- `--prepare`: builds the game's code without a window, prints `progress <0-1> <text>` lines and exits with 0
  when it is built (or already was)
- `RECOMPLAUNCHER_DATA` in the environment: the folder for everything the game writes (`settings.toml`, `hdd`
  with the saves, `logs`, `CrashDumps`, `textures`) instead of the folder of the executable

Without them nothing changes. `release.bat v1.0.0` makes `Splashdown-v1.0.0-Windows-x64.zip`, and `release.sh v1.0.0`
on Linux makes `Splashdown-v1.0.0-Linux-x64.tar.gz`.

## Build

Needs Visual Studio 2022 Build Tools (C++), CMake, Ninja and LLVM clang.

The build directory must have a short path: CMake's fetched dependencies exceed Windows' 260 character limit
otherwise.

```
cmake --preset release -B C:\sd
cmake --build C:\sd
```

Make `C:\sd\assets` a link to (or copy of) `assets/`, then run `C:\sd\Splashdown.exe`. The first start after the
executable changes relinks `Splashdown.dll` (a minute or two).

After changing `config/game.toml`, the recompiler runs again as part of the build.

## Layout

- `config/game.toml` — symbol addresses for the XDK 4531 libraries in this executable, data addresses, extra
  function entry points
- `sdk/` — XboxXBERecomp at commit 4a07436b, with the changes listed below
- `sdk/xdk/4531/layout.toml` — Direct3D device and DirectSound structure offsets for XDK 4531 (new)
- `src/game/hooks.cpp` — the startup skips (`[[hook]]` entries in `config/game.toml` for the videos, legal screen and music screen)
- `sdk/runtime/app/linux.cpp`, `app/game_code_posix.cpp`, `audio/sdl_audio.cpp`, `compat/linux/` — the Linux host:
  SDL window and event loop, the first-start code build, sound output, and stand-ins for the Windows headers the
  shared renderer code includes (new)
- `src/common/recomp_menu.cpp` — the Recomp Settings and Cheat Codes menus (an overlay drawn with ImGui)
- `src/common/cheats.cpp` — the cheats, and keeping the player's progress apart from the unlock cheats
- `recomplauncher.json` — what RecompLauncher needs to set the game up and show its settings
- `src/common/keyboard.cpp` — keyboard as controller 1, and scripted input for tests
- `generated/` — recompiler output
- `tools/` — disc extraction, XBE inspection, disassembly, symbol merge, build and frame capture scripts
- `analysis/` — XBE header dump, XbSymbolDatabase results, library disassembly

## Changes to the SDK

XDK 4531 is older than anything the SDK supported; these were needed for this game.

- Render state numbering for 4531 (`RenderState_DeferredFirst`, `ComplexFirst`, `NoSampleAlpha` layout keys)
- `D3DDevice_SetVertexShaderConstant` (not inlined in 4531), `SetRenderState_ZBias`
- A vertex program loaded over the selected slot takes effect without another select (the riders' skinning)
- Pushed command buffers may hold indexed draws (`RunPushBuffer` replays the water grid's triangle strip)
- Render targets and depth surfaces bound as vertex streams: the GPU's result is copied back to game memory,
  a frame late and without waiting; depth as D24S8, from a z or a w buffer (the water grid's wave data). Copies are kept
  for each viewport they are drawn in, as split screen makes both players' water in the same surfaces
- Screen space vertex programs no longer take the separable clip depth path (the UI was invisible)
- DirectSound: cone, distance, rolloff and doppler setters for buffers and streams, speaker config override
- `aspect` setting (0 by the output's shape, 1 4:3, 2 16:9) behind `app::Widescreen()`
- Tests: `gpu::g_window_shot` saves the presented picture, overlay included
- Controllers: Windows XInput is read when SDL finds no controller, and rumble also goes to XInput
  (`runtime/core/input.cpp`)
- `XInputOpen` fails on an empty port, as on the console. The game opens all four ports at boot and reads a
  failed `XInputGetState` as success, so every press was repeated on four ports and the menu selection
  wrapped back to where it started
- RecompLauncher: `--game`, `--prepare` and `RECOMPLAUNCHER_DATA` (`app::GameArg`, `PrepareMode`, `DataDir`),
  the old DLL and its stamp removed before a build starts, a missing stamp written back, settings strings saved in double quotes
- Disk size reported below 4 GiB (the game reads only the low dword and thought the disk was full)
- Diagnostics: `XBE_VERBOSE`, `XBE_CAPTURE_FRAME=n,n`, `XBE_DUMP_PUSHBUFFER=dir`, `XBE_BACKGROUND`,
  dropped-draw logging, more detail in frame captures

## Testing without touching the keyboard

```
set SPLASHDOWN_INPUT=30:start 36:a 42:a 50:a 62:a:40 70:left:3
set XBE_CAPTURE_DIR=cap
set XBE_CAPTURE_FRAME=3300,3700
Splashdown.exe
```

`time:button` presses for 0.2 s, `time:button:seconds` holds. `SPLASHDOWN_INPUT2` does the same for a second controller, which
connects with it (Vs. in the main menu needs one). Captured frames are the game's own render output.
