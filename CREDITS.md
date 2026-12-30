# Blood Player credits

## Song generation on Linux and Windows

Based on Ruach Studio by Viktor Zhuromskyy · https://github.com/igrbible/Ruach_Studio · GNU AGPL v3 or later

The model choices and request format draw on Ruach Studio (© 2026 Viktor Zhuromskyy)
and [YuE2 in Blood](https://github.com/khromov/yue2-web/tree/main/blood) by Stanislav Khromov.
See the [Ruach Studio additional terms](https://github.com/igrbible/Ruach_Studio/blob/main/LICENSE-ADDITIONAL-TERMS.md)
and [port notice](https://github.com/khromov/yue2-web/blob/main/blood/NOTICE.md).
Blood Player has its own interface and calls the upstream yue2.cpp command-line tool.
Neither reference application is bundled.

### Optional model downloads

[Multimodal Art Projection](https://huggingface.co/m-a-p) created
[YuE2-3B](https://huggingface.co/m-a-p/YuE2-3B) and the
[YuE2 VAE](https://huggingface.co/m-a-p/YuE2-Vae).
See the [original notices](https://huggingface.co/m-a-p/YuE2-3B/blob/main/THIRD_PARTY_NOTICES.md)
and [model terms](https://github.com/multimodal-art-projection/YuE/blob/main/MODEL_LICENSE).

- **Faster** uses `YuE2-3B-Q6_K.gguf`. Both choices use `YuE2-Vae-F32.gguf`.
  [Serveurperso](https://huggingface.co/Serveurperso/YuE2-GGUF/tree/e630f2b8f6aedf8254c3186438633c1b5eeaf80a)
  converted these files to GGUF. Both are [CC BY-NC 4.0](https://creativecommons.org/licenses/by-nc/4.0/).
- **Better** uses `YuE2-RS-FTW-4.6B-Q8_0.gguf` from
  [goldhub](https://huggingface.co/goldhub/YuE2-RS-FTW-4.6B_v2/tree/e83aaaa23bacc1a7b35aa727f97577aebc45cb89).
  Viktor Zhuromskyy expanded and trained this version of YuE2-3B with Claude at Ruach Studio.
  The v2 weights are [CC BY-NC-SA 4.0](https://creativecommons.org/licenses/by-nc-sa/4.0/).
  See the [model card](https://huggingface.co/goldhub/YuE2-RS-FTW-4.6B_v2#licence).

The player downloads the selected files unchanged and checks their SHA-256 hashes.
Release packages contain no model weights. The licenses above describe the weights.
For the terms covering generated songs, consult the model authors' linked guidance.

### Native generator

- [yue2.cpp](https://github.com/ServeurpersoCom/yue2.cpp/tree/6958f1ed508d9742451ae5e8a9ae75387ab5a8d5)
  by ServeurpersoCom and the yue2.cpp authors (MIT). Blood Player uses the yue-synth executable.
- [ggml](https://github.com/ServeurpersoCom/ggml/tree/9b044a1dabb929ba14444fab3fdff5ddebe067ee)
  by the ggml authors (MIT), including [YaRN](https://github.com/jquesnelle/yarn) by Jeffrey Quesnelle and Bowen Peng.
- [yyjson](https://github.com/ibireme/yyjson) by YaoYuan (MIT) and
  [minimp3](https://github.com/lieff/minimp3) by lieff and contributors (CC0).
- [Vulkan-Headers](https://github.com/KhronosGroup/Vulkan-Headers) and
  [SPIRV-Headers](https://github.com/KhronosGroup/SPIRV-Headers) by the Khronos Group.
  Release builds use [humbletim/install-vulkan-sdk](https://github.com/humbletim/install-vulkan-sdk).

Packages with the generator include its notices in `yue-synth-LICENSE.txt`.

## Player

- [Blood](https://github.com/anomalyco/blood/tree/v0.0.24) and its UI toolkit by Anomaly (MIT).
  [Vendored changes](https://github.com/phenomen/blood-player/blob/main/pkg/VENDORED.md).
- [Geist Mono](https://github.com/vercel/geist-font) by the Geist Project Authors (SIL OFL 1.1).
- Desktop audio uses [miniaudio](https://github.com/mackron/miniaudio) by David Reid and
  [stb_vorbis](https://github.com/nothings/stb) by Sean Barrett and contributors (public domain).
- Desktop network discovery uses [MiniUPnPc](https://github.com/miniupnp/miniupnp) by Thomas Bernard (BSD-3-Clause).
- The Windows player uses the [MinGW-w64 runtime](https://github.com/mingw-w64/mingw-w64/tree/v14.0.0/COPYING.MinGW-w64-runtime).
- Linux uses [wgpu-native](https://github.com/gfx-rs/wgpu-native/tree/v29.0.1.1) by the gfx-rs developers
  (MIT or Apache-2.0) and generated [Wayland protocol](https://gitlab.freedesktop.org/wayland/wayland-protocols) bindings (MIT).
