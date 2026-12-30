# Third-party notices

## Steam Deck edition

Based on [Decky-ZeroFG-VK 0.4.1 by sherkovpt](https://github.com/sherkovpt/Decky-ZeroFG-VK/tree/869cdd18333cf9c3f59c25482f323eb2adcb665b)
under the [Apache License 2.0](LICENSE). This independent edition changes Vulkan frame scheduling, resource
allocation, presentation, telemetry, the launch wrapper, profiles, Decky controls, packaging and tests.
The optional on-device benchmark derives its scene from the upstream Vulkan test game.

## In the layer (`bin/*/libVkLayer_ZEROFG.so`)

```text
ZeroFG — frame generation for mobile GPUs
https://github.com/ZeroFGLabs/ZeroFG
Copyright 2026 hy300leosquizz and the ZeroFG contributors
Version: 1.3.0 (commit 1e4b887)
Used under: Apache-2.0
Local changes: memory barrier before clearing the cleanup buffer
               (layer/patches/zerofg-cleanup-barrier.patch), optional prediction
               API and compute pipeline, and the reduced motion grid used for
               GPU overload recovery in the ReallyZero backend
               (layer/patches/zerofg-deck-prediction.patch). The Deck-specific
               prediction shader is in layer/shaders/deck_predict.comp.
```

License: [LICENSES/ZeroFG.txt](LICENSES/ZeroFG.txt)

The LLVM project's libc++, libc++abi, libunwind and compiler-rt, linked statically, as shipped with Zig 0.16.0.
Apache-2.0 WITH LLVM-exception: [LICENSES/LLVM.txt](LICENSES/LLVM.txt)

Built with the Khronos Vulkan-Headers (Apache-2.0 OR MIT).

## In the interface (`dist/index.js`)

- [@decky/api](https://github.com/SteamDeckHomebrew/decky-frontend-lib), LGPL-2.1: [LICENSES/decky-api.txt](LICENSES/decky-api.txt).
  `dist/index.js` is not minified, and builds from this repository with any version of the library.
- [react-icons](https://github.com/react-icons/react-icons), MIT: [LICENSES/react-icons.txt](LICENSES/react-icons.txt).
  The panel's icon is from [Font Awesome Free](https://fontawesome.com) by Fonticons, Inc., CC BY 4.0.

## Studied, not included

ArmadaOS, Decky Loader, decky-lsfg-vk, lsfg-vk, DroidDeck, ARMSX3 and Xendroid+ showed how the pieces fit together. No code
of theirs is in this project.
