<!-- SPDX-FileCopyrightText: 2026 Kinefin contributors -->
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
# Acceptance checklist

The manual rounds that no automated check replaces. The steps to cut a release are in [Releasing](../../CONTRIBUTING.md#releasing), and the release channel, the job table and the recovery procedures are in the [release tooling README](README.md#signed-flatpak-repository). Flathub follows after 1.0.0.

Every box needs evidence and a maintainer decision; no test marks one done. 1.0.0 and the Flathub submission wait for the gates under [Before 1.0.0](#before-100). A green offline preflight does not stand in for them.

## Prerequisites

These hold before any tag:

- [x] The signing key exists and its public part is committed as `build/flatpak/signing-key.asc`.
- [x] The environment `release-signing` has a required reviewer and a deployment tag policy `v*`.
- [x] The secret `FLATPAK_GPG_PRIVATE_KEY` exists only in that environment.
- [x] The tag ruleset and the `main` ruleset are active.
- [x] `flatpak_image_sha256` in `build/flatpak/runtime-pins.conf` is the reviewed image digest (see [Image and runtime pins](README.md#image-and-runtime-pins)).
- [ ] `appimage_image_sha256` in `build/appimage/image.conf` is the reviewed digest of the AppImage image (see [Image and runtime pins](README.md#image-and-runtime-pins)).
- [x] The repository is public.
- [ ] After any change to `release.yml`, a [manual run](README.md#manual-run) of the Release workflow (Actions, Release, Run workflow, which builds without releasing) is green on `main` before the first tag.

## Before 1.0.0

- [x] Implement and validate all v1 movie/TV features. Every feature described in `docs/user-guide.md` must work and have test evidence; edit the guide rather than ship a description of something that does not work yet.
- [x] Run one manual acceptance round on a KDE Plasma Wayland desktop with the installed Flatpak, against a real Jellyfin 12.4 server. Prepare a series with at least three episodes, a film that needs a transcode, and a second Jellyfin client (jellyfin-web in a browser) for the remote-control and SyncPlay steps. A missing prerequisite is recorded as blocked, never as passed. Go in this order, sign-in first and the destructive keyring cases last (on Plasma and on GNOME):
  1. Launch: `--version`; start twice; open a `jellyfin://item/<id>` link while the app runs. One instance stays, the second start and the link raise it, and the About dialog shows the bundle version.
  2. Sign-in: add the server, sign in, quit, start again. No password prompt appears, `servers.json` holds no token and `~/.var/app/io.github.the_beper.Kinefin/data/keyrings/default.keyring` exists. After an update from 0.x every remembered user signs in once more.
  3. Browsing: Home, Movies, TV Shows, a series, an item and Search (Ctrl+F) with the keyboard only and then with Orca, in the light and dark theme and at a window width of 560 px. The Tab order follows the layout, every control has a spoken name and no label is clipped.
  4. Player: direct play a film and the transcoded film; switch audio and subtitles; seek on the trickplay preview; pause; stop. Playback Info names the method, the stop updates Continue Watching in jellyfin-web and the transcode job ends on the server.
  5. The player on real hardware: mpv's rendering, trickplay previews in order, true full screen under KWin, touch input and the Breeze look.
  6. Series: play episode 1 to near its end and let Up Next start episode 2, picking another audio or subtitle language there. The Up Next card and countdown appear, chapters show on the timeline and episode 3 keeps the choice made for the series.
  7. Mini player: go back while a film plays, use its controls, open the player again. Playback continues throughout.
  8. Picture-in-picture: open it, drag to move, drag an edge to resize, close it with KWin's close and with the X, and repeat after moving between screens. The window stays above others, closing returns to the player at the same position, Playback Info still shows hardware decoding and the focus goes back to the main window.
  9. Plasma integration: the media applet, lock screen controls, media keys, KDE Connect from a phone, and Raise from the applet; play for 15 minutes with the screen idle; send a command through the remote-control socket from a host shell. Every control acts on the player, the screen stays on only while playing, and the socket command works.
  10. Downloads and offline: download an episode with an external text subtitle and a film with chapters; pause, quit and resume a large one; switch to Work Offline and play both; watch one past 90 %; go online. The byte count resumes, offline the subtitle track and chapters are there and nothing reaches the server, and online the outbox marks the item watched.
  11. Export: export a completed download to a folder through the portal, restart, export again. The files land in `Movies/` or `Series/Season XX/`, and the grant survives the restart or the control says it does not.
  12. Restart while opening: start a film and kill the app (`flatpak kill io.github.the_beper.Kinefin`) while it opens, then start again. After the server's timeout no phantom session remains in its dashboard, and a new play works.
  13. Remote control and SyncPlay: from jellyfin-web, list sessions, pause, resume and stop; create a SyncPlay group with the app and the browser, play, seek and leave. Commands act within a second and the group stays in step.
  14. Playlists: create, reorder, rename and delete one; open one shared by another user. Edits persist in jellyfin-web and a non-owner's edit is refused with a message.
  15. Italian: start with `LANGUAGE=it`. Main pages, player and dialogs are in Italian, with no English fallback in new strings.
  16. Keyring: on Plasma and on GNOME, with the keyring locked, check that Kinefin asks for the unlock or for the password again instead of failing; on a session without a Secret portal, check that sign-in works and the next start asks for the password. Then sign out and run `--delete-profile` on a second profile. `flatpak info --show-permissions` lists no `kwalletd6`, and `flatpak uninstall --delete-data` removes `keyrings/`.

  Not in this round: other distributions, GPUs and compositors, OpenSubtitles (needs an OpenSubtitles.com account), Cast to a DLNA renderer and to a Google Cast device, and server-driven token expiry (needs an administrator). Save redacted logs and screenshots; never upload tokens.

## Release and installation review

- [x] Push the protected `vX.Y.Z` tag at the accepted `main` commit, following the [release flow](../../CONTRIBUTING.md#releasing). Do not move an existing release tag.
- [ ] Confirm `release.yml` is green from that real tag, every job of the [job table](README.md#signed-flatpak-repository) included: both `build-flatpak-<arch>` jobs, `build-appimage`, the approved `sign-flatpak` deployment, the `check-bundle` install check, the signed attestation and the final tag recheck before the release is published.
- [x] Enable Pages after the first publication, as described in [First publication](README.md#first-publication).
- [x] After the first pre-release, with a real client: install from `https://the-beper.github.io/Kinefin/kinefin.flatpakref` and check the `GPGKey` bytes of the site files against `build/flatpak/signing-key.asc`.
- [x] After the second pre-release: `flatpak remote-info --log kinefin io.github.the_beper.Kinefin` shows the commit of the first one as the parent.
- [ ] Download all six public assets (`Kinefin-x86_64.flatpak`, `Kinefin-aarch64.flatpak`, `Kinefin-x86_64.AppImage`, `Kinefin-x86_64.AppImage.zsync`, `PROVENANCE.json`, `SHA256SUMS`) on a separate machine and check them as [Verify a downloaded release](README.md#verify-a-downloaded-release) describes: the source commit and an independent digest of each bundle with `verify_release_assets.py`, the build signer of every artifact with `verify_attestation.py`. Each bundle must also install on its own, without the remote (the aarch64 one on an aarch64 machine).
- [x] Install and launch the downloaded Flatpak on a KDE Plasma Wayland host. Confirm icon, desktop protocol, localization, first-run login, library browsing, video playback and quit/reopen; preserve anonymized evidence.
- [ ] On an aarch64 machine with KDE Plasma Wayland, install from the remote (`kinefin.flatpakref`, no local bundle): `flatpak info io.github.the_beper.Kinefin` shows the `aarch64` arch, the app starts, signs in and plays a video, and a later release arrives with `flatpak update`. On an x86_64 machine the same remote installs and updates the x86_64 app.

## AppImage review

The AppImage is checked on a real tag and a real desktop. Nothing here is covered by the smoke test, which runs offscreen in containers.

- [ ] From a real candidate tag: the attestation covers the four artifacts (both bundles, the AppImage and its `.zsync` file), the release has six uploads, and `./Kinefin-x86_64.AppImage --appimage-updateinfo` of the candidate prints its own tag.
- [ ] Gear Lever and AppImageUpdate offer nothing for a 0.x release, because `latest` skips pre-releases. The first zsync update, from the last 0.x release to 1.0.0, is checked at 1.0.0 only.
- [ ] On KDE Plasma Wayland, with a throw-away profile and the Flatpak not running: start the AppImage from Gear Lever and from a shell; the theme follows the desktop; the portal dialog opens for an export folder, a subtitle file and an image; the token is stored in the KWallet folder `io.github.the_beper.Kinefin` and no password is asked after a restart.
- [ ] On the same desktop: VA-API hardware decoding on AMD and on Intel (Playback Info), HDR output on an HDR screen, the picture-in-picture surface, passthrough and the audio device list, a gamepad, the media applet with its icon, a notification at the end of a download run, the screen kept on while playing, `jellyfin://` through the entry that Gear Lever writes, `LANGUAGE=it`, and subtitles with the host's fonts.
- [ ] Side by side with the Flatpak: whichever starts second raises the first and exits, and the two keep separate data.
- [ ] On GNOME: sign-in with gnome-keyring, the screen kept on while playing, and the portal dialog.
- [ ] On a machine with an NVIDIA GPU: the bundle's loader finds the host's `libcuda.so.1` and `libnvcuvid.so.1`, and `hwdec=auto-copy` picks `nvdec-copy` (Playback Info). With no such machine this is recorded as blocked, never as passed.

## Flathub submission (separate manual approval)

The Flathub manifest is written by hand in the Flathub repository, as [Flathub's requirements](https://docs.flathub.org/docs/for-app-authors/requirements) ask: nothing in this repository generates, checks or submits it, and the release workflow does not publish to Flathub.

- [ ] Write the manifest with Kinefin as a `type: git` source holding the release tag and its full commit, the module pins and the reviewed `finish-args` of the checked-in manifest, and no local-build comments.
- [ ] Provide real application screenshots, final AppStream content and verified permissions. Do not submit mockups as application screenshots.
- [ ] Lint it with `flatpak-builder-lint manifest`, build, install and run it with Flatpak Builder in a clean environment, never the host installation, resolve review findings, and submit it through Flathub's normal review flow.
