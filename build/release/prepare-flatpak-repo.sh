#!/bin/sh
# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# Puts the exported unsigned commits of every arch on a fresh clone of the published repository and lists what the signing job must sign, without the signing key
# shellcheck disable=SC2154 # $base, $refs and $tab come from flatpak-lib.sh
set -eu
tools=$(cd "$(dirname "$0")/../.." && pwd)
root=${KINEFIN_ROOT:-$tools}
pubkey=${SIGNING_PUBKEY:-$tools/build/flatpak/signing-key.asc}
me=prepare-flatpak-repo
scratch=${RUNNER_TEMP:-${TMPDIR:-/tmp}}
tmp=$(mktemp -d "$scratch/prepare.XXXXXX")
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
usage: prepare-flatpak-repo.sh <commits-dir> <out-dir>
  <commits-dir> holds flatpak-commits-<arch>.tar of every release arch (x86_64, aarch64) and nothing else
  writes <out-dir>/prepared.tar and <out-dir>/sign-list.txt
environment: EXPECT_COMMITS_SHA256_X86_64 EXPECT_COMMITS_SHA256_AARCH64 EXPECT_REFS_SHA256_X86_64 EXPECT_REFS_SHA256_AARCH64 SITE_URL GITHUB_SHA GITHUB_REPOSITORY (or PAGES_REMOTE) GH_TOKEN
  the COMMITS hash is that of the flatpak-commits-<arch>.tar of the arch, the REFS hash that of the refs-<arch>.txt in it
  optional: RUNNER_TEMP, SIGNING_PUBKEY (default build/flatpak/signing-key.asc), KINEFIN_ROOT
  optional: KINEFIN_FLATPAK_BRANCH, stable (default) or beta: the builds' refs must be of that branch, and a candidate (beta) is made on an empty repository, with no read of gh-pages or of the published releases, has no appstream data, signs its app refs alone and refuses a refs file that has a base
  GITHUB_OUTPUT receives prepared_sha256 signlist_sha256 heads_sha256 base_sha
exit: 0 ok, 1 a check failed, 2 bad input or FLATPAK_GPG_PRIVATE_KEY set, 3 stale base
EOF
    exit 2
}

