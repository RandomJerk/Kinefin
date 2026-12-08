// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDeadlineTimer>
#include <QElapsedTimer>
#include <QHash>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QTimer>
#include <QUrl>

#include <QVariantList>
#include <QtQml/qqmlregistration.h>
#include <memory>
#include <optional>

#include "DownloadsController.h"
#include "RemoteCommands.h"
#include "api/JellyfinClient.h"
#include "api/JellyfinSocketClient.h"
#include "imagecache/ImageOrigin.h"
#include "models/BulkItemActions.h"
#include "models/CollectionsModel.h"
#include "models/EditImagesModel.h"
#include "models/FavoritesModel.h"
#include "models/GenreRailsModel.h"
#include "models/HomeRowsModel.h"
#include "models/ItemDetailsModel.h"
#include "models/LibraryItemsModel.h"
#include "models/LibrarySubtabController.h"
#include "models/PersonItemsModel.h"
#include "models/PlayQueue.h"
#include "models/PlaylistEntriesModel.h"
#include "models/PlaylistSharingModel.h"
#include "models/PlaylistsController.h"
#include "models/RemoteImagesModel.h"
#include "models/RemoteSessionsModel.h"
#include "models/ResumeItemsModel.h"
#include "models/SearchModel.h"
#include "models/SessionTargetsModel.h"
#include "models/UserConfigurationModel.h"
#include "settings/BrowseStateStore.h"
#include "settings/ServerCredentialSync.h"
#include "settings/TokenStore.h"

namespace Kinefin {
// What the Servers, sign-in and Home pages render: one active server at a time, the stored servers of the profile, and the state of the connection to the active one. It owns the JellyfinClient and the ServerCredentialSync of the profile and only reports what they report; the pages never talk to the client. `errorText` is translated and fixed: no URL, body or server text ever reaches it. `libraries` entries (`id`, `name`, `collectionType`, `imageUrl`, `browsable`, `tab`) carry server metadata: render it as plain text
class ConnectionController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Created by the application")
    Q_PROPERTY(State state READ state NOTIFY stateChanged)
    Q_PROPERTY(QString errorText READ errorText NOTIFY errorTextChanged)
    Q_PROPERTY(QString serverUrl READ serverUrl NOTIFY serverUrlChanged)
    Q_PROPERTY(QString quickConnectCode READ quickConnectCode NOTIFY quickConnectCodeChanged)
    Q_PROPERTY(QVariantList servers READ servers NOTIFY serversChanged)
    // Anonymous, one-shot availability checks. Keys are the submitted server URLs; the
    // status carries testing/reachable/message/resolvedUrl. No credentials are transmitted.
    Q_PROPERTY(
        QVariantMap serverReachability READ serverReachability NOTIFY serverReachabilityChanged)
    // The saved users of the active server, most recently used first: `id`, `name`, `imageUrl` (a QUrl, empty without an avatar), `remembered` (a token is stored, so choosing the user needs no password) and `askPassword`. `name` is remote text as displayName() shows it, with the end of the id where two users would show the same: render it as plain text. Empty while no server is active and while credentials cannot be sent to it
    Q_PROPERTY(QVariantList users READ users NOTIFY usersChanged)
    // What the server lists on its sign-in screen (after loadPublicUsers()), without the users already in `users`: `id`, `name` and `imageUrl` as above, and `loginName`, the name as the account spells it, which only usePublicUser() takes
    Q_PROPERTY(QVariantList publicUsers READ publicUsers NOTIFY publicUsersChanged)
    // The name the sign-in page starts with: the saved user that was chosen or whose session ended, empty for a fresh sign-in
    Q_PROPERTY(QString loginUserName READ loginUserName NOTIFY loginUserNameChanged)
    // `loginUserName` as the sign-in page shows it: the label of the saved user in `users`, which is computed among the saved users, or the label of the tile in `publicUsers`, computed among those tiles, else displayName() of the name: remote text, plain text only
    Q_PROPERTY(QString loginDisplayName READ loginDisplayName NOTIFY loginUserNameChanged)
    // Whether the sign-in is for the known account of `loginUserName` (a saved user, or a tile of the server's users), whose name the page shows as fixed text and sends back as the server spells it; false for a user typed in. useOtherLoginUser() ends it
    Q_PROPERTY(bool loginNameFixed READ loginNameFixed NOTIFY loginUserNameChanged)
    Q_PROPERTY(bool hasSavedUsers READ hasSavedUsers NOTIFY usersChanged)
    // Whether the server has Quick Connect on, as checkQuickConnect() last found: false until the server answers true, after any failure and once the server is left
    Q_PROPERTY(
        bool quickConnectAvailable READ quickConnectAvailable NOTIFY quickConnectAvailableChanged)
    // The id of the signed-in user, empty while nobody is (also during a restore that has not landed yet): the page matches it against the `id` of `users`
    Q_PROPERTY(QString currentUserId READ currentUserId NOTIFY currentUserIdChanged)
    // The signed-in user's name as the server last reported it, empty while unknown (a restored session until its re-check answers) and signed out: remote text, render it as plain text
    Q_PROPERTY(QString currentUserName READ currentUserName NOTIFY currentUserAccountChanged)
    // Whether the signed-in user may change the password and the picture: an administrator, or `Policy.EnableUserPreferenceAccess`; false while unknown. The Profile entry of Settings shows only with it
    Q_PROPERTY(bool currentUserCanEditProfile READ currentUserCanEditProfile NOTIFY
                   currentUserAccountChanged)
    // `HasConfiguredPassword` of the signed-in user, true while unknown: a password change asks for the current one only with it
    Q_PROPERTY(
        bool currentUserHasPassword READ currentUserHasPassword NOTIFY currentUserAccountChanged)
    // `Policy.IsAdministrator` of the signed-in user, false while unknown (a restored session until its re-check answers): only for showing or hiding entries, the server enforces the rights
    Q_PROPERTY(bool currentUserIsAdministrator READ currentUserIsAdministrator NOTIFY
                   currentUserIsAdministratorChanged)
    // `Policy.EnableCollectionManagement` of the signed-in user, false while unknown: Add to Collection… and Remove from Collection… show only with it, administrators included
    Q_PROPERTY(bool currentUserCanManageCollections READ currentUserCanManageCollections NOTIFY
                   currentUserCanManageCollectionsChanged)
    // True in the Offline state: only the Downloads tab and the player are usable
    Q_PROPERTY(bool offline READ offline NOTIFY stateChanged)
    // The saved user whose downloads are shown while offline, as displayName() shows its name
    Q_PROPERTY(QString offlineUserName READ offlineUserName NOTIFY stateChanged)
    // Whether Work Offline can start: a user who is remembered and does not ask for the password has a completed download whose file is still there
    Q_PROPERTY(bool offlineAvailable READ offlineAvailable NOTIFY offlineAvailableChanged)
    Q_PROPERTY(QVariantList libraries READ libraries NOTIFY librariesChanged)
    // True only after a successful /UserViews response in this session; an
    // empty list before that is loading or a failed request, not an empty library.
    Q_PROPERTY(bool librariesLoaded READ librariesLoaded NOTIFY homeProjectionChanged)
    // The libraries of each tab type (the `libraries` entries whose `tab` is "movies" or "tvshows"); a tab shows only when its list is not empty
    Q_PROPERTY(QVariantList movieLibraries READ movieLibraries NOTIFY librariesChanged)
    Q_PROPERTY(QVariantList showLibraries READ showLibraries NOTIFY librariesChanged)
    Q_PROPERTY(Kinefin::LibraryItemsModel *library READ library CONSTANT)
    Q_PROPERTY(Kinefin::LibraryItemsModel *movies READ movies CONSTANT)
    Q_PROPERTY(Kinefin::LibraryItemsModel *shows READ shows CONSTANT)
    Q_PROPERTY(Kinefin::HomeRowsModel *homeRows READ homeRows CONSTANT)
    Q_PROPERTY(Kinefin::SearchModel *search READ search CONSTANT)
    Q_PROPERTY(Kinefin::GenreRailsModel *genreRails READ genreRails CONSTANT)
    // The sub-tabs of the Movies and Shows pages and the data of the one showing; it follows openType (opened for the scope the tab opens, closed with the Home tab and the session) and drives `genreRails` while its Genres sub-tab shows
    Q_PROPERTY(Kinefin::LibrarySubtabController *subtabs READ subtabs CONSTANT)
    Q_PROPERTY(Kinefin::ResumeItemsModel *resumeItems READ resumeItems CONSTANT)
    Q_PROPERTY(Kinefin::PersonItemsModel *personItems READ personItems CONSTANT)
    Q_PROPERTY(Kinefin::CollectionsModel *collections READ collections CONSTANT)
    Q_PROPERTY(Kinefin::RemoteSessionsModel *remoteSessions READ remoteSessions CONSTANT)
    // The user's other Jellyfin apps the Cast dialog lists
    Q_PROPERTY(Kinefin::SessionTargetsModel *sessionTargets READ sessionTargets CONSTANT)
    Q_PROPERTY(Kinefin::PlayQueue *queue READ queue CONSTANT)
    // The editor of the signed-in user's server-side preferences (the user preferences page); it follows the session and is fed the `libraries` ids and names
    Q_PROPERTY(Kinefin::UserConfigurationModel *userConfiguration READ userConfiguration CONSTANT)
    // The Home projection of the user's configuration: `homeLibraries` are the tiles of the Home page (`libraries` ordered by OrderedViews, without MyMediaExcludes), `recentLibraries` the libraries whose Recently Added row shows (without MyMediaExcludes and LatestItemsExcludes). Both are empty until the session's configuration has been loaded or has failed to load (then they are `libraries` as they are), so a hidden library never shows for a moment; `libraries` itself is never filtered
    Q_PROPERTY(QVariantList homeLibraries READ homeLibraries NOTIFY homeProjectionChanged)
    Q_PROPERTY(QVariantList recentLibraries READ recentLibraries NOTIFY homeProjectionChanged)
    // The favorites of the signed-in user across `libraries` (the Favorites page), and the same snapshot split into groups; both follow the session and the library list
    Q_PROPERTY(Kinefin::FavoritesModel *favorites READ favorites CONSTANT)
    // The user's video playlists, and the entries of the one the Playlist page shows
    Q_PROPERTY(Kinefin::PlaylistsController *playlists READ playlists CONSTANT)
    Q_PROPERTY(Kinefin::PlaylistEntriesModel *playlistEntries READ playlistEntries CONSTANT)
    // What the signed-in user may do with the playlist the Playlist page shows, and its sharing
    Q_PROPERTY(Kinefin::PlaylistSharingModel *playlistSharing READ playlistSharing CONSTANT)
    // The actions of the items selected in a library list, one batch at a time
    Q_PROPERTY(Kinefin::BulkItemActions *bulk READ bulk CONSTANT)
    // What other Jellyfin sessions ask of this one over the WebSocket: the shell plays it
    Q_PROPERTY(Kinefin::RemoteCommands *remoteCommands READ remoteCommands CONSTANT)
    // The downloads of the profile: its model, the policy and the actions the Downloads page and the item pages take
    Q_PROPERTY(Kinefin::DownloadsController *downloads READ downloads CONSTANT)

