# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# build/package/build-package.sh defines kinefin_version and mpvqt_url from the root CMakeLists.txt (build/package/recipes.py), so the spec carries no copy of either
Name:           kinefin
Version:        %{kinefin_version}
Release:        1%{?dist}
Summary:        Native KDE Plasma client for Jellyfin servers
License:        GPL-3.0-or-later AND (LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL) AND BSD-3-Clause AND MIT AND CC0-1.0
URL:            https://github.com/the-beper/Kinefin
Source0:        kinefin-%{version}.tar.gz
Source1:        %{mpvqt_url}
# CMake compiles mpvqt into the binary from Source1, with the renderer of third_party/mpvqt
Provides:       bundled(mpvqt)

BuildRequires:  cmake
BuildRequires:  ninja-build
BuildRequires:  gcc-c++
BuildRequires:  pkgconf-pkg-config
BuildRequires:  extra-cmake-modules
BuildRequires:  gettext
BuildRequires:  python3
BuildRequires:  desktop-file-utils
BuildRequires:  appstream
BuildRequires:  qt6-qtbase-devel
BuildRequires:  qt6-qtbase-private-devel
BuildRequires:  qt6-qtdeclarative-devel
BuildRequires:  qt6-qtwayland-devel
BuildRequires:  qt6-qtwebsockets-devel
BuildRequires:  wayland-devel
BuildRequires:  kf6-kconfig-devel
BuildRequires:  kf6-kcolorscheme-devel
BuildRequires:  kf6-kcoreaddons-devel
BuildRequires:  kf6-ki18n-devel
BuildRequires:  kf6-kdbusaddons-devel
BuildRequires:  kf6-kwindowsystem-devel
BuildRequires:  kf6-kirigami-devel
BuildRequires:  kf6-kjobwidgets-devel
BuildRequires:  kf6-knotifications-devel
BuildRequires:  kf6-kirigami-addons
BuildRequires:  kf6-qqc2-desktop-style
BuildRequires:  mpv-devel
BuildRequires:  SDL3-devel
BuildRequires:  qtkeychain-qt6-devel
BuildRequires:  openssl-devel

# The libraries come from rpm's automatic requires, among them the Qt_6.N_PRIVATE_API symbol versions of QtGui, QtQml and QtWaylandClient, which hold Qt to the minor version of the build: the QML modules are loaded at run time and listed here
Requires:       qt6-qtdeclarative
Requires:       qt6-qtsvg
Requires:       kf6-kirigami
Requires:       kf6-kirigami-addons
Requires:       kf6-kcoreaddons
Requires:       kf6-qqc2-desktop-style
# The iso_639-3 gettext catalog, which translates the language names of audio and subtitle tracks at run time
Requires:       iso-codes
Recommends:     qt6-qtwayland
Recommends:     breeze-icon-theme

%description
Kinefin is a native KDE Plasma client for Jellyfin media servers: a Kirigami interface, its own client for the Jellyfin API and playback with libmpv.

%prep
%autosetup -n kinefin-%{version}

%build
# The mpvqt tarball is a local file: FetchContent must still unpack and patch it, which a disconnected FetchContent skips
%cmake -G Ninja \
    -DBUILD_TESTING=OFF \
    -DKINEFIN_REQUIRE_WAYLAND_FEATURES=ON \
    -DFETCHCONTENT_FULLY_DISCONNECTED=OFF \
    -DKINEFIN_MPVQT_URL=file://%{SOURCE1}
%cmake_build

%install
%cmake_install
%find_lang kinefin

%check
desktop-file-validate %{buildroot}%{_datadir}/applications/io.github.the_beper.Kinefin.desktop
appstreamcli validate --no-net %{buildroot}%{_metainfodir}/io.github.the_beper.Kinefin.metainfo.xml

%files -f kinefin.lang
%license LICENSES/*.txt
%doc README.md
%{_bindir}/kinefin
%{_datadir}/applications/io.github.the_beper.Kinefin.desktop
%{_datadir}/krunner/dbusplugins/io.github.the_beper.Kinefin.desktop
%{_datadir}/icons/hicolor/*/apps/io.github.the_beper.Kinefin.*
%{_datadir}/icons/hicolor/*/actions/kinefin-cast.svg
%{_datadir}/knotifications6/Kinefin.notifyrc
%{_metainfodir}/io.github.the_beper.Kinefin.metainfo.xml
