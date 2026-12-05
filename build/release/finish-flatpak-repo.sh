#!/bin/sh
# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# Verifies the signed Flatpak repository with the public key only, then writes the site archive and the signed bundle of every arch of the release
# shellcheck disable=SC2154,SC2034 # $tab, $refs and $remote (used by check_pages_base) come from flatpak-lib.sh
set -eu
tools=$(cd "$(dirname "$0")/../.." && pwd)
root=${KINEFIN_ROOT:-$tools}
pubkey=${SIGNING_PUBKEY:-$tools/build/flatpak/signing-key.asc}
me=finish-flatpak-repo
scratch=${RUNNER_TEMP:-${TMPDIR:-/tmp}}
tmp=$(mktemp -d "$scratch/finish.XXXXXX")
cleanup() {
    set +e
    gpgconf --homedir "$tmp/gnupg" --kill all 2> /dev/null
    chmod -R u+w "$tmp" 2> /dev/null
    rm -rf "$tmp"
}
trap cleanup EXIT
trap 'exit 130' INT TERM HUP
# shellcheck source=/dev/null
. "$tools/build/release/flatpak-lib.sh"

usage() {
    cat >&2 <<'EOF'
usage: finish-flatpak-repo.sh <prepared.tar> <sign-list.txt> <signed-repo.tar> <refs-dir> <out-dir>
  <refs-dir> holds the refs-<arch>.txt of every release arch (x86_64, aarch64) and nothing else
  writes <out-dir>/Kinefin-<arch>.flatpak for every release arch and, for the branch stable, <out-dir>/site.tar, only when every check passed (a candidate has no site)
  builds the bundles but does not install them: check-flatpak-bundle.sh does, in a job of its own
environment: EXPECT_PREPARED_SHA256 EXPECT_SIGNLIST_SHA256 EXPECT_SIGNED_SHA256 EXPECT_REFS_SHA256_X86_64 EXPECT_REFS_SHA256_AARCH64 EXPECT_BASE_SHA SITE_URL GITHUB_SHA GITHUB_REPOSITORY (or PAGES_REMOTE)
  optional: RUNNER_TEMP, SIGNING_PUBKEY (default build/flatpak/signing-key.asc), KINEFIN_ROOT
  optional: KINEFIN_FLATPAK_BRANCH, stable (default) or beta: the ref of the build and of the sign list must be of that branch (a candidate signs its app ref alone), the bundle is made for it, and a candidate (beta) reads no gh-pages and writes no site archive
  GITHUB_OUTPUT receives site_sha256 (stable only) flatpak_sha256_<arch> for every release arch, and base_sha
  refuses to run with FLATPAK_GPG_PRIVATE_KEY set
exit: 0 ok, 1 a check failed, 2 bad input or the secret is set, 3 stale base
EOF
    exit 2
}