  public:
    enum State {
        Idle,            // no active server
        Connecting,      // probing the address, or restoring a stored session
        ConfirmInsecure, // plain HTTP to a non-loopback host: waiting for the user's explicit opt-in
        NeedsLogin,      // the server is known, no session
        SigningIn,       // password login in flight
        QuickConnectPending, // a Quick Connect code is (about to be) shown
        Authenticated,
        ChoosingUser, // the server is known and has saved users: waiting for the choice of one (QML compares states by name, so new values go last)
        Offline       // a saved owner's downloads are shown and played; no session, no request
    };
    Q_ENUM(State)

    // The choices of the Refresh Metadata dialog: new and changed files only, the missing metadata, or all of it again
    enum RefreshMode { RefreshScan, RefreshMissing, RefreshReplaceAll };
    Q_ENUM(RefreshMode)

    // `deviceId` is the profile's stable device id (profileDeviceId()). Tokens go to `store`, which must outlive the controller; without one the user's keyring is used
    ConnectionController(const QString &profileId, const QString &deviceId, const QString &version,
                         TokenStore *store = nullptr, QObject *parent = nullptr);
    ~ConnectionController() override;

    State state() const { return m_state; }
    QString errorText() const { return m_errorText; }
    QString serverUrl() const { return m_serverUrl; }
    QString quickConnectCode() const { return m_quickConnectCode; }
    QVariantList servers() const { return m_servers; }
    QVariantMap serverReachability() const { return m_serverReachability; }
    QVariantList users() const { return m_users; }
    QVariantList publicUsers() const { return m_publicUsers; }
    QString loginUserName() const { return m_loginUserName; }
    QString loginDisplayName() const { return m_loginDisplayName; }
    bool loginNameFixed() const { return m_loginNameFixed; }
    QString currentUserId() const { return m_client.userId(); }
    QString currentUserName() const { return m_currentUserName; }
    bool currentUserCanEditProfile() const { return m_currentUserCanEditProfile; }
    bool currentUserHasPassword() const { return m_currentUserHasPassword; }
    bool currentUserIsAdministrator() const { return m_client.isAdministrator(); }
    bool currentUserCanManageCollections() const { return m_client.canManageCollections(); }
    bool offline() const { return m_state == Offline; }
    // The value last announced: the records are looked at again at most once a second
    bool offlineAvailable() const { return m_offlineAvailable; }
    QString offlineUserName() const { return m_offlineUserName; }
    bool hasSavedUsers() const { return !m_users.isEmpty(); }
    bool quickConnectAvailable() const { return m_quickConnectAvailable; }
    QVariantList libraries() const { return m_libraries; }
    bool librariesLoaded() const { return m_librariesLoaded; }
    // The server's EnableNextEpisodeAutoPlay for the signed-in user, true while the configuration is unknown
    bool nextEpisodeAutoPlay() const
    {
        return !m_hasPreferences || m_preferences.enableNextEpisodeAutoPlay;
    }
    // The server's RememberAudioSelections and RememberSubtitleSelections for the signed-in user, true while the configuration is unknown
    bool rememberAudioSelections() const
    {
        return !m_hasPreferences || m_preferences.rememberAudioSelections;
    }
    bool rememberSubtitleSelections() const
    {
        return !m_hasPreferences || m_preferences.rememberSubtitleSelections;
    }
    QVariantList movieLibraries() const { return typeLibraries(QStringLiteral("movies")); }
    QVariantList showLibraries() const { return typeLibraries(QStringLiteral("tvshows")); }
    // The `libraries` entries of a tab type ("movies" or "tvshows"); empty for another type
    QVariantList typeLibraries(const QString &type) const;
    LibraryItemsModel *library() { return &m_library; }
    LibraryItemsModel *movies() { return &m_movies; }
    LibraryItemsModel *shows() { return &m_shows; }
    HomeRowsModel *homeRows() { return &m_home; }
    SearchModel *search() { return &m_search; }
    GenreRailsModel *genreRails() { return &m_genreRails; }
    LibrarySubtabController *subtabs() { return &m_subtabs; }
    ResumeItemsModel *resumeItems() { return &m_resumeItems; }
    PersonItemsModel *personItems() { return &m_personItems; }
    CollectionsModel *collections() { return &m_collections; }
    RemoteSessionsModel *remoteSessions() { return &m_remoteSessions; }
    SessionTargetsModel *sessionTargets() { return &m_sessionTargets; }
    PlayQueue *queue() { return &m_queue; }
    JellyfinClient &playbackClient() { return m_client; }
    UserConfigurationModel *userConfiguration() { return &m_userConfiguration; }
    QVariantList homeLibraries() const;
    QVariantList recentLibraries() const;
    FavoritesModel *favorites() { return &m_favorites; }
    PlaylistsController *playlists() { return &m_playlists; }
    PlaylistEntriesModel *playlistEntries() { return &m_playlistEntries; }
    PlaylistSharingModel *playlistSharing() { return &m_playlistSharing; }
    BulkItemActions *bulk() { return &m_bulk; }
    RemoteCommands *remoteCommands() { return &m_remoteCommands; }
    DownloadsController *downloads() { return &m_downloads; }
    // For tests: the server's push channel this controller owns
    JellyfinSocketClient *socket() { return &m_socket; }

