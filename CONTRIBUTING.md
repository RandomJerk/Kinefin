# Contributing to Kinefin

This page covers building, checking, packaging and the working rules. The [architecture overview](docs/architecture.md) maps the source code.

## Repository layout

| Path | Content |
| --- | --- |
| `build/Containerfile` | The build/check image (Fedora 45, Qt 6/KF6/ECM, mpv-devel, gettext) |
| `build/build-env.sh` | Runs any command in that image: the only supported way to build and check locally |
| `build/check.sh` | Every automated check (clang-format, cppcheck, build, ctest, qmllint, metainfo, desktop file, translation consistency, Python contract tests, release simulation, `reuse lint`, catalogs): the one list |
| `build/dev-run.sh` | Builds the dev tree and runs it on the desktop's Wayland session from the build image, with its data on a tmpfs (nothing outlives the run, the installed Flatpak's data is untouched), so a change can be tried against a server without a Flatpak build; `--shots=home,movies,...` instead renders one PNG per step offscreen into `tmp/shots`. The image is `build/dev.Containerfile` (the build image plus the Breeze style and the KDE platform theme). `.env` in the repository root (git-ignored, `chmod 600`) with `KINEFIN_DEV_SERVER`, `KINEFIN_DEV_USER` and `KINEFIN_DEV_PASSWORD` signs the dev build in at every start (a compile option, `KINEFIN_DEV_AUTOLOGIN`, that only this script turns on). It is not the Flatpak: no VA-API decoders (hardware decoding is off), no portals, a private session bus |
| `build/desktop-check.sh` | Reads a running Plasma session and reports on MPRIS, the screen and suspend inhibitions, the token keyring (the Flatpak's keyring file exists and is private) and KRunner (`--act` also controls the player; run it with Kinefin open and a video playing) |
| `build/screenshots.sh` | Renders the screenshots of `docs/images`, light, and `docs/images/dark` (README and user guide) from a library of the CC BY open films of Blender (`tests/DocScene.h`, artwork in `tests/assets/doc`), in a build-image layer with the Breeze style, the KDE platform theme and a nested KWin that draws the title bar and shadow (`build/screenshots/Containerfile`, `build/screenshots/shoot.sh`); it needs the host's GPU. The metainfo screenshots point at the same PNGs and state their size, which follows the window size of the test. Run it after a change of the look and commit the new PNGs |
| `build/flatpak/` | The Flatpak image (`Containerfile`), the manifest (`io.github.the_beper.Kinefin.yml`), and its build/test scripts |
| `build/release/` | Version bump, Flatpak source/runtime/permission/Action gates, Flathub manifest generator, artifact verification, attestation checks, signing-environment check, signed-repository scripts, release publisher and acceptance checklist |
| `cmake/` | The vendored `FindLibmpv.cmake`, and `KinefinTests.cmake`, the project's own function that registers the C++ tests |
| `data/` | Desktop file, AppStream metainfo and icons (`icons/hicolor`: the scalable SVG source and the 128/256 px PNG renders) |
| `po/` | Gettext: `LINGUAS`, `POTFILES.in`, `extract.sh`, per-language catalogs |
| `docs/` | The user guide, the settings reference and the architecture overview |
| `src/`, `tests/` | The application and its tests, mapped in the [architecture overview](docs/architecture.md); `tests/fixtures/` is the server-response corpus the fake server replays; `tests/tooling/` holds the Python tests of the build, CI and release scripts |
| `third_party/` | The vendored mpvqt renderer, KWin's picture-in-picture protocol and the Google Cast root certificates; [THIRD_PARTY.md](THIRD_PARTY.md) lists them with every other component and its license |
| `scripts/testing/` | The read-only Jellyfin API probe (`probe_jellyfin.py`), which `tests/test_contracts.py` runs against the fixtures |
| `scripts/po.py` | Status, listing and writing of the gettext catalogs (`po/*.po`) |

## Building

The build image exists because a bare host `cmake` misses ECM and friends; Fedora's own packages don't give a reproducible environment. Inside, `QT_QPA_PLATFORM=offscreen` is set for you.

```sh
build/build-env.sh cmake -S . -B "${KINEFIN_BUILD_DIR:-/buildtmp/check}" -G Ninja -DBUILD_TESTING=ON
build/build-env.sh cmake --build "${KINEFIN_BUILD_DIR:-/buildtmp/check}"
build/build-env.sh ctest --test-dir "${KINEFIN_BUILD_DIR:-/buildtmp/check}" --output-on-failure -j 4
```

A C++ test is one `kinefin_add_test(<name> ... LIBS <libraries>)` call in `CMakeLists.txt`: it builds `tests/test_<name>.cpp` as `test_<name>` and registers the CTest test `<name>`. The function and its options (`SOURCE_DIR`, `DBUS`, `OFFSCREEN`, `I18N`, `INCLUDES`) are in `cmake/KinefinTests.cmake`.

The UI tests are one executable per area, listed under [UI tests](#ui-tests): each runs all of its functions in one process, and the areas run side by side under `-j`. `KINEFIN_TEST_TIMEOUT_SCALE` (integer 1 to 10, default 1) multiplies every wait of the UI tests; CI sets it to 3. One UI test alone: `build/build-env.sh /buildtmp/check/bin/test_ui_<area> <function>`. Screenshots for a UI review: `KINEFIN_SHOTS=<directory inside the checkout> build/build-env.sh /buildtmp/check/bin/test_ui_screenshots visualTourWhenRequested` walks Home, a library, the details page (wide and narrow), the track list and the edit dialogs and saves one PNG per step; without the variable the test skips. The directory must be inside the checkout because the build container mounts only that.

`build/check.sh` uses ccache automatically when the image has it (cache in `/buildtmp/ccache`, the same build volume); CI restores the newest cache of that directory with `actions/cache`; only a push to main saves a new one, and `build/ci/prune_caches.py` keeps the two newest.

The build tree defaults to `/buildtmp/check` (a named podman volume that build-env.sh mounts, incremental between runs). Keep CMake build trees outside the checkout: the `dist/` tree is scanned by the REUSE gate, which would otherwise have to cover the fetched third-party mpvqt sources. `dist/` is not in git. To run the built app in the container you are on your own: playback needs a real session; do that on the host once it can be host-built, or inside the container for offscreen-only experiments.

mpvqt 1.2.1 is fetched by the root `CMakeLists.txt` (`FetchContent`, SHA256 pinned); the Flatpak manifest pins the same tarball and points `KINEFIN_MPVQT_URL` at it, so the two pins must move together. Its renderer is replaced by the copy in `third_party/mpvqt/` (the patch step of `FetchContent`); a new mpvqt version needs that copy diffed against its own renderer first.

The `find_package` calls of the root `CMakeLists.txt` declare the minimum versions of the other dependencies, and are the only place that lists them. CI builds against two sets: the Fedora 45 packages of the build image, at the digest pinned in `ci.yml` (`images.yml` rebuilds the image weekly, and the pin moves only with a reviewed commit), and the KDE runtime named by `runtime-version` in the Flatpak manifest, at the commits of `build/flatpak/runtime-pins.conf`. No CI job builds at the declared minimums, so a minimum is a declaration that nothing tests.

The picture-in-picture window's KWin surface (`src/app/PipSurface.cpp`, the `xx_pip_v1` protocol vendored in `third_party/wayland/`) and the HDR output (`src/app/HdrVideoWindow.cpp`, `HdrColorManagement.cpp`) use QtWaylandClient's private headers. The build image has them (`qt6-qtbase-private-devel`) and so has the Flatpak SDK, so both builds compile the picture-in-picture surface and the HDR output (CMake prints `KWin picture-in-picture surface (xx_pip_v1): ON` and `HDR video output (color-management-v1): ON`). The offscreen tests still get the ordinary-window fallback.

After changing `build/Containerfile`, rebuild the local image before checking:

```sh
podman build -t localhost/kinefin-build:fedora45 -f build/Containerfile build
```

CI runs `check` and `gates` in `ghcr.io/the-beper/kinefin-build` selected by digest (the `image` literal of both jobs in `ci.yml`, kept equal by a test), and its `flatpak` job pulls the `kinefin-flatpak` digest of `build/flatpak/runtime-pins.conf` like the release does, so a CI result does not depend on when an image was last rebuilt. `images.yml` rebuilds both images on a push to `main` that changes a Containerfile or `images.yml`, and every week, and pushes the `:fedora45` tag, but no job waits for it or pulls it. An image change is therefore two commits: the Containerfile, then, after reviewing the Images run on `main`, a commit that bumps the digests from the Digest lines of its summary, whose CI is the first to run in the new image. Never delete an untagged version of these packages on ghcr while a pin names its digest: the pin would stop resolving.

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

`build/check.sh gates` runs what needs no build (formatting, cppcheck, metainfo, catalogs, the Python tests, the release simulation, REUSE) and `build/check.sh build` the build, the tests and qmllint; with no argument both run, the gates first, and CI runs them as two jobs side by side. Every test has a 15-minute timeout. With `KINEFIN_RELEASE_SIMULATION=false` it skips the release simulation, which CI does for a pull request that touches no release script. With `CI` set, `build/check.sh` reruns the failed tests once and prints a warning, so that a timing flake of the UI tests costs one rerun instead of the whole job; locally a failure fails at once. In CI the `changes` job also runs the static checks (shellcheck, actionlint, zizmor) and the release source verifiers (`build/release/preflight.py`) before the long jobs start.

`tests/shell_smoke.py` starts the binary offscreen five times (Servers, then Settings, About, the sign-in page and Home through the `KINEFIN_START_PAGE` start-up hook; the sign-in page and Home open without a session) and fails on any QML problem. Run it before proposing a commit. Shell scripts (`build/`, `scripts/`, `po/`) are clean for the ShellCheck version pinned in `ci.yml` (`--severity=warning`); C++ code follows the Qt-like style of `.clang-format` (LLVM base with explicit knobs: the image's clang-format has no `Qt` preset). Run `clang-format -i <files>` before proposing, because the image gate fails on drift. `.editorconfig` governs the non-C++ text files.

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
build/flatpak/build-flatpak.sh                 # dist/Kinefin-x86_64.flatpak
KINEFIN_EXPECT_VERSION=X.Y.Z build/flatpak/test-flatpak.sh dist/Kinefin-x86_64.flatpak
```

The build script installs the org.kde runtime at commits recorded in `build/flatpak/runtime-pins.conf` and refuses to run outside rootless podman. The runtimes live in the podman volume `kinefin-flatpak`; the flatpak-builder state (module cache, sources, ccache) lives in the volume `kinefin-flatpak-state`, or in the host directory `KINEFIN_FLATPAK_STATE_DIR`, which CI restores on every run and saves after a push to main, with a key per month and without the build trees (the release job has none and builds clean). The About dialog of a local bundle shows its build time (`YYYY.MM.DD.HHMM`, the host's local time, or `KINEFIN_BUILD_ID` when set) in place of the version; a build with `CI` set (every workflow) keeps the version, and `--version` and the server always get the version of `CMakeLists.txt`. `test-flatpak.sh` installs the bundle into a throwaway container `HOME`, checks the version, installed sandbox permissions and raster icons, the VA-API DRM backend in libmpv (default hardware decoding needs it), D-Bus single-instance behaviour, the MPRIS name, the remote-control socket (private, with its welcome, taken back after a killed instance), private profile storage and QML start-up. A real Plasma/Wayland host is still needed for playback, the keyring and the Secret portal, other portals and GUI acceptance.

The `repo-update` CI job (after `flatpak`, on a plain `ubuntu-24.04` runner, so with Ubuntu's own flatpak and ostree) runs `build/flatpak/test-repo-update.sh` against the repository the `flatpak` job built (`dist/flatpak-repo`). With a real flatpak and ostree, throwaway keys and a local web server, it makes a first and a second release through the release scripts and checks that an installed client updates, that a commit signed by another key is refused, that the signed bundle installs with only its embedded key while a bundle with another key is refused, and that the served `.flatpakref` installs. It also puts a release candidate through the same scripts as the branch `beta` and checks that its bundle installs as `//beta` beside `//stable`. Locally, after a Flatpak build, run it in the Flatpak image: `podman run --rm --security-opt label=disable -v "$PWD:$PWD" -w "$PWD" localhost/kinefin-flatpak:fedora45 build/flatpak/test-repo-update.sh dist/flatpak-repo` (rebuild the image first when its `Containerfile` changed).

`build/build-env.sh build/release/simulate.sh` runs the release scripts against fake tools (`check.sh` includes it, and CI also runs it with Ubuntu's dash).

The weekly `Sources` workflow (`.github/workflows/sources.yml`, also started by hand, never on a pull request) runs `flatpak-external-data-checker --check-outdated` on the manifest. It only reads, and it fails when a module with an `x-checker-data` marker (mpv, libplacebo, uchardet, qtkeychain, mpvqt) has a newer upstream release. Whether it also fails when a pinned git tag no longer points at its commit or an upstream cannot be reached is not verified. It does not look for newer releases of hwdata, libdisplay-info and libass (no marker), kirigami-addons (its version follows the Fedora package of the build image) or qtwebsockets (its tag is the Qt version of the KDE runtime). The checker image is pinned by digest in the workflow and bumped by hand, and GitHub disables a scheduled workflow after 60 days without repository activity.

No automated security-advisory feed is checked for the bundled modules, so a maintainer reads the release notes of each update. The libraries of the KDE runtime come from Flathub, not from the manifest, so no check here covers them.

## Translations

Strings are `i18n()` calls (QML: plain `i18n()` injected with `KLocalization::setupLocalizedContext()` from `KF6::I18nQml`). The project requires KF6 >= 6.24, the first Kirigami with `Kirigami.StyleHints` (the KDE 6.11 Flatpak runtime ships Kirigami 6.32). When a file gains its first translatable string, add it to `po/POTFILES.in` in the same change (the extraction script fails otherwise), then regenerate `po/kinefin.pot` with `build/build-env.sh po/extract.sh` and fill `it.po` (`python3 scripts/po.py todo` lists the pending entries). `en.po` repeats the msgid. Catalogs are compiled by the CMake install (ECM PO); `po/extract.sh --check` must verify real source extraction, and `po.py status --strict` must report zero pending per language or the check fails.

`po/kinefin.pot` is generated: never edit it by hand.

Action labels follow the KDE HIG ellipsis rule ([Text and labels](https://develop.kde.org/hig/text_and_labels/#ellipses)):

- End a label with `…` (the U+2026 character, never three periods) when the action always requires additional user input before it completes, such as a dialog, a picker or a confirmation.
- Leave it off when the action completes at once or only toggles state (`Mark as Watched`, `Download`, `Ask for Password`).
- An entry that opens a popup submenu shows the menu arrow, not an ellipsis.
- A dialog title repeats the action's wording without the ellipsis (`Delete Media…` opens `Delete Media`).

## Releasing

A release publishes the app to Kinefin's signed Flatpak repository and attaches the signed bundle, `PROVENANCE.json` and `SHA256SUMS` to a GitHub release. The channel (URL, remote, branch), the job table, the version rules, the pins, the one-time signing setup and the recovery procedures are in the [release tooling](build/release/README.md#signed-flatpak-repository); the manual rounds, the gates for 1.0.0 and the Flathub submission are in the [acceptance checklist](build/release/ACCEPTANCE.md).

1. Run `python3 -I build/release/preflight.py` for the offline source gates, then `build/build-env.sh build/check.sh` for the native and container checks. The release-script simulation and the real-client repository test are described under [Flatpak](#flatpak).
2. Run `git fetch --tags`, because the bump refuses a version that has a tag or is below one, and reads local tags only. Then prepare the version with `build/release/version-bump.sh [--dry-run] [--date YYYY-MM-DD] --notes FILE X.Y.Z`, where FILE holds the [release notes](build/release/README.md#release-notes) (the AppStream description and the text of the GitHub release). Review and commit CMake and AppStream together.
3. If the Flatpak build image or the KDE runtime changed, bump their pins in `build/flatpak/runtime-pins.conf` in a reviewed commit, as [Image and runtime pins](build/release/README.md#image-and-runtime-pins) describes, and run a real Flatpak build: the offline gate checks consistency, not that the pinned commits still exist. If the icon or the AppStream or desktop description changed, review them at small and large sizes against what actually works.
4. Push to `main` and wait for green CI on that exact commit: it runs `build/check.sh`, the Flatpak build and the smoke test. Read its logs, especially the desktop and AppStream validation and the icon-install check.
5. Tag the commit locally and, with the tag checked out on a clean tree, run `python3 -I build/release/preflight.py --tag vX.Y.Z` (for a release it also dry-runs the Flathub manifest). Then push the protected tag: one that fails the workflow's `validate` job cannot be moved. The workflow builds, signs and publishes; `ci-gate` first checks the protection of the `release-signing` environment, and a maintainer approves the `sign-flatpak` deployment of that environment, the only place that holds the signing key.

A release candidate follows the same steps with `X.Y.Z-rc.N` and the tag `vX.Y.Z-rc.N`, and publishes on the `beta` Flatpak branch ([Release candidates](build/release/README.md#release-candidates)). The [manual run](build/release/README.md#manual-run) builds without releasing.

## How to work here

- Follow the [code of conduct](CODE_OF_CONDUCT.md).
- Follow the [KDE HIG](https://develop.kde.org/hig/); a deliberate exception states its reason in the change.
- Client settings keep Jellyfin Desktop's names, defaults and values wherever they map to mpv. A setting added, renamed or dropped updates the [settings reference](docs/settings.md) in the same change; `test_settings_parity` fails otherwise.
- A change users or contributors can see updates the [user guide](docs/user-guide.md) or the [architecture overview](docs/architecture.md) in the same change.
- Every new source file starts with its SPDX header (the KDE REUSE convention): `SPDX-FileCopyrightText: 2026 <author>` + `SPDX-License-Identifier: GPL-3.0-or-later`; the metainfo metadata keeps CC0 and the docs carry no header: `REUSE.toml` covers them, `LICENSES/` provides license texts, and `reuse lint` is mandatory in the build image. Verify exceptions and file-level headers when adding third-party files.
- Keep shell scripts POSIX sh (the build runs plain `/bin/sh` inside Fedora images) and oksh/fish out of CI.
- Treat remote metadata (item names, cast text, images) as untrusted input everywhere; see the invariants in the [architecture overview](docs/architecture.md#invariants). Never log or leak the access token.
