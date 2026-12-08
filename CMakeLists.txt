# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# KDE Frameworks 6.24's own minimum
cmake_minimum_required(VERSION 3.27)
project(kinefin VERSION 1.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)

# 6.24 is the first Kirigami with Kirigami.StyleHints, which the list rows use
find_package(ECM 6.24.0 REQUIRED NO_MODULE)
set(CMAKE_MODULE_PATH ${ECM_MODULE_PATH})
include(KDEInstallDirs6)
include(KDECMakeSettings)
include(KDECompilerSettings NO_POLICY_SCOPE)

# The Qt and KDE Frameworks minimums are those of Ubuntu 26.04, the oldest distribution found with Kirigami 6.24: build/minimum/Containerfile checks them and tests/tooling/test_minimum_image.py keeps the two in step
find_package(Qt6 6.10 REQUIRED COMPONENTS Core Gui Widgets Quick Qml QuickControls2 DBus Network WebSockets)
# libcrypto verifies the device authentication of Cast devices (CastDeviceAuth.cpp): Qt has no RSA signature API and checks chains against the process-wide CA list
find_package(OpenSSL 3.5 REQUIRED COMPONENTS Crypto)
find_package(KF6 6.24 REQUIRED COMPONENTS Config ColorScheme CoreAddons I18n DBusAddons WindowSystem Kirigami JobWidgets Notifications)
find_package(Qt6Keychain 0.15 REQUIRED)
# The QML modules the pages import (and the org.kde.desktop style the app selects) are not linked, so only this check tells a distribution or runtime that lacks one before the first start
include(ECMFindQmlModule)
# No minimum versions here: ECM reads a module's version file only under this project's install prefix, which in the Flatpak is /app while the modules are in the runtime, and then falls back to qmlplugindump, which fails in the build sandbox; the KF6 minimum comes from find_package above
foreach(module QtQuick QtQuick.Controls QtQuick.Dialogs QtQuick.Effects QtQuick.Layouts QtQuick.Shapes QtQuick.Templates
        org.kde.kirigami org.kde.coreaddons org.kde.ki18n org.kde.desktop
        org.kde.kirigamiaddons.components org.kde.kirigamiaddons.delegates org.kde.kirigamiaddons.formcard)
    ecm_find_qmlmodule(${module} REQUIRED)
endforeach()
include(FeatureSummary)
feature_summary(WHAT REQUIRED_PACKAGES_NOT_FOUND FATAL_ON_MISSING_REQUIRED_PACKAGES)
# The KDE runtime 6.11 ships SDL 3.2; the gamepad input needs nothing but the library
find_package(SDL3 3.2 REQUIRED CONFIG)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
qt_standard_project_setup(REQUIRES 6.10)
# The QML files are flattened with resource aliases, so there is no extra directory whose qmldir the new behaviour of this policy would generate; set after the setup call, which turns on the policies of the Qt it requires
qt_policy(SET QTP0004 OLD)
set(KINEFIN_MPVQT_URL "https://download.kde.org/stable/mpvqt/mpvqt-1.2.1.tar.xz"
    CACHE STRING "URL of the pinned mpvqt 1.2.1 tarball (see the Flatpak manifest)")
include(FetchContent)
# The hashes of the vendored sources are part of the patch step, so an edit of third_party/mpvqt reaches an existing build tree too
file(SHA256 ${CMAKE_CURRENT_SOURCE_DIR}/third_party/mpvqt/mpvrenderer.cpp KINEFIN_MPVQT_RENDERER_CPP)
file(SHA256 ${CMAKE_CURRENT_SOURCE_DIR}/third_party/mpvqt/mpvrenderer.h KINEFIN_MPVQT_RENDERER_H)
file(SHA256 ${CMAKE_CURRENT_SOURCE_DIR}/third_party/mpvqt/mpvcontroller.cpp KINEFIN_MPVQT_CONTROLLER_CPP)
FetchContent_Declare(mpvqt
    URL "${KINEFIN_MPVQT_URL}"
    URL_HASH SHA256=6ff5f56a0edd8248073446e5cc038f47d4b17c46b6af43cf438123d0ac911189
    # The renderer and controller sources of third_party/mpvqt replace the tarball's (the build image has no patch tool); copy_if_different keeps a repeated populate harmless. A new mpvqt version needs each of them diffed against its own copy first
    PATCH_COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party/mpvqt/mpvrenderer.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party/mpvqt/mpvrenderer.h
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party/mpvqt/mpvcontroller.cpp
        <SOURCE_DIR>/src/
    # mpvqt 1.2.1 extracts its metatypes only with ECM 6.27 or newer; without them the type registrar of kinefin_ui cannot find MpvAbstractItem, the base of MpvVideoItem (the minimum image has ECM 6.24)
    COMMAND ${CMAKE_COMMAND} -DFILE=<SOURCE_DIR>/src/CMakeLists.txt -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/MpvQtMetatypes.cmake
    COMMAND ${CMAKE_COMMAND} -E echo "vendored mpvqt sources ${KINEFIN_MPVQT_RENDERER_CPP} ${KINEFIN_MPVQT_RENDERER_H} ${KINEFIN_MPVQT_CONTROLLER_CPP}"
)
set(BUILD_SHARED_LIBS OFF)
if(POLICY CMP0169)
    cmake_policy(SET CMP0169 OLD)
endif()
FetchContent_GetProperties(mpvqt)
if(NOT mpvqt_POPULATED)
    FetchContent_Populate(mpvqt)
    # The patched mpvqt extracts its metatypes with any ECM and installs them into this directory, which ECM before 6.27 does not name
    if(NOT KDE_INSTALL_QTMETATYPESDIR)
        set(KDE_INSTALL_QTMETATYPESDIR "${KDE_INSTALL_LIBDIR}/metatypes")
    endif()
    add_subdirectory(${mpvqt_SOURCE_DIR} ${mpvqt_BINARY_DIR} EXCLUDE_FROM_ALL)
endif()
unset(BUILD_SHARED_LIBS)