    // The place images may be fetched from: the server URL while Authenticated, ChoosingUser or NeedsLogin (the avatars), nothing in every other state. Shared with the image fetcher, which runs on QML's network thread
    void setImageOrigin(std::shared_ptr<ImageOrigin> origin);
    // Accept the server's invalid TLS certificates on every connection this controller owns (the API client, the reachability probes, the WebSocket and, through the image origin, the image fetchers); follows `ClientSettings::certificateErrorsIgnored`. New requests and connections follow at once; an open WebSocket is reopened when the value turns off
    void setIgnoreCertificateErrors(bool ignore);

    // For tests; the default is 5 s
    void setQuickConnectPollInterval(std::chrono::milliseconds interval);
    // For tests; the default is 10 s: the longest one reachability probe of an endpoint may take in all, however slowly its body drips
    void setProbeDeadline(std::chrono::milliseconds deadline);

    // The key the browse state store keeps a view under, `libraryId` lower-cased without dashes. Without a `subtab` it is the scope of a tab or a collection library: `movies`, `tvshows:<id>`, `boxsets:<id>` (an empty `libraryId` is all libraries). The sub-tabs are `movies` or `tvshows` + `favorites` (`movies/favorites[:<id>]`, `tvshows/favorites[:<id>]`), `movies` or `tvshows` + `collections` (`movies/collections` for both, `libraryId` ignored: collections belong to no one library), `tvshows` + `episodes` (`tvshows/episodes[:<id>]`) and `tvshows` + `network`, where `libraryId` is the studio id (`tvshows/network:<studioId>`, required). Empty for any other combination
    static QString scopeKey(const QString &type, const QString &subtab, const QString &libraryId);