no_secret
[ $# -eq 5 ] || usage
: "${GITHUB_SHA:?}" "${EXPECT_PREPARED_SHA256:?}" "${EXPECT_SIGNLIST_SHA256:?}" "${EXPECT_SIGNED_SHA256:?}" "${EXPECT_BASE_SHA:?}"
: "${SITE_URL:?}"
remote=${PAGES_REMOTE:-https://github.com/${GITHUB_REPOSITORY:?}.git}
printf '%s\n' "$EXPECT_BASE_SHA" | grep -Eq '^(-|[0-9a-f]{40})$' || bad_input "EXPECT_BASE_SHA is not a commit or -"
[ "$(git -C "$root" rev-parse HEAD)" = "$GITHUB_SHA" ] || fail "HEAD is not $GITHUB_SHA"
for f in "$1" "$2" "$3"; do [ -f "$f" ] || bad_input "$f does not exist"; done
prepared=$(readlink -f "$1")
signlist=$(readlink -f "$2")
signed=$(readlink -f "$3")
mkdir -p "$5"
out=$(cd "$5" && pwd)
rm -f "$out/site.tar"
for arch in $release_arches; do rm -f "$out/Kinefin-$arch.flatpak"; done
mkdir -m 700 "$tmp/gnupg"
GNUPGHOME=$tmp/gnupg
export GNUPGHOME

# the files
check_sha256 "$prepared" "$EXPECT_PREPARED_SHA256" "the prepared site"
check_sha256 "$signlist" "$EXPECT_SIGNLIST_SHA256" "the sign list"
check_sha256 "$signed" "$EXPECT_SIGNED_SHA256" "the signed repository"
read_refs_dir "$4"
[ "$base" = "$EXPECT_BASE_SHA" ] || bad_input "the refs say the builds started from $base, not from $EXPECT_BASE_SHA"
tar_safe "$prepared" site
tar_safe "$signed" repo
mkdir "$tmp/prepared" "$tmp/signed"
tar -xf "$prepared" -C "$tmp/prepared" --no-same-owner
tar -xf "$signed" -C "$tmp/signed" --no-same-owner
site=$tmp/prepared/site
new=$tmp/signed/repo
old=$site/repo
[ -d "$old/objects" ] && [ -d "$new/objects" ] || bad_input "the prepared site or the signed archive has no ostree repository"
for r in "$old" "$new"; do mkdir -p "$r/refs/heads" "$r/refs/mirrors" "$r/refs/remotes" "$r/tmp"; done
read_signlist "$signlist" "$refs"

# the signed repository is the prepared one plus signatures
ref_map "$old" > "$tmp/refs.old"
ref_map "$new" > "$tmp/refs.new"
[ -s "$tmp/refs.old" ] || fail "the prepared repository has no ref"
cmp -s "$tmp/refs.old" "$tmp/refs.new" || { diff "$tmp/refs.old" "$tmp/refs.new" >&2 || true; fail "the signed repository has other refs or commits than the prepared one"; }
while IFS=$tab read -r ref commit; do
    grep -qxF "$ref $commit" "$tmp/refs.new" || fail "$ref is not at the listed commit $commit in the signed repository"
done < "$signlist"
ostree --repo="$new" fsck --quiet > "$tmp/fsck.log" 2>&1 || { sed 's/^/    /' "$tmp/fsck.log" >&2; fail "ostree fsck of the signed repository failed"; }
while IFS=$tab read -r ref commit; do
    check_binding "$new" "$ref" "$commit"
    check_appstream_commit "$new" "$ref" "$commit"
done < "$signlist"

no_deltas "$old"
no_deltas "$new"
check_repo_entries "$old"
check_repo_entries "$new"
# against gh-pages: the prepared repository is not trusted for what the build did not make
check_pages_base "$new"
check_repo_paths "$old"
check_repo_paths "$new"
# The only files that may be new, changed or gone: the summary files and the signatures of commits
allowed='^\./(summary|summary\.sig|summary\.idx|summary\.idx\.sig)$|^\./summaries/[^/]+$'
while IFS=$tab read -r ref commit; do printf './objects/%s/%s.commitmeta\n' "$(printf '%s' "$commit" | cut -c1-2)" "${commit#??}"; done < "$signlist" > "$tmp/files.signatures"
for r in old new; do
    case $r in old) d=$old ;; *) d=$new ;; esac
    (cd "$d" && find . -type f -print0 | LC_ALL=C sort -z | xargs -0 -r sha256sum > "$tmp/files.$r")
done
# Lines are "hash  ./path": a path that is in one list only, or with another hash, shows up as a line of the diff
diff "$tmp/files.old" "$tmp/files.new" | sed -n 's/^[<>] [0-9a-f]\{64\}  //p' | LC_ALL=C sort -u > "$tmp/files.changed"
if bad=$(grep -Ev "$allowed" "$tmp/files.changed" | grep -vxF -f "$tmp/files.signatures"); then
    printf '%s\n' "$bad" | sed 's/^/    /' >&2
    fail "the signed repository differs from the prepared one in files that are not summary files or signatures of the listed commits"
fi
echo "$me: the signed repository is the prepared one plus $(wc -l < "$tmp/files.changed") summary and signature files"

# the key
want_fpr=$(key_fpr "$pubkey")
printf '%s\n' "$want_fpr" | grep -Eq '^[0-9A-F]{40}$' || bad_input "cannot read the fingerprint of $pubkey"
gpg --batch --dearmor < "$pubkey" > "$tmp/public.gpg"
# Byte for byte, not by fingerprint: the same key with other packets (a subkey stripped, extra ones) would pass a fingerprint check and could stop new clients from verifying
want_gpgkey=$(base64 -w0 < "$tmp/public.gpg")
for f in kinefin.flatpakrepo kinefin.flatpakref; do
    [ "$(sed -n 's/^GPGKey=//p' "$site/$f")" = "$want_gpgkey" ] || fail "the GPGKey of $f is not $(basename "$pubkey") ($want_fpr) byte for byte"
done

# Everything outside the repository is what publish-repo.sh writes for this URL and this key, and nothing else (no extra file, no changed .flatpakrepo, .flatpakref, icon or .nojekyll)
mkdir "$tmp/expected"
GPG_KEY_B64=$want_gpgkey "$tools/build/flatpak/write-site-files.sh" "$tmp/expected" "$SITE_URL"
diff -r -x repo "$site" "$tmp/expected" > "$tmp/site.diff" 2>&1 || { sed 's/^/    /' "$tmp/site.diff" >&2; fail "the files of the site outside repo/ are not the ones publish-repo.sh writes"; }

