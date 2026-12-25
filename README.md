<div align="center">

<img src="assets/banner.svg" alt="Decky-ZeroFG-VK: ZeroFG frame generation for ArmadaOS" width="100%">

[![Release](https://img.shields.io/github/v/release/sherkovpt/Decky-ZeroFG-VK?style=for-the-badge&color=2dd4bf&label=release)](https://github.com/sherkovpt/Decky-ZeroFG-VK/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/sherkovpt/Decky-ZeroFG-VK/total?style=for-the-badge&color=38bdf8)](https://github.com/sherkovpt/Decky-ZeroFG-VK/releases)
[![License](https://img.shields.io/github/license/sherkovpt/Decky-ZeroFG-VK?style=for-the-badge&color=a78bfa)](LICENSE)

![ArmadaOS](https://img.shields.io/badge/ArmadaOS-handhelds-0f172a?style=flat-square)
![Decky Loader](https://img.shields.io/badge/Decky_Loader-plugin-0f172a?style=flat-square)
![Vulkan](https://img.shields.io/badge/Vulkan-layer-a41e22?style=flat-square&logo=vulkan&logoColor=white)
![Architectures](https://img.shields.io/badge/arch-ARM64_%7C_x86__64-0f172a?style=flat-square)
[![ZeroFG](https://img.shields.io/badge/engine-ZeroFG_1.3.0-0f172a?style=flat-square)](https://github.com/ZeroFGLabs/ZeroFG)

**Smoother Vulkan games on ArmadaOS handhelds, controlled from the Quick Access Menu.**

[Install](#install) · [Use](#use) · [Best settings](#best-settings) · [Troubleshooting](#troubleshooting) · [How it works](#how-it-works) · [Build](#build)

</div>

---

Decky-ZeroFG-VK creates one, two or three new frames between every two frames a game renders, so 30 fps can be shown as 60,
90 or 120. It uses the open source [ZeroFG](https://github.com/ZeroFGLabs/ZeroFG) engine, which is included: there is nothing
else to buy or download.

## Features

- **2×, 3× and 4× frame generation** for Vulkan games, including Windows games that run through DXVK or VKD3D-Proton.
- **Live controls.** Turn it on or off, and change the multiplier or the frame limit, while you play.
- **Settings for each game**, or one set for all of them.
- **Live readout** of real and shown fps, GPU time, delay and skipped frames.
- **Paced to the screen.** Each frame is planned for a refresh of the display instead of being shown as soon as it is ready.
- **No root, no system files.** Everything is installed in your home folder.

## Compatibility

| Device | System | Status |
|---|---|---|
| AYN Odin 3 Portal | ArmadaOS | ✅ Confirmed working |
| Other handhelds | ArmadaOS | Not tested yet: [reports are welcome](https://github.com/sherkovpt/Decky-ZeroFG-VK/issues) |

## Install

1. Download `Decky-ZeroFG-VK-v0.1.3.zip` from the [latest release](https://github.com/sherkovpt/Decky-ZeroFG-VK/releases/latest).
2. In Decky's settings, turn on **Developer mode**.
3. Go to **Developer → Install Plugin from ZIP File** and pick the file.

## Use

1. Open the Quick Access Menu → Decky → **ZeroFG** and turn on **Generate frames**.
2. Start a game and return to the panel. If there is a **Connect to this game** button, press it.
3. Close the game and start it again.
4. Pick a multiplier and a **frame limit** the game always holds. The top of the panel shows the result, such as `30 → 60 fps`.

> [!NOTE]
> **Connect to this game** adds the plugin to that game's launch options and keeps what is already there. It is needed once
> per game, on ArmadaOS versions that do not run plugin wrappers by themselves, such as the 9 November 2026 release. Where the
> system does it, the button does not appear. To undo it: **Advanced → Disconnect from this game**.

### Best settings

| Screen | Limit the game to | Multiplier |
|---|---|---|
| 60 Hz | 30 fps | 2× |
| 60 Hz | 20 fps | 3× |
| 120 Hz | 60 fps | 2× |
| 120 Hz | 40 fps | 3× |
| 120 Hz | 30 fps | 4× |

- **Use this plugin's limit, not Steam's.** Steam's limit also holds back the generated frames.
- **A steady limit beats a high frame rate.** ZeroFG needs GPU time too. If the GPU is already full, lower the limit or the
  game's graphics.
- **Controls respond a little later.** The next frame has to exist before the one in between can be made. The panel shows the
  current delay.
- **Use one frame generator at a time.** Turn off LSFG-VK and the game's own FSR or DLSS frame generation.

## Limitations

- OpenGL games are not supported.
- HDR is not supported, and is turned off by default in games that use frame generation.
- Flatpak apps, which include many emulators, do not see the layer.
- The whole picture is interpolated, HUD included, so moving text can shimmer.

> [!WARNING]
> Do not use it in online games with anti-cheat. A Vulkan layer loaded into the game may be treated as tampering.

## Troubleshooting

The panel tells you what is happening in the running game. **Advanced → Show the layer's log** has the details, and **Export diagnostics** saves them to `zerofg-diagnostics.txt` in your home folder.

| Panel or symptom | What to do |
|---|---|
| "Not connected to this game yet" | Press **Connect to this game**, then restart the game |
| "Restart the game…" even after a restart | Open the log. Empty: the plugin was not started. Only `[zerofg-launch]` lines: the game does not use Vulkan, or did not load the layer |
| "Not possible in this game" | The reason is shown below it |
| Many skipped frames | The GPU cannot keep up: lower the limit, the multiplier or the resolution |
| Broken picture | Turn on **Compatibility mode** |
| The game does not start | Turn off **Generate frames** for it and [open an issue](https://github.com/sherkovpt/Decky-ZeroFG-VK/issues) with the diagnostics file |

To start a game without the layer, use `DISABLE_ZEROFG_VK=1 %command%` as its launch options.

**Uninstalling:** Decky removes the layer. Where games are connected by hand, a small launch script stays behind and does
nothing: without it, those games would not start.

## How it works

```mermaid
flowchart LR
  Steam --> Wrapper[zerofg-launch] --> Game
  Game --> Loader[Vulkan loader] --> Layer[ZeroFG layer] --> Driver[GPU driver]
  Panel[Decky panel] -- settings --> Layer
  Layer -- status --> Panel
```

1. The layer sits between the game and the driver, asks for extra swapchain images and presents in FIFO mode.
2. On each `vkQueuePresentKHR` it copies the game's frame, and ZeroFG records the new frames straight into the extra images.
3. ZeroFG's `InlinePacer` decides which refresh each frame belongs to. A separate thread presents them, so the game does not wait.
4. With `VK_KHR_present_wait` or `VK_KHR_present_wait2`, another thread sees when frames really reached the screen and corrects the timing.

| Folder | Contents |
|---|---|
| `layer/` | The Vulkan layer in C++, its tests, and a synchronization fix applied to ZeroFG |
| `main.py`, `py_modules/` | Decky backend: installation, settings, refresh rate detection |
| `src/` | The panel |
| `bin/zerofg-launch` | The launch wrapper |

## Build

You need Linux x86_64 or WSL, with `git`, `curl`, Python 3 and Node 24. Zig, ZeroFG and the Vulkan headers are downloaded at
pinned versions.

```sh
bash scripts/build-layer.sh      # bin/aarch64 and bin/x86_64
npm ci && npm run build          # dist/index.js
python3 scripts/package.py       # out/Decky-ZeroFG-VK-v0.1.3.zip
```

<details>
<summary><b>Tests</b></summary>

```sh
python3 -m unittest discover tests                              # backend and wrapper
npm test                                                        # launch options
bash scripts/build-layer.sh --test
python3 layer/tests/run.py build/test --validation <folder>     # correctness, with the Khronos validation layers
python3 layer/tests/run.py build/test                           # pacing
python3 tests/e2e.py build/test/test_game                       # plugin → wrapper → loader → layer
```

The layer tests need lavapipe (`mesa-vulkan-drivers`). They cover 2×, 3× and 4×, sRGB, resizing, submits from another thread,
the game's own `present_id`, and a simulated 59.94 Hz screen. 10-bit formats are not covered, as lavapipe does not offer them.

</details>

## Credits

- [ZeroFG](https://github.com/ZeroFGLabs/ZeroFG) by hy300leosquizz and contributors: the frame generation engine.
- [ArmadaOS](https://github.com/armada-os) and [Decky Loader](https://github.com/SteamDeckHomebrew/decky-loader): the platform this runs on.
- [lsfg-vk](https://github.com/PancakeTAS/lsfg-vk) and [decky-lsfg-vk](https://github.com/xXJSONDeruloXx/decky-lsfg-vk), which
  showed that frame generation fits well in a Vulkan layer and a Decky panel.

This is an independent project, not affiliated with any of them.

## License

[Apache-2.0](LICENSE). See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for the components it includes.