    // Connects to the most recently used stored server, if there is one
    Q_INVOKABLE void start();
    // Enters Offline on the saved user with the most recent completed download; false when there is none
    Q_INVOKABLE bool workOffline();
    // Whether a saved user that needs no password has a completed download to show offline
    Q_INVOKABLE bool canWorkOffline() const;
    // `address` is what the user typed; without a scheme it is taken as https. Once the server answers: no saved user goes to the sign-in, a single saved user that is remembered and does not ask for the password is restored, a single other one goes to the sign-in with the name filled in, and two or more go to the picker (ChoosingUser)
    Q_INVOKABLE void connectTo(const QString &address);
    // The user accepted sending credentials over plain HTTP to this server (this connection only)
    Q_INVOKABLE void confirmInsecureHttp();
    Q_INVOKABLE void login(const QString &username, const QString &password);
    Q_INVOKABLE void startQuickConnect();
    Q_INVOKABLE void cancelQuickConnect();
    // Asks the server whether Quick Connect is on; the answer sets `quickConnectAvailable`
    Q_INVOKABLE void checkQuickConnect();
    // Signs in the device that shows this Quick Connect code as the signed-in user (6 to 16 digits, whitespace ignored); false when the code is refused or a call is under way. The outcome is quickConnectAuthorized/quickConnectAuthorizeFailed (401: Quick Connect is off, or the session ended)
    Q_INVOKABLE bool authorizeQuickConnect(const QString &code);
    // Forgot Password on the sign-in page (NeedsLogin only): asks the server for a reset PIN for `username`, then redeems the PIN, which becomes the password of the users it matches. False when the call is refused: another one under way, a transport that may not carry credentials, invalid input. The outcomes are passwordResetStarted/passwordResetStartFailed and passwordResetPinRedeemed/passwordResetPinFailed (404: the PIN matched no user)
    Q_INVOKABLE bool requestPasswordReset(const QString &username);
    Q_INVOKABLE bool redeemPasswordResetPin(const QString &pin);
    // Changes the signed-in user's password (`current` empty for a user without one); needs `currentUserCanEditProfile`. False when the change is refused without a request (an administrator's empty new password, a change under way). The outcome is passwordChanged/passwordChangeFailed (403: the current password is wrong); `currentUserHasPassword` follows the new password before passwordChanged; after passwordChanged the signed-in user is signed out of this device (its token is forgotten and revoked, its saved queue stays) and its sign-in page asks for the new password with the name filled in
    Q_INVOKABLE bool changePassword(const QString &current, const QString &newPassword);
    // Sets the signed-in user's picture from a local JPEG, PNG or WebP of at most 20 MiB, or removes it; needs `currentUserCanEditProfile`. False when the file or the call is refused without a request. The outcome is userImageChanged/userImageChangeFailed; the new picture reaches `users` once the server's answer to the following session check has
    Q_INVOKABLE bool uploadUserImage(const QUrl &fileUrl);
    Q_INVOKABLE bool deleteUserImage();
    // Disconnects the active server and returns to Idle, cancelling what is in flight; the stored session is kept (a later connect restores it)
    Q_INVOKABLE void cancel();
    // Removes the signed-in user as removeUser() does; lands on the picker when other users of the server remain, else on Idle. Without a signed-in user it only leaves the server
    Q_INVOKABLE void signOut();
    // Leaves the session and opens the picker of the same server: the token and the saved queue stay, so choosing the user again needs no password. A session that could not be saved leaves no one to pick, so it goes to the sign-in
    Q_INVOKABLE void switchUser();
    // Picks a saved user of the active server (from ChoosingUser, the sign-in page or, for another user than the signed-in one, a session, which it leaves as switchUser() does): one that is remembered and does not ask for the password is restored (Connecting), any other goes to the sign-in with its name in `loginUserName`. Ignored for an unknown id, for the signed-in user and in any other state, Connecting and SigningIn included
    Q_INVOKABLE void chooseUser(const QString &userId);
    // Signs one saved user of the active server out: its token, its saved queue and what the player keeps of it (storedUserForgotten) go, its record (name, avatar, Ask for Password) stays, so the picker keeps it and choosing it asks for the password. Signing the signed-in user out ends its session, revokes its token on the server (JellyfinClient::logout) and lands on the picker (on Idle when no record of the server is left). Ignored for an id that is neither a saved user nor the signed-in one
    Q_INVOKABLE void signOutUser(const QString &userId);
    // Leaves the session, if any, and goes to the sign-in of the same server for a new user; the saved tokens stay
    Q_INVOKABLE void addUser();
    // Forgets one saved user of the active server: token, record and saved queue (the browse state stays). Removing the signed-in user ends its session and revokes its token on the server (JellyfinClient::logout). Lands on the picker when other users remain, else on Idle. Ignored for an id that is neither a saved user nor the signed-in one
    Q_INVOKABLE void removeUser(const QString &userId);
    // Turns "Ask for Password" of a saved user on or off: on, no token is kept for the user (a live session stays in memory only) and choosing it always asks for the password
    Q_INVOKABLE void setUserAskPassword(const QString &userId, bool ask);
    // From the sign-in page back to the picker; ignored without saved users
    Q_INVOKABLE void chooseAnotherUser();
    // Asks the server for the users of its sign-in screen: the answer fills `publicUsers`
    Q_INVOKABLE void loadPublicUsers();
    // Makes the sign-in page the one of a user of `publicUsers` (by id): `loginUserName` is the account's own spelling, `loginDisplayName` its shown name and `loginNameFixed` true. Ignored for an id that is not listed
    Q_INVOKABLE void usePublicUser(const QString &userId);
    // Turns the sign-in of a known account into one for a user typed in: the three login properties are cleared
    Q_INVOKABLE void useOtherLoginUser();
    // Loads the items of one of the current `libraries` into `library`; false for an id that is not in the list or whose type cannot be browsed
    Q_INVOKABLE bool openLibrary(const QString &libraryId);
    // The details of one item for the page `owner`: the model is a child of `owner` and dies with it. Null unless signed in and `owner` exists
    Q_INVOKABLE Kinefin::ItemDetailsModel *createItemDetails(const QString &itemId, QObject *owner);
    // Filters kept under a name, for the signed-in user and a kind of list (`LibraryItemsModel::filterKind`): `{name}` by name; `saveFilters` takes the filters of the dialog's draft (the format of `LibraryItemsModel::filters`) and answers `saved`, `replaced`, `exists` (the name is taken and `replace` is false), `full` or `invalid`; `applySavedFilters` puts a set on a list (the sort and the view options stay); `renameSavedFilters` answers `renamed`, `missing`, `exists` or `invalid`; `removeSavedFilters` keeps the one set removed last for `undoRemoveSavedFilters`
    Q_PROPERTY(int savedFiltersRevision READ savedFiltersRevision NOTIFY savedFiltersChanged)
    int savedFiltersRevision() const { return m_savedFiltersRevision; }
    Q_INVOKABLE QVariantList savedFilters(const QString &kind) const;
    Q_INVOKABLE QString saveFilters(const QString &kind, const QString &name,
                                    const QVariantMap &filters, bool replace);
    Q_INVOKABLE bool applySavedFilters(Kinefin::LibraryItemsModel *list, const QString &name);
    Q_INVOKABLE QString renameSavedFilters(const QString &kind, const QString &name,
                                           const QString &newName);
    Q_INVOKABLE bool removeSavedFilters(const QString &kind, const QString &name);
    Q_INVOKABLE bool undoRemoveSavedFilters();
    // Loads the home rows again (the libraries are kept)
    Q_INVOKABLE void reloadHome();
    // While something plays the server sends a UserDataChanged with every progress report: the ids wait and are read again once the playback is over. `hold` false lets them go at once
    Q_INVOKABLE void holdUserDataRefresh(bool hold);
    // Test-only: the length of a socket gap that counts as one in which events were missed, in ms
    void setTestSocketGap(qint64 ms) { m_socketGapMs = ms; }
    // Turns the Home Favorites row on or off (the Show on Home setting): off makes no request for it, and a change shows at once without reloading the other rows
    Q_INVOKABLE void setHomeFavoritesEnabled(bool enabled) { m_home.setFavoritesEnabled(enabled); }
    // Whether a library of this tab type ("movies" or "tvshows") is listed
    Q_INVOKABLE bool hasType(const QString &type) const;
    // Loads a tab type's items into `movies` or `shows`, with the sort order, filters and view options last used for that scope (a saved tag or rating is resolved by the model once its facet list has loaded, see LibraryItemsModel). An empty `libraryId` is the library selected last (kept per server and user); an id that is not a library of the type, "*" say, selects all libraries of it. With fewer than two libraries of the type the scope is always all of them. Nothing is reloaded when the scope is already open. False when signed out, for another type or when no library of the type is listed
    Q_INVOKABLE bool openType(const QString &type, const QString &libraryId = {});
    // The same scope choice as openType, but always reopened as a one-off view: newest first, no filter and no search term, whatever is stored (the view mode, image type and card options stay as stored). Nothing of it is written to the browse state: the stored sort, direction and filters stay, while an edit made meanwhile is saved with them (a filter edit replaces the stored filters). The view lasts until the user picks another sort or the next openType of that type, which reopens with the stored view. Same false cases as openType
    Q_INVOKABLE bool openRecentlyAdded(const QString &type, const QString &libraryId = {});
    // Starts the genre rails of the library open in `model` (`library`, `movies` or `shows`); false when it is none of them or none is open
    Q_INVOKABLE bool openGenreRails(Kinefin::LibraryItemsModel *model);
    // The sub-tabs the settings turn on for `type` (the ids of LibrarySubtabController::subtabId, e.g. "favorites"; unknown ones are ignored): the sub-tab entries of the toolbar follow at once, and a showing sub-tab that went off gives way to the main one. Kept across sessions
    Q_INVOKABLE void setSubtabsEnabled(const QString &type, const QStringList &ids);
    // Leaves the Movies and Shows pages (the Home tab): the showing sub-tab's data and channels are released, the sub-tab last used stays remembered
    Q_INVOKABLE void closeSubtabs();
    // Starts loading everything in Continue Watching into `resumeItems` (the page that shows it calls its `close()` when it goes); false when not signed in
    Q_INVOKABLE bool openResumeItems();
    // Starts a new scan of the favorites into `favorites` (the page that shows it calls its `close()` when it goes), so a visit never shows a snapshot of an earlier one; a scan already under way is kept. False when not signed in
    Q_INVOKABLE bool openFavorites();
    // Sets the favorite flag of an item for the signed-in user (the card menu); false when the request cannot be sent, such as one already pending for the item. The cards follow `itemFavoriteUpdated` of the client, and a failed answer to a request made here is signalled by `favoriteUpdateFailed`
    Q_INVOKABLE bool setFavorite(const QString &itemId, bool favorite);
    // Marks a video watched or unwatched for the signed-in user (the card menu and Continue Watching's button), as setFavorite does: the views follow `itemPlayedUpdated` of the client, and a failed answer to a request made here is signalled by `playedUpdateFailed`
    Q_INVOKABLE bool setPlayed(const QString &itemId, bool played);
    // The token-free static stream URL of an item, for Copy Stream URL; empty when not signed in or for an invalid id
    Q_INVOKABLE QUrl streamUrl(const QString &itemId,
                               const QString &mediaSourceId = QString()) const;
    // Asks the server to refresh the metadata and images of an item or a library; administrators only. The two replace flags count only outside RefreshScan. False when the request cannot be sent or another refresh is pending. The outcome is `itemRefreshFinished`
    Q_INVOKABLE bool refreshItem(const QString &itemId, RefreshMode mode = RefreshMissing,
                                 bool replaceImages = false, bool regenerateTrickplay = false);
    // The same for the items of a selection, one after the other through `bulk`: false when a batch is on its way or the input is refused. The outcome is the batch's `finished`
    Q_INVOKABLE bool refreshItems(const QStringList &itemIds, RefreshMode mode,
                                  bool replaceImages = false, bool regenerateTrickplay = false);
    // Creates a collection holding one item, adds the item to an existing one, or takes items out of one (they stay in the library); each needs `currentUserCanManageCollections`. The outcomes are collectionCreated/collectionCreateFailed, collectionItemsAdded/collectionItemsAddFailed and collectionItemsRemoved/collectionItemsRemoveFailed, for the writes made here only: the writes of `bulk` end with its own outcome
    Q_INVOKABLE bool createCollection(const QString &name, const QString &itemId);
    Q_INVOKABLE bool addToCollection(const QString &collectionId, const QString &itemId);
    Q_INVOKABLE bool removeFromCollection(const QString &collectionId, const QStringList &itemIds);
    // Deletes a movie, episode or video after the server says CanDelete; administrators only. The outcome is itemDeleted/itemDeleteFailed
    Q_INVOKABLE bool deleteItem(const QString &itemId);
    // Updates Name, Overview, ProductionYear, OfficialRating and Genres; administrators only. The outcome is itemUpdated/itemUpdateFailed
    Q_INVOKABLE bool updateItem(const QString &itemId, const QVariantMap &fields);
    // Identify: searches the providers of a Movie, Series, BoxSet or Person by name, year (Movie and Series) and provider ids ({key: id}), and applies one result; administrators only. The outcomes are remoteSearchFinished/remoteSearchFailed and remoteSearchApplied/remoteSearchApplyFailed
    Q_INVOKABLE bool remoteSearch(const QString &itemId, const QString &type, const QString &name,
                                  int year, const QVariantMap &providerIds = {});
    Q_INVOKABLE bool applyRemoteSearch(const QString &itemId, const QVariantMap &result);
    // The official ratings and the providers the server offers for an item's editors; administrators only. The outcome is metadataEditorReady/metadataEditorFailed
    Q_INVOKABLE bool fetchMetadataEditor(const QString &itemId);
    // Split Versions: makes each version Group Versions linked to the item an item of its own again; administrators only. The outcome is versionsSplit/versionsSplitFailed
    Q_INVOKABLE bool splitVersions(const QString &itemId);
    // Group Versions: joins 2 to 8 movies, episodes or videos into one item with several versions; administrators only. The outcome is versionsMerged/versionsMergeFailed
    Q_INVOKABLE bool mergeVersions(const QStringList &itemIds);
    // Edit Images: uploads a local file to an image type (Backdrop and Screenshot take an index from 0 to 99, or -1 to add one after the others; the other types take -1) or deletes one; administrators only. The outcomes are itemImageUpdated/itemImageUpdateFailed
    Q_INVOKABLE bool uploadImage(const QString &itemId, const QString &imageType, int index,
                                 const QUrl &fileUrl);
    Q_INVOKABLE bool deleteImage(const QString &itemId, const QString &imageType, int index);
    // Moves one image of a type with several (Backdrop, Screenshot) to another index; administrators only. The outcome is itemImageUpdated (with the new index) or itemImageUpdateFailed
    Q_INVOKABLE bool moveImage(const QString &itemId, const QString &imageType, int index,
                               int newIndex);
    // The images of one item for the Edit Images page `owner`, and what the providers offer for it for the online image page `owner` (`imageType` is the type to look for first): each model is a child of `owner`, takes a listing channel of its own and dies with it. `types`, when not empty, are the only image types the Edit Images model offers. Null unless signed in as an administrator and `owner` exists
    Q_INVOKABLE Kinefin::EditImagesModel *createEditImages(const QString &itemId, QObject *owner,
                                                           const QStringList &types = {});
    Q_INVOKABLE Kinefin::RemoteImagesModel *
    createRemoteImages(const QString &itemId, const QString &imageType, QObject *owner);
    // Edit Subtitles: uploads a local srt/ass/ssa/vtt (UTF-8, at most 2 MiB) or deletes an external subtitle by index; administrators only. The outcomes are itemSubtitleUpdated/itemSubtitleUpdateFailed
    Q_INVOKABLE bool uploadSubtitle(const QString &itemId, const QUrl &fileUrl,
                                    const QString &language, bool forced);
    Q_INVOKABLE bool deleteSubtitle(const QString &itemId, int index);
    // The Undo of a Mark as Watched: back at the saved position `positionTicks` when the item had one, unwatched unless `played` (a rewatch the server kept as played); the same signals as setPlayed
    Q_INVOKABLE bool undoPlayed(const QString &itemId, qint64 positionTicks, bool played = false);
    // Asks the server for the libraries again (the Home page's retry)
    Q_INVOKABLE void reloadLibraries();
    // Removes a stored server with all its users, saved queues and browse state; disconnects first when it is the active one
    // Probe /System/Info/Public once, without a session/token. An address without a scheme (host, host:port, [ipv6]:port, each with an optional path) is tried on https then http (see connectionCandidates) when `standardPortFallback` is set, and the reachability entry's resolvedUrl is the one that answered; one with a scheme is tried as given. A certificate error on an https candidate ends the test with its own message and never moves on to http
    Q_INVOKABLE void testServer(const QString &address, bool standardPortFallback = false);
    // Connecting from the new-server form: the same candidates as testServer(address, true), moving to the next one only when an attempt fails at network level (refused, unreachable, timeout, a port that does not speak TLS). A certificate error stops with its own error text. The endpoint that answered is the one connected and saved; an http one always goes through ConfirmInsecure, even for a saved server. Saved-server connections use connectTo() and never silently change their endpoint
    Q_INVOKABLE void connectToWithFallback(const QString &address);
    Q_INVOKABLE void removeServer(const QString &serverId);
    // Opens the admin dashboard of the active server's web interface in the host browser (the app's one action for everything server-side). False when there is no server or its address is not an http(s) link
    Q_INVOKABLE bool openAdminDashboard() const;
    // The endpoints tried for a server address, in order; empty for an invalid one. Without a scheme and with `standardPortFallback`: no port gives https://host, https://host:8920, http://host:8096, http://host; a typed port gives https then http on that port. Without `standardPortFallback` the address gets https and nothing else. With a scheme it is the one endpoint (public for the tests)
    static QList<QUrl> connectionCandidates(const QString &address, bool standardPortFallback);
    // The name the server lists this device under (Remote Sessions, the cast menus, the dashboard's devices): `host`, the machine's name, as other clients send theirs, or Kinefin when it is empty or holds anything a host name does not (public for the tests)
    static QString deviceNameFor(const QString &host);