add_library(kinefin_core STATIC
    src/app/ColorSchemeSetting.cpp
    src/app/ColorSchemeSetting.h
    src/app/EarlyUiScale.cpp
    src/app/EarlyUiScale.h
    src/app/Logging.cpp
    src/app/Logging.h
    src/app/ProfileCommands.cpp
    src/app/ProfileCommands.h
    src/api/JellyfinClient.cpp
    src/api/JellyfinClient.h
    src/api/JellyfinSocketClient.cpp
    src/api/JellyfinSocketClient.h
    src/api/DeviceProfile.cpp
    src/api/DeviceProfile.h
    src/api/DisplayName.cpp
    src/api/DisplayName.h
    src/api/MediaSourceSelection.cpp
    src/api/MediaSourceSelection.h
    src/api/PlaybackReport.cpp
    src/api/PlaybackReport.h
    src/api/SyncPlayProtocol.cpp
    src/api/SyncPlayProtocol.h
    src/downloads/DownloadManager.cpp
    src/downloads/DownloadManager.h
    src/downloads/DownloadStore.cpp
    src/downloads/DownloadStore.h
    src/downloads/DownloadTransfer.cpp
    src/downloads/DownloadTransfer.h
    src/downloads/SpeedAverage.cpp
    src/downloads/SpeedAverage.h
    src/downloads/WatchedOutbox.cpp
    src/downloads/WatchedOutbox.h
    src/downloads/ExportNames.cpp
    src/downloads/ExportNames.h
    src/downloads/DownloadRules.cpp
    src/downloads/DownloadRules.h
    src/models/DownloadsModel.cpp
    src/models/DownloadsModel.h
    src/syncplay/ServerClock.cpp
    src/syncplay/ServerClock.h
    src/syncplay/SyncPlayGroupsModel.cpp
    src/syncplay/SyncPlayGroupsModel.h
    src/syncplay/SyncPlayQueueModel.cpp
    src/syncplay/SyncPlayQueueModel.h
    src/models/CultureOptionsModel.cpp
    src/models/CultureOptionsModel.h
    src/models/FilterOptionsModel.cpp
    src/models/FilterOptionsModel.h
    src/models/FavoritesModel.cpp
    src/models/FavoritesModel.h
    src/models/FavoritesSectionModel.cpp
    src/models/FavoritesSectionModel.h
    src/models/UserConfigurationModel.cpp
    src/models/UserConfigurationModel.h
    src/models/GenreRailsModel.cpp
    src/models/GenreRailsModel.h
    src/models/PlayQueue.cpp
    src/models/PlayQueue.h
    src/models/PlaylistEntriesModel.cpp
    src/models/PlaylistEntriesModel.h
    src/models/PlaylistSharingModel.cpp
    src/models/PlaylistSharingModel.h
    src/models/BulkItemActions.cpp
    src/models/BulkItemActions.h
    src/models/PlaylistsController.cpp
    src/models/PlaylistsController.h
    src/models/CardRoles.cpp
    src/models/CardRoles.h
    src/models/HomeRowsModel.cpp
    src/models/HomeRowsModel.h
    src/models/ItemDetails.cpp
    src/models/ItemDetails.h
    src/models/ItemDetailsModel.cpp
    src/models/ItemDetailsModel.h
    src/models/ItemChildrenModel.cpp
    src/models/ItemChildrenModel.h
    src/models/ItemRowModel.cpp
    src/models/ItemRowModel.h
    src/models/ItemSummary.cpp
    src/models/PagedItemsModel.cpp
    src/models/SearchModel.cpp
    src/models/SearchModel.h
    src/models/SeasonEpisodesModel.cpp
    src/models/SeasonEpisodesModel.h
    src/models/PagedItemsModel.h
    src/models/ResumeItemsModel.cpp
    src/models/ResumeItemsModel.h
    src/models/PersonEpisodesModel.cpp
    src/models/PersonEpisodesModel.h
    src/models/PersonItemsModel.cpp
    src/models/PersonItemsModel.h
    src/models/CollectionsModel.cpp
    src/models/CollectionsModel.h
    src/models/RemoteSessionsModel.cpp
    src/models/RemoteSessionsModel.h
    src/models/SessionTargetsModel.cpp
    src/models/SessionTargetsModel.h
    src/models/EditImagesModel.cpp
    src/models/EditImagesModel.h
    src/models/RemoteImagesModel.cpp
    src/models/RemoteImagesModel.h
    src/models/ItemSummary.h
    src/models/LibraryItemsModel.cpp
    src/models/LibraryItemsModel.h
    src/models/LibrarySubtabController.cpp
    src/models/LibrarySubtabController.h
    src/models/RecommendationRowsModel.cpp
    src/models/RecommendationRowsModel.h
    src/imagecache/BlurHash.cpp
    src/imagecache/BlurHash.h
    src/imagecache/ImageNetworkAccess.cpp
    src/imagecache/ImageNetworkAccess.h
    src/imagecache/ImageOrigin.cpp
    src/imagecache/ImageOrigin.h
    src/player/PlaybackReporter.cpp
    src/player/PlaybackReporter.h
    src/player/PlaybackSession.cpp
    src/player/TrackLabel.cpp
    src/player/TrackLabel.h
    src/integration/LinkRouter.cpp
    src/settings/BrowseStateStore.cpp
    src/settings/BrowseStateStore.h
    src/settings/ClientSettings.cpp
    src/settings/ClientSettings.h
    src/settings/KeychainTokenStore.cpp
    src/settings/KeychainTokenStore.h
    src/settings/ProfileIdentity.cpp
    src/settings/ProfileIdentity.h
    src/settings/ProfileIndex.cpp
    src/settings/ProfileIndex.h
    src/settings/MpvConf.cpp
    src/settings/MpvConf.h
    src/settings/ProfilePaths.cpp
    src/settings/ProfilePaths.h
    src/settings/ServerCredentials.cpp
    src/settings/ServerCredentials.h
    src/settings/ServerCredentialSync.cpp
    src/settings/ServerCredentialSync.h
    src/settings/SettingDefinitions.cpp
    src/settings/SettingDefinitions.h
    src/settings/SettingsSectionModel.cpp
    src/settings/SettingsSectionModel.h
    src/settings/TokenStore.h
)
target_include_directories(kinefin_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
# Lets the QML module see the core library's types that src/app/ClientSettingsQml.h exposes.
qt_extract_metatypes(kinefin_core)
target_compile_definitions(kinefin_core PRIVATE TRANSLATION_DOMAIN="kinefin")
target_link_libraries(kinefin_core PUBLIC Qt6::Core Qt6::Gui Qt6::DBus Qt6::Network Qt6::WebSockets KF6::ConfigCore KF6::I18n)
target_link_libraries(kinefin_core PRIVATE Qt6Keychain::Qt6Keychain KF6::ColorScheme)

add_library(kinefin_player STATIC
    src/player/BandwidthTest.cpp
    src/player/BandwidthTest.h
    src/player/BitrateFallback.cpp
    src/player/BitrateFallback.h
    src/player/ClipExporter.cpp
    src/player/ClipExporter.h
    src/player/HdrPolicy.cpp
    src/player/HdrPolicy.h
    src/player/MpvConfValidator.cpp
    src/player/MpvConfValidator.h
    src/player/PlaybackChain.cpp
    src/player/PlaybackChain.h
    src/player/PlaybackEngine.cpp
    src/player/PlaybackEngine.h
    src/player/GroupPlayback.h
    src/player/PlayerController.cpp
    src/player/PlayerController.h
    src/player/PlayerSettings.cpp
    src/player/PlayerSettings.h
    src/player/SeriesPreferences.cpp
    src/player/SeriesPreferences.h
    src/player/ThemeMediaController.cpp
    src/player/ThemeMediaController.h
    src/player/Trickplay.cpp
    src/player/Trickplay.h
    src/syncplay/SyncPlayController.cpp
    src/syncplay/SyncPlayController.h
)
target_compile_definitions(kinefin_player PRIVATE TRANSLATION_DOMAIN="kinefin")
target_include_directories(kinefin_player PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(kinefin_player PUBLIC kinefin_core MpvQt::MpvQt Qt6::Gui)
if(mpvqt_BINARY_DIR)
    target_include_directories(kinefin_player PRIVATE ${mpvqt_BINARY_DIR}/src)
endif()
# The QML module registers SyncPlayController as a foreign type: its type registrar needs this library's metatypes
qt_extract_metatypes(kinefin_player)

# The desktop around the app: MPRIS and the screensaver inhibition on the session bus, the download queue in Plasma's notifications, the remote-control socket
add_library(kinefin_integration STATIC
    src/app/InputFilter.cpp
    src/app/InputFilter.h
    src/integration/DownloadProgress.cpp
    src/integration/DownloadProgress.h
    src/integration/GamepadInput.cpp
    src/integration/GamepadInput.h
    src/integration/GamepadMapper.cpp
    src/integration/GamepadMapper.h
    src/integration/KRunnerProvider.cpp
    src/integration/KRunnerProvider.h
    src/integration/Mpris.cpp
    src/integration/Mpris.h
    src/integration/MprisArtwork.cpp
    src/integration/MprisArtwork.h
    src/integration/RemoteInputServer.cpp
    src/integration/RemoteInputServer.h
    src/integration/ScreenSaverInhibitor.cpp
    src/integration/ScreenSaverInhibitor.h
    src/integration/SuspendInhibitor.cpp
    src/integration/SuspendInhibitor.h
    src/integration/SpatialNavigation.cpp
    src/integration/SpatialNavigation.h
)
target_compile_definitions(kinefin_integration PRIVATE TRANSLATION_DOMAIN="kinefin")
target_link_libraries(kinefin_integration PUBLIC kinefin_player Qt6::DBus Qt6::Gui Qt6::Network Qt6::Quick KF6::CoreAddons KF6::I18n SDL3::SDL3)

# Cast-out building blocks: SSDP and mDNS search, UPnP descriptions, SOAP, DIDL, the renderer device profile and the Cast V2 channel with its device authentication; Qt Core and Network, and libcrypto
add_library(kinefin_cast STATIC
    src/cast/CastChannel.cpp
    src/cast/CastChannel.h
    src/cast/CastController.cpp
    src/cast/CastController.h
    src/cast/CastDeviceAuth.cpp
    src/cast/CastDeviceAuth.h
    src/cast/CastNetwork.cpp
    src/cast/CastNetwork.h
    src/cast/CastProfile.cpp
    src/cast/CastProfile.h
    src/cast/CastProto.cpp
    src/cast/CastProto.h
    src/cast/CastRenderer.h
    src/cast/CastSender.cpp
    src/cast/CastSender.h
    src/cast/CastTargetsModel.cpp
    src/cast/CastTargetsModel.h
    src/cast/CastText.cpp
    src/cast/CastText.h
    src/cast/Didl.cpp
    src/cast/Didl.h
    src/cast/DlnaRenderer.cpp
    src/cast/DlnaRenderer.h
    src/cast/Mdns.cpp
    src/cast/Mdns.h
    src/cast/RendererProfile.cpp
    src/cast/RendererProfile.h
    src/cast/Soap.cpp
    src/cast/Soap.h
    src/cast/Ssdp.cpp
    src/cast/Ssdp.h
    src/cast/StreamProbe.cpp
    src/cast/StreamProbe.h
    src/cast/UpnpDescription.cpp
    src/cast/UpnpDescription.h
    src/cast/XmlTree.cpp
    src/cast/XmlTree.h
)
target_include_directories(kinefin_cast PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_definitions(kinefin_cast PRIVATE TRANSLATION_DOMAIN="kinefin")
target_link_libraries(kinefin_cast PUBLIC Qt6::Core Qt6::Network KF6::I18n)
target_link_libraries(kinefin_cast PRIVATE OpenSSL::Crypto)
# The pinned Cast roots; the resource is initialised by CastTrust::google() because the library is static
qt_add_resources(kinefin_cast "cast_roots"
    PREFIX "/cast"
    BASE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/openscreen"
    FILES third_party/openscreen/cast_root_ca.der third_party/openscreen/eureka_root_ca.der
)
target_link_libraries(kinefin_player PUBLIC kinefin_cast)

# The QML module lives in a static library of its own so that the UI tests can import it like the application does
foreach(page Main PageMetrics PlayerPage OsdButton OsdBox OsdMetrics MiniPlayer PictureInPictureWindow PlaybackInfoOverlay PlaybackText FactBadge ShellHeader ShellNavigation ShellSidebar AboutDialog ShortcutsDialog DialogTitleBar RemoteSessionsDialog SyncPlayDialog MediaInfoDialog CastDialog CastTargetRow HomePage LibraryTile LibraryActions LibraryMenu LibraryPage ResumeItemsPage PersonPage PersonSeriesEpisodesPage MediaCard CardMenu CardRow EpisodeRow ItemDetailsPage SearchPopup QueueDialog FilterDialog FilterChips GenreRailsView GenreRailsPage LibraryContent ItemListRow ItemRowGrid SelectionBar LoginPage ForgotPasswordDialog UserPickerPage UserTile MessageBox ServersPage SettingsPage QuickConnectDialog ProfilePictureDialog ChangePasswordDialog SettingRow UserPreferencesForm UserPreferencesSaveBar FavoritesPage FavoriteCard FavoritesBanners FavoritesSectionPage TopShadow MediaListRow PlaylistsPage PlaylistPage PlaylistDialogs PlaylistShareDialog AddToPlaylistDialog AddToCollectionDialog CollectionDialogs EditMetadataDialog RefreshMetadataDialog IdentifyDialog EditImagesPage RemoteImagesPage ImageTypes EditSubtitlesDialog PageToolbar CornerStrip PageBackButton FadeInOnShow PageTitle PlainToolTip PopupPlacement ChoiceBox AutoScroll DownloadsPage DownloadRulesPage DownloadAllDialog RuleDialog SubtitleSearchDialog SavedFiltersDialog UploadSubtitleDialog PlainMenuItem)
    set_source_files_properties(src/qml/${page}.qml PROPERTIES QT_RESOURCE_ALIAS ${page}.qml)
endforeach()
# The images the pages draw themselves, beside the QML files they belong to
foreach(icon critic-fresh critic-rotten)
    set_source_files_properties(src/qml/icons/${icon}.svg PROPERTIES QT_RESOURCE_ALIAS icons/${icon}.svg)
endforeach()
# A singleton needs the flag before the module lists the file
set_source_files_properties(src/qml/PageMetrics.qml src/qml/OsdMetrics.qml src/qml/PlaybackText.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
qt_add_library(kinefin_ui STATIC)
qt_add_qml_module(kinefin_ui
    URI org.kde.kinefin
    VERSION 1.0
    # The import path of the build tree is its root: Qt wants the module's own folder to end in its URI
    OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/org/kde/kinefin
    QML_FILES
        src/qml/Main.qml
        src/qml/PlayerPage.qml
        src/qml/OsdBox.qml
        src/qml/OsdButton.qml
        src/qml/OsdMetrics.qml
        src/qml/PageMetrics.qml
        src/qml/MiniPlayer.qml
        src/qml/PictureInPictureWindow.qml
        src/qml/MediaListRow.qml
        src/qml/PlaylistsPage.qml
        src/qml/PlaylistPage.qml
        src/qml/PlaylistDialogs.qml
        src/qml/PlaylistShareDialog.qml
        src/qml/AddToPlaylistDialog.qml
        src/qml/PageToolbar.qml
        src/qml/CornerStrip.qml
        src/qml/PageBackButton.qml
        src/qml/FadeInOnShow.qml
        src/qml/PageTitle.qml
        src/qml/PlainToolTip.qml
        src/qml/PopupPlacement.qml
        src/qml/ChoiceBox.qml
        src/qml/AutoScroll.qml
        src/qml/PlaybackInfoOverlay.qml
        src/qml/PlaybackText.qml
        src/qml/FactBadge.qml
        src/qml/ShellHeader.qml
        src/qml/ShellNavigation.qml
        src/qml/ShellSidebar.qml
        src/qml/ShortcutsDialog.qml
        src/qml/DialogTitleBar.qml
        src/qml/AboutDialog.qml
        src/qml/RemoteSessionsDialog.qml
        src/qml/SyncPlayDialog.qml
        src/qml/MediaInfoDialog.qml
        src/qml/CastDialog.qml
        src/qml/CastTargetRow.qml
        src/qml/HomePage.qml
        src/qml/LibraryTile.qml
        src/qml/LibraryActions.qml
        src/qml/LibraryMenu.qml
        src/qml/LibraryPage.qml
        src/qml/SelectionBar.qml
        src/qml/ResumeItemsPage.qml
        src/qml/PersonPage.qml
        src/qml/PersonSeriesEpisodesPage.qml
        src/qml/AddToCollectionDialog.qml
        src/qml/CollectionDialogs.qml
        src/qml/EditMetadataDialog.qml
        src/qml/RefreshMetadataDialog.qml
        src/qml/IdentifyDialog.qml
        src/qml/EditImagesPage.qml
        src/qml/RemoteImagesPage.qml
        src/qml/ImageTypes.qml
        src/qml/EditSubtitlesDialog.qml
        src/qml/MediaCard.qml
        src/qml/CardMenu.qml
        src/qml/CardRow.qml
        src/qml/EpisodeRow.qml
        src/qml/ItemDetailsPage.qml
        src/qml/SearchPopup.qml
        src/qml/QueueDialog.qml
        src/qml/DownloadsPage.qml
        src/qml/DownloadRulesPage.qml
        src/qml/DownloadAllDialog.qml
        src/qml/RuleDialog.qml
        src/qml/SubtitleSearchDialog.qml
        src/qml/FilterDialog.qml
        src/qml/FilterChips.qml
        src/qml/SavedFiltersDialog.qml
        src/qml/UploadSubtitleDialog.qml
        src/qml/PlainMenuItem.qml
        src/qml/GenreRailsView.qml
        src/qml/GenreRailsPage.qml
        src/qml/LibraryContent.qml
        src/qml/TopShadow.qml
        src/qml/ItemListRow.qml
        src/qml/ItemRowGrid.qml
        src/qml/LoginPage.qml
        src/qml/ForgotPasswordDialog.qml
        src/qml/UserPickerPage.qml
        src/qml/UserTile.qml
        src/qml/MessageBox.qml
        src/qml/ServersPage.qml
        src/qml/SettingsPage.qml
        src/qml/QuickConnectDialog.qml
        src/qml/ProfilePictureDialog.qml
        src/qml/ChangePasswordDialog.qml
        src/qml/SettingRow.qml
        src/qml/UserPreferencesForm.qml
        src/qml/UserPreferencesSaveBar.qml
        src/qml/FavoritesPage.qml
        src/qml/FavoriteCard.qml
        src/qml/FavoritesBanners.qml
        src/qml/FavoritesSectionPage.qml
    RESOURCES
        src/qml/icons/critic-fresh.svg
        src/qml/icons/critic-rotten.svg
    SOURCES
        src/app/ClientSettingsQml.h
        src/app/ConnectionController.cpp
        src/app/ConnectionController.h
        src/app/DownloadsController.cpp
        src/app/DownloadsController.h
        src/app/EpisodeLabelQml.cpp
        src/app/EpisodeLabelQml.h
        src/app/HdrOutput.cpp
        src/app/HdrOutput.h
        src/app/ImageNetworkFactory.cpp
        src/app/ImageNetworkFactory.h
        src/app/InputModality.cpp
        src/app/InputModality.h
        src/app/ModelsQml.h
        src/app/MiddleButtonWatcher.cpp
        src/app/MiddleButtonWatcher.h
        src/app/MouseNavigation.cpp
        src/app/MouseNavigation.h
        src/app/ReturnPressesButtons.cpp
        src/app/ReturnPressesButtons.h
        src/app/BlurHashImageProvider.cpp
        src/app/BlurHashImageProvider.h
        src/app/MpvVideoItem.cpp
        src/app/MpvVideoItem.h
        src/app/PipAspect.h
        src/app/PipShadow.h
        src/app/PipSurface.cpp
        src/app/PipSurface.h
        src/app/RemoteCommands.cpp
        src/app/RemoteCommands.h
        src/app/SpatialQml.h
        src/app/ThemeVideoItem.cpp
        src/app/ThemeVideoItem.h
        src/app/WindowStatesQml.h
)
target_include_directories(kinefin_ui PUBLIC src/app)
target_compile_definitions(kinefin_ui PRIVATE TRANSLATION_DOMAIN="kinefin")
target_link_libraries(kinefin_ui PUBLIC
    kinefin_core kinefin_player kinefin_integration MpvQt::MpvQt
    Qt6::Gui Qt6::Quick Qt6::Qml Qt6::QuickControls2
    KF6::I18n KF6::I18nQml KF6::WindowSystem
)
# AUTOMOC puts <target>_autogen/include on the include path of the target and of its resource libraries but creates it only when a generated header lands there, and KDECompilerSettings turns -Wmissing-include-dirs on
foreach(autogen_target kinefin_cast kinefin_ui kinefin_uiplugin)
    file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/${autogen_target}_autogen/include)
endforeach()
# KWin's picture-in-picture surface needs QtWaylandClient's private headers: the Flatpak SDK ships them, and so do the Fedora build image (qt6-qtbase-private-devel) and the minimum image (qt6-base-private-dev). Without them PipSurface reports itself unavailable and the window stays an ordinary one
find_package(Qt6 QUIET COMPONENTS WaylandClient WaylandClientPrivate WaylandScannerTools)
find_program(KINEFIN_WAYLAND_SCANNER wayland-scanner)
set(KINEFIN_XX_PIP OFF)
if(TARGET Qt6::WaylandClientPrivate AND COMMAND qt6_generate_wayland_protocol_client_sources AND KINEFIN_WAYLAND_SCANNER)
    find_path(KINEFIN_WAYLAND_CLIENT_PRIVATE_DIR QtWaylandClient/private/qwaylandshellsurface_p.h
        PATHS "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_HEADERS}/QtWaylandClient/${Qt6WaylandClient_VERSION}"
              "${QT6_INSTALL_PREFIX}/include/QtWaylandClient/${Qt6WaylandClient_VERSION}"
              "${QT6_INSTALL_PREFIX}/include/qt6/QtWaylandClient/${Qt6WaylandClient_VERSION}"
        NO_DEFAULT_PATH)
    # Qt's own copy first: the interface tables below then describe the same xdg-shell as QtWaylandClient's
    find_file(KINEFIN_XDG_SHELL_XML xdg-shell.xml
        PATHS "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_DATA}/wayland/protocols/xdg-shell"
              "${QT6_INSTALL_PREFIX}/share/qt6/wayland/protocols/xdg-shell"
              "${QT6_INSTALL_PREFIX}/share/wayland-protocols/stable/xdg-shell"
        NO_DEFAULT_PATH)
    if(KINEFIN_WAYLAND_CLIENT_PRIVATE_DIR AND KINEFIN_XDG_SHELL_XML)
        # The scanner writes the protocols' interface tables as C sources
        enable_language(C)
        # PUBLIC_CODE is the default that Qt 6.12's policy QTP0006 deprecates: stated, it keeps the generated code and needs no policy (the option exists since Qt 6.8)
        qt6_generate_wayland_protocol_client_sources(kinefin_ui PUBLIC_CODE FILES
            ${CMAKE_CURRENT_SOURCE_DIR}/third_party/wayland/xx-pip-v1.xml)
        # Only the interface tables of xdg-shell, which xx-pip-v1 refers to: its C++ wrappers come from QtWaylandClient, which exports them, and a second copy of those classes would stand in for Qt's own
        set(KINEFIN_XDG_SHELL_TABLES ${CMAKE_CURRENT_BINARY_DIR}/kinefin-xdg-shell-interfaces.c)
        add_custom_command(OUTPUT ${KINEFIN_XDG_SHELL_TABLES}
            COMMAND ${KINEFIN_WAYLAND_SCANNER} private-code ${KINEFIN_XDG_SHELL_XML} ${KINEFIN_XDG_SHELL_TABLES}
            DEPENDS ${KINEFIN_XDG_SHELL_XML}
            VERBATIM)
        target_sources(kinefin_ui PRIVATE ${KINEFIN_XDG_SHELL_TABLES})
        target_link_libraries(kinefin_ui PRIVATE Qt6::WaylandClientPrivate)
        target_compile_definitions(kinefin_ui PRIVATE KINEFIN_HAVE_XX_PIP)
        set(KINEFIN_XX_PIP ON)
    endif()
endif()
message(STATUS "KWin picture-in-picture surface (xx_pip_v1): ${KINEFIN_XX_PIP}")

# HDR video on a subsurface below the window needs QtWaylandClient's private headers, among them Qt's own wrappers of color-management-v1 (the Fedora build image and the minimum image have them, and so does the Flatpak SDK; build/flatpak/test-flatpak.sh checks that the bundle has the path). Every request goes through those exported wrappers, so no interface tables of the protocol are built here. Without the headers HdrOutput reports that this build has no HDR output
set(KINEFIN_HDR_OUTPUT OFF)
if(TARGET Qt6::WaylandClientPrivate)
    find_path(KINEFIN_COLOR_MANAGEMENT_DIR QtWaylandClient/private/qwayland-color-management-v1.h
        PATHS "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_HEADERS}/QtWaylandClient/${Qt6WaylandClient_VERSION}"
              "${QT6_INSTALL_PREFIX}/include/QtWaylandClient/${Qt6WaylandClient_VERSION}"
              "${QT6_INSTALL_PREFIX}/include/qt6/QtWaylandClient/${Qt6WaylandClient_VERSION}"
        NO_DEFAULT_PATH)
    if(KINEFIN_COLOR_MANAGEMENT_DIR AND EXISTS "${KINEFIN_COLOR_MANAGEMENT_DIR}/QtWaylandClient/private/qwaylandsubsurface_p.h")
        target_sources(kinefin_ui PRIVATE
            src/app/HdrColorManagement.cpp
            src/app/HdrColorManagement.h
            src/app/HdrVideoWindow.cpp
            src/app/HdrVideoWindow.h
        )
        target_link_libraries(kinefin_ui PRIVATE Qt6::WaylandClientPrivate)
        target_compile_definitions(kinefin_ui PRIVATE KINEFIN_HAVE_HDR_OUTPUT)
        set(KINEFIN_HDR_OUTPUT ON)
    endif()
endif()
message(STATUS "HDR video output (color-management-v1): ${KINEFIN_HDR_OUTPUT}")
# build/check.sh turns it on: the build images have everything both features need, so a feature that builds OFF there is a broken image, not a smaller build
option(KINEFIN_REQUIRE_WAYLAND_FEATURES "Fail the configuration when the picture-in-picture surface or the HDR output would build OFF" OFF)
if(KINEFIN_REQUIRE_WAYLAND_FEATURES AND NOT (KINEFIN_XX_PIP AND KINEFIN_HDR_OUTPUT))
    message(FATAL_ERROR "KINEFIN_REQUIRE_WAYLAND_FEATURES is ON, but the picture-in-picture surface is ${KINEFIN_XX_PIP} and the HDR output ${KINEFIN_HDR_OUTPUT}: QtWaylandClient's private headers, qtwaylandscanner or wayland-scanner are missing")
endif()

add_executable(kinefin src/main.cpp)
qt_add_resources(kinefin "licenses"
    PREFIX "/"
    BASE "${CMAKE_CURRENT_SOURCE_DIR}/LICENSES"
    FILES LICENSES/GPL-3.0-or-later.txt
)
# The window icon when the theme does not have the app icon: an uninstalled run (build/dev-run.sh) and an AppImage without desktop integration
qt_add_resources(kinefin "app_icon"
    PREFIX "/icons"
    BASE "${CMAKE_CURRENT_SOURCE_DIR}/data/icons/hicolor/scalable/apps"
    FILES data/icons/hicolor/scalable/apps/io.github.the_beper.Kinefin.svg
)
target_link_libraries(kinefin PRIVATE
    kinefin_ui kinefin_uiplugin kinefin_core kinefin_player kinefin_integration
    Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Quick Qt6::Qml Qt6::QuickControls2 Qt6::DBus
    KF6::CoreAddons KF6::I18n KF6::I18nQml KF6::DBusAddons KF6::JobWidgets KF6::Notifications
)
target_include_directories(kinefin PRIVATE src/app)
# A development Flatpak names itself after its build time in About (build/flatpak/build-flatpak.sh writes the file for the length of the build); the version the server sees stays PROJECT_VERSION
set(KINEFIN_DISPLAY_VERSION "${PROJECT_VERSION}")
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/build/flatpak/build-id")
    file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/build/flatpak/build-id" KINEFIN_DISPLAY_VERSION LIMIT_COUNT 1 REGEX "^[0-9.]+$")
    if(NOT KINEFIN_DISPLAY_VERSION)
        set(KINEFIN_DISPLAY_VERSION "${PROJECT_VERSION}")
    endif()
endif()
target_compile_definitions(kinefin PRIVATE KINEFIN_VERSION="${PROJECT_VERSION}" KINEFIN_DISPLAY_VERSION="${KINEFIN_DISPLAY_VERSION}" TRANSLATION_DOMAIN="kinefin")
# Only build/dev-run.sh turns it on: no release build signs in from the environment
option(KINEFIN_DEV_AUTOLOGIN "Sign in from KINEFIN_DEV_SERVER, KINEFIN_DEV_USER and KINEFIN_DEV_PASSWORD" OFF)
if(KINEFIN_DEV_AUTOLOGIN)
    target_compile_definitions(kinefin PRIVATE KINEFIN_DEV_AUTOLOGIN)
endif()

# po/ is flat (<language>.po), while ki18n_install expects <language>/<domain>.po and would install the catalogs under the wrong names: compile each one to <locale>/<language>/LC_MESSAGES/kinefin.mo instead
if(NOT KDE_INSTALL_LOCALEDIR)
    set(KDE_INSTALL_LOCALEDIR "share/locale")
endif()
find_package(Gettext REQUIRED)
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/po/LINGUAS" KINEFIN_LANGUAGES)
set(KINEFIN_MO_FILES)
foreach(language IN LISTS KINEFIN_LANGUAGES)
    set(po_file "${CMAKE_CURRENT_SOURCE_DIR}/po/${language}.po")
    set(mo_file "${CMAKE_CURRENT_BINARY_DIR}/locale/${language}/LC_MESSAGES/kinefin.mo")
    add_custom_command(
        OUTPUT "${mo_file}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/locale/${language}/LC_MESSAGES"
        COMMAND ${GETTEXT_MSGFMT_EXECUTABLE} -c -o "${mo_file}" "${po_file}"
        DEPENDS "${po_file}"
        COMMENT "Compiling the ${language} translation"
        VERBATIM
    )
    install(FILES "${mo_file}" DESTINATION "${KDE_INSTALL_LOCALEDIR}/${language}/LC_MESSAGES")
    list(APPEND KINEFIN_MO_FILES "${mo_file}")
endforeach()
add_custom_target(kinefin-translations ALL DEPENDS ${KINEFIN_MO_FILES})

install(TARGETS kinefin ${KDE_INSTALL_TARGETS_DEFAULT_ARGS})
install(FILES data/io.github.the_beper.Kinefin.desktop DESTINATION ${KDE_INSTALL_APPDIR})
install(FILES data/krunner/io.github.the_beper.Kinefin.desktop DESTINATION ${KDE_INSTALL_DATADIR}/krunner/dbusplugins)
install(DIRECTORY data/icons/hicolor DESTINATION ${KDE_INSTALL_ICONDIR})
install(FILES data/io.github.the_beper.Kinefin.metainfo.xml DESTINATION ${KDE_INSTALL_METAINFODIR})
# KNotification looks the events up by the application name, Kinefin
install(FILES data/Kinefin.notifyrc DESTINATION ${KDE_INSTALL_KNOTIFYRCDIR})

include(CTest)
if(BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    # Included by path because CMAKE_MODULE_PATH holds only ECM's directories
    include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/KinefinTests.cmake)
    kinefin_add_test(playback_session LIBS kinefin_core Qt6::Test)
    kinefin_add_test(playback_session_portable LIBS kinefin_core)
    kinefin_add_test(jellyfin_client SOURCE_DIR LIBS kinefin_core Qt6::Test Qt6::Network)
    kinefin_add_test(device_profile SOURCE_DIR LIBS kinefin_core Qt6::Test)
    kinefin_add_test(media_source_selection SOURCE_DIR LIBS kinefin_core Qt6::Test)
    kinefin_add_test(playback_report SOURCE_DIR LIBS kinefin_core Qt6::Test)
    kinefin_add_test(playback_reporter SOURCE_DIR LIBS kinefin_core Qt6::Test)
    kinefin_add_test(trickplay LIBS kinefin_player Qt6::Test)
    kinefin_add_test(playback_engine SOURCE_DIR LIBS kinefin_player Qt6::Test)
    kinefin_add_test(bitrate_fallback LIBS kinefin_player Qt6::Test)
    kinefin_add_test(bandwidth_test LIBS kinefin_player Qt6::Test)
    kinefin_add_test(playback_chain LIBS kinefin_player Qt6::Test)
    kinefin_add_test(series_preferences LIBS kinefin_player Qt6::Test)
    kinefin_add_test(player_controller SOURCE_DIR LIBS kinefin_player kinefin_core Qt6::Test Qt6::Network OpenSSL::Crypto)
    kinefin_add_test(syncplay_controller SOURCE_DIR LIBS kinefin_player kinefin_core Qt6::Test Qt6::Network)

    # The MPRIS and screensaver tests need a session bus of their own
    kinefin_add_test(mpris SOURCE_DIR DBUS LIBS kinefin_integration kinefin_core Qt6::Test Qt6::Network Qt6::DBus)
    kinefin_add_test(krunner SOURCE_DIR DBUS LIBS kinefin_integration kinefin_core Qt6::Test Qt6::Network Qt6::DBus)
    kinefin_add_test(clip_exporter LIBS kinefin_player Qt6::Test)
    kinefin_add_test(input_filter OFFSCREEN LIBS kinefin_integration Qt6::Test Qt6::Gui)
    kinefin_add_test(blurhash LIBS kinefin_ui kinefin_core Qt6::Test Qt6::Gui)
    kinefin_add_test(pip_aspect INCLUDES src/app LIBS Qt6::Test Qt6::Core)
    kinefin_add_test(pip_shadow INCLUDES src/app LIBS Qt6::Test Qt6::Gui Qt6::Core)
    kinefin_add_test(gamepad_mapper LIBS kinefin_integration Qt6::Test)
    kinefin_add_test(gamepad_input OFFSCREEN LIBS kinefin_integration Qt6::Test Qt6::Gui)
    kinefin_add_test(cast_ssdp LIBS kinefin_cast Qt6::Test Qt6::Network)
    kinefin_add_test(cast_description LIBS kinefin_cast Qt6::Test)
    kinefin_add_test(cast_soap LIBS kinefin_cast Qt6::Test)
    kinefin_add_test(cast_renderer_profile LIBS kinefin_cast Qt6::Test)
    kinefin_add_test(cast_renderer LIBS kinefin_cast Qt6::Test Qt6::Network)
    kinefin_add_test(cast_mdns SOURCE_DIR LIBS kinefin_cast Qt6::Test Qt6::Network)
    kinefin_add_test(cast_proto LIBS kinefin_cast Qt6::Test)
    kinefin_add_test(cast_device_auth LIBS kinefin_cast Qt6::Test OpenSSL::Crypto)
    kinefin_add_test(cast_channel LIBS kinefin_cast Qt6::Test Qt6::Network OpenSSL::Crypto)
    kinefin_add_test(cast_profile LIBS kinefin_cast Qt6::Test)
    kinefin_add_test(cast_sender LIBS kinefin_cast Qt6::Test Qt6::Network OpenSSL::Crypto)
    kinefin_add_test(cast_controller LIBS kinefin_cast Qt6::Test Qt6::Network OpenSSL::Crypto)
    kinefin_add_test(screensaver_inhibitor SOURCE_DIR DBUS LIBS kinefin_integration kinefin_core Qt6::Test Qt6::Network Qt6::DBus)
    kinefin_add_test(suspend_inhibitor SOURCE_DIR DBUS LIBS kinefin_integration kinefin_core Qt6::Test Qt6::Network Qt6::DBus)
    kinefin_add_test(remote_input OFFSCREEN LIBS kinefin_integration kinefin_core Qt6::Test Qt6::Gui Qt6::Network)
    kinefin_add_test(spatial_navigation OFFSCREEN LIBS kinefin_integration Qt6::Test Qt6::Gui Qt6::Quick Qt6::Qml)
    kinefin_add_test(jellyfin_socket SOURCE_DIR LIBS kinefin_core Qt6::Test Qt6::Network Qt6::WebSockets)
    kinefin_add_test(syncplay_protocol SOURCE_DIR LIBS kinefin_core Qt6::Test Qt6::Network)
    kinefin_add_test(server_clock LIBS kinefin_core Qt6::Test)
    kinefin_add_test(jellyfin_live LIBS kinefin_player kinefin_core Qt6::Test Qt6::Network Qt6::WebSockets)
    kinefin_add_test(link_router LIBS kinefin_core Qt6::Test)
    kinefin_add_test(profile_index LIBS kinefin_core Qt6::Test)
    kinefin_add_test(early_ui_scale LIBS kinefin_core Qt6::Test)
    kinefin_add_test(color_scheme OFFSCREEN DBUS LIBS kinefin_core Qt6::Test Qt6::Gui Qt6::DBus KF6::ColorScheme)
    kinefin_add_test(profile_identity LIBS kinefin_core Qt6::Test)
    kinefin_add_test(connection_controller SOURCE_DIR I18N LIBS kinefin_ui kinefin_core Qt6::Test Qt6::Gui Qt6::Qml KF6::I18n)
    kinefin_add_test(remote_commands LIBS kinefin_ui kinefin_core Qt6::Test)
    kinefin_add_test(home_rows_model SOURCE_DIR LIBS kinefin_core Qt6::Test Qt6::Network)

    # The UI tests, one executable per area on the shared harness tests/UiHarness.h (CONTRIBUTING.md, UI tests)
    set(ui_test_libs kinefin_ui kinefin_uiplugin kinefin_integration kinefin_core Qt6::Test Qt6::DBus Qt6::Gui Qt6::Widgets Qt6::Quick Qt6::QuickControls2 Qt6::Qml KF6::I18n KF6::I18nQml)
    kinefin_add_test(ui_shell SOURCE_DIR OFFSCREEN I18N LIBS ${ui_test_libs})
    kinefin_add_test(ui_navigation SOURCE_DIR OFFSCREEN I18N LIBS ${ui_test_libs})
    kinefin_add_test(ui_sign_in SOURCE_DIR OFFSCREEN I18N LIBS ${ui_test_libs})
    kinefin_add_test(ui_home SOURCE_DIR OFFSCREEN I18N LIBS ${ui_test_libs})
    kinefin_add_test(ui_library SOURCE_DIR OFFSCREEN I18N LIBS ${ui_test_libs})
    kinefin_add_test(ui_favorites SOURCE_DIR OFFSCREEN I18N LIBS ${ui_test_libs})
    kinefin_add_test(ui_details SOURCE_DIR OFFSCREEN I18N LIBS ${ui_test_libs})
    kinefin_add_test(ui_settings SOURCE_DIR OFFSCREEN I18N LIBS ${ui_test_libs})
    kinefin_add_test(ui_downloads SOURCE_DIR OFFSCREEN I18N LIBS ${ui_test_libs})
    kinefin_add_test(ui_player SOURCE_DIR OFFSCREEN I18N LIBS ${ui_test_libs})
    kinefin_add_test(ui_mini_player SOURCE_DIR OFFSCREEN I18N LIBS ${ui_test_libs})
    kinefin_add_test(ui_queue_remote SOURCE_DIR OFFSCREEN I18N LIBS ${ui_test_libs})
    kinefin_add_test(ui_screenshots SOURCE_DIR OFFSCREEN I18N LIBS ${ui_test_libs})
    # The one UI area that runs in Italian: it reads the catalogs compiled into the build tree (<locale>/<language>/LC_MESSAGES/kinefin.mo)
    kinefin_add_test(ui_translation SOURCE_DIR OFFSCREEN I18N LIBS ${ui_test_libs})
    target_compile_definitions(test_ui_translation PRIVATE KINEFIN_LOCALE_DIR="${CMAKE_CURRENT_BINARY_DIR}/locale")
    add_dependencies(test_ui_translation kinefin-translations)
    # glibc ignores the language list under the C locale: the build images carry it_IT.UTF-8 for this test
    set_tests_properties(ui_translation PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;LC_ALL=it_IT.UTF-8")

    kinefin_add_test(filter_options_model SOURCE_DIR LIBS kinefin_core Qt6::Test Qt6::Network)
    kinefin_add_test(playlists SOURCE_DIR LIBS kinefin_core Qt6::Test Qt6::Network)
    kinefin_add_test(playlist_sharing_model SOURCE_DIR LIBS kinefin_core Qt6::Test Qt6::Network)
    kinefin_add_test(bulk_item_actions SOURCE_DIR LIBS kinefin_core Qt6::Test Qt6::Network)
    kinefin_add_test(play_queue SOURCE_DIR LIBS kinefin_core Qt6::Test Qt6::Network)
    kinefin_add_test(browse_state_store LIBS kinefin_core Qt6::Test)
    kinefin_add_test(download_store LIBS kinefin_core Qt6::Test)
    kinefin_add_test(speed_average LIBS kinefin_core Qt6::Test)
    kinefin_add_test(download_transfer SOURCE_DIR LIBS kinefin_core Qt6::Test Qt6::Network)
    kinefin_add_test(download_manager SOURCE_DIR LIBS kinefin_core Qt6::Test Qt6::Network)
    kinefin_add_test(download_progress SOURCE_DIR LIBS kinefin_integration kinefin_core Qt6::Test Qt6::Network KF6::CoreAddons)
    kinefin_add_test(downloads_model LIBS kinefin_core Qt6::Test)
    kinefin_add_test(downloads_controller SOURCE_DIR I18N LIBS kinefin_ui kinefin_core Qt6::Test Qt6::Gui Qt6::Qml KF6::I18n)
    kinefin_add_test(download_export LIBS kinefin_core Qt6::Test)
    kinefin_add_test(watched_outbox LIBS kinefin_core Qt6::Test)
    kinefin_add_test(genre_rails_model SOURCE_DIR LIBS kinefin_core Qt6::Test Qt6::Network)
    kinefin_add_test(user_configuration_model SOURCE_DIR LIBS kinefin_core Qt6::Test Qt6::Network)
    kinefin_add_test(search_model SOURCE_DIR LIBS kinefin_core Qt6::Test Qt6::Network)
    kinefin_add_test(item_children_model SOURCE_DIR LIBS kinefin_core Qt6::Test Qt6::Network)
    kinefin_add_test(item_details_model SOURCE_DIR LIBS kinefin_core Qt6::Test Qt6::Network)
    kinefin_add_test(image_network SOURCE_DIR LIBS kinefin_core Qt6::Test Qt6::Network)
    kinefin_add_test(library_items_model SOURCE_DIR LIBS kinefin_core Qt6::Test Qt6::Network)
    kinefin_add_test(library_subtab_controller SOURCE_DIR LIBS kinefin_core Qt6::Test Qt6::Network)
    kinefin_add_test(favorites_model SOURCE_DIR LIBS kinefin_core Qt6::Test Qt6::Network)
    kinefin_add_test(remote_sessions_model SOURCE_DIR LIBS kinefin_core Qt6::Test Qt6::Network)
    kinefin_add_test(edit_images_models SOURCE_DIR LIBS kinefin_core Qt6::Test Qt6::Network)
    kinefin_add_test(resume_items_model SOURCE_DIR LIBS kinefin_core Qt6::Test Qt6::Network)
    kinefin_add_test(person_items_model SOURCE_DIR LIBS kinefin_core Qt6::Test Qt6::Network)
    kinefin_add_test(server_credentials LIBS kinefin_core Qt6::Test)
    kinefin_add_test(client_settings LIBS kinefin_core Qt6::Test)
    kinefin_add_test(mpv_conf LIBS kinefin_player Qt6::Test)
    kinefin_add_test(hdr_policy LIBS kinefin_player Qt6::Test)
    kinefin_add_test(settings_parity SOURCE_DIR LIBS kinefin_core Qt6::Test)
    kinefin_add_test(qml_text_sources SOURCE_DIR LIBS Qt6::Test)
    kinefin_add_test(logging LIBS kinefin_core Qt6::Test)
    kinefin_add_test(profile_commands LIBS kinefin_core Qt6::Test)
    kinefin_add_test(keychain_token_store LIBS kinefin_core Qt6::Test)
    kinefin_add_test(keychain_host LIBS kinefin_core Qt6::Test)
    kinefin_add_test(server_credential_sync SOURCE_DIR LIBS kinefin_core Qt6::Test)

    add_test(NAME shell_smoke
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/shell_smoke.py $<TARGET_FILE:kinefin>)

    add_test(NAME cli_profiles
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_profiles.py $<TARGET_FILE:kinefin>)

    add_test(NAME fixture_contracts
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_contracts.py)
endif()
