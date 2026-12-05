#!/bin/sh
set -eu

out=${GITHUB_OUTPUT:-/dev/stdout}
code=false
packaging=false
images=false
release=false

# Prose and templates never need a build, except the settings reference and the Jellyfin API coverage, which test_settings_parity and test_jellyfin_api_doc read
is_doc() {
    case $1 in
        docs/settings.md | docs/jellyfin-api.md) return 1 ;;
        *.md | LICENSE | .github/ISSUE_TEMPLATE/* | .gitignore) return 0 ;;
    esac
    return 1
}

# Packaging inputs: every source that can change the build artifact, including C++ and headers, dependencies, shell scripts, resources, translation catalogs and CI/configuration.
is_packaging() {
    case $1 in
        build/* | .github/* | cmake/* | CMakeLists.txt | */CMakeLists.txt | src/* | data/* | po/* | REUSE.toml | LICENSES/*) return 0 ;;
    esac
    return 1
}

# What the simulation of the release scripts exercises: the release, Flatpak and AppImage scripts and the workflows that call them
is_release() {
    case $1 in
        build/release/* | build/flatpak/* | build/appimage/* | .github/workflows/ci.yml | .github/workflows/release.yml) return 0 ;;
    esac
    return 1
}

# The paths that make ci.yml publish the build images (images.yml) on a push to main: the images are published for the next pin bump, and no job waits for them
is_image_input() {
    case $1 in
        build/Containerfile | build/flatpak/Containerfile | build/appimage/Containerfile | build/minimum/Containerfile | .github/workflows/images.yml) return 0 ;;
    esac
    return 1
}

if [ "${EVENT_NAME:-}" != pull_request ]; then
    code=true
    packaging=true
    release=true
    # Only a push to main publishes the images, and only when it changed one of those paths: judge by the pushed range, as GitHub's path filter does. After a force-push (or a new branch) the previous head is not in the checkout, so the range is unknown: images=maybe publishes them to be safe
    if [ "${EVENT_NAME:-}" = push ]; then
        if [ -z "${BEFORE_SHA:-}" ] || ! git cat-file -e "${BEFORE_SHA}^{commit}" 2>/dev/null; then
            echo "changes.sh: previous commit '${BEFORE_SHA:-}' not available, cannot tell whether the push changed an image input (images=maybe)" >&2
            images=maybe
        else
            pushed=$(git -c core.quotePath=false diff --name-only "$BEFORE_SHA" HEAD)
            while IFS= read -r f; do
                if is_image_input "$f"; then images=true; fi
            done <<EOF
$pushed
EOF
        fi
    fi
elif [ -z "${BASE_SHA:-}" ] || ! git cat-file -e "${BASE_SHA}^{commit}" 2>/dev/null; then
    echo "changes.sh: base commit '${BASE_SHA:-}' not available, running everything" >&2
    code=true
    packaging=true
    release=true
else
    files=$(git -c core.quotePath=false diff --name-only "$BASE_SHA" HEAD)
    echo "Changed files:"
    printf '%s\n' "$files" | sed 's/^/  /'
    # The loop reads a here-document, not a pipe, so the variables it sets are kept.
    while IFS= read -r f; do
        [ -n "$f" ] || continue
        is_doc "$f" && continue
        if is_release "$f"; then release=true; fi
        code=true
        if is_packaging "$f"; then packaging=true; fi
    done <<EOF
$files
EOF
fi

echo "code=$code" >>"$out"
echo "packaging=$packaging" >>"$out"
echo "images=$images" >>"$out"
echo "release=$release" >>"$out"
echo "code=$code packaging=$packaging images=$images release=$release"