  Q_SIGNALS:
    void favoriteUpdateFailed(const QString &itemId);
    void playedUpdateFailed(const QString &itemId);
    // A watched-state write made through setPlayed or undoPlayed that the server confirmed
    void playedUpdated(const QString &itemId, bool played);
    // A metadata refresh requested through refreshItem ended
    void itemRefreshFinished(const QString &itemId, bool ok, int httpStatus);
    // The outcomes of the collection writes made here: a collection created, items added to one or taken out of one
    void collectionCreated(const QString &collectionId, const QString &name);
    void collectionCreateFailed(int httpStatus);
    void collectionItemsAdded(const QString &collectionId, const QStringList &itemIds);
    void collectionItemsAddFailed(const QString &collectionId, const QStringList &itemIds,
                                  int httpStatus);
    void collectionItemsRemoved(const QString &collectionId, const QStringList &itemIds);
    void collectionItemsRemoveFailed(const QString &collectionId, const QStringList &itemIds,
                                     int httpStatus);
    // A media delete the server confirmed, or one it refused
    void itemDeleted(const QString &itemId);
    void itemDeleteFailed(const QString &itemId, int httpStatus);
    void itemUpdated(const QString &itemId);
    void itemUpdateFailed(const QString &itemId, int httpStatus);
    void remoteSearchFinished(const QString &itemId, const QVariantList &results);
    void remoteSearchFailed(const QString &itemId, int httpStatus);
    void remoteSearchApplied(const QString &itemId);
    void remoteSearchApplyFailed(const QString &itemId, int httpStatus);
    // `providers` holds {key, name, type} maps
    void metadataEditorReady(const QString &itemId, const QStringList &ratings,
                             const QVariantList &providers);
    void metadataEditorFailed(const QString &itemId, int httpStatus);
    void versionsSplit(const QString &itemId);
    void versionsSplitFailed(const QString &itemId, int httpStatus);
    void versionsMerged(const QStringList &itemIds);
    void versionsMergeFailed(const QStringList &itemIds, int httpStatus);
    void itemImageUpdated(const QString &itemId, const QString &imageType, int index);
    void itemImageUpdateFailed(const QString &itemId, const QString &imageType, int index,
                               int httpStatus);
    void itemSubtitleUpdated(const QString &itemId);
    void itemSubtitleUpdateFailed(const QString &itemId, int httpStatus);
    void quickConnectAuthorized();
    void quickConnectAuthorizeFailed(int httpStatus);
    // `action` is "PinCode" (with the path of the PIN file on the server, remote text, and its expiry, invalid when unknown), "InNetworkRequired" or "ContactAdmin"
    void passwordResetStarted(const QString &action, const QString &pinFile,
                              const QDateTime &expires);
    void passwordResetStartFailed(int httpStatus);
    // The names of the users whose password is now the PIN: remote text
    // `users` as they are shown, `loginNames` the same users as the server spells them: the sign-in after a reset sends the latter
    void passwordResetPinRedeemed(const QStringList &users, const QStringList &loginNames);
    void passwordResetPinFailed(int httpStatus);
    void passwordChanged();
    void passwordChangeFailed(int httpStatus);
    void userImageChanged();
    void userImageChangeFailed(int httpStatus);
    void stateChanged();
    void errorTextChanged();
    void serverUrlChanged();
    void quickConnectCodeChanged();
    void quickConnectAvailableChanged();
    void serversChanged();
    void offlineAvailableChanged();
    void savedFiltersChanged();
    // The server socket came back after a gap long enough for a user data change to have been missed: the page in front reads what it shows again
    void serverEventsMissed();
    void serverReachabilityChanged();
    // A test of `address` (the saved URL, or the form's host and port) ended: `message` says what it found
    void serverTested(const QString &address, bool reachable, const QString &message);
    void usersChanged();
    void publicUsersChanged();
    void loginUserNameChanged();
    void currentUserIdChanged();
    void currentUserAccountChanged();
    void currentUserIsAdministratorChanged();
    void currentUserCanManageCollectionsChanged();
    void librariesChanged();
    // `homeLibraries` or `recentLibraries` may have changed (also with every librariesChanged)
    void homeProjectionChanged();
    void aboutToLeaveSession();
    // What the profile keeps for a user (signed out or removed) or for every user of a removed server is to go: the queue and the browse state go here, the player's memory with these, sent once the session was left
    void storedUserForgotten(const QString &serverId, const QString &userId);
    void storedServerForgotten(const QString &serverId);

