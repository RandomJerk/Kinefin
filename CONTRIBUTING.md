# Contributing to Kinefin

This page covers building, checking, packaging and the working rules. The [architecture overview](docs/architecture.md) maps the source code.

## Repository layout

| Path | Content |
| --- | --- |
| `build/Containerfile` | The build/check image (Fedora 45, Qt 6/KF6/ECM, mpv-devel, gettext) |
| `build/minimum/` | The minimum image (`Containerfile`): Ubuntu 26.04, with the oldest Qt and KDE Frameworks the code supports, for the build and the tests |
| `build/build-env.sh` | Runs any command in that image: the only supported way to build and check locally |
| `build/check.sh` | Every automated check (clang-format, cppcheck, shellcheck, actionlint, zizmor, build, ctest, qmllint, metainfo, desktop file, translation consistency, Python contract tests, release simulation, `reuse lint`, catalogs), and the `asan` phase: the one list |
| `build/build-dir.sh` | Prints the CMake build tree of this checkout on the build volume (`check`, `dev` or `asan`) |
| `build/stress.sh` | Runs test executables many times at once to find flakes, see [Stress runs](#stress-runs) |
| `build/lint-tools.conf` | The versions and SHA-256 sums of the shellcheck, actionlint and zizmor releases that `build/check.sh` downloads |
| `build/dev-run.sh` | Builds the dev tree and runs it on the desktop's Wayland session from the build image, with its data on a tmpfs (nothing outlives the run, the installed Flatpak's data is untouched), so a change can be tried against a server without a Flatpak build; `--shots=home,movies,...` instead renders one PNG per step offscreen into `tmp/shots`. The image is `build/dev.Containerfile` (the build image plus the Breeze style and the KDE platform theme). `.env` in the repository root (git-ignored, `chmod 600`) with `KINEFIN_DEV_SERVER`, `KINEFIN_DEV_USER` and `KINEFIN_DEV_PASSWORD` signs the dev build in at every start (a compile option, `KINEFIN_DEV_AUTOLOGIN`, that only this script turns on). It is not the Flatpak: no VA-API decoders (hardware decoding is off), no portals, a private session bus |
| `build/desktop-check.sh` | Reads a running Plasma session and reports on MPRIS, the screen and suspend inhibitions, the token keyring (the Flatpak's keyring file exists and is private) and KRunner (`--act` also controls the player; run it with Kinefin open and a video playing) |
| `build/screenshots.sh` | Renders the screenshots of `docs/images`, light, and `docs/images/dark` (README and user guide) from a library of the CC BY open films of Blender (`tests/DocScene.h`, artwork in `tests/assets/doc`), in a build-image layer with the Breeze style, the KDE platform theme and a nested KWin that draws the title bar and shadow (`build/screenshots/Containerfile`, `build/screenshots/shoot.sh`); it needs the host's GPU. The metainfo screenshots point at the same PNGs at the commit the last version bump sat on (`version-bump.sh` moves the links) and state their size, which follows the window size of the test. Run it after a change of the look and commit the new PNGs |
| `build/flatpak/` | The Flatpak image (`Containerfile`), the manifest (`io.github.the_beper.Kinefin.yml`), and its build, test and Flathub lint scripts |
| `build/appimage/` | The x86_64 AppImage: the Arch image (`Containerfile`), the build, FFmpeg check and smoke-test scripts, the AppRun hook (`anylinux.hook`), the notices written into the bundle (`bundled_licenses.py`, `appimage-tools.txt`) |
| `build/release/` | Version bump, Flatpak source/runtime/permission/Action gates, artifact verification, attestation checks, signing-environment check, signed-repository scripts, release publisher and acceptance checklist |
| `cmake/` | The vendored `FindLibmpv.cmake`, and `KinefinTests.cmake`, the project's own function that registers the C++ tests |
| `data/` | Desktop file, AppStream metainfo and icons (`icons/hicolor`: the scalable SVG source and the 128/256 px PNG renders) |
| `po/` | Gettext: `LINGUAS`, `POTFILES.in`, `extract.sh`, per-language catalogs |
| `docs/` | The user guide, the settings reference, the architecture overview and the Jellyfin API coverage |
| `src/`, `tests/` | The application and its tests, mapped in the [architecture overview](docs/architecture.md); `tests/fixtures/` is the server-response corpus the fake server replays; `tests/tooling/` holds the Python tests of the build, CI and release scripts |
| `third_party/` | The vendored mpvqt renderer and controller, KWin's picture-in-picture protocol and the Google Cast root certificates; [THIRD_PARTY.md](THIRD_PARTY.md) lists them with every other component and its license |
| `scripts/testing/` | The read-only Jellyfin API probe (`probe_jellyfin.py`), which `tests/test_contracts.py` runs against the fixtures |
| `scripts/po.py` | Status, listing and writing of the gettext catalogs (`po/*.po`) |

## Building

The build image exists because a bare host `cmake` misses ECM and friends; Fedora's own packages don't give a reproducible environment. Inside, `QT_QPA_PLATFORM=offscreen` is set for you.

```sh
build/build-env.sh cmake -S . -B "$(build/build-dir.sh)" -G Ninja -DBUILD_TESTING=ON
build/build-env.sh cmake --build "$(build/build-dir.sh)"
build/build-env.sh ctest --test-dir "$(build/build-dir.sh)" --output-on-failure -j 4
```

A C++ test is one `kinefin_add_test(<name> ... LIBS <libraries>)` call in `CMakeLists.txt`: it builds `tests/test_<name>.cpp` as `test_<name>` and registers the CTest test `<name>`. The function and its options (`SOURCE_DIR`, `DBUS`, `OFFSCREEN`, `I18N`, `INCLUDES`) are in `cmake/KinefinTests.cmake`.

The UI tests are one executable per area, listed under [UI tests](#ui-tests): each runs all of its functions in one process, and the areas run side by side under `-j`. `KINEFIN_TEST_TIMEOUT_SCALE` (integer 1 to 10, default 1) multiplies every wait of the UI tests; CI sets it to 3. One UI test alone: `build/build-env.sh "$(build/build-dir.sh)/bin/test_ui_<area>" <function>`. Screenshots for a UI review: `KINEFIN_SHOTS=<directory inside the checkout> build/build-env.sh "$(build/build-dir.sh)/bin/test_ui_screenshots" visualTourWhenRequested` walks Home, a library, the details page (wide and narrow), the track list and the edit dialogs and saves one PNG per step; without the variable the test skips. The directory must be inside the checkout because the build container mounts only that.

`build/check.sh` uses ccache automatically when the image has it (cache in `/buildtmp/ccache`, the same build volume); CI restores the newest cache of that directory with `actions/cache`; only a push to main saves a new one, and `build/ci/prune_caches.py` keeps the two newest of `check` and the newest of `minimum`.

Each checkout has its own build trees on the build volume, a named podman volume that build-env.sh mounts: `build/build-dir.sh [check|dev|asan]` prints the path (`/buildtmp/<checkout folder>-<hash of its path>/<kind>`), so worktrees never build over each other, and `KINEFIN_BUILD_DIR` replaces the `check` tree. They are incremental between runs; the compiler cache stays shared. Keep CMake build trees outside the checkout: the `dist/` tree is scanned by the REUSE gate, which would otherwise have to cover the fetched third-party mpvqt sources. `dist/` is not in git. To run the built app in the container you are on your own: playback needs a real session; do that on the host once it can be host-built, or inside the container for offscreen-only experiments.

mpvqt 1.2.1 is fetched by the root `CMakeLists.txt` (`FetchContent`, SHA256 pinned); the Flatpak manifest pins the same tarball and points `KINEFIN_MPVQT_URL` at it, so the two pins must move together. Its renderer (`mpvrenderer.{h,cpp}`) and the source of its controller (`mpvcontroller.cpp`) are replaced by the copies in `third_party/mpvqt/` (the patch step of `FetchContent`); a new mpvqt version needs each copy diffed against its own file first, and the Kinefin changes, listed at the top of each copy, carried over. It is added `EXCLUDE_FROM_ALL`, so none of its install rules (static library, headers, CMake package) reaches an install.

The picture-in-picture window's KWin surface (`src/app/PipSurface.cpp`, the `xx_pip_v1` protocol vendored in `third_party/wayland/`) and the HDR output (`src/app/HdrVideoWindow.cpp`, `HdrColorManagement.cpp`) use QtWaylandClient's private headers. The build image has them (`qt6-qtbase-private-devel`), and so have the minimum image (`qt6-base-private-dev`) and the Flatpak SDK, so all three builds compile the picture-in-picture surface and the HDR output (CMake prints `KWin picture-in-picture surface (xx_pip_v1): ON` and `HDR video output (color-management-v1): ON`). `build/check.sh` configures with `-DKINEFIN_REQUIRE_WAYLAND_FEATURES=ON`, which turns either of them building OFF into a CMake error, so an image that loses the headers or a scanner fails the check instead of building without them; the Flatpak build leaves the option off, and `build/flatpak/test-flatpak.sh` checks the bundle for the HDR path instead. The offscreen tests still get the ordinary-window fallback, so CI compiles the two at every version but never runs them.

After changing `build/Containerfile`, rebuild the local image before checking:

```sh
podman build -t localhost/kinefin-build:fedora45 -f build/Containerfile build
```

CI runs `check` and `gates` in `ghcr.io/the-beper/kinefin-build` selected by digest (the `image` literal of both jobs in `ci.yml`, kept equal by a test), `minimum` in the Ubuntu image of the same package, also by digest; its `flatpak` job pulls the `kinefin-flatpak` digest of `build/flatpak/runtime-pins.conf` and its `appimage` job the `kinefin-appimage` digest of `build/appimage/image.conf`, both like the release does, so a CI result does not depend on when an image was last rebuilt. `images.yml` rebuilds the four images on a push to `main` that changes a Containerfile or `images.yml`, and every week, and pushes the `:fedora45`, `:ubuntu26.04` and `:arch` tags, but no job waits for them or pulls them. `kinefin-flatpak` is built natively on an x86_64 and an aarch64 runner, and its `:fedora45` tag is an index of the two images, so one digest serves both arches: `build/release/pull-pinned-image.sh` lets podman take the image of the host's arch and refuses an image of another arch. `kinefin-build` and `kinefin-appimage` are x86_64 only, and the script takes the image to pull (`kinefin-flatpak` by default). An image change is therefore two commits: the Containerfile, then, after reviewing the Images run on `main`, a commit that bumps the digests from the Digest lines of its summary (for `kinefin-flatpak`, the line of the index), whose CI is the first to run in the new image. Never delete an untagged version of these packages on ghcr while a pin names its digest, or the digest of an index that lists it: the pin would stop resolving.

### Minimum versions

CI builds against four sets of dependencies:

| Set | Pinned by | CI jobs |
| --- | --- | --- |
| The Fedora 45 packages of the build image (`build/Containerfile`) | The image digest in `ci.yml` | `check`, `gates` |
| The KDE runtime named by `runtime-version` in the Flatpak manifest | The commits of `build/flatpak/runtime-pins.conf` | `flatpak` |
| The Ubuntu 26.04 packages of the minimum image (`build/minimum/Containerfile`), with the oldest Qt and KDE Frameworks the code supports | The image digest in `ci.yml` | `minimum` |
| The Arch Linux packages of the AppImage image (`build/appimage/Containerfile`), the newest of each | The image digest in `build/appimage/image.conf` | `appimage` |

The root `CMakeLists.txt` declares the minimum versions. The minimum image checks its Qt and KDE Frameworks versions while it is built, so an Ubuntu update past them fails the Images run instead of testing newer versions, and `tests/tooling/test_minimum_image.py` keeps those versions equal to the declarations. Which job builds the oldest version of each dependency:

| Dependency | Minimum declared by | Oldest version CI builds |
| --- | --- | --- |
| Qt | `find_package(Qt6)`, `qt_standard_project_setup(REQUIRES)` | The minimum image's (`minimum`) |
| KDE Frameworks with Kirigami, ECM | `find_package(KF6)`, `find_package(ECM)` | The minimum image's (`minimum`) |
| QtKeychain | `find_package(Qt6Keychain)` | The minimum image's (`minimum`) |
| OpenSSL | `find_package(OpenSSL)` | The minimum image's (`minimum`) |
| SDL3 | `find_package(SDL3)` | The KDE runtime's (`flatpak`, which builds without the tests) |
| CMake | `cmake_minimum_required`, the minimum of KDE Frameworks itself | None: every job runs a newer CMake |
| kirigami-addons, qqc2-desktop-style | `ecm_find_qmlmodule` in the root `CMakeLists.txt`: they are runtime QML modules, and a missing one fails the configuration; their oldest version is the one of the minimum image (kirigami-addons 1.11), which builds against it | The minimum image's (`minimum`) |
| libmpv | Nothing: mpvqt looks it up | The minimum image's and the build image's (`minimum`, `check`) |

The `appimage` job builds the newest Qt, KDE Frameworks and the rest that Arch ships, so no row above names it.

The minimums bind the code: no Qt API newer than the Qt minimum, and no Kirigami or kirigami-addons API newer than the minimum image's. A UI-test or qmllint warning that only the minimum image shows is fixed in the QML first; a noise entry (in step in `tests/UiHarness.h` and `tests/shell_smoke.py`, with the version in its comment) or a qmllint suppression is only for a named gap of the old version. The floor moves with the next Ubuntu LTS, or earlier when a feature needs a newer Kirigami: the `FROM` line and the version checks of the Containerfile, the declarations of `CMakeLists.txt` and the digest in `ci.yml` move together.

The Flatpak bundles no Qt WebSockets and no kirigami-addons: it uses those of the KDE runtime. qmllint and the UI tests load Fedora's `kf6-kirigami-addons` of the build image instead, so the installed Flatpak can run a newer kirigami-addons than any CI test does, and a change that relies on kirigami-addons behaviour is tried in a Flatpak build too.

To run the build, the tests and qmllint in the minimum image locally (`build/build-env.sh` builds the image the first time; after a change of its Containerfile, rebuild it with `podman build -t localhost/kinefin-build:ubuntu26.04 -f build/minimum/Containerfile build/minimum`):

```sh
KINEFIN_BUILD_IMAGE=localhost/kinefin-build:ubuntu26.04 KINEFIN_BUILD_CONTAINERFILE=build/minimum/Containerfile build/build-env.sh env KINEFIN_BUILD_DIR=/buildtmp/minimum CCACHE_DIR=/buildtmp/ccache-minimum build/check.sh build
```

A build tree and a compiler cache of its own keep the two images from overwriting each other's builds in the shared build volume. `build-env.sh` does not pass those two variables into the container, hence `env`.

## Checks

Run the whole suite:

```sh
build/build-env.sh build/check.sh
```

`python3 scripts/po.py status` alone shows the pending translations per language (zero is required).

cppcheck runs once in `build/check.sh` with `--enable=style`, which also covers the warning, performance and portability findings, and any finding fails the check. A false positive gets an inline `// cppcheck-suppress <id> ; <reason>` on the line before it: the usual one is a pointer checked with `QVERIFY` and used on the next line, which cppcheck reports as possibly null because its Qt library models `QVERIFY` without the return on failure. Only these ids are switched off, for the whole tree or for `tests/`, because their findings here are almost always false positives or a matter of taste; a new one goes in this table and in `build/check.sh`, and `test_repo_consistency` checks that the two match:

| Id | Where | Why it is off |
| --- | --- | --- |
| `returnByReference` | everywhere | Qt's value getters return by value on purpose (implicit sharing) |
| `unusedStructMember` | everywhere | each header is checked on its own, without the `.cpp` files that use its members |
| `useStlAlgorithm` | everywhere | a plain loop reads as well as `std::find_if` or `std::all_of` |
| `shadowFunction` | everywhere | an argument named after a getter (`identity` and `identity()`) is the Qt convention |
| `functionStatic` | everywhere | Qt slots (test slots included) and D-Bus adaptor methods have to stay members |
| `knownConditionTrueFalse` | everywhere | it does not follow signals, the event loop, output pointers or `#ifdef` |
| `redundantAssignment`, `unreadVariable` | `tests/` | the fake servers read their fields when the next request comes in, which cppcheck does not see |

`build/check.sh gates` runs what needs no build (formatting, cppcheck, shellcheck, actionlint and zizmor, metainfo, catalogs, the Python tests, the release simulation, REUSE) and `build/check.sh build` the build, the tests and qmllint (`src/qml/.qmllint.ini` sets `MaxWarnings=0`, so any qmllint warning fails the lint target and the check, in both images; a `// qmllint disable` needs a reason and a Qt version in its comment block, which `test_repo_consistency` checks; a file reads the window as `readonly property var shell: Window.window`, untyped, because a property typed `Main` closes a type cycle through `Main.qml` that Qt 6.10 fails to load without a message); with no argument both run, the gates first, and CI runs them as two jobs side by side. Every test has a 15-minute timeout. With `KINEFIN_RELEASE_SIMULATION=false` it skips the release simulation, which CI does for a pull request that touches no release script and nothing under `build/appimage/`. With `CI` set, `build/check.sh` reruns the failed tests once and prints a warning, so that a timing flake of the UI tests costs one rerun instead of the whole job; locally a failure fails at once. The tests run in parallel on the cores minus one, at most 8. The three lint tools are downloaded once, at the versions and SHA-256 sums of `build/lint-tools.conf`, into `/buildtmp/lint-tools` of the build volume and checked before they are extracted: the first run of the gates needs the network, later ones do not, and offline without the cache the step fails with a message that says so. In CI the `changes` job runs the release source verifiers (`build/release/preflight.py`) before the long jobs start.

`build/check.sh asan` is a separate build of the same tests in the `asan` tree with AddressSanitizer and UndefinedBehaviorSanitizer (`-fsanitize=address,undefined`, `halt_on_error=1`), which needs `libasan` and `libubsan` in the image (`build/Containerfile`). The UI tests run under it too (offscreen, no suppressions needed), which makes it slow: on a busy 16-core machine with a cold compiler cache, 51 minutes in all (34 of them tests) against 19 for `build`, so it is not part of the default run and CI does not run it. Run it after changes to memory-owning or threaded code. Leak detection is off (`detect_leaks=0`): the few non-UI tests tried with it on reported none, but the UI tests have not been run with it.

`tests/shell_smoke.py` starts the binary offscreen five times (Servers, then Settings, About, the sign-in page and Home through the `KINEFIN_START_PAGE` start-up hook; the sign-in page and Home open without a session) and fails on any QML problem. Run it before proposing a commit. Shell scripts (`build/`, `scripts/`, `po/`) are clean for the ShellCheck version pinned in `build/lint-tools.conf` (`--severity=warning`); C++ code follows the Qt-like style of `.clang-format` (LLVM base with explicit knobs: the image's clang-format has no `Qt` preset). Run `clang-format -i <files>` before proposing, because the image gate fails on drift. `.editorconfig` governs the non-C++ text files.

### Stress runs

A new asynchronous or UI test is run many times at once before it is trusted: the flakes found that way have been real bugs. `build/stress.sh` runs the given functions of a test executable of a build tree (the `check` tree of the checkout by default, `-b "$(build/build-dir.sh asan)"` for the sanitizer tree) 12 times, a few at a time (the cores minus one, at most 6), and prints how many runs passed and the distinct failing checks:

```sh
build/build-env.sh build/stress.sh "test_ui_home restoresScrollPosition" test_download_manager
```

`-n` and `-j` change the runs and the parallelism, `-f` reads the specs from a file; the logs are in `stress-logs` of the build tree. `--help` lists the rest.

### UI tests

Each area is one file, `tests/test_ui_<area>.cpp`, built as `test_ui_<area>` on the shared harness `tests/UiHarness.h` (the fake server, the window, the waits, the stubs and the list of tolerated QML warnings). A test goes to the area of the page or component it drives; a test that checks one invariant across several pages goes to `navigation`. A new area is a file with the same head and tail as the others, one `kinefin_add_test(ui_<area> ...)` line in `CMakeLists.txt` and a row in this table. An area whose run grows past about 400 s in a local `build/check.sh` is split in two.

| Area | Covers |
|---|---|
| `shell` | The rail, the drawer, the main menu, the header, tabs, Back and Escape, the search popup |
| `navigation` | Keyboard, gamepad and focus navigation; invariants that hold on every page |
| `sign_in` | The servers page, sign-in, the user picker, sign-out, the loss of the session |
| `home` | Home rows, tiles and cards, Continue Watching, the see-all pages |
| `library` | The library grid, type tabs, sub-tabs, the selector, genres, filters, sort, view mode |
| `favorites` | The Favorites page, its rows, filters and section pages |
| `details` | The details pages (item, series, season, episode, collection, person) and their edit dialogs |
| `settings` | The settings pages and the user preferences |
| `downloads` | The Downloads page, download rules, offline mode, the download count on the rail |
| `player` | The full player: OSD, pointer, full screen, keys, menus, timeline, volume, playback info |
| `mini_player` | The mini player and picture in picture |
| `queue_remote` | The queue, playlists, cast, SyncPlay, remote sessions, remote input |
| `translation` | The compiled Italian catalog reaching the QML labels; the only area that runs in another language |
| `screenshots` | The documentation screenshots and the visual tour, taken only when `KINEFIN_DOC_SHOTS` or `KINEFIN_SHOTS` is set |

Running one UI test function and the screenshot tour (`visualTourWhenRequested`) are under [Building](#building). Kirigami and Qt Quick behaviours that have failed these tests offscreen:

- Two `Shortcut`s with the same sequence are ambiguous and neither fires, and Kirigami templates register their own. The section shortcuts (Ctrl+1 to Ctrl+6, Ctrl+PgUp, Ctrl+PgDown, Ctrl+[, Ctrl+], Ctrl+Tab and Ctrl+Shift+Tab) and Ctrl+F belong to the shell (`ShellNavigation`, `Main.qml`). Do not add a probe shortcut on a sequence already in use.
- A popup with `CloseOnEscape` (the default) blocks the window's shortcuts while it is `visible`. `opened` turns false when the exit transition starts and `visible` when it ends, so wait for `visible` before pressing a key.
- A `MenuItem` of a closed `Menu` reports `visible` false: open the menu first.
- Pages outside the viewport are disabled, so a page sliding back in ignores `click()` for its first frame while `invokeMethod` still returns true. Wait until the target is `enabled` (`clickCenter` does), and never click mid-slide: a press on the page below makes that page current.
- `ScrollablePage` hands the focus to its scroll view after creation, and `forceActiveFocus()` does not take it back.

Debugging:

- The QML is embedded in `kinefin_ui`: `touch` an edited `.qml` before rebuilding, or the old copy runs.
- Print probes with `fprintf(stderr, …)`: a `qWarning` or `console.warn` lands in the warning list and fails the run.
- To find which item claims a key, send a fresh `QKeyEvent(QEvent::ShortcutOverride, …)` with `setAccepted(false)` to each item of the focus chain and read `isAccepted()`; an event filter on the window sees the event before delivery, so its flag says nothing. If a KeyPress is delivered at all, the shortcut map found no unambiguous match.
- Offscreen renders ignore `QT_SCALE_FACTOR`: a scaled or dark render needs the desktop.

### Keychain host test

`tests/test_keychain_host.cpp` runs `KeychainTokenStore` against the session's real keyring (a throw-away entry, removed again; an unlock prompt may appear) and is skipped unless `KINEFIN_TEST_KEYCHAIN=1`. Run it against the session bus from the build container, after a build in `/buildtmp/dev`:

```sh
podman run --rm --userns=keep-id --network=host --security-opt label=disable -e QT_QPA_PLATFORM=offscreen -e KINEFIN_TEST_KEYCHAIN=1 -e DBUS_SESSION_BUS_ADDRESS="unix:path=$XDG_RUNTIME_DIR/bus" -v "$XDG_RUNTIME_DIR/bus:$XDG_RUNTIME_DIR/bus" -v "$PWD:$PWD" -w "$PWD" -v kinefin-buildtmp:/buildtmp localhost/kinefin-build:fedora45 /buildtmp/dev/bin/test_keychain_host
```

## Flatpak

```sh
build/flatpak/build-flatpak.sh                 # dist/Kinefin-<arch>.flatpak, for the host's arch
KINEFIN_EXPECT_VERSION=X.Y.Z build/flatpak/test-flatpak.sh "dist/Kinefin-$(uname -m).flatpak"
build/flatpak/lint-flatpak.sh                  # Flathub's linter on the metainfo and dist/flatpak-repo
```

The build script builds for the host's arch, x86_64 or aarch64, installs the org.kde runtime at the commits `build/flatpak/runtime-pins.conf` records for that arch, and refuses to run outside rootless podman. CI's `flatpak` job builds and smoke-tests each arch natively, x86_64 on `ubuntu-24.04` and aarch64 on `ubuntu-24.04-arm`, with no emulation; the release does the same in one job per arch (`build-flatpak-x86_64` and `build-flatpak-aarch64`) and publishes both. The runtimes live in the podman volume `kinefin-flatpak`; the flatpak-builder state (module cache, sources, ccache) lives in the volume `kinefin-flatpak-state`, or in the host directory `KINEFIN_FLATPAK_STATE_DIR`, which CI restores on every run and saves after a push to main, with a key per arch and month and without the build trees (the release job has none and builds clean). The About dialog of a local bundle shows its build time (`YYYY.MM.DD.HHMM`, the host's local time, or `KINEFIN_BUILD_ID` when set) in place of the version; a build with `CI` set (every workflow) keeps the version, and `--version` and the server always get the version of `CMakeLists.txt`. `test-flatpak.sh` installs the bundle into a throwaway container `HOME`, checks the version, installed sandbox permissions and raster icons, the VA-API DRM backend in libmpv (default hardware decoding needs it), D-Bus single-instance behaviour, the MPRIS name, the remote-control socket (private, with its welcome, taken back after a killed instance), private profile storage and QML start-up. A real Plasma/Wayland host is still needed for playback, the keyring and the Secret portal, other portals and GUI acceptance.

`lint-flatpak.sh` runs Flathub's `flatpak-builder-lint` in podman, from the image pinned by digest in the script: `appstream` on the metainfo, offline, then `repo` on `dist/flatpak-repo` (or `KINEFIN_FLATPAK_REPO`), which checks the finish-args, the AppStream catalog, the desktop file and the icons of the real build; `appstreamcli compose` drops a screenshot whose link does not answer, and the `repo` check then fails on the catalog without screenshots. CI's `flatpak` job runs it on each arch after the smoke test. Any error or warning fails it, except these accepted findings:

| Finding | Kind | Why it is accepted |
| --- | --- | --- |
| `appstream-external-screenshot-url`, `appstream-screenshots-not-mirrored-in-ostree` | Error | Flathub's own build mirrors the screenshots to its media server and into a `screenshots/<arch>` ref; Kinefin's repository links them at a commit on GitHub |
| `finish-args-only-wayland` | Warning | Wayland is the tested platform, and the Flatpak has no X11 fallback ([Decisions](docs/architecture.md#decisions)) |

The checked-in manifest is not linted with `manifest`: its `type: dir` source is the error `module-kinefin-source-dir-not-allowed`, which has no exception. Bump the image by hand, like the checker image of the Sources workflow: take the digest of the `latest` index of `ghcr.io/flathub/flatpak-builder-lint`, note the linter commit that its other tag names, and review the new findings before accepting any.

The `repo-update` CI job (after `flatpak`, on a plain `ubuntu-26.04` runner like the release's flatpak jobs, so with Ubuntu's own flatpak and ostree; Ubuntu 24.04's flatpak 1.14 is older than the app's minimum) runs `build/flatpak/test-repo-update.sh` against the repository the x86_64 leg of the `flatpak` job built (`dist/flatpak-repo`). The script exports that commit a second time as the aarch64 app, so that each release has both arches; only the x86_64 bundle is installed, because the bundle check runs on a machine of its arch. With a real flatpak and ostree, throwaway keys and a local web server, it makes a first and a second release through the release scripts and checks that an installed client updates, that a commit signed by another key is refused, that the signed bundle installs with only its embedded key while a bundle with another key is refused, and that the served `.flatpakref` installs. It also puts a release candidate through the same scripts as the branch `beta` and checks that its bundle installs as `//beta` beside `//stable`. Locally, after a Flatpak build, run it in the Flatpak image: `podman run --rm --security-opt label=disable -v "$PWD:$PWD" -w "$PWD" localhost/kinefin-flatpak:fedora45 build/flatpak/test-repo-update.sh dist/flatpak-repo` (rebuild the image first when its `Containerfile` changed).

`build/build-env.sh build/release/simulate.sh` runs the release scripts against fake tools (`check.sh` includes it, and CI also runs it with Ubuntu's dash).

The weekly `Sources` workflow (`.github/workflows/sources.yml`, also started by hand, never on a pull request) runs `flatpak-external-data-checker --check-outdated` on the manifest. It only reads, and it fails when a module with an `x-checker-data` marker has a newer upstream release; every source downloaded by the manifest has one (mpv, libdisplay-info, libplacebo, libass, uchardet, qtkeychain, mpvqt). Whether it also fails when a pinned git tag no longer points at its commit or an upstream cannot be reached is not verified. The checker image is pinned by digest in the workflow and bumped by hand, and GitHub disables a scheduled workflow after 60 days without repository activity.

No automated security-advisory feed is checked for the bundled modules, so a maintainer reads the release notes of each update. The libraries of the KDE runtime come from Flathub, not from the manifest, so no check here covers them.

## AppImage

```sh
build/appimage/build-appimage.sh               # dist/Kinefin-x86_64.AppImage and its .zsync
KINEFIN_EXPECT_VERSION=X.Y.Z build/appimage/test-appimage.sh dist/Kinefin-x86_64.AppImage
```

The AppImage is built for x86_64 only, the Anylinux way: [quick-sharun](https://github.com/pkgforge-dev/Anylinux-AppImages) bundles the binary with its own ld.so, glibc, Qt 6, KDE Frameworks, libmpv and FFmpeg, so it does not depend on the host's libc (tested on Debian, Ubuntu 22.04, Fedora, Alpine and NixOS). It is Wayland only like the Flatpak: the xcb platform plugin is taken out. The theme follows Breeze through plasma-integration: `anylinux.hook` sets `QT_QPA_PLATFORMTHEME=kde`, keeps a value the bundle has a platform theme plugin for (`kde`, `qt6ct`, `gtk3`, `xdgdesktopportal`) and replaces any other (`lxqt`, `qt5ct`, `kvantum`) with `kde`. Kvantum (mostly its themes) and `lxqt-qtplugin` (with the LXQt libraries) are not bundled, so quick-sharun's warnings about their missing plugins stay in the build log. The GPU drivers, and so the VA-API decoders, are the host's and are not bundled. Both scripts need rootless podman and install nothing on the host. The build mounts the checkout read-only and only `dist/` writable. CI's `appimage` job and `build-appimage` of the release then check the `.zsync` file and the update information of the AppImage as [the release tooling](build/release/README.md#signed-flatpak-repository) describes, and the CI job reads the version with `verify_release.py --current --outputs`. What is bundled, with versions, licenses and sources, is in [THIRD_PARTY.md](THIRD_PARTY.md#bundled-in-the-appimage).

The build runs in the image of `build/appimage/Containerfile` (`localhost/kinefin-appimage:arch`, built by the script when missing; rebuild it with `podman build -t localhost/kinefin-appimage:arch -f build/appimage/Containerfile build/appimage` after a change; CI and the release build in the image pinned by digest in `build/appimage/image.conf`, which `build/release/pull-pinned-image.sh kinefin-appimage` pulls and tags with that name). It is Arch Linux on purpose, for the newest Qt and KDE Frameworks, and its packages are rolling. Only quick-sharun is pinned in the Containerfile, by commit and SHA-256; bump it after reading its diff, together with the tools list in `build/appimage/appimage-tools.txt`. libmpv is built from the mpv source that the Flatpak manifest pins, with the manifest's options plus the list in `build/appimage/build-appimage.sh` (`--mpv-options` prints them), so the player is the one the Flatpak ships. FFmpeg is built there too, from the release tarball that the script pins by URL and SHA-256 (9.1, the series Arch ships and the one libmpv 0.42.0 was tested with), with `--enable-gpl --enable-version3` (configure accepts OpenSSL 3, which is Apache-2.0, only with version 3), OpenSSL instead of GnuTLS, NVDEC and CUVID (`ffnvcodec-headers` in the image, no NVENC; FFmpeg loads `libcuda` and `libnvcuvid` from the host's NVIDIA driver at run time and the bundle has neither), `--disable-autodetect` and the libraries listed in the script (`--ffmpeg-options` prints them): every native decoder, demuxer, parser and protocol stays on, and a new Arch package cannot slip in. The image has no `ffmpeg` package, so no GnuTLS stack is in the bundle, and the build fails if quick-sharun writes a path-mapping hook or a hook, `AppRun.sh` or `AppRun.lib` mentions `/tmp`. `build/appimage/check-ffmpeg.sh` runs inside the build: license, linked libraries, the decoders and encoders Kinefin uses, the CUDA and NVDEC pieces, and `build/appimage/check-tls.sh`.

mpv opens http(s) through its own libcurl stream (Arch's libcurl with OpenSSL), nested HLS and DASH connections included, and falls back to FFmpeg's TLS only for a URL libcurl does not take (mpv 0.42 `stream/stream.c` and `demux/demux_lavf.c`). `check-tls.sh` therefore runs its cases twice, against a local HTTPS server with a throw-away CA: through FFmpeg after it is installed, and through the `mpv` binary of the libmpv build after it is compiled. Each must succeed with the right CA file, fail without a CA and with another CA, and refuse a certificate for `localhost` reached as `127.0.0.1`, between two fetches that work. libcurl reads only the bundle compiled into it, `/etc/ssl/certs/ca-certificates.crt`, when Auto-Detect Certificate Bundle is off: it ignores `SSL_CERT_FILE` and `SSL_CERT_DIR`, which only FFmpeg's OpenSSL honours. A host without that file (Debian and Fedora have it, Fedora as a link to its own bundle) leaves mpv without a CA when the setting is off.

| Knob | Effect |
| --- | --- |
| `KINEFIN_APPIMAGE_JOBS` | Compile jobs; default half of the cores, at least 1 |
| `KINEFIN_APPIMAGE_CHANNEL` | The release the embedded update information follows: `latest` (the default) or the tag `vX.Y.Z-rc.N` of a release candidate, whose AppImage is then never offered an update |
| Podman volume `kinefin-appimage` | Keeps the mpv source, the build trees, ccache and the build's HOME; `podman volume rm kinefin-appimage` clears it |

`test-appimage.sh` runs the AppImage offscreen, on a private session bus, in a throw-away container of each of Debian, Alpine (musl), NixOS (no FHS), Fedora and Ubuntu 22.04, with Mesa installed from the distribution; the script lists what it checks. It starts the app the way the AppImage runtime does, with `APPIMAGE` set, and expects the cache at `~/.cache/kinefin`: the build makes `USE_HOST_XDG_CACHE_HOME=1` the default in the bundled `AppRun.lib`, which would otherwise move it to `~/.cache/AppImage-Cache`. The app may write only under `~/.config/kinefin`, `~/.local/share/kinefin`, `~/.cache/kinefin`, Qt's QML cache `~/.cache/Kinefin`. It also checks that the platform theme of each value the hook accepts has its plugin in the bundle, that the desktop entry says `StartupWMClass=io.github.the_beper.Kinefin` (the app id, which quick-sharun would otherwise replace by the binary name), that the hooks run when the image is extracted into a folder whose name has a space (quick-sharun before its commit 600763c skipped them all there), and that the bundle has no GnuTLS, p11-kit, PKCS#11 module, zmq or x265 library and no path-mapping hook, and that the FFmpeg is the built 9.1 with OpenSSL and NVDEC, with no NVIDIA library in the bundle. NVDEC itself needs an NVIDIA GPU and is not tested. The window on a real session, playback, VA-API, the portals and the keyring need a desktop.

To try a build on a Plasma Wayland desktop, use a throw-away profile and never run it while the Flatpak runs, because the second instance hands over to the first:

```sh
t=$(mktemp -d); XDG_DATA_HOME=$t/data XDG_CONFIG_HOME=$t/config XDG_CACHE_HOME=$t/cache dist/Kinefin-x86_64.AppImage
```

The tokens of that profile go to the real keyring (KWallet or the Secret Service), in the same place as a build from source.

## Translations

Strings are `i18n()` calls (QML: `KI18n.i18n()`, `KI18n.i18nc()` and the plural forms, with `import org.kde.ki18n`, so that qmllint checks them; the singleton is available once `KLocalization::setupLocalizedContext()` from `KF6::I18nQml` has run on the engine). When a file gains its first translatable string, add it to `po/POTFILES.in` in the same change (the extraction script fails otherwise), then regenerate `po/kinefin.pot` with `build/build-env.sh po/extract.sh` and fill `it.po` (`python3 scripts/po.py todo` lists the pending entries). `en.po` repeats the msgid. Catalogs are compiled by the CMake install (ECM PO); `po/extract.sh --check` must verify real source extraction, and `po.py status --strict` must report zero pending per language or the check fails.

`po/kinefin.pot` is generated: never edit it by hand.

Action labels follow the KDE HIG ellipsis rule ([Text and labels](https://develop.kde.org/hig/text_and_labels/#ellipses)):

- End a label with `…` (the U+2026 character, never three periods) when the action always requires additional user input before it completes, such as a dialog, a picker or a confirmation.
- Leave it off when the action completes at once or only toggles state (`Mark as Watched`, `Download`, `Ask for Password`).
- An entry that opens a popup submenu shows the menu arrow, not an ellipsis.
- A dialog title repeats the action's wording without the ellipsis (`Delete Media…` opens `Delete Media`).

## Releasing

A release publishes the app, for x86_64 and aarch64, to Kinefin's signed Flatpak repository and attaches the signed bundle of each arch, the x86_64 AppImage with its `.zsync` file, `PROVENANCE.json` and `SHA256SUMS` to a GitHub release. The channel (URL, remote, branch), the job table, the version rules, the pins, the one-time signing setup and the recovery procedures are in the [release tooling](build/release/README.md#signed-flatpak-repository); the manual rounds, the gates for 1.0.0 and the Flathub submission are in the [acceptance checklist](build/release/ACCEPTANCE.md).

1. Run `python3 -I build/release/preflight.py` for the offline source gates, then `build/build-env.sh build/check.sh` for the native and container checks. The release-script simulation and the real-client repository test are described under [Flatpak](#flatpak).
2. Run `git fetch --tags`, because the bump refuses a version that has a tag or is below one, and reads local tags only. Then prepare the version with `build/release/version-bump.sh [--dry-run] [--date YYYY-MM-DD] --notes FILE X.Y.Z`, where FILE holds the [release notes](build/release/README.md#release-notes) (the AppStream description and the text of the GitHub release). Review and commit CMake and AppStream together.
3. If the Flatpak build image or the KDE runtime changed, bump their pins in `build/flatpak/runtime-pins.conf` in a reviewed commit, as [Image and runtime pins](build/release/README.md#image-and-runtime-pins) describes, and run a real Flatpak build: the offline gate checks consistency, not that the pinned commits still exist. If the AppImage build image changed, put its digest from the Images run in `appimage_image_sha256` of `build/appimage/image.conf` the same way, and build and smoke-test the AppImage (see [AppImage](#appimage)). A fix in FFmpeg needs a new version and SHA-256 in `build/appimage/build-appimage.sh`. If the icon or the AppStream or desktop description changed, review them at small and large sizes against what actually works.
4. Push to `main` and wait for green CI on that exact commit: it runs `build/check.sh`, the Flatpak build, the smoke test and the Flathub lint, and the AppImage build with its smoke test. Read its logs, especially the desktop and AppStream validation and the icon-install check.
5. Tag the commit locally and, with the tag checked out on a clean tree, run `python3 -I build/release/preflight.py --tag vX.Y.Z`. Then push the protected tag: one that fails the workflow's `validate` job cannot be moved. The workflow builds, signs and publishes; `ci-gate` first checks the protection of the `release-signing` environment, and a maintainer approves the `sign-flatpak` deployment of that environment, the only place that holds the signing key, once every build job, `build-appimage` included, has passed its smoke test.

A release candidate follows the same steps with `X.Y.Z-rc.N` and the tag `vX.Y.Z-rc.N`, and publishes on the `beta` Flatpak branch ([Release candidates](build/release/README.md#release-candidates)). The [manual run](build/release/README.md#manual-run) builds without releasing.

## How to work here

- Follow the [code of conduct](CODE_OF_CONDUCT.md).
- Follow the [KDE HIG](https://develop.kde.org/hig/); a deliberate exception states its reason in the change.
- Client settings keep Jellyfin Desktop's names, defaults and values wherever they map to mpv. A setting added, renamed or dropped updates the [settings reference](docs/settings.md) in the same change; `test_settings_parity` fails otherwise.
- A change users or contributors can see updates the [user guide](docs/user-guide.md) or the [architecture overview](docs/architecture.md) in the same change.
- Every new source file starts with its SPDX header (the KDE REUSE convention): `SPDX-FileCopyrightText: 2026 <author>` + `SPDX-License-Identifier: GPL-3.0-or-later`; the metainfo metadata keeps CC0 and the docs carry no header: `REUSE.toml` covers them, `LICENSES/` provides license texts, and `reuse lint` is mandatory in the build image. Verify exceptions and file-level headers when adding third-party files.
- Keep shell scripts POSIX sh (the build runs plain `/bin/sh` inside Fedora images) and oksh/fish out of CI.
- Treat remote metadata (item names, cast text, images) as untrusted input everywhere; see the invariants in the [architecture overview](docs/architecture.md#invariants). Never log or leak the access token.