# check it as a client would: only the public key, a keyring of its own. A remote install honours --no-deploy, a bundle install does not (see check-flatpak-bundle.sh)
FLATPAK_USER_DIR=$tmp/client
export FLATPAK_USER_DIR
mkdir "$FLATPAK_USER_DIR"
flatpak remote-add --user --gpg-import="$tmp/public.gpg" verify "file://$new"
flatpak remote-ls --user verify > /dev/null
while IFS=$tab read -r ref commit; do
    case $ref in
        app/*) flatpak install --user --noninteractive -y --no-deps --no-related --no-deploy verify "$ref" ;;
    esac
done < "$signlist"
# Flatpak does not refuse an unsigned appstream commit when it updates the appstream data (tried), so every listed head, the appstream ones too, is also pulled the way ostree does with signature checks on (commits and summary)
ostree --repo="$tmp/chk" init --mode=archive
ostree --repo="$tmp/chk" remote add --set=gpg-verify=true --set=gpg-verify-summary=true --gpg-import="$tmp/public.gpg" chk "file://$new"
# shellcheck disable=SC2046 # refs have no spaces (read_signlist)
ostree --repo="$tmp/chk" pull --untrusted chk $(cat "$tmp/sign.refs") > "$tmp/pull.log" 2>&1 || { sed 's/^/    /' "$tmp/pull.log" >&2; fail "a pull with signature checks of the listed refs failed"; }
echo "$me: a client with only the public key accepts the summary and the new commits"

# the signed repository becomes the site (without git metadata and scratch files), and its tools get an empty tmp/ to open it
rm -rf "$old"
mv "$new" "$old"
rm -rf "$old/tmp"
mkdir "$old/tmp"
# The bundles of the release are made from the signed repository, in scratch space until the repository has been checked again below: the public key travels in each (--gpg-keys). Installing them is check-flatpak-bundle.sh, in a job of its own per arch, because flatpak deploys a bundle even with --no-deploy
mkdir "$tmp/bundle-out"
(cd "$old" && find . -type f -print0 | LC_ALL=C sort -z | xargs -0 -r sha256sum > "$tmp/files.pre-bundle")
for arch in $release_arches; do
    flatpak build-bundle --arch="$arch" --gpg-keys="$tmp/public.gpg" --runtime-repo=https://dl.flathub.org/repo/flathub.flatpakrepo "$old" "$tmp/bundle-out/Kinefin-$arch.flatpak" "$app_id" "$branch" > "$tmp/bundle.log" 2>&1 || { sed 's/^/    /' "$tmp/bundle.log" >&2; fail "flatpak build-bundle failed for $arch"; }
done
# Building the bundles only reads the repository
rm -rf "$old/tmp"
no_deltas "$old"
check_repo_entries "$old"
check_repo_paths "$old"
(cd "$old" && find . -type f -print0 | LC_ALL=C sort -z | xargs -0 -r sha256sum > "$tmp/files.post-bundle")
cmp -s "$tmp/files.pre-bundle" "$tmp/files.post-bundle" || fail "flatpak build-bundle changed the repository"
: > "$tmp/bundle.sums"
for arch in $release_arches; do
    mv "$tmp/bundle-out/Kinefin-$arch.flatpak" "$out/Kinefin-$arch.flatpak"
    printf '%s %s\n' "$arch" "$(sha256sum "$out/Kinefin-$arch.flatpak" | cut -d' ' -f1)" >> "$tmp/bundle.sums"
done
bundle_list=$(awk '{ printf "%s%s %s", sep, "Kinefin-" $1 ".flatpak", $2; sep = ", " }' "$tmp/bundle.sums")
# Only the site of a stable release goes to gh-pages: a candidate is published as its bundles alone
site_sha=
if [ "$branch" = stable ]; then
    tar --sort=name --owner=0 --group=0 --numeric-owner --exclude=./.git -C "$site" -cf "$out/site.tar" .
    site_sha=$(sha256sum "$out/site.tar" | cut -d' ' -f1)
    echo "$me: site.tar $site_sha, built on gh-pages $EXPECT_BASE_SHA; $bundle_list"
else
    echo "$me: $bundle_list, for the branch $branch (no site archive)"
fi
if [ -n "${GITHUB_OUTPUT:-}" ]; then
    {
        if [ -n "$site_sha" ]; then echo "site_sha256=$site_sha"; fi
        while read -r arch sum; do echo "flatpak_sha256_$arch=$sum"; done < "$tmp/bundle.sums"
        echo "base_sha=$EXPECT_BASE_SHA"
    } >> "$GITHUB_OUTPUT"
fi
