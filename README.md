<h1 align="center">OParametricEQ8</h1>

<p align="center">
  <b>A free, open-source eight-band parametric equalizer.</b><br>
  CLAP and VST3 for Windows and macOS, and an Audio Unit on macOS.
</p>

<p align="center"><img src="docs/images/oparametriceq8.png" width="1000" alt="OParametricEQ8: the response curve with eight numbered bands over the spectrum, a strip of Freq, Gain and Q knobs per band below it, the depth fader on the left, output faders and meters on the right"></p>

OParametricEQ8 was first a VST2 plug-in written in Delphi between 2006 and 2011. This is the same
equalizer written anew in C++ for today's formats: the same filters, ranges and presets, a new
interface, and controls that move without clicks. How close the sound is, and what differs on
purpose, is measured in [docs/sound.md](docs/sound.md).

## Features

- **Eight bands**, each one of six types: high-pass, low shelf, peak, notch, high shelf, low-pass.
  20 Hz to 20 kHz, ±18 dB, Q from 0.37 to 55. The passes have slopes of 12 to 60 dB/octave, and
  their Gain knob sets the resonance.
- **Depth**: one fader scales the gain of all bands together, from 200 % through flat to -200 %,
  which turns every boost into a cut and the other way round.
- **Eight snapshots** (A to H): complete settings to switch between and to copy into one another.
- **Spectrum** behind the curve, before or after the equalizer.
- **Output** faders for left and right, together or apart, ±18 dB, with meters and clip lights.
- **Presets of the original** (`.fxp`, `.fxb`) open, and presets are saved in the same format.
- Everything you hear can be automated. Changes glide, switches cross-fade.
- Mono and stereo, any sample rate, no latency.

## Using it

| | |
|---|---|
| Drag a node | frequency and gain (Shift: finer) |
| Wheel over a node | Q, or the slope of a pass |
| Double-click a node | gain back to 0 dB |
| Right-click a node | the band's menu |
| Drag a knob or fader, or turn the wheel over it | change it (Shift: finer) |
| Double-click a knob or fader | back to its default |
| Right-click a knob or fader | type a value |
| A band's number | the band on or off |
| The picture beside it | the filter type |

The window can be resized; **View** sets the size of what is in it.

## Installing

Get the installer from the [releases](https://github.com/agorka2000-droid/oparametriceq8/releases/latest):
the `.exe` for Windows 10 and 11 (x64), the `.pkg` for macOS 10.15 or later (Apple Silicon and
Intel). [docs/install.md](docs/install.md) tells what goes where, and how to open installers that
are not signed.

The editor has been used on Windows only. On macOS the sound, the formats and the installer are
tested automatically, but nobody has looked at the window yet: if something is wrong with it, please
[open an issue](https://github.com/agorka2000-droid/oparametriceq8/issues).

## Building

CMake 3.21+ with Visual Studio 2022 on Windows or Xcode's command-line tools on macOS; everything
else is fetched at configure time.

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release "-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64"
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

The plug-ins land in `build/plugins`. `packaging/windows` (Inno Setup) and `packaging/macos` turn
them into installers; `.github/workflows/release.yml` builds and tests both, and publishes them for
a `v*` tag.

## Tests

- `opeq_sound_test` compares the filters with 1135 recorded responses of the original plug-in,
  drives them to the ends of every range, and reads damaged preset files.
- `opeq_test_host` loads the built `.clap` like a DAW would: parameters and their texts, automation
  in blocks of any size, saved state, mono and stereo, 8 to 384 kHz, clicks, NaN in the input.
  With `--editor` it works the editor with the mouse (Windows); with `--gui 10` it shows it.

## Inside

| File | What |
|---|---|
| `src/eq_dsp.*` | the filters, their smoothing, the drawn response |
| `src/params.*` | the parameters, numbered as in the original, and their texts |
| `src/preset_file.*` | the saved state, `.fxp` and `.fxb` |
| `src/eq_plugin.*` | the CLAP plug-in |
| `src/editor_ui.*` | the editor (Dear ImGui, the same on every platform) |
| `src/win32/`, `src/mac/` | its window: Direct3D 11, Metal |

VST3 and AU come from the same CLAP through
[clap-wrapper](https://github.com/free-audio/clap-wrapper). On Linux the plug-in builds without an
editor and is not tested.

## License

MIT, see [LICENSE](LICENSE). The code it is built from is listed in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md); about the name, see [TRADEMARKS.md](TRADEMARKS.md).
The graphics of the original plug-in are not part of this repository.
