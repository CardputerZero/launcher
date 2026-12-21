# Cardputer Zero Emulator

Requires CMake 3.20 or newer and SDL2 2.0.18 or newer. Install the build dependencies:

```sh
brew install cmake sdl2 sdl2_image freetype pkg-config nlohmann-json
python3 -m pip install --user --break-system-packages parse requests tqdm
```

From the repository root, initialize the pinned SDK and LVGL submodules:

```sh
git submodule update --init --depth=1 SDK projects/CardputerZero-Emulator/lib/lvgl
(cd projects/APPLaunch && bash ../../.github/scripts/prepare-sdk-source.sh eventpp include/eventpp/callbacklist.h)
```

Build and run the headless tests:

```sh
cmake -S projects/CardputerZero-Emulator -B build/emulator -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build/emulator --parallel
ctest --test-dir build/emulator --output-on-failure --no-tests=error
```

On macOS and Linux, `emulator-runtime` queues a mouse click and a physical-key
SDL event through `SDL_PushEvent` and verifies both reach the app's
`LV_EVENT_KEYBOARD` path. Navigation and reset are smoke checks: the emulator
performs them and exits cleanly; the test does not assert the selected app or
rendered UI state. `emulator-saved-volume-exit` starts with a saved volume and
checks clean shutdown of the restore worker; each uses its own configuration
under the build directory instead of the developer's home configuration.
`emulator-web-input-filter` compiles the Web filter shim branch on the host,
`emulator-service-stubs` checks the unavailable-service placeholders, and on
Linux `emulator-host-filter-symbols` verifies the executable resolves the app's
strong lock-screen filter symbols instead of defining weak stubs.

Change into the build directory and run `./cardputer-zero-emu` to open the
compact device skin. The native cp0 input runtime handles physical/on-screen
keys and side buttons; the CLI uses a host PTY.

The emulator is not a hardware simulator. OS information, battery, Wi-Fi,
audio, process, PTY, and sudo controls still use placeholder or Linux-oriented
implementations; macOS behavior for those services is limited. On macOS the
admin prompt is simulated and does not run sudo, and built-in CLI apps run host
tools. These changes have not been tested on a physical CardputerZero.

For distribution, configure a separate Release build with `-DBUILD_TESTING=OFF`;
this excludes the input test driver. Package its `cardputer-zero-emu`, `apps/`,
`assets/`, `images/`, `APPLaunch/` (containing `APPLaunch/share/` fonts, images,
and sounds), `licenses/` (third-party notices), and the top-level `LICENSE`. The
macOS archive is built on GitHub's arm64 `macos-latest` runner and still expects
Homebrew SDL2, SDL2_image, and FreeType libraries under `/opt/homebrew` on the
target Mac; the archive does not bundle those system dependencies.

On Linux, resource paths are relative to the working directory. Change into the
extracted package directory before launching so bundled icons, fonts, and sounds
can be found:

```sh
cd CardputerZero-Emulator
./cardputer-zero-emu
```

On Windows, the emulator changes to its executable directory before loading
resources, so bundled `APPLaunch/share/` files are found when the archive is
extracted as a unit. The Windows runtime implements only the `Path` filesystem
command; other device-backed services respond as unavailable rather than
blocking the UI, so directory listing, file reads, directory watching, and
launch/process controls are unavailable. Desktop app scanning, custom
wallpapers, and starting external apps are not supported on Windows yet.

The Web build is single-threaded and can be served as a static directory (for
example with `python3 -m http.server`). Packaged images are loaded from the
preloaded `/images` directory; audio and fonts are not bundled in the Web
archive. The Web runtime implements only the `Path` filesystem command;
device-backed services respond as unavailable immediately, and some controls
revert without a visible message.
