#!/bin/sh
# Every automated check, the same list locally and in CI. It needs the build image (Qt, KF6, ECM, dbus-daemon, gettext): locally run it as `build/build-env.sh build/check.sh`.
set -eu
cd "$(dirname "$0")/.."
export QT_QPA_PLATFORM="${QT_QPA_PLATFORM:-offscreen}"

step() { printf '\n== %s\n' "$*"; }

# `gates` is everything that needs no build, `build` the build, the tests and qmllint (CI runs the two side by side); with no argument both run, the gates first. `asan` is a separate build with the sanitizers and is not part of the default run
phase=${1:-all}
case $phase in
    all | gates | build | asan) ;;
    *) echo "usage: build/check.sh [gates|build|asan]" >&2; exit 2 ;;
esac

# The lint tools are fetched once, from the pinned release archives, into a cache on the build volume: the first run of the gates needs the network, later ones do not
lint_tools=${KINEFIN_LINT_TOOLS:-/buildtmp/lint-tools}

install_lint_tool() {
    name=$1 version=$2 sha256=$3 url=$4
    dest="$lint_tools/$name-$version"
    [ -x "$dest/$name" ] && return 0
    rm -rf "$dest.part"
    mkdir -p "$dest.part"
    if ! curl -fsSL --retry 2 -o "$dest.part/archive" "$url"; then
        echo "cannot download $name $version from $url: the lint tools are fetched once into $lint_tools and cached there, so the first run of the gates needs the network (or fill the cache while online)" >&2
        rm -rf "$dest.part"
        return 1
    fi
    if ! echo "$sha256  $dest.part/archive" | sha256sum -c - >/dev/null; then
        echo "the archive of $name $version at $url does not match the SHA-256 in build/lint-tools.conf" >&2
        rm -rf "$dest.part"
        return 1
    fi
    mkdir "$dest.part/files"
    tar -xf "$dest.part/archive" -C "$dest.part/files"
    binary=$(find "$dest.part/files" -type f -name "$name" | head -n 1)
    [ -n "$binary" ] || { echo "no $name in the archive from $url" >&2; rm -rf "$dest.part"; return 1; }
    mkdir -p "$dest"
    mv "$binary" "$dest/$name"
    chmod +x "$dest/$name"
    rm -rf "$dest.part"
}

lint_static() {
    [ "$(uname -m)" = x86_64 ] || { echo "the lint tools are pinned for x86_64 only, this host is $(uname -m)" >&2; return 1; }
    # shellcheck source=build/lint-tools.conf
    . build/lint-tools.conf
    github=https://github.com
    install_lint_tool shellcheck "$SHELLCHECK_VERSION" "$SHELLCHECK_SHA256" "$github/koalaman/shellcheck/releases/download/v$SHELLCHECK_VERSION/shellcheck-v$SHELLCHECK_VERSION.linux.x86_64.tar.xz"
    install_lint_tool actionlint "$ACTIONLINT_VERSION" "$ACTIONLINT_SHA256" "$github/rhysd/actionlint/releases/download/v$ACTIONLINT_VERSION/actionlint_${ACTIONLINT_VERSION}_linux_amd64.tar.gz"
    install_lint_tool zizmor "$ZIZMOR_VERSION" "$ZIZMOR_SHA256" "$github/zizmorcore/zizmor/releases/download/v$ZIZMOR_VERSION/zizmor-x86_64-unknown-linux-gnu.tar.gz"
    PATH="$lint_tools/shellcheck-$SHELLCHECK_VERSION:$lint_tools/actionlint-$ACTIONLINT_VERSION:$lint_tools/zizmor-$ZIZMOR_VERSION:$PATH"
    status=0
    echo "-- shellcheck $SHELLCHECK_VERSION"
    find build scripts po \( -name '*.sh' -o -name '*.hook' \) -print0 | xargs -0 shellcheck -x --severity=warning || status=1
    echo "-- actionlint $ACTIONLINT_VERSION"
    actionlint || status=1
    echo "-- zizmor $ZIZMOR_VERSION"
    zizmor --offline .github/workflows || status=1
    return $status
}

# The cores a parallel run may use: one fewer than the machine has, at least 1 and at most 8
parallel_jobs() {
    jobs=$(($(nproc) - 1))
    [ "$jobs" -ge 1 ] || jobs=1
    [ "$jobs" -le 8 ] || jobs=8
    echo "$jobs"
}

# The compiler cache launcher arguments for cmake, when the image has ccache
use_ccache() {
    ccache_args=
    if command -v ccache >/dev/null 2>&1; then
        export CCACHE_DIR="${CCACHE_DIR:-/buildtmp/ccache}"
        ccache_args="-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache"
    fi
}