  private:
    void onServerReady();
    void onRestoreFinished();
    // The server is probed and credentials may be sent: sign-in, an automatic restore or the picker, by how many users are saved
    void proceedAfterProbe();
    // Lets credentials travel over plain HTTP to the probed server for this connection, then goes on as proceedAfterProbe(): what the user's confirmation does, and what a server saved earlier gets without asking
    void allowInsecureHttp();
    // Starts restoring a saved user: Connecting, or the sign-in with the name filled in when the restore cannot start
    void restoreUser(const QString &userId);
    // The sign-in page for a saved user (empty id: a fresh sign-in)
    void askPasswordOf(const QString &userId);
    // The saved user of the active server with this id
    std::optional<ServerCredential> savedUser(const QString &userId) const;
    // Removes a user's token, record and saved queue; the downloads stay on disk for that user
    void forgetUserData(const QString &userId);
    // Ends the session of the user who changed the password: the token is forgotten and revoked as signOutUser() does, the saved queue and what the player keeps stay, and the sign-in of that user opens with no stop on the picker (landAfterSessionEnded() when the record is not there)
    void signOutAfterPasswordChange(const QString &userId);
    // Where a session that ended by a sign-out or a removal lands: the picker while users of the server remain, else Idle
    void landAfterSessionEnded();
    // The saved user of the newest completed download whose file is there, remembered and not asked for the password
    std::optional<ServerCredential> offlineUser() const;
    void refreshOfflineAvailable();
    // The session is gone, the server stays probed: no libraries, nothing pending. `revoke` (signing the user out or removing it) also ends the token on the server; switching or adding a user keeps it, since the saved token restores that user later
    void leaveSession(bool revoke = false);
    void preparePlaybackDisconnect();
    void onLoginSucceeded();
    void onSessionExpired(const QString &userId);
    void onRequestFailed(int status);
    void onUserViews(const QJsonArray &items);
    LibraryItemsModel *typeModel(const QString &type);
    // The scope a tab type can open: `requested` when two or more libraries of the type are listed and it is one of them, else all (empty)
    QString resolveScope(const QString &type, const QString &requested) const;
    // The scope openType and openRecentlyAdded open: `requested` (or the stored selection when empty) resolved, and remembered as the selection when it can be one
    QString chooseScope(const QString &type, const QString &libraryId);
    // Ends a one-off view of the type's model, then opens `scope` unless it is already open and no one-off was showing
    bool openTypeScope(const QString &type, const QString &scope);
    // Opens `scope` with `view`, or with the stored view of the scope when none is given
    bool openScopeView(const QString &type, const QString &scope,
                       const std::optional<LibraryItemsModel::ViewState> &view);
    void keepTypeModelsConsistent();
    // The name of one of the libraries of a tab type, empty for all of them
    QString libraryNameOf(const QString &type, const QString &libraryId) const;
    // The key the browse state store keeps the view of the showing sub-tab's list under, empty when it has none
    QString subtabViewKey() const;
    void connectViewPersistence(LibraryItemsModel *model);
    void setState(State state);
    void updateImageOrigin();
    // Whether the state lets the pages load images: the same states the image origin is set in
    bool imagesAllowed() const;
    QUrl avatarUrl(const QString &userId, const QString &tag) const;
    void setError(const QString &text);
    void clearQuickConnect();
    void setQuickConnectAvailable(bool available);
    void clearLibraryError();
    void refreshServers();
    // `redirected` is the public info URL a redirect of this candidate pointed to, empty for the candidate itself, whose probe starts `due`: the redirects share the candidate's deadline
    void startProbeCheck(const QString &key, const QList<QUrl> &candidates, int index,
                         quint64 generation, const QUrl &redirected = {}, int redirects = 0,
                         QDeadlineTimer due = {});
    void setReachability(const QString &key, bool testing, bool reachable, const QString &message,
                         const QUrl &resolved = {});
    void tryNextConnection();
    // The label of each saved user as the picker shows it: displayName() and the end of the id where two would show the same
    static QStringList savedUserLabels(const QList<ServerCredential> &saved);
    void refreshUsers();
    void refreshPublicUsers();
    // `label` is what the page shows for `name` (displayName() when empty) and `fixed` makes it the known account's name (ignored for an empty `name`)
    void setLoginUserName(const QString &name, const QString &label = {}, bool fixed = false);
    // The sign-in for a saved user: its name fixed, with the label the picker shows; cleared for an id that is not saved
    void setSavedLoginUser(const QString &userId);
    // Emits currentUserIdChanged when the client's user differs from the last one announced
    void refreshCurrentUserId();
    // Emits currentUserIsAdministratorChanged, currentUserCanManageCollectionsChanged and currentUserAccountChanged when what the client knows of the user differs from what was last announced
    void refreshCurrentUserIsAdministrator();
    // Takes the configuration the server confirmed (null: it could not be loaded, Home goes unprojected) as the Home projection and rebuilds the Home rows when what they ask for changed
    void applyPreferences(const UserPreferencesSnapshot *snapshot);
    // Forgets the projection of the session that ended
    void resetHomeProjection();
    bool hidePlayedInLatest() const { return m_hasPreferences && m_preferences.hidePlayedInLatest; }

