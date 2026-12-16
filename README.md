# Konvex

**Free, open source harmonic exciter/waveshaper by Skeptik Audio.**
Makes your sounds louder and fuller by introducing harmonics, while staying transparent: it reshapes the waveform by adding density.

Made by [Skeptik Audio](https://www.skeptikaudio.com), the hard-dance brand of producer Pittboy. Watch the demo and find free hardstyle kick packs on the [Konvex page](https://www.skeptikaudio.com/plugins/konvex).

![Konvex](Artwork/Konvex-hires-screenshot.png)

- **Effect** – how much of the shaped signal you hear
- **Curve** – the character of the shaping, from gentle to aggressive
- **Input / Output gain** – drive the shaper harder, then trim the level back
- **Band Split** – shapes lows, mids and highs separately for a cleaner result
- **Clip 0 dB** – hard ceiling at 0 dBFS
- Fixed 4x oversampling (low latency, reported to your DAW), click-free bypass

Formats: **VST3** on Windows 10/11 (64-bit); **VST3 and AU** on macOS 11 or newer (Intel and Apple Silicon).

## Download and install

Get the latest `.zip` from the [Releases page](https://github.com/SkeptikAudio/Konvex/releases),
then follow [INSTALL.md](INSTALL.md).

## Build from source

Requirements: Windows, Visual Studio 2022 or newer (C++ desktop workload),
CMake 3.22 or newer, and the Microsoft Edge WebView2 Runtime.
JUCE 8.0.14 is downloaded automatically during configuration.

```
cmake -S . -B Build
cmake --build Build --config Release
ctest --test-dir Build -C Release
```

The plugin ends up in `Build/Konvex_artefacts/Release/VST3/Konvex.vst3`.

## Quality checks

Each release is checked with [pluginval](https://github.com/Tracktion/pluginval)
at strictness level 10 and with Steinberg's VST3 validator, besides the tests
in [`Tests/`](Tests).

## License

Konvex is free software: you can redistribute it and/or modify it under the
terms of the **GNU Affero General Public License v3.0**, as published by the
Free Software Foundation. See [LICENSE](LICENSE).

Konvex is distributed in the hope that it will be useful, but **without any
warranty**; without even the implied warranty of merchantability or fitness
for a particular purpose.

Anything you make *with* Konvex (your music, mixes, audio) is entirely yours.
The license only applies to the plugin's code.

Third-party components and their licenses are listed in
[THIRD_PARTY_NOTICES.txt](THIRD_PARTY_NOTICES.txt).

## Acknowledgements

The shaping curve builds on published community research, in particular the
[RCInflator2 JSFX](https://github.com/ReaTeam/JSFX) and
[JS_Inflator](https://github.com/Kiriki-liszt/JS_Inflator) projects (both GPLv3),
which were studied to understand the technique. Konvex's code is written from
scratch.

## Trademarks

"Konvex" and "Skeptik Audio" are trademarks of Skeptik Audio. The license
covers the code, not these names: if you distribute a modified version, give it
a different name and don't present it as an official Skeptik Audio product.

© 2026 Skeptik Audio
