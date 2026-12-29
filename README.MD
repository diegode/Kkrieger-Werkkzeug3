[![build_werkkzeug3](https://github.com/steven-schronk/Kkrieger-Werkkzeug3/actions/workflows/build_werkkzeug3.yml/badge.svg)](https://github.com/steven-schronk/Kkrieger-Werkkzeug3/actions/workflows/build_werkkzeug3.yml)

# .kkrieger & .werkkzeug3

.kkrieger is a German first-person shooter video game created by German demogroup [.theprodukkt](http://www.theproduct.de/) (a former subdivision of Farbrausch).  The entire game compiles down to a 96kb executable that can be run on a Windows computer with a [DirectX 9](https://en.wikipedia.org/wiki/DirectX) or greater graphics card.

.kkrieger makes extensive use of procedural generation methods. Textures are stored via their creation history instead of a per-pixel basis, thus only requiring the history data and the generator code to be compiled into the executable, producing a relatively small file size. Meshes are created from basic solids such as boxes and cylinders, which are then deformed to achieve the desired shape - essentially a special way of [box modeling](https://en.wikipedia.org/wiki/Box_modeling). These two generation processes account for the extensive loading time of the game — all assets of the gameplay are reproduced during the loading phase.

The entire game uses only 97,280 [bytes](https://en.wikipedia.org/wiki/Byte) of disk space. In contrast, most contemporaneous first-person shooters filled one or more CDs or DVDs. According to the developers, .kkrieger itself would take up around 200–300 MB of space if it had been stored the conventional way.

The game music and sounds are produced by a multifunctional synthesizer called V2, which is fed a continuous stream of [MIDI](https://en.wikipedia.org/wiki/MIDI) data. The synthesizer then produces the music in real time.

.werkkzeug3 is the tool used to create .kkrieger.

```
  kkrunchy/             - Executable compression tool for Windows.
  ktg/                  - OpenKTG texture generation tool.
  v2/                   - Multifunctional synthesizer produces music in realtime.
  werkkzeug3_kkrieger/
    fried/              - Farbrausch Image Encoder/Decoder
    materials/          - Direct Material System
    player_demo/        - Output player for Werkkzeug files.
    player_intro/       - Output player for Werkkzeug files.
    player_kkrieger/    - Output from Kkrieger Werkkzeug files.
    pngloader/          - Portable Network Graphics library and header files.
    shadercompile/      - Farbrausch Shader Compiler converts shader code into either binary or C/C++ header.
    werkkzeug3/         - Demoscene creation tool - used to create Kkrieger.
  yasm-1.3.0/           - YASM Assembler. Complete rewrite of NASM under BSD License.
```

This version of the project should build without much fuss on Visual Studio 2022 Community.

Just add YASM folder to your PATH and then build.

## Play on Apple Silicon

The [macOS player](macos/CMakeLists.txt) builds a standalone ARM64 app using SDL2, OpenGL, MojoShader and the C++ V2 synthesizer. It runs natively without Wine or Rosetta. CMake signs the app locally with an ad hoc signature.

### Build and launch

The repository includes the original April 2004 [.kkrieger executable](werkkzeug3_kkrieger/data/pno0001.exe) by .theprodukkt (97,280 bytes, SHA-256 `ac2192b740c57125067a29d2e0ea6d95b222543398188c5f67bbf01157622685`). The [importer](macos/import_2004.py) verifies the file and uses Unicorn to run its decompressor at build time. The app bundles the extracted game document. You only need Python, Unicorn and the Windows executable for the import.

With Xcode Command Line Tools, Homebrew and Python 3 installed, run these commands from the repository root. CMake downloads the pinned MojoShader source during configuration.

```sh
brew install cmake sdl2
python3 -m venv .macos-build/extraction-tools
.macos-build/extraction-tools/bin/python -m pip install unicorn==2.1.4
.macos-build/extraction-tools/bin/python macos/import_2004.py \
  werkkzeug3_kkrieger/data/pno0001.exe .macos-build/kkrieger-2004.kx
cmake -S macos -B .macos-build/native -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_OSX_ARCHITECTURES=arm64 -DKKRIEGER_3383_FIXTURE=OFF \
  -DKKRIEGER_2004_DATA="$PWD/.macos-build/kkrieger-2004.kx"
cmake --build .macos-build/native --target Kkrieger --parallel
open .macos-build/native/Kkrieger.app
```

Press Space to skip the intro, then Enter to start. Use the arrow keys to navigate, Enter to select, and Esc to go back or pause. During gameplay, use the mouse to look, W/A/S/D to move, left click to fire, 1–5 to select collected weapons, Space to jump, and left Shift to interact. Shift+Esc exits the player.

### Test the port

Run `ctest --test-dir .macos-build/native --verbose` in a graphical macOS session. This runs the executable with `--smoke-test`. Let the input replay finish without interacting with the window. It checks cube geometry, intro, menus, corridor lighting, movement, ammunition pickups, combat, the first door, automatic fire, pause and restart. It also checks the projectile glow and all 25 synthesized sound effects. The replay measures gunfire, wall impacts, explosions and player damage separately from music in the offline mixer.

To test the older 3383 development export, use a separate build directory and configure it with `-DKKRIEGER_3383_FIXTURE=ON`. Its shorter replay checks the options menu and resolution changes. The 2004 build rejects missing or altered data instead of silently switching campaigns.

### Remaining work on Apple Silicon

The automated replay reaches the first automatic weapon. The following checks are still open.

- [ ] Play the campaign from start to finish on Mac and compare progression, pickups, death and restart with the April 2004 Windows release.
- [ ] Compare enemy visibility, foot placement and hitboxes across all four walker types. Check firing cadence, projectile paths, impacts, ammo use and damage against the same encounters on Windows.
- [ ] Test collision at doorways, stairs, coplanar faces and cell boundaries. Run the Windows build to check for regressions in the shared collision code and V2 synthesizer.
- [ ] Compare lighting, shadows, normal maps, weapon placement and HUD text at matching camera positions and resolutions. CoreText can render fonts differently, and the OpenGL texture uploader currently ignores the original mipmap threshold.
- [ ] Compare positional sound and volume during extended play. Verify mouse capture and release when switching apps and returning to the game.

## License and documentation

All of this code is released either under a BSD license or put in the public domain as stated per project.

Documentation for the tool is located [here](docs/index.md).

----

https://en.wikipedia.org/wiki/.kkrieger

https://en.wikipedia.org/wiki/Demoscene

https://www.youtube.com/watch?v=bD1wWY1YD-M