if [ "$phase" = all ] || [ "$phase" = gates ]; then
    step "Format (C++)"
    cpp_sources=$(find src tests \( -name '*.cpp' -o -name '*.h' \))
    # clang-format --dry-run -Werror fuzzes nothing: word splitting is the point, one path per arg.
    # shellcheck disable=SC2086
    clang-format --dry-run -Werror $cpp_sources

    step "Static analysis (cppcheck)"
    # Same shape as Kwi's .kde-ci.yml: keep Qt's value getters (implicit sharing) and let moc-only macros pass; word splitting deliberate. A verified false positive carries an inline suppression that says why, and the ids switched off here are explained in CONTRIBUTING (Checks). -j 4 caps the threads, below the core count of a dev machine and a runner
    # shellcheck disable=SC2086
    cppcheck --language=c++ --library=qt --enable=style --inline-suppr --error-exitcode=1 -q -j 4 \
        --suppress=returnByReference --suppress=unusedStructMember --suppress=useStlAlgorithm \
        --suppress=shadowFunction --suppress=functionStatic --suppress=knownConditionTrueFalse \
        '--suppress=redundantAssignment:tests/*' '--suppress=unreadVariable:tests/*' $cpp_sources

    # The gates that need no build run first: a failure there is known in seconds, not after the build
    step "Static lint (shellcheck, actionlint, zizmor)"
    lint_static

    step "Metainfo and desktop file"
    xmllint --noout data/*.metainfo.xml
    appstreamcli validate --no-net data/*.metainfo.xml
    desktop-file-validate data/io.github.the_beper.Kinefin.desktop

    step "Translation extraction and source/catalog consistency"
    po/extract.sh --check
    python3 scripts/po.py status --strict
    python3 -m unittest discover -s scripts -p 'test_po.py' -v

    step "Python tests"
    python3 -m unittest discover -s tests -p 'test_*.py' -v
    python3 -m unittest discover -s tests/tooling -p 'test_*.py' -v

    step "Release simulation"
    if [ "${KINEFIN_RELEASE_SIMULATION:-true}" = false ]; then
        echo "(skipped: nothing the simulation exercises changed)"
    else
        build/release/simulate.sh
    fi

    step "REUSE license coverage"
    reuse lint

    step "Catalogs"
    while read -r l; do
        msgfmt -c --statistics -o /dev/null "po/$l.po"
    done < po/LINGUAS
fi

if [ "$phase" = all ] || [ "$phase" = build ]; then
    step "Build and tests"
    [ -f CMakeLists.txt ] || { echo "missing required CMakeLists.txt" >&2; exit 1; }
    bdir=${KINEFIN_BUILD_DIR:-$(build/build-dir.sh check)}
    use_ccache
    # The build images have QtWaylandClient's private headers: a picture-in-picture surface or HDR output that builds OFF there fails the configuration. The ccache arguments are split on purpose
    # shellcheck disable=SC2086
    cmake -S . -B "$bdir" -G Ninja -DBUILD_TESTING=ON -DKINEFIN_REQUIRE_WAYLAND_FEATURES=ON $ccache_args
    if command -v ccache >/dev/null 2>&1; then ccache -z >/dev/null; fi
    cmake --build "$bdir"
    if command -v ccache >/dev/null 2>&1; then ccache -s; fi
    jobs=$(parallel_jobs)
    if ! ctest --test-dir "$bdir" --output-on-failure --timeout 900 -j "$jobs"; then
        [ -n "${CI:-}" ] || exit 1
        echo "::warning::Tests failed and are rerun once: a test that passes now is a flake to fix"
        ctest --test-dir "$bdir" --rerun-failed --no-tests=error --output-on-failure --timeout 900 -j "$jobs"
    fi

    step "qmllint"
    qml_sources=$(find src/qml -name '*.qml' 2>/dev/null || true)
    [ -n "$qml_sources" ] || { echo "no QML source files found" >&2; exit 1; }
    for qml in $qml_sources; do
        grep -q "$qml" CMakeLists.txt || { echo "$qml is not registered in CMakeLists.txt" >&2; exit 1; }
    done
    cmake --build "$bdir" --target kinefin_ui_qmllint
fi

if [ "$phase" = asan ]; then
    step "AddressSanitizer and UndefinedBehaviorSanitizer"
    printf 'int main(void) { return 0; }\n' | gcc -fsanitize=address,undefined -x c - -o /dev/null ||
        { echo "the build image lacks libasan or libubsan: rebuild it from build/Containerfile" >&2; exit 1; }
    adir=${KINEFIN_ASAN_BUILD_DIR:-$(build/build-dir.sh asan)}
    use_ccache
    flags="-fsanitize=address,undefined -fno-omit-frame-pointer -g -O1"
    # shellcheck disable=SC2086
    cmake -S . -B "$adir" -G Ninja -DBUILD_TESTING=ON -DKINEFIN_REQUIRE_WAYLAND_FEATURES=ON "-DCMAKE_C_FLAGS=$flags" "-DCMAKE_CXX_FLAGS=$flags" $ccache_args
    cmake --build "$adir"
    export ASAN_OPTIONS="halt_on_error=1:detect_stack_use_after_return=1:strict_string_checks=1:detect_leaks=0"
    export UBSAN_OPTIONS="halt_on_error=1:print_stacktrace=1"
    # The sanitizers slow the UI tests down, as a loaded runner does
    export KINEFIN_TEST_TIMEOUT_SCALE="${KINEFIN_TEST_TIMEOUT_SCALE:-3}"
    ctest --test-dir "$adir" --output-on-failure --timeout 1800 -j "$(parallel_jobs)"
fi