    std::unique_ptr<TokenStore> m_ownedStore; // The keyring, unless a store was passed in
    // Declared before the client so it outlives the signals the client emits while it goes: the models showing a one-off view and the state it was opened with, which is not what is stored for the scope
    QHash<const LibraryItemsModel *, LibraryItemsModel::ViewState> m_oneOff;
    JellyfinClient m_client;
    // The items whose favorite write came from `setFavorite`, by dashless lower-case id: the details page reports its own failures
    QSet<QString> m_cardFavoriteRequests;
    // The items whose watched write came from `setPlayed`, by dashless lower-case id: the details page reports its own failures
    QSet<QString> m_cardPlayedRequests;
    // The collection writes made here, `create` and `add:` with the dashless lower-case collection id: the client takes one create and one write per collection at a time, so an answer under a key held here is this write's, and the bulk actions' answers are not relayed
    QSet<QString> m_collectionRequests;
    ServerCredentialSync m_sync;
    // After the sync, so the sync has connected to the client first on every shared signal
    DownloadsController m_downloads;
    LibraryItemsModel m_library{&m_client, LibraryItemsModel::TileChannel};
    LibraryItemsModel m_movies{&m_client, LibraryItemsModel::MoviesChannel};
    LibraryItemsModel m_shows{&m_client, LibraryItemsModel::ShowsChannel};
    HomeRowsModel m_home{&m_client};
    SearchModel m_search{&m_client};
    GenreRailsModel m_genreRails{&m_client};
    // After the client and the rails it drives (its destructor clears them)
    LibrarySubtabController m_subtabs{&m_client, &m_genreRails};
    ResumeItemsModel m_resumeItems{&m_client};
    PersonItemsModel m_personItems{&m_client};
    CollectionsModel m_collections{&m_client};
    RemoteSessionsModel m_remoteSessions{&m_client};
    SessionTargetsModel m_sessionTargets{&m_client};
    // The collection type the rails were opened for: re-scoping another type leaves them alone
    QString m_genreRailsType;
    PlayQueue m_queue{&m_client};
    UserConfigurationModel m_userConfiguration{&m_client};
    FavoritesModel m_favorites{&m_client};
    PlaylistsController m_playlists{&m_client};
    PlaylistEntriesModel m_playlistEntries{&m_client};
    PlaylistSharingModel m_playlistSharing{&m_client};
    BulkItemActions m_bulk{&m_client};
    // The server's push channel: it starts with every sign-in or restored session, stops with the credentials, announces media control and carries the remote commands
    JellyfinSocketClient m_socket{&m_client};
    RemoteCommands m_remoteCommands;
    BrowseStateStore m_browse;
    int m_nextDetailsChannel = ItemDetailsModel::FirstChannel;
    int m_nextImagesChannel = EditImagesModel::FirstChannel;
    // The next channel of an image page: it wraps below the details pages' range, since the pages of long ago have released theirs
    int takeImagesChannel();
    std::shared_ptr<ImageOrigin> m_imageOrigin;
    QTimer m_quickConnectTimer;
    State m_state = Idle;
    QString m_errorText;
    QString m_serverUrl;
    QString m_quickConnectCode;
    bool m_quickConnectAvailable = false;
    QVariantList m_servers;
    QVariantMap m_serverReachability;
    QNetworkAccessManager m_probeNetwork;
    std::chrono::milliseconds m_probeDeadline{10'000};
    bool m_ignoreCertificateErrors = false;
    QHash<QString, QPointer<QNetworkReply>> m_probeReplies;
    QHash<QString, quint64> m_probeGeneration;
    QList<QUrl> m_connectionFallback;
    // Set by connectToWithFallback for an address typed without a scheme: an http endpoint that answers is one the user did not type, so it always asks, even for a saved server
    bool m_schemeGuessed = false;
    quint64 m_testGeneration = 0;
    QVariantList m_users;
    QList<PublicUser>
        m_publicSource; // what the server listed, before the saved users are taken out
    QVariantList m_publicUsers;
    QString m_loginUserName;
    QString m_loginDisplayName;
    bool m_loginNameFixed = false;
    QString m_offlineUserName;
    bool m_offlineAvailable = false; // the last value announced
    // A record changes with every progress tick: the files are looked at once a second at most
    QTimer m_offlineRefresh;
    static constexpr int UserDataPendingMax = 10000;
    static constexpr int UserDataRound = 500;
    // The ids a UserDataChanged named, normalized, until the next round reads them again: a burst is one round of at most UserDataRound ids, the rest wait for the next, and a round starts once a second at most. The event is a hint, never data: it names the item and its season, never the series, and the answer is always read over REST
    QTimer m_userDataRefresh;
    QSet<QString> m_userDataPending;
    bool m_userDataHeld = false;
    int m_savedFiltersRevision = 0;
    // The set removed last, for Undo
    std::optional<BrowseStateStore::SavedFilter> m_removedFilter;
    // The server and the user it was removed for: Undo restores it only to them
    QString m_removedFilterOwner;
    QElapsedTimer m_removedFilterAge;
    // The last frame the socket had when it dropped after having been up (wall clock, ms), 0 while it is up or never was
    qint64 m_socketLastSeenMs = 0;
    bool m_socketWasUp = false;
    static constexpr qint64 SocketGapMs = 30000;
    qint64 m_socketGapMs = SocketGapMs;
    QString m_currentUserId;                        // the last value announced
    bool m_currentUserIsAdministrator = false;      // the last value announced
    bool m_currentUserCanManageCollections = false; // the last value announced
    QString m_currentUserName;                      // the last value announced
    bool m_currentUserCanEditProfile = false;       // the last value announced
    bool m_currentUserHasPassword = true;           // the last value announced
    QString m_restoringUserId;                      // the saved user a restore in flight is for
    QVariantList m_libraries;
    bool m_identityValid = false;
    bool m_libraryError = false; // errorText currently shows the libraries' failure
    // The Home projection: the last configuration the server confirmed for this session (`m_hasPreferences`), whether its load has been answered (`m_preferencesSettled`, failure included) and whether the libraries have been listed (`m_librariesLoaded`: the rows load once both are)
    UserPreferencesSnapshot m_preferences;
    bool m_hasPreferences = false;
    bool m_preferencesSettled = false;
    bool m_librariesLoaded = false;
};
} // namespace Kinefin