no_secret
# The token is for gh alone: flatpak, ostree and git never see it
gh_token=${GH_TOKEN:-}
unset GH_TOKEN
[ $# -eq 2 ] || usage
: "${GITHUB_SHA:?}" "${SITE_URL:?}"
remote=${PAGES_REMOTE:-https://github.com/${GITHUB_REPOSITORY:?}.git}
[ "$(git -C "$root" rev-parse HEAD)" = "$GITHUB_SHA" ] || fail "HEAD is not $GITHUB_SHA"
[ -d "$1" ] || bad_input "$1 does not exist"
commitsdir=$(readlink -f "$1")
mkdir -p "$2"
out=$(cd "$2" && pwd)
mkdir -m 700 "$tmp/gnupg"
GNUPGHOME=$tmp/gnupg
export GNUPGHOME

# the commits, one archive per arch, and nothing else next to them
for arch in $release_arches; do printf 'flatpak-commits-%s.tar\n' "$arch"; done | LC_ALL=C sort > "$tmp/commits.want"
find "$commitsdir" -mindepth 1 -maxdepth 1 -printf '%f\n' | LC_ALL=C sort > "$tmp/commits.entries"
cmp -s "$tmp/commits.want" "$tmp/commits.entries" || bad_input "$1 must hold the flatpak-commits-<arch>.tar of each release arch and nothing else"
mkdir "$tmp/commits" "$tmp/refsdir"
for arch in $release_arches; do
    tarfile=$commitsdir/flatpak-commits-$arch.tar
    [ -f "$tarfile" ] && [ ! -L "$tarfile" ] || bad_input "$tarfile is not a file"
    expect_commits=$(pin EXPECT_COMMITS_SHA256 "$arch")
    check_sha256 "$tarfile" "$expect_commits" "the commits archive of $arch"
    tar_safe "$tarfile" repo "refs-$arch.txt"
    mkdir "$tmp/commits/$arch"
    tar -xf "$tarfile" -C "$tmp/commits/$arch" --no-same-owner
    [ -f "$tmp/commits/$arch/refs-$arch.txt" ] || bad_input "the commits archive of $arch has no refs-$arch.txt"
    [ -d "$tmp/commits/$arch/repo" ] || bad_input "the commits archive of $arch has no repo"
    cp "$tmp/commits/$arch/refs-$arch.txt" "$tmp/refsdir/refs-$arch.txt"
done
read_refs_dir "$tmp/refsdir"
# shellcheck disable=SC2046 # refs have no spaces (read_refs_dir)
set -- $(cat "$tmp/ref.names")

# the public key
want_fpr=$(key_fpr "$pubkey")
printf '%s\n' "$want_fpr" | grep -Eq '^[0-9A-F]{40}$' || bad_input "cannot read the fingerprint of $pubkey"

# Releases that are published: the anchor outside gh-pages for the check against a rolled-back gh-pages below, the newest non-draft vX.Y.Z release (a pre-release too) that has the Flatpak bundle (a release made by hand has no files and was never on Pages). A candidate is on no site, so it has no anchor and lists none
if [ "$branch" = stable ]; then
    GH_TOKEN=$gh_token gh api --paginate "repos/${GITHUB_REPOSITORY:?}/releases?per_page=100" > "$tmp/releases.json" || bad_input "cannot list the releases of $GITHUB_REPOSITORY (gh needs GH_TOKEN)"
else
    echo '[]' > "$tmp/releases.json"
fi
published=$(python3 -I - "$tmp/releases.json" << 'PY'
import json
import re
import sys

text = open(sys.argv[1]).read()
decoder = json.JSONDecoder()
found = []
pos = 0
while True:
    while pos < len(text) and text[pos].isspace():
        pos += 1
    if pos >= len(text):
        break
    page, pos = decoder.raw_decode(text, pos)
    for release in page if isinstance(page, list) else [page]:
        tag = release.get("tag_name", "")
        has_bundle = any(a.get("name") == "Kinefin-x86_64.flatpak" and a.get("state", "uploaded") == "uploaded" for a in release.get("assets", []))
        if re.fullmatch(r"v\d+\.\d+\.\d+", tag) and not release.get("draft") and has_bundle:
            found.append(tag)
print(max(found, key=lambda t: tuple(int(n) for n in t[1:].split("."))) if found else "")
PY
) || bad_input "cannot read the list of releases"

# the published repository
site=$tmp/site
if [ "$branch" = beta ]; then
    # A candidate has a repository of its own: gh-pages, which exists, is not read (read_refs_dir made sure the build had no base)
    mkdir "$site"
else
    heads=$(git ls-remote --heads "$remote" gh-pages | cut -f1)
    if [ "$base" = - ]; then
        [ -z "$heads" ] || stale "the build saw no gh-pages, but it exists now ($heads)"
        [ -z "$published" ] || fail "there is no gh-pages, but $published is published: gh-pages was deleted. Restore it first (build/release/README.md, Deleted gh-pages)"
        mkdir "$site"
    else
        [ "$heads" = "$base" ] || stale "gh-pages is $heads, the build started from $base"
        git clone --quiet --depth 1 --branch gh-pages "$remote" "$site"
        [ "$(git -C "$site" rev-parse HEAD)" = "$base" ] || stale "the clone of gh-pages is not at $base"
    fi
fi
repo=$site/repo
if [ ! -d "$repo" ]; then ostree --repo="$repo" init --mode=archive-z2; fi
# git keeps no empty directory, and ostree (Ubuntu's at least) fails without these
mkdir -p "$repo/refs/heads" "$repo/refs/mirrors" "$repo/refs/remotes" "$repo/tmp"

# The key every installed client trusts must not change by accident: $pubkey dearmored, which must be the published bytes
GPG_KEY_B64=$(gpg --batch --dearmor < "$pubkey" | base64 -w0)
old_gpgkey=
if [ -f "$site/kinefin.flatpakrepo" ]; then old_gpgkey=$(sed -n 's/^GPGKey=//p' "$site/kinefin.flatpakrepo"); fi
if [ -n "$old_gpgkey" ]; then
    [ "$old_gpgkey" = "$GPG_KEY_B64" ] \
        || bad_input "the GPGKey of the published .flatpakrepo is not $(basename "$pubkey") ($want_fpr) byte for byte: installed clients would stop updating"
    echo "$me: the GPGKey is the published one, the key $want_fpr"
else
    echo "$me: there was no published .flatpakrepo: the GPGKey is made from $(basename "$pubkey")"
fi
export GPG_KEY_B64

# What this build is put on must be what was signed: the published summary and the head commits of the published refs verify with the pinned key (a pull with signature checks from the clone), so a gh-pages that was altered is not re-signed
if [ "$base" != - ]; then
    gpg --batch --dearmor < "$pubkey" > "$tmp/pinned.gpg"
    published_refs=$(ostree --repo="$repo" refs | LC_ALL=C sort)
    [ -n "$published_refs" ] || bad_input "gh-pages has a repository without a ref"
    ostree --repo="$tmp/verify" init --mode=archive
    ostree --repo="$tmp/verify" remote add --set=gpg-verify=true --set=gpg-verify-summary=true --gpg-import="$tmp/pinned.gpg" published "file://$repo"
    # shellcheck disable=SC2086 # refs have no spaces
    ostree --repo="$tmp/verify" pull --untrusted published $published_refs > "$tmp/verify.log" 2>&1 || {
        sed 's/^/    /' "$tmp/verify.log" >&2
        bad_input "the published repository does not verify with the pinned key $want_fpr: gh-pages was altered, or is not signed by that key"
    }
    # The pull takes the commit of a ref from the verified summary, not from refs/heads of the clone: an attacker who writes gh-pages can move refs/heads/X and keep the old, signed summary (tried with ostree 2024.5). So the refs of the clone, the refs and commits of the verified summary and what was pulled must be the same
    ostree --repo="$tmp/verify" remote summary published 2> /dev/null | awk '/^\* / { r = $2 } /Latest Commit/ { getline; print r, $1 }' | LC_ALL=C sort > "$tmp/summary.refs"
    ref_map "$repo" > "$tmp/heads.refs"
    if ! { [ -s "$tmp/summary.refs" ] && cmp -s "$tmp/summary.refs" "$tmp/heads.refs"; }; then
        bad_input "the refs of gh-pages are not the refs and commits of its signed summary: gh-pages was altered"
    fi
    while read -r ref commit; do
        [ "$(ostree --repo="$tmp/verify" rev-parse "published:$ref" 2> /dev/null || ostree --repo="$tmp/verify" rev-parse "$ref" 2> /dev/null)" = "$commit" ] \
            || bad_input "what was pulled for $ref is not the commit $commit of the signed summary"
    done < "$tmp/summary.refs"
    echo "$me: the published summary and heads verify with the pinned key"
    # gh-pages must not be older than the last published release: someone who can push only to gh-pages could bring back an older, validly signed state, and a new version would be built on it. The version is read from each signed app head that gh-pages has (the first <release> of its metainfo, in the repository that was just pulled and verified), not from anything gh-pages says. A ref that an arch has no head of yet (the first release with that arch) is skipped, but at least one must be there
    if [ -n "$published" ]; then
        metainfo=/files/share/metainfo/io.github.the_beper.Kinefin.metainfo.xml
        heads_read=0
        for arch in $release_arches; do
            ref=$(app_ref_of "$arch")
            printf '%s\n' "$published_refs" | grep -qxF "$ref" || continue
            app_version=$({ ostree --repo="$tmp/verify" cat "published:$ref" "$metainfo" 2> /dev/null || ostree --repo="$tmp/verify" cat "$ref" "$metainfo" 2> /dev/null; } \
                | awk '/<release / && !d { v = $0; sub(/.*version="/, "", v); sub(/".*/, "", v); print v; d = 1 }') || app_version=
            printf '%s\n' "$app_version" | grep -Eq '^[0-9]+\.[0-9]+\.[0-9]+$' || fail "cannot read the version of the signed app head $ref of gh-pages (metainfo, first <release>), and $published is published"
            [ "$(printf '%s\n%s\n' "v$app_version" "$published" | sort -V | tail -n 1)" = "v$app_version" ] \
                || fail "$ref of gh-pages is at $app_version, but $published is published: gh-pages was rolled back or never updated. Restore it first (build/release/README.md, Deleted gh-pages)"
            echo "$me: the signed $ref of gh-pages is at $app_version, the newest published release is $published"
            heads_read=$((heads_read + 1))
        done
        [ "$heads_read" -gt 0 ] || fail "gh-pages has no app ref, and $published is published"
    fi
fi

# Each ref moves from its published commit to the new one: no commit is skipped or replaced
while IFS=$tab read -r ref commit parent; do
    [ "$ref" != base ] || continue
    if current=$(ostree --repo="$repo" rev-parse "$ref" 2> /dev/null); then :; else current=-; fi
    [ "$current" = "$parent" ] || stale "$ref is at $current in the published repository, the new commit $commit has parent $parent"
done < "$refs"
ref_map "$repo" > "$tmp/refs.before"
# --untrusted: the objects come from a build job, so ostree checks every object against its checksum
for arch in $release_arches; do
    ostree --repo="$repo" pull-local --untrusted "$tmp/commits/$arch/repo" "$(app_ref_of "$arch")"
done
for ref in "$@"; do
    want=$(awk -F'\t' -v r="$ref" '$1 == r { print $2 }' "$refs")
    [ "$(ostree --repo="$repo" rev-parse "$ref")" = "$want" ] || fail "$ref is not at the exported commit after the pull"
done

# finish it, unsigned: summary, appstream data (new commits, unsigned) for a release only, the files users add the repository with
if [ "$branch" = beta ]; then
    "$tools/build/flatpak/publish-repo.sh" --no-appstream "$site" "$SITE_URL"
else
    "$tools/build/flatpak/publish-repo.sh" "$site" "$SITE_URL"
fi

# what the signing job signs: the refs that are not what gh-pages has, and nothing unexpected
: > "$tmp/sign-list.txt"
for ref in $(ostree --repo="$repo" refs | LC_ALL=C sort); do
    new=$(ostree --repo="$repo" rev-parse "$ref")
    old=$(awk -v r="$ref" '$1 == r { print $2 }' "$tmp/refs.before")
    [ "$new" != "$old" ] || continue
    case $ref in
        appstream/* | appstream2/*) printf '%s\n' "$ref" | grep -Eq "^appstream2?/($arches_re)\$" || fail "$ref changed, and it is neither a ref of the build nor an appstream ref of a release arch" ;;
        *)
            want=$(awk -F'\t' -v r="$ref" '$1 == r { print $2 }' "$refs")
            [ "$want" = "$new" ] || fail "$ref changed, and it is neither a ref of the build nor an appstream ref"
            ;;
    esac
    printf '%s\t%s\n' "$ref" "$new" >> "$tmp/sign-list.txt"
done
for ref in "$@"; do
    awk -F'\t' -v r="$ref" '$1 == r { f = 1 } END { exit !f }' "$tmp/sign-list.txt" || fail "$ref is not on the list to sign"
done

# the prepared site and the list, as artifacts
tar --sort=name --owner=0 --group=0 --numeric-owner --exclude=site/.git --exclude=site/repo/tmp -C "$tmp" -cf "$out/prepared.tar" site
cp "$tmp/sign-list.txt" "$out/sign-list.txt"
heads_list "$repo" > "$tmp/heads.list" || fail "cannot list the refs of the repository"
heads_sha=$(sha256sum "$tmp/heads.list" | cut -d' ' -f1)
prepared_sha=$(sha256sum "$out/prepared.tar" | cut -d' ' -f1)
signlist_sha=$(sha256sum "$out/sign-list.txt" | cut -d' ' -f1)
echo "$me: prepared.tar $prepared_sha, built on gh-pages $base; to sign:"
cat "$out/sign-list.txt"
if [ -n "${GITHUB_OUTPUT:-}" ]; then
    {
        echo "prepared_sha256=$prepared_sha"
        echo "signlist_sha256=$signlist_sha"
        echo "heads_sha256=$heads_sha"
        echo "base_sha=$base"
    } >> "$GITHUB_OUTPUT"
fi
