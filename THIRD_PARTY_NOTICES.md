# Third-party code

OParametricEQ8 itself is MIT-licensed (`LICENSE`). It is built from the following projects;
binary releases must carry their license texts (the packaging scripts collect them).

| Component | Where | License |
|---|---|---|
| [clap-wrapper](https://github.com/free-audio/clap-wrapper) | fetched by CMake | MIT |
| [CLAP SDK](https://github.com/free-audio/clap) | fetched by clap-wrapper | MIT |
| [VST 3 SDK](https://github.com/steinbergmedia/vst3sdk) 3.8 | fetched by clap-wrapper | MIT |
| [AudioUnitSDK](https://github.com/apple/AudioUnitSDK) (Audio Unit, macOS) | fetched by clap-wrapper | Apache 2.0 |
| [Dear ImGui](https://github.com/ocornut/imgui) | fetched by CMake | MIT |
| [IBM Plex Sans Condensed](https://github.com/IBM/plex), built into the editor | `resources/fonts` | SIL Open Font License 1.1 (`resources/fonts/OFL.txt`) |

The build scripts, the editor's window code and the packaging started from the MIT-licensed
SampleCloud plug-ins ([SampleCloud Player](https://github.com/agorka2000-droid/samplecloud-player)
and SampleCloud Beats) by the same author. The filter formulas are Robert Bristow-Johnson's
*Audio EQ Cookbook*.

VST is a registered trademark of Steinberg Media Technologies GmbH.
