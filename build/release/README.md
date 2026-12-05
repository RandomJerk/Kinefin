<!-- SPDX-FileCopyrightText: 2026 Kinefin contributors -->
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
# Release tooling

The scripts and gates behind a Kinefin release: the version bump, the verifiers, the signed-repository scripts, the AppImage build and the publisher. The steps to cut a release are the numbered flow under [Releasing](../../CONTRIBUTING.md#releasing) in CONTRIBUTING.md, and the manual rounds before 1.0.0 are in [ACCEPTANCE.md](ACCEPTANCE.md).

## Signed Flatpak repository

A release publishes the app commit of each arch (x86_64 and aarch64) to one OSTree repository and attaches the signed bundle of each arch to the GitHub release, together with the x86_64 AppImage and its `.zsync` file, which have no repository: they are built beside the Flatpaks and only attested. The channel of the Flatpak is:

- URL: `https://the-beper.github.io/Kinefin`, served by GitHub Pages from the `gh-pages` branch.
- Flatpak remote: `kinefin`. Flatpak branch: `stable`, or `beta` for a [release candidate](#release-candidates).
- Site files: `kinefin.flatpakref`, `kinefin.flatpakrepo`, `icon.svg` and the repository under `repo/`.

Releases below 1.0.0 are pre-releases that are never "latest"; from 1.0.0 a release is the latest. Do not link `releases/latest` anywhere: it does not resolve while only pre-releases exist. Flathub, when it comes, is a second remote for the same app id `io.github.the_beper.Kinefin`, and moving users from one remote to the other is a separate decision.

The commits are signed with an ed25519 key without expiry, user id "Kinefin Flatpak repository"; the fingerprint is in the [user guide](../../docs/user-guide.md#check-the-signature). The public part is `build/flatpak/signing-key.asc`. The private key exists only as the secret `FLATPAK_GPG_PRIVATE_KEY` of the environment `release-signing` and in the maintainer's offline copy.

| Job | Does | Permissions |
| --- | --- | --- |
| `validate` | tag, CMake, AppStream, main ancestry, newest tag; outputs the version and the Flatpak branch (`stable` or `beta`) | contents: read |
| `ci-gate` | checks the protection of `release-signing` (`check_signing_env.py`), then waits for the green CI run of the commit on main | contents, actions: read |
| `build-flatpak-x86_64`, `build-flatpak-aarch64` | one job per arch, each on a runner of that arch (`ubuntu-24.04`, `ubuntu-24.04-arm`), no emulation, identical apart from the arch and the runner: pinned image (by digest), builds on an anonymous clone of gh-pages (a candidate: on an empty folder), smoke test, exports the unsigned commit of its arch; each reports only its own hashes, image digest and artifact ids, the jobs do not cancel each other, and the approval below is asked only when both are green | contents, packages: read |
| `build-appimage` | the x86_64 AppImage and its `.zsync` file on `ubuntu-24.04`: pulls the pinned image (by digest, see [Image and runtime pins](#image-and-runtime-pins)), builds with the update information of the run (`latest` for a release, the tag for a candidate), smoke test on five distributions with the version of the tag; checks the `.zsync` file and the update information of the real AppImage with the checks of `verify_release_assets.py` against the run's tag (a candidate must carry its own); reports its own hashes, image digest and the artifact ids of its two files; no secret, and the approval below waits for it too | contents, packages: read |
| `prepare-flatpak` | unsigned repository on top of gh-pages with the commits of every arch (a candidate: a new one, without appstream), summary, appstream for a release, list of refs to sign; no secret | contents: read |
| `check-flatpak` | a second keyless job checks what prepare made | contents: read |
| `sign-flatpak` | the only job with the signing key, which needs every build job including `build-appimage`: environment `release-signing` (a maintainer approves it, once, when every build passed its smoke test), secret `FLATPAK_GPG_PRIVATE_KEY`; its first step checks the environment's protection again | contents, actions: read |
| `finish-flatpak` | checks the signed repository with a client (no deploy), writes the signed bundles `Kinefin-x86_64.flatpak` and `Kinefin-aarch64.flatpak` (public key embedded) and, for a release, the site archive | contents: read |
| `check-bundle` | one leg per arch, each on a runner of that arch (`ubuntu-26.04`, `ubuntu-26.04-arm`): the only job that installs (deploys) a signed bundle, in a scratch user installation with only the key embedded in the bundle; checks that the installed commit is the listed app commit of that arch and is signed by the pinned key; passes nothing on, it only passes or fails (`check-flatpak-bundle.sh`) | contents: read |
| `attest` | needs every `check-bundle` leg and `build-appimage`; has no checkout and runs no repository code: downloads the two AppImage files by artifact id into `leg-appimage/appimage` and `leg-appimage/zsync`, checks the four attested files with `sha256sum -c --strict` and attests them in one step, one subject per file (Sigstore, `actions/attest`) | contents: read, id-token: write, attestations: write, artifact-metadata: write |
| `verify` | attestation of every artifact, the zsync header and update information of the AppImage, `PROVENANCE.json`, `SHA256SUMS` | contents, attestations: read |
| `publish` | the only job that writes: draft release, the six assets, pushes the site to gh-pages (a release only; the old head is kept as `gh-pages-previous`), waits until Pages serves the new summary, then publishes the release; refuses a tag that is not above the published releases in the order of `verify_release.py` | contents: write, attestations: read |

The table is the tag run; the [manual run](#manual-run) stops before `sign-flatpak`. Every signing step accepts only the app refs of the run's branch, `app/io.github.the_beper.Kinefin/<arch>/stable` (`.../beta` for a candidate) for each arch, and for a release the appstream refs of both arches, so a compromised build job cannot get a runtime, another app or the other branch signed. Each arch has its own refs file (`refs-<arch>.txt`), pinned by its own SHA-256, which may hold only the app ref of that arch, so a compromised build job cannot get the other arch's ref signed. The AppImage files follow the same rule: `build-appimage` uploads each file as an artifact of its own and reports the id of each, `attest`, `verify` and `publish` download them by those ids into `leg-appimage/appimage` and `leg-appimage/zsync`, and `verify` and `publish` (`attest` runs no script) use `place-leg-file.sh` to take the one expected file from each folder. `publish` takes them again from `build-appimage` instead of from the artifact of `verify`, and checks their hashes against the outputs of `build-appimage` before it reads them. The two build jobs are not a matrix, whose legs share one `outputs` map that the last leg to finish decides: the pins of an arch (`commits_sha256`, `refs_sha256`, `image_digest`) and the ids of its two artifacts are outputs of the job of that arch alone, and every later job reads them from that job only. The files of an arch are downloaded by that artifact id, never by name or pattern, into a folder of the arch (`leg-commits/<arch>`, `leg-refs/<arch>`), and `place-leg-file.sh` requires the folder to hold exactly the one expected file (a missing, extra, nested, renamed or linked file fails the job) before it moves it to the folder the scripts read. The two build jobs must start from the same head of gh-pages; otherwise the scripts exit 3 (stale base) and you run all jobs again. Signatures are detached, so signing does not change the commit id: the signed commit is the smoke-tested one. The local simulation and the real-client test of these scripts are described in [CONTRIBUTING.md](../../CONTRIBUTING.md#flatpak).

## Prepare a version

`build/release/version-bump.sh` prepares the two versioned source files for a release or a release candidate. It creates no tag and publishes, pushes and installs nothing. Run it from any directory of a local checkout:

```sh
build/release/version-bump.sh [--dry-run] [--date YYYY-MM-DD] --notes FILE X.Y.Z[-rc.N]
```

`--date` defaults to today's UTC date and `--notes` is required (see [Release notes](#release-notes)). The version is `X.Y.Z` (a release) or `X.Y.Z-rc.N` (a release candidate, N from 1), with no `v` prefix and no leading zeroes. CMake keeps the numeric `X.Y.Z` for both, because its version cannot carry a suffix, and a candidate is named by its AppStream entry and its tag. What a bump does depends on where CMake and the AppStream history stand:

| Argument | When it is accepted | CMake | AppStream history |
| --- | --- | --- | --- |
| `X.Y.Z-rc.N` | CMake is below `X.Y.Z` (the first candidate) | set to `X.Y.Z` | new entry on top, with `type="development"` |
| `X.Y.Z-rc.N` | CMake is `X.Y.Z` and the newest entries are candidates of it with a lower N | unchanged | new development entry on top |
| `X.Y.Z` | CMake is below `X.Y.Z` | set to `X.Y.Z` | new entry on top |
| `X.Y.Z` | CMake is `X.Y.Z` and the newest entries are its candidates (the promotion) | unchanged | those candidate entries are removed, then the new entry goes on top |

The order of the releases is the one of `verify_release.py`: a candidate sorts below its release and above the previous one. The bump compares the version with the local `vX.Y.Z` and `vX.Y.Z-rc.N` tags (other tag names are ignored):

| Version | Must be above |
| --- | --- |
| `X.Y.Z` | every stable tag; candidate tags do not count, so a fix such as 1.0.1 stays possible while 1.1.0-rc.1 is out |
| `X.Y.Z-rc.N` | every stable tag, by `X.Y.Z`, and every candidate tag of the same `X.Y.Z`, by N; candidates of other versions do not count |

The version must have no tag yet. Only local tags are read, so run `git fetch --tags` first. A bump aborts without writing a file on any of these:

- invalid XML, a duplicate or newer AppStream release, an existing tag or one that breaks the order;
- a Git failure or a folder outside a checkout;
- a missing, unreadable or empty notes file, and malformed input;
- a candidate of a version that is already released or below CMake, a candidate that does not follow the ones on top, candidate entries of another version in the history, or CMake below the version of the history's candidates;
- a screenshot link that is not a file of `docs/images` in this repository, or a linked screenshot that the commit the bump sits on lacks or that has uncommitted changes;
- a result that fails `verify_release.py` for the new tag.

The bump also moves every screenshot link of the metainfo to the commit it sits on (`https://raw.githubusercontent.com/the-beper/Kinefin/<commit>/docs/images/...`), because Flathub wants screenshots linked at a tag or a commit, never at a branch. That commit is already on GitHub when the bump commit is pushed, so the CI run of the bump, which the release waits for, composes the AppStream catalogue with its screenshots; a link at the new tag would not resolve before the tag is pushed. A rebase of the bump before its push rewrites that commit, and the `changes` job of CI then fails on the links: drop the bump commit and bump again on the new history. Review and commit `CMakeLists.txt` and `data/io.github.the_beper.Kinefin.metainfo.xml` together. The script does not handle the image digest, the runtime pins, the artwork or the manual checks.

## Release metadata

`verify_release.py` owns the version grammar and the release order that `version_bump.py` and `publish_release.py` reuse. A version is `X.Y.Z` or `X.Y.Z-rc.N`, with ASCII digits, no leading zeroes and N from 1. For a tag it requires:

- `project(kinefin VERSION ...)` in `CMakeLists.txt` is the numeric `X.Y.Z` of the tag;
- the newest AppStream `<release>` entry is the version of the tag and has a non-empty `<description>` (the entries before notes were required have none and are not checked);
- every entry has a valid date and the history is in descending order, a candidate sorting below its release;
- the rest of the history follows the tag:

| Tag | Newest AppStream entry | Rest of the history |
| --- | --- | --- |
| `vX.Y.Z` | `X.Y.Z`, without `type` or with `type="stable"` | no development entry anywhere: the release replaces its candidates |
| `vX.Y.Z-rc.N` | `X.Y.Z-rc.N` with `type="development"` | below it only candidates of the same `X.Y.Z` with a lower N, then the earlier releases |

Every candidate entry has `type="development"` and no other entry has it.

The release workflow adds two checks: the tagged commit is on `main`, and the tag may follow the other release tags (`--require-newest`, which reads `git tag -l 'v*'` and ignores other names, with the order of the table under [Prepare a version](#prepare-a-version)).

A run without a tag asks for the version of the sources with `--current`. It checks the CMake version against the newest AppStream entry like the tag check does (the entry is read as the tag of a candidate when it is a candidate of the CMake version) and prints `X.Y.Z`, also for a candidate. It cannot be combined with a tag or `--require-newest`. `--outputs`, with a tag or with `--current`, prints the two lines of a workflow step output instead: `version=X.Y.Z` (the numeric core, which the Flatpak smoke test expects) and `branch=stable` or `branch=beta`. With a tag the success message then moves to stderr, so stdout holds only those lines.

## Release notes

`--notes FILE` of the bump is UTF-8 text: paragraphs separated by blank lines, and consecutive lines that start with `- ` form one list. They are escaped as XML, so `&`, `<` and `>` need no care. Write them for users, because they go to two places (in the GitHub release the Markdown specials are escaped, so `*` and `_` show as typed):

- the `<description>` of the new AppStream release, which software centers show;
- the text of the GitHub release: `release_notes` in `publish_release.py` turns the description of the tagged version, read from the metainfo of the checked-out commit, into Markdown paragraphs and `- ` items for `gh release create --notes-file`.

Every bump needs notes, and the promotion of a candidate takes the notes given to it, not those of the candidates. A version with no description is refused before the first request, so no draft exists, and a resumed draft keeps the notes it was created with.

## Verifiers

The gates read the repository and change nothing. Only `verify_attestation.py` and `check_signing_env.py` need GitHub (network and a token); the others are offline. The CI `changes` job runs `preflight.py` once, which is the one list of the verifiers that take no argument (`COMMANDS` in the script); the release workflow runs the rest at the points named below.

| Gate | Checks | Command | Runs in | Changes when |
| --- | --- | --- | --- | --- |
| `preflight.py` | The five source gates below, in this order: action pins, runtime pins, Flatpak sources, Flatpak permissions, branding. With `--tag`, also `verify_release.py` for the tag. It verifies no build, live server or desktop session | `python3 -I build/release/preflight.py [--tag vX.Y.Z]` | CI `changes` job; by hand before the tag | a verifier without arguments is added or removed |
| `verify_action_pins.py` | Every `uses:` of the workflows and of `.github/actions/` is a full, nonzero, lowercase 40-character commit, a `docker://` image with a nonzero SHA-256 digest, or a local action or reusable workflow that resolves to a file inside `.github/`. Mutable tags, branches, short SHAs, expressions, YAML aliases and merges and ambiguous `uses:` syntax are rejected. A narrow line-based check, not a YAML parser and not a signature or provenance check; actionlint validates the syntax | `python3 -I build/release/verify_action_pins.py` | `preflight.py` | an action is updated: review the upstream release and resolve its tag to a commit before changing the SHA |
| `verify_runtime_pins.py` | `build/flatpak/runtime-pins.conf` has exactly the keys `sdk`, `platform`, `flatpak_image_sha256` and, for each arch the Flatpak is built for (x86_64 and aarch64), `sdk_commit_<arch>` and `platform_commit_<arch>`, each once; the SDK and platform match `sdk`, `runtime` and `runtime-version` of the manifest; the commits and the image digest are nonzero lowercase SHA-256 values; `build-flatpak.sh` and `test-flatpak.sh` source the file once and hard-code no copy (no assignment of a key, nor of the single-arch names `sdk_commit` and `platform_commit`), and the smoke test mounts it read-only. It also checks `build/appimage/image.conf` (see [Image and runtime pins](#image-and-runtime-pins)). It does not check that the commits or the image still exist: the build does | `python3 -I build/release/verify_runtime_pins.py` | `preflight.py` | the KDE runtime or the build image changes, see [Image and runtime pins](#image-and-runtime-pins) |
| `verify_flatpak_sources.py` | Every downloadable source of the manifest: a git source has a full commit id, an archive or file a nonzero SHA-256, every URL is HTTPS. Mutable branches, missing hashes, extra local directories and YAML layouts it does not know are rejected; Kinefin's module has exactly one `type: dir` source, the checkout, and no git source. Offline: the builder still downloads and verifies the sources | `python3 -I build/release/verify_flatpak_sources.py [--manifest FILE]` | `preflight.py` | a module or source is added or updated; a new source format has to be supported by the script explicitly |
| `verify_flatpak_permissions.py` | App id, KDE runtime and SDK, launch command and every `finish-args` entry against the allowlist in the script. Duplicate and unreviewed grants (new filesystem, broad D-Bus, X11 or host-device access) are rejected. With `--metadata` (the output of `flatpak info --show-metadata`) and `--arch` (the arch of the bundle) it audits an installed bundle | `python3 -I build/release/verify_flatpak_permissions.py [--manifest FILE] [--metadata FILE --arch ARCH]` | `preflight.py`; `test-flatpak.sh` on the installed bundle, before it starts the app | a permission changes on purpose: it needs a security review and an update of the allowlist in the same change, the gate does not replace the review |
| `verify_release_branding.py` | The SVG source, both PNG pixel streams (128 and 256 px), their dimensions and alpha margins, the desktop entry, the AppStream identity and the screenshot links, each a file of `docs/images` at a commit that is an ancestor of HEAD and holds it (it needs the full history) or at the tag of the newest AppStream release. The smoke test also requires both rasters in the installed Flatpak and no scalable SVG (the manifest removes it for AppStream composition). Not a substitute for looking at the artwork on Plasma | `python3 -I build/release/verify_release_branding.py` | `preflight.py` | the icon is edited, see [Icon rasters](#icon-rasters) |
| `verify_release.py` | The tag, the CMake version and the AppStream history agree, in the grammar and order of [Release metadata](#release-metadata). It changes no file and needs no GitHub access | `python3 -I build/release/verify_release.py vX.Y.Z[-rc.N] [--require-newest] [--outputs]`<br>`python3 -I build/release/verify_release.py --current [--outputs]` | release `validate`; `preflight.py --tag` (without `--require-newest`) | the version rules change |
| `verify_release_assets.py` | The files of a release (both bundles, the AppImage and its `.zsync` file, `PROVENANCE.json`, `SHA256SUMS`) against a trusted tag, repository and commit; the `.zsync` header must describe the AppImage (`Filename`, `URL`, `Length`, `SHA-1`), and the ELF section `.upd_info` of the AppImage must be the update information of [the candidate table](#release-candidates), and anything else fails. Missing, symlinked, changed or inconsistent assets, malformed JSON, wrong checksums, a mismatched tag, repository or commit, and a schema that is not the one of the tag are rejected: a tag up to v0.10.0 (candidates included) takes the schema 1 set (one bundle) and a later tag the schema 2 set. It reads files only | `python3 -I build/release/verify_release_assets.py vX.Y.Z DIRECTORY --commit SHA [--expected-sha256 [NAME=]SHA256]... [--repository OWNER/NAME] [--run-id ID] [--image-digest [NAME=]sha256:DIGEST]...` | `verify` job, before the upload; by hand on downloaded assets | the assets or the provenance format change |
| `verify_attestation.py` | GitHub's Sigstore SLSA attestation of the artifacts of the release (the bundles, the AppImage and its `.zsync` file), through `gh`: the signature, the bundle digest, the repository identity, `.github/workflows/release.yml` as the only signer, the full source commit and the exact `refs/tags/vX.Y.Z` ref, and prints how many of the artifacts of the tag it verified (`N of M artifacts`), so that a check of one bundle by hand does not read as the whole release. It fails when `gh` is missing, GitHub is unreachable or the attestation is missing or inconsistent | `python3 -I build/release/verify_attestation.py FILE... --commit SHA --tag vX.Y.Z [--complete] [--repository OWNER/NAME]` | `verify` and `publish` jobs with `--complete`, which requires every artifact of the tag (again on every retry); by hand | the signing workflow or its path changes |
| `check_signing_env.py` | Runs first in `ci-gate` and again as the first step of `sign-flatpak` (tag runs). It accepts administrators bypassing the rules (`can_admins_bypass`), a deliberate choice. The environment `release-signing` has a required reviewer, deployments limited to selected branches and tags, and exactly one deployment policy, the tag pattern `v*`. A missing environment, a weakened rule, an API error or an unexpected reply fails; it never creates or repairs the environment | `GH_TOKEN=TOKEN GITHUB_REPOSITORY=the-beper/Kinefin python3 -I build/release/check_signing_env.py` | first step of `ci-gate`, in a tag run and in a manual run | the protection of the environment changes, together with the [one-time setup](#one-time-setup) |

### Verify a downloaded release

Run `verify_release_assets.py` from a trusted copy of this repository, and give the expected commit from an independent source, not from the downloaded `PROVENANCE.json`. `--expected-sha256` needs a checksum from an independent, trusted channel, given as `NAME=SHA256` for each bundle (without `NAME=` only for a release that has a single bundle, where it is not ambiguous). `--run-id` and `--image-digest` compare against known workflow values, `--image-digest` for one bundle as `NAME=sha256:DIGEST` or for all of them without `NAME=`; without them they are checked only as claims in the manifest. The repository defaults to `the-beper/Kinefin`. `verify_attestation.py` takes any artifacts of the release, for example only the bundle of your architecture, and refuses a file that is not one of the tag's artifacts; with `--complete`, as the workflow calls it, it also refuses a set that lacks one. The artifacts depend on the tag: v0.10.0 and the earlier releases have the x86_64 bundle only (the first version of each artifact is under [GitHub publication](#github-publication)).

This is an integrity check, not authentication. `SHA256SUMS` and `PROVENANCE.json` are unsigned, so anyone able to replace the release files could rewrite all of them consistently, and a matching commit in the manifest is no cryptographic evidence that the commit built the bundle. Compare the SHA-256 of each bundle with a trusted checksum, take the commit and the tag from a trusted source, and authenticate the build with `verify_attestation.py`. A valid attestation proves the recorded GitHub identity of the build and the SHA-256 of the artifact. It does not prove that the workflow was uncompromised, that dependencies were reproduced independently or that the token and the branch and tag protection are configured correctly. Neither check inspects the contents of the bundle.

### Verify a downloaded AppImage

The AppImage has no signature of its own, embedded or detached: its authenticity is the Sigstore attestation, and its integrity is `SHA256SUMS` and the hash you take from a trusted channel. With the release files in one folder and the commit and the tag from a trusted source:

```sh
sha256sum -c --strict SHA256SUMS
python3 -I build/release/verify_attestation.py Kinefin-x86_64.AppImage Kinefin-x86_64.AppImage.zsync --commit SHA --tag vX.Y.Z
./Kinefin-x86_64.AppImage --appimage-updateinfo
```

The last command prints the update information embedded in the AppImage, which must be the one of [the candidate table](#release-candidates). `verify_release_assets.py` reads the same text from the file without running it.

### Icon rasters

The final icon is the 48 px grid SVG `data/icons/hicolor/scalable/apps/io.github.the_beper.Kinefin.svg`, with committed 128 px and 256 px PNG exports for Flatpak and AppStream. After any SVG edit, export both again (Inkscape command line as an example) and run `verify_release_branding.py`:

```sh
for size in 128 256; do
  inkscape data/icons/hicolor/scalable/apps/io.github.the_beper.Kinefin.svg \
    --export-area-page --export-width="$size" --export-height="$size" \
    --export-filename="data/icons/hicolor/${size}x${size}/apps/io.github.the_beper.Kinefin.png"
done
```

The `<branding>` colours of the metainfo, the light and dark `primary` colours that software centres such as Flathub put behind the icon, come from the purple play button so that they contrast with the teal tile: check them again after a change of the icon's colours.

## Image and runtime pins

Two files pin what a release builds in. `build/flatpak/runtime-pins.conf` pins the Flatpak build image and the KDE runtime for the build, the smoke test and the release alike:

| Key | Pins |
| --- | --- |
| `sdk`, `platform` | the KDE SDK and Platform refs, which match `runtime`, `sdk` and `runtime-version` of the manifest |
| `sdk_commit_<arch>`, `platform_commit_<arch>` | their immutable OSTree commits for each arch, `x86_64` and `aarch64`: the build and the smoke test take those of `flatpak --default-arch` and stop on an arch without them |
| `flatpak_image_sha256` | the digest of the `ghcr.io/the-beper/kinefin-flatpak` index, which holds one image per arch, as 64 lowercase hex digits without `sha256:` |

To bump the runtime pins:

1. List the commits of both refs on both arches, in the Flatpak image:

   ```sh
   podman run --rm localhost/kinefin-flatpak:fedora45 sh -c '
     flatpak remote-add flathub https://dl.flathub.org/repo/flathub.flatpakrepo
     for arch in x86_64 aarch64; do for ref in Sdk Platform; do
       flatpak remote-info --log --arch=$arch flathub runtime/org.kde.$ref/$arch/6.11
     done; done'
   ```

   The OSTree commits differ per arch and their subject (`Export org.kde.Sdk`) names no build, so pair the four commits by their export date, the same day for both arches. A bump waits until Flathub has published both arches.
2. Put the commits in `sdk_commit_<arch>` and `platform_commit_<arch>`, in a reviewed commit, and run a real Flatpak build: `verify_runtime_pins.py` checks consistency, not that the commits can still be downloaded. The build installs and verifies the pinned commits of its arch before bundling, and the smoke test checks the same commits before and after it runs the app.

To change the image, open the successful Images workflow run on `main`, review the builds of both arches (`:fedora45-amd64` and `:fedora45-arm64`), and put the digits after `sha256:` in the line of the index that the `flatpak-index` job writes (`ghcr.io/the-beper/kinefin-flatpak:fedora45@sha256:<64 hex digits>`) in `flatpak_image_sha256`, in a reviewed commit. The digest cannot be inferred from this repository, because the GHCR image is private.

`release.yml` and the `flatpak` job of `ci.yml` run `build/release/pull-pinned-image.sh` (its argument is the image, `kinefin-flatpak` by default). It reads the pin from the commit it runs on, pulls `ghcr.io/the-beper/kinefin-flatpak@sha256:<digest>` (podman takes the image of the host's arch from the index), refuses the image unless its architecture is the host's, gives the verified image the local name `build-flatpak.sh` expects and writes the digest it pulled to the step output `digest` and to the job summary. A missing or malformed value, a host arch with no image, or missing credentials, stops the build before any network or Podman operation, and neither a release nor CI's Flatpak build pulls `:fedora45`. Because the digest is part of the tagged commit, a retry rebuilds in the image of that tag, CI tested that image on the same commit, and a new image reaches a release only after its digest was reviewed and committed. The smoke test runs Python 3 in this image, so it fails on an image built without it. The `kinefin-build` image of CI's `check` and `gates` jobs is pinned in `ci.yml`, see [Building](../../CONTRIBUTING.md#building).

`build/appimage/image.conf` pins the AppImage build image with one key, `appimage_image_sha256`, the digest of `ghcr.io/the-beper/kinefin-appimage:arch` as 64 lowercase hex digits without `sha256:`, nonzero, and nothing else in the file. The `appimage` job of `ci.yml` and `build-appimage` of `release.yml` run `build/release/pull-pinned-image.sh kinefin-appimage`, which reads that file, pulls the image by its digest, refuses an image that is not amd64 and a host that is not x86_64 (there is no aarch64 AppImage), tags it `localhost/kinefin-appimage:arch` for `build/appimage/build-appimage.sh` and writes the same `digest` output and job summary line. The script logs podman out of ghcr.io when it exits. To change it, review the Images run on `main` and put the digest of the `kinefin-appimage` leg, from its Digest line, in the file in a reviewed commit, as for the other images. FFmpeg and libmpv are not in the image: their pins (the FFmpeg version and SHA-256 in `build/appimage/build-appimage.sh`, the mpv source of the Flatpak manifest) are in the tagged commit as well. Why a bundled library's fix needs a release is in [SECURITY.md](../../SECURITY.md#scope-and-threat-model).

## One-time setup

A repository admin does this once, in this order, before the first tag.

1. Generate the signing key in a throwaway `GNUPGHOME`, with no expiry (an installed client does not refresh the key), and commit the public part as `build/flatpak/signing-key.asc`:

   ```sh
   export GNUPGHOME=$(mktemp -d)
   gpg --batch --pinentry-mode loopback --passphrase '' --quick-gen-key 'Kinefin Flatpak repository' ed25519 sign never
   fpr=$(gpg --list-keys --with-colons | awk -F: '$1=="fpr"{print $10; exit}')
   gpg --armor --export "$fpr" > build/flatpak/signing-key.asc
   ```

   Keep an offline copy of the private key (`gpg --armor --export-secret-keys`).
2. Create the environment `release-signing` before anything refers to it: a job that names a missing environment makes GitHub create it without protection. It needs you as its required reviewer and a deployment policy limited to the tag pattern `v*`, which `ci-gate` checks before every release:

   ```sh
   gh api -X PUT repos/the-beper/Kinefin/environments/release-signing --input - <<<"{\"prevent_self_review\":false,\"reviewers\":[{\"type\":\"User\",\"id\":$(gh api user --jq .id)}],\"deployment_branch_policy\":{\"protected_branches\":false,\"custom_branch_policies\":true}}"
   gh api -X POST repos/the-beper/Kinefin/environments/release-signing/deployment-branch-policies -f name='v*' -f type=tag
   ```
3. Store the private key as the secret `FLATPAK_GPG_PRIVATE_KEY` of that environment only, then destroy the temporary keyring. `gh secret list` must show no repository-level secret of that name:

   ```sh
   gpg --armor --export-secret-keys "$fpr" | gh secret set FLATPAK_GPG_PRIVATE_KEY --env release-signing
   gpgconf --kill all; rm -rf "$GNUPGHOME"
   ```
4. Create a ruleset for `refs/tags/v*` that blocks update, deletion and non-fast-forward and lets only admins create tags (a moved tag races the publisher's final tag check), and a ruleset for `main` that requires the `required` check of GitHub Actions and blocks force-push and deletion. Keep the default `GITHUB_TOKEN` read-only.
5. Enable Pages from `gh-pages` only after the first `publish` job has pushed the branch, as described next.

### First publication

Pages is not enabled before the first publication, because there is no `gh-pages` branch yet. The first `publish` job pushes it, its Pages wait fails and the release stays a draft. Then enable Pages from `gh-pages` (root) and re-run the failed job:

```sh
gh api -X POST repos/the-beper/Kinefin/pages -f 'source[branch]=gh-pages' -f 'source[path]=/'
```

Never create `gh-pages` by hand: a branch without a signed repository makes `prepare-flatpak` fail. The checks to run with a real client after the first two releases are in [ACCEPTANCE.md](ACCEPTANCE.md#release-and-installation-review).

## Release candidates

A tag `vX.Y.Z-rc.N` (N from 1) goes through the same jobs as a release, with the same signing key and the same approval of `release-signing`, on the Flatpak branch `beta`. `validate` prints the branch (`verify_release.py --outputs`), and every job that builds, prepares, checks, signs or bundles gets it as `KINEFIN_FLATPAK_BRANCH`. The scripts take the app ref from it (`flatpak-lib.sh`): a candidate run refuses a `stable` ref in a refs file or in the sign list, a stable run refuses `beta`, an unset variable means `stable`, and any other value, an empty one included, is refused.

| | Release `vX.Y.Z` | Candidate `vX.Y.Z-rc.N` |
| --- | --- | --- |
| Flatpak refs | `app/io.github.the_beper.Kinefin/<arch>/stable` | `app/io.github.the_beper.Kinefin/<arch>/beta` |
| Repository | the repository on `gh-pages`, continued by a new commit | a new repository with one commit per run: no clone of `gh-pages`, no list of published releases, a refs file with a base is refused |
| `gh-pages` | the site is pushed | never read or written |
| GitHub release | a pre-release below 1.0.0, otherwise the latest | a pre-release, never the latest, titled `X.Y.Z-rc.N` |
| AppImage update information | `gh-releases-zsync\|the-beper\|Kinefin\|latest\|Kinefin-x86_64.AppImage.zsync` | the same with the tag in place of `latest`: an updater that follows its own tag is never offered the stable release, and `verify` fails closed on any other value |
| Assets | both bundles, the AppImage and its `.zsync` file, `PROVENANCE.json`, `SHA256SUMS` | the same six |

The branch is `beta` and not `stable` because installing a bundle of the same ref replaces the user's stable install and detaches it from the `kinefin` remote *(inferred, not tested)*, while `//beta` installs beside it. The name is the one of Flathub's beta channel *(inferred, not checked against Flathub's documentation)*. A user who installs the candidate bundle gets `io.github.the_beper.Kinefin//beta` next to the stable app and goes back with `flatpak make-current io.github.the_beper.Kinefin stable` (see the [user guide](../../docs/user-guide.md#install-from-a-bundle)).

A candidate is made and promoted with the bump table under [Prepare a version](#prepare-a-version), then tagged as a release is. Its bundle is never an upgrade path, because its repository has no history: install the next one with `--reinstall`.

## Manual run

Actions, Release, Run workflow, on a branch, with no input. The run builds, prepares and checks on the runners like a tag run, and cannot sign or publish:

- `validate` skips the tag checks and reads the version and the Flatpak branch of the sources with `verify_release.py --current --outputs`. A commit whose newest AppStream entry is a candidate builds the branch `beta`.
- `ci-gate` still checks the protection of `release-signing`, which also tries the token's read access before a tag, and skips the CI wait.
- `build-appimage` needs only `validate`, so the run builds and smoke-tests the AppImage too, with `latest` as its update information, and keeps its two files as run artifacts for 14 days; nothing is attested or published.
- `sign-flatpak` runs on a tag push only and every later job needs it, so nothing is signed, attested or published.
- The run has its own concurrency group, because GitHub keeps one pending run per group and a pending manual run would cancel a pending tag run; for the same reason a release (`release`), a candidate (`release-candidate`) and a manual run (`release-build-only`) each have their own.

## Maintainer procedures

| Situation | Action |
| --- | --- |
| Approve a release | Approve the `sign-flatpak` deployment of `release-signing` in the run |
| Interrupted publish | "Re-run failed jobs": every step resumes (draft, assets, gh-pages push, Pages wait) |
| Exit 3 in prepare, check, finish or publish | gh-pages moved since the build: "Re-run all jobs". This relies on GitHub replacing the artifacts of a re-run job's previous attempt; that has not been tested |
| Three tags pushed quickly | The newest-tag rule refuses the older ones: cut the next version |
| Old run re-run after a newer release | `publish` refuses, because a published release above the tag exists in the same order, so an old run cannot downgrade clients: cut the next version |
| Build without releasing | The [manual run](#manual-run) |
| Lost key | No automated path |

### Bad release

Clients that already updated keep the bad commit, so the fix is a new version:

1. `git fetch origin gh-pages-previous`
2. `git push --force origin origin/gh-pages-previous:gh-pages`
3. `gh release edit vX.Y.Z --draft=true`
4. Fix forward and cut the next version.

Never re-run the bad run's publish job afterwards: it would push the bad site again.

### Deleted gh-pages

`prepare-flatpak` refuses to run. Either:

1. Take the commit from the `gh-pages is now <commit>` log line.
2. `git fetch origin <commit>`
3. `git push --force origin <commit>:gh-pages`

or re-run the publish job of the newest release's run only, while its artifacts exist (14 days).

### Leaked key

1. Delete the environment secret at once.
2. Make a new key and re-sign gh-pages.
3. Update the `GPGKey` of both site files and `signing-key.asc` in one change.
4. Every installed client then runs `flatpak remote-modify --gpg-import=<new key> kinefin`.

## GitHub publication

The `publish` job of `.github/workflows/release.yml` runs `build/release/publish_release.py` only after the CI and Flatpak artifact verification gates pass. It checks out the tagged source commit, because the helper is part of the repository; `GITHUB_REPOSITORY` and `GH_TOKEN` come from GitHub Actions. The workflow never creates or pushes a tag.

The release has six assets: `Kinefin-x86_64.flatpak` and `Kinefin-aarch64.flatpak` (signed), `Kinefin-x86_64.AppImage` and `Kinefin-x86_64.AppImage.zsync` (attested, with no signature of their own), `PROVENANCE.json` and `SHA256SUMS` (the four artifacts and the provenance file, in that order). The set is the table `ARTIFACTS` of `publish_release.py` (`asset_names`), which `create_provenance.py`, `verify_release_assets.py` and `verify_attestation.py` read: a new artifact is one entry in `ARTIFACTS` plus the workflow lines that `test_release_flatpak_workflow.py` checks. An entry has the ghcr repository of its build image, the variable that carries the digest of that image (the AppImage and its `.zsync` file share one) and the first version that carries it (`0.10.1-rc.1` for the aarch64 bundle, the AppImage and its `.zsync` file), so that the set of a tag is the entries of its version. `PROVENANCE.json` (schema 2) is deterministic and names the release tag, the exact source commit, the GitHub repository and Actions run id and, for each artifact, its name, SHA-256, byte size and the pinned GHCR image it was built in. The `build-flatpak` job of each arch reports the actual image digest it pulled and `finish-flatpak` the SHA-256 of each bundle it built, and `build-appimage` the image digest and the SHA-256 of its two files; `verify` compares the downloaded files with those SHA-256 values before it writes the record. The record is self-reported release metadata, not a signature: the signed statement is the Sigstore attestation of the `attest` job, which `verify` and `publish` both check for the trusted repository, tag, source commit and signer workflow. `verify_release_assets.py` audits schema 2, the one the publisher writes, for every tag above v0.10.0, and schema 1 (one bundle, with `build.image` and `artifact`), the format of the releases from 0.9.0 to 0.10.0, for those tags only. A missing or invalid attestation blocks publication, and it does not replace branch protection or an independent reproducible build.

Before it contacts GitHub, the publisher validates the local checksums and the provenance schema against `RELEASE_COMMIT`, `GITHUB_RUN_ID` and the image digest output of each build job (`RELEASE_IMAGE_DIGEST_X86_64`, `RELEASE_IMAGE_DIGEST_AARCH64`, `RELEASE_IMAGE_DIGEST_APPIMAGE`, one per image of the `ARTIFACTS` entries; a missing or malformed one fails before any request). It then creates a draft release or resumes an existing one, uploading only missing or mismatched draft assets. The draft lookup goes through the release list, because the by-tag endpoint does not show drafts. The notes of a new draft are described under [Release notes](#release-notes). The SHA-256 digests and sizes of all the remote assets must match before the release is published, and a missing remote digest fails closed.

It also verifies that the current remote Git tag resolves to `RELEASE_COMMIT` (`github.sha`), for lightweight and annotated tags alike. The check runs before the draft is created and again after the upload, right before publishing. A tag that was moved, deleted or points elsewhere blocks publication and leaves the draft unpublished. The `target_commitish` of a GitHub release is not reliable evidence of a pre-existing tag's target and is not used. Protect the release tags against force-push: no sequence of API queries can prevent a tag from changing in the instant after the final check.

The site comes from the workflow through `SITE_TAR`, `EXPECT_SITE_SHA256`, `SITE_BASE_SHA` and `SITE_URL`; `REPO_REMOTE` is optional. Once the assets match, the publisher pushes the site to `gh-pages` (the old head stays as `gh-pages-previous`; a push is skipped when the tree is unchanged, and a moved base exits with 3), waits until Pages serves the new summary, and only then publishes the release, as a pre-release or as the latest by the rule of the [channel](#signed-flatpak-repository). A candidate has no site step: `publish_release.py` takes no site inputs for it and never pushes `gh-pages`.

An interrupted upload or publication is retried by re-running the job with its original artifacts. A release that is already published counts as successful only when all its assets still match, and the helper never replaces a published asset. Extra or duplicated assets need a manual review.

### Pages size

Published GitHub Pages sites are limited to 1 GB ([GitHub Pages limits](https://docs.github.com/en/pages/getting-started-with-github-pages/github-pages-limits)) and pushed files to 100 MB *(the 100 MB figure is not on that page: unverified)*. `prepare-flatpak` prunes the repository at every release through `publish-repo.sh` (`flatpak build-update-repo --prune --prune-depth=3`): each ref keeps its newest commit and at most three parents, and the objects used only by older commits are deleted, so the size of the site depends on the commits kept, not on the whole history. `gh-pages` gets each site as one orphan Git commit, so its Git history does not grow either. `publish_site.py` refuses a site over 800 MiB (`MAX_SITE_BYTES`, the summed size of the regular files of the site archive) before the first request, so a refused release has no draft. Every publication prints the size as `publish-site: the site is N MiB of 800 MiB`, which shows the trend. Each arch has its own refs and commits, so the site is about twice the size of a one-arch site *(inferred, not measured)*. Past the limit, a lower `--prune-depth` keeps fewer old commits. The 100 MB limit per file is not checked.
