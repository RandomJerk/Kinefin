// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QTimer>
#include <QUrl>

#include <chrono>
#include <functional>
#include <memory>
#include <optional>

#include "api/MediaSourceSelection.h"
#include "api/PlaybackReport.h"
#include "api/SyncPlayProtocol.h"

class QNetworkReply;

namespace Kinefin {

bool isValidHeaderField(const QString &field);

// A text value of a pipe-delimited filter (tag, official rating): non-empty, at most MaxFilterValueChars, one line without control characters, and no '|' (the delimiter, which the server could not tell apart)
bool isValidFilterText(const QString &text);

// The most genre ids one query may carry
constexpr int MaxGenreIds = 50;
constexpr int MaxPersonIds = 20;

// The most values of one multi-value filter (tags, official ratings, years, video types, series status, studio ids) one query may carry, and the longest text value
constexpr int MaxFilterValues = 50;
constexpr int MaxFilterValueChars = 128;

// The longest encoded query of an Items listing: below the 8 KiB request line the server and the usual proxies accept. fetchItems refuses a longer one without a request; the filter UI keeps its selections within it by asking itemsQueryChars()
constexpr int MaxItemsQueryChars = 7000;

// The longest playlist name (in Unicode code points), the most ids one create, add or remove call may carry, the largest page fetchPlaylistEntries asks for (a larger `limit` is cut to it) and the most shares of one playlist fetchPlaylist keeps
constexpr int MaxPlaylistNameChars = 128;
constexpr int MaxPlaylistWriteIds = 100;
constexpr int MaxPlaylistPageSize = 100;
constexpr int MaxPlaylistShares = 256;
// The largest page fetchPlaylistEntries asks for when it is told to read the ids only: the server still sends a whole item for each (about 400 bytes, 1.2 KB at most with a long name, inferred and not measured), so 500 stay near 200 KB, 600 KB at most, under the 1 MiB response cap
constexpr int MaxPlaylistIdPageSize = 500;
// The reason of the listingFailed("Playlist") that tells the reply of fetchPlaylist passed the 1 MiB response cap (a playlist of more than about 27,000 entries), with the HTTP status 200
inline constexpr QLatin1StringView PlaylistTooLargeReason{"Playlist too large"};

// The playlist name `name` stands for: trimmed, 1 to MaxPlaylistNameChars code points, at least one visible (non-space) character, valid UTF-16 with no control, format (bidi and zero-width), line or paragraph separator, surrogate, unassigned or noncharacter code point; empty when it does not qualify
QString normalizedPlaylistName(const QString &name);

// Random sorting is requested as one page of this many items, never a later one: the order differs on every request
constexpr int RandomPageSize = 100;

// Bounds of the user fields taken from the server, and of the user lists: the sign-in screen's and the whole server's
constexpr int MaxUserNameChars = 128;
constexpr int MaxPublicUsers = 100;
constexpr int MaxServerUsers = 500;

// Bounds of a provider image reply: the images of one page (a larger `limit` is cut to it), the providers listed, and the characters of a provider name
constexpr int MaxRemoteImagesPerPage = 30;
constexpr int MaxRemoteImageProviders = 32;
constexpr int MaxRemoteImageNameChars = 128;

// Bounds of the current images of an item: the entries of `GET /Items/{id}/Images` kept (chapter images are dropped first), and the highest index of a type that holds several images (a backdrop)
constexpr int MaxItemImages = 200;
constexpr int MaxImageIndex = 99;

// Bounds of the MetadataEditor reply: the official ratings and the providers kept
constexpr int MaxRatingOptions = 300;
constexpr int MaxProviderOptions = 16;

// The most items one Group Versions joins: ItemDetails::MaxSources, the most versions a details page lists, and SelectionBar.qml's limit; a static_assert in test_item_details_model and the Group Versions test of test_ui_library keep the three in step
constexpr int MaxMergeVersions = 8;

struct ItemQuery {
    QString parentId;
    QString includeItemTypes; // comma-separated BaseItemKind tokens
    QString excludeItemTypes;
    // comma-separated MediaType tokens: Video, Audio, Photo, Book (a playlist is listed by its own)
    QString mediaTypes;
    QStringList itemIds;
    QString searchTerm;
    QString sortBy;    // comma-separated sorting keys (shape-checked letters/digits/underscores)
    QString sortOrder; // "Ascending" or "Descending"
    int startIndex = -1;
    int limit = -1;
    bool recursive = false;
    QString filters;    // comma-separated ItemFilter tokens (e.g. "IsResumable")
    QStringList fields; // ItemFields tokens
    // Also ask for the image types a card shows (one tag per type)
    bool cardImages = false;
    // With `cardImages`, one more image type whose tag is wanted: "Banner", "Disc" or "Logo" (the card's Primary, Backdrop and Thumb tags are always asked for); empty asks for nothing more
    QString cardImageType;
    // Genre ids (hex ids from /Genres or Items/Filters2, never names): an item matches any of them. Written comma-delimited (the server ignores a pipe between ids), at most MaxGenreIds
    QStringList genreIds;
    // Person ids (hex ids from a details page's People): the items that person appears in, comma-delimited, at most MaxPersonIds
    QStringList personIds;
    // The server-side filters of a library grid (see LibraryFilterState.h for the composer): sections combine with AND, the values of one list with OR. A flag or optional that is false/unset sends nothing; `isHd` false is the SD choice. Written only for a listing, never for an ids= resolution. `videoTypes` ("BluRay", "Dvd"), `seriesStatus` ("Continuing", "Ended", "Unreleased"), `years` (1 to 9999) and `studioIds` (hex ids) are comma-separated on the wire; `tags` (text from Items/Filters2) and `officialRatings` (text from Items/Filters; each isValidFilterText) are pipe-delimited; every list holds at most MaxFilterValues. `parentIndexNumber` 0 selects the specials, -1 sends none
    bool hasSubtitles = false;
    bool hasTrailer = false;
    bool hasSpecialFeature = false;
    bool hasThemeSong = false;
    bool hasThemeVideo = false;
    std::optional<bool> isHd;
    bool is4K = false;
    bool is3D = false;
    QStringList videoTypes;
    QStringList seriesStatus;
    QStringList tags;
    QStringList officialRatings;
    QList<int> years;
    QStringList studioIds;
    int parentIndexNumber = -1;
    bool isMissing = false;
    bool isUnaired = false;
};

// One entry of `GET /Users/Public`, already validated: a Jellyfin id, a bounded name with no control character, as the server spells it (the sign-in form takes it as it is; show it through ConnectionController's `publicUsers`, which makes it one line) and a safe avatar tag (empty when the user has no avatar)
struct PublicUser {
    QString id;
    QString name;
    QString imageTag;
};

// The theme songs and videos of an item (`GET /Items/{id}/ThemeMedia`), already validated: at most MaxThemeMediaIds distinct valid ids of each kind in the server's order, and the item each kind belongs to (an episode's are its series'), empty when the server names no valid one
struct ThemeMedia {
    QStringList songIds;
    QString songOwnerId;
    QStringList videoIds;
    QString videoOwnerId;
};
constexpr int MaxThemeMediaIds = 50;
ThemeMedia parseThemeMedia(const QJsonObject &reply);

class JellyfinClient final : public QObject {
    Q_OBJECT

  public:
    // The writes of a playlist: the `op` of playlistWriteSucceeded and playlistWriteFailed
    enum class PlaylistOp { Create, Add, Remove, Move, Rename, Delete, Share, Unshare, SetPublic };
    Q_ENUM(PlaylistOp)
    // The choices of jellyfin-web's Refresh Metadata dialog, for refreshItem
    enum class RefreshMode { Scan, Missing, ReplaceAll };
    Q_ENUM(RefreshMode)

    // No limit: the same value as the profile's MaxStaticBitrate. The server's default (8 Mbps) would transcode most files
    static constexpr qint64 DefaultMaxStreamingBitrate = 1'000'000'000;

    explicit JellyfinClient(QObject *parent = nullptr);
    ~JellyfinClient() override;

    // A stable DeviceId must be supplied by the profile layer, not generated afresh on every login. Reject fields that could inject auth directives
    bool setDeviceIdentity(const QString &name, const QString &id, const QString &version);
    void setAllowInsecureHttp(bool allowed); // explicit user opt-in for non-loopback HTTP
    // Accept the server's invalid TLS certificates (the Ignore Certificate Errors setting). Applies to the requests and connections started after the call; a connection already accepted stays up until it ends
    void setIgnoreCertificateErrors(bool ignore);
    [[nodiscard]] bool ignoresCertificateErrors() const { return m_ignoreCertificateErrors; }

    bool connectToServer(const QUrl &baseUrl);
    bool authenticate(const QString &username, const QString &password);
    bool initiateQuickConnect();
    // The UI may poll every ~5 seconds; no timers or secrets are exposed here
    bool pollQuickConnect();
    void cancelQuickConnect();
    bool isQuickConnectPending() const;
    bool fetchUserViews();
    // The universal listing of `/Items`: library grids, search and ids= resolution. The members of `query` are validated and composed into the camelCase query the 12.4 routes accept; the ids better than one item are joined comma-only. `channel` names the consumer: a family keeps one request in flight per channel, a new call on the same channel aborts the pending one, and every signal of the call carries the channel back, so independent consumers (the library grid, the home rows) pass distinct channels and ignore the others' replies. Only the families with several consumers (Items, Resume, Latest, NextUp, Similar, Seasons, Episodes, Genres, Filters) take a channel; the others have the single channel 0
    bool fetchItems(const ItemQuery &query, int channel = 0);
    // The length of the encoded query fetchItems would send for `query` (the current user's id included), to compare with MaxItemsQueryChars; the validity of the members is not checked here
    int itemsQueryChars(const ItemQuery &query) const;
    // The Continue Watching row: `GET /UserItems/Resume` (the route the upstream resume section speaks on the 12.x generation), video items; the envelope's total is still required and validated and `resumeItemsReady` carries it. A `startIndex` of 0 or more pages the list, -1 sends none
    bool fetchResumeItems(int limit, int channel = 0, int startIndex = -1);
    // One library's Recently Added row: `GET /Items/Latest` — the bare-array endpoint. An empty `parentId` spans the whole library set. An `isPlayed` that is set rides as `isPlayed=true|false` (false asks for unplayed items only, the user's HidePlayedInLatest), unset sends nothing
    bool fetchLatestItems(const QString &parentId, int limit, int channel = 0,
                          std::optional<bool> isPlayed = std::nullopt);
    // The Next Up row: `GET /Shows/NextUp`. An empty `seriesId` spans every series of the parent (or the whole library). `nextUpDateCutoff` is the upstream user setting's `yyyy-MM-dd` date string the server should not look behind; `enableRewatching` rides as true or false
    bool fetchNextUp(const QString &seriesId, const QString &parentId,
                     const QString &nextUpDateCutoff, bool enableRewatching, int limit,
                     int channel = 0);
    // One series' seasons, and its episodes per season (`seasonId` empty = every season, paged by `startIndex`/`limit`; `startIndex` < 0 lets the server default)
    bool fetchSeasons(const QString &seriesId, int channel = 0);
    // `forRuleScan` asks for `DateCreated` instead of `Overview`: the server sends the date only when asked. The episodes the server only knows of (missing and unaired ones, LocationType Virtual) are left out with `isMissing=false`, which the route does not apply by itself; `withVirtual` lets them in, for the list a user reads while DisplayMissingEpisodes is on
    bool fetchEpisodes(const QString &seriesId, const QString &seasonId, int startIndex, int limit,
                       int channel = 0, bool forRuleScan = false, bool withVirtual = false);
    // Similar items of any item kind (the generic `/Items/{itemId}/Similar` route)
    bool fetchSimilarItems(const QString &itemId, int limit, int channel = 0);
    // The extras of an item (`GET /Items/{itemId}/SpecialFeatures`): a bare array with no paging of behind the scenes, deleted scenes, featurettes, interviews and the like, each with its ExtraType. `specialFeaturesReady` carries it, failures arrive as listingFailed("SpecialFeatures")
    bool fetchSpecialFeatures(const QString &itemId, int channel = 0);
    // The collections (BoxSets) an item belongs to (`GET /Items/{itemId}/Collections`): an envelope of at most `limit` collections; the route takes no image parameters. `itemCollectionsReady` carries it, failures arrive as listingFailed("ItemCollections")
    bool fetchItemCollections(const QString &itemId, int limit, int channel = 0);
    // The other parts of a multi-part movie (`GET /Videos/{itemId}/AdditionalParts`): an envelope of every part but `itemId` itself, which the server sorts by SortName. `additionalPartsReady` carries it, failures arrive as listingFailed("AdditionalParts")
    bool fetchAdditionalParts(const QString &itemId, int channel = 0);
    // The trailer files the server keeps with an item (`GET /Items/{itemId}/LocalTrailers`): a bare array with no paging, in the server's order. `localTrailersReady` carries it, failures arrive as listingFailed("LocalTrailers")
    bool fetchLocalTrailers(const QString &itemId, int channel = 0);
    // The intros the server plays before an item (`GET /Items/{itemId}/Intros`): an envelope, empty unless an intros plugin offers some. `introsReady` carries it, failures arrive as listingFailed("Intros")
    bool fetchIntros(const QString &itemId, int channel = 0);
    // The theme songs and videos of an item or, when it has none, of its nearest parent with some (`GET /Items/{itemId}/ThemeMedia?inheritFromParent=true&sortBy=Random`): an object the server shuffles. `themeMediaReady` carries it parsed by parseThemeMedia, failures arrive as listingFailed("ThemeMedia")
    bool fetchThemeMedia(const QString &itemId, int channel = 0);
    // Drops the pending requests of one channel (silently, like a superseded one) and forgets its bookkeeping: for a consumer that is going away, or one that abandons what it asked for and may use the channel again later. Channel 0 is not releasable
    void releaseListingChannel(int channel);
    // Genre rails: `/Genres` validated as an envelope (the items carry Name and Id). An empty `parentId` sends none (every library of the kinds)
    bool fetchGenres(const QString &parentId, int startIndex, int limit,
                     const QString &includeItemTypes = QString(), int channel = 0);
    // The browse filter values: `GET /Items/Filters2`. The known arrays (`Genres` rows of Name/Id, `Tags` strings) and any other QueryFilters member pass through as-is. An empty `parentId` sends none
    bool fetchFilters(const QString &parentId, const QString &includeItemTypes = QString(),
                      int channel = 0);
    // The legacy filter values: `GET /Items/Filters` (OfficialRatings and Years, which Filters2 lacks), family "FiltersLegacy" with its own signals so that an endpoint missing on the server (a 404 in legacyFiltersFailed) only hides those sections. The object is passed through as-is, legacyFacetsFrom() bounds it. An empty `parentId` sends none
    bool fetchLegacyFilters(const QString &parentId, const QString &includeItemTypes = QString(),
                            int channel = 0);
    // The movie recommendation rows: `GET /Movies/Recommendations` (bare array of RecommendationDto, each with its own Items). An empty `parentId` spans every library. `categoryLimit` 1 to 20, `itemLimit` 1 to 100
    bool fetchMovieRecommendations(const QString &parentId, int categoryLimit, int itemLimit,
                                   int channel = 0);
    // The server's suggestions: `GET /Items/Suggestions`. The route has no parentId, so the answer is always for the whole library set of the user. `type` is one BaseItemKind, `limit` 1 to 100
    bool fetchSuggestions(const QString &type, int startIndex, int limit, int channel = 0);
    // Upcoming episodes: `GET /Shows/Upcoming` (not NextUp). An empty `parentId` spans every library. `startIndex` -1 sends none, `limit` is 1 to 100
    bool fetchUpcomingEpisodes(const QString &parentId, int startIndex, int limit, int channel = 0);
    // The studios (the networks of a series library): `GET /Studios`, items with Name and Id. An empty `parentId` sends none; `startIndex` and `limit` -1 send none
    bool fetchStudios(const QString &parentId, const QString &includeItemTypes, int startIndex,
                      int limit, int channel = 0);
    // The people whose name matches `searchTerm` (actors, directors and the other credits): `GET /Persons`, an envelope of full items with their Primary image tag, asked with the signed-in user's id. `searchTerm` is 1 to 512 characters and goes percent-encoded like the one of fetchItems, `limit` is 1 to 100. Same channel rules as fetchItems; the outcome is personsReady or listingFailed("Persons")
    bool fetchPersons(const QString &searchTerm, int limit, int channel = 0);
    // The connected sessions of the server (`GET /Sessions`): the Remote page's data and the Cast dialog's Jellyfin apps, each on its own channel. With `controllableByUserOnly` the server is asked for the sessions this user may control
    bool fetchSessions(bool controllableByUserOnly, int channel = 0);
    // Control another session returned by /Sessions (`POST /Sessions/{id}/Playing/{command}`): the command is one of Pause, Unpause, Stop, PreviousTrack, NextTrack, Rewind, FastForward and Seek, and only Seek sends `seekPositionTicks`, 0 to MaxSessionSeekTicks (any other command takes -1). The id is validated and the token rides only in the header; the outcome is sessionPlaystateSucceeded or sessionPlaystateFailed
    bool sendSessionPlaystate(const QString &sessionId, const QString &command,
                              qint64 seekPositionTicks = -1);
    static constexpr qint64 MaxSessionSeekTicks = 24LL * 3600 * 10'000'000;
    // A general command for another session (`POST /Sessions/{id}/Command` with `Name` and `Arguments`), only from sessionCommandNames(): the track commands take one `Index` (0 to 1024 for audio, -1 to 1024 for subtitles, -1 turning them off), the others no argument; anything else is refused without a request. The arguments go as strings, as the server's GeneralCommand has them; the outcome is sessionCommandSucceeded or sessionCommandFailed
    bool sendSessionCommand(const QString &sessionId, const QString &name,
                            const QVariantMap &arguments = {});
    static const QStringList &sessionCommandNames();
    // A text for another session's screen (`POST /Sessions/{id}/Message` with `Header` and `Text`): `text` is trimmed and then 1 to MaxSessionMessageChars characters, else refused without a request. The header is the signed-in user's name as shown (userDisplayName(); the server shows "Message from Server" for an empty one) and no `TimeoutMs` goes, so the other app leaves it on screen until it is dismissed. The outcome is sessionMessageSent or sessionMessageFailed
    bool sendSessionMessage(const QString &sessionId, const QString &text);
    static constexpr int MaxSessionMessageChars = 500;
    // Adds a user to the users who watch along on another session, or takes one off (`POST` or `DELETE /Sessions/{sessionId}/User/{userId}`, 204): they get the session's progress and watched marks while the server keeps the list, in memory. Adding anyone but yourself takes an administrator, and the session's own user gets 400 (read in the server's source). Both ids are validated; the outcome is sessionUserChanged or sessionUserChangeFailed
    bool setSessionUser(const QString &sessionId, const QString &userId, bool add);
    // Starts an item on another session returned by /Sessions (`POST /Sessions/{id}/Playing`, playCommand PlayNow), as jellyfin-web's cast menu does: the session plays it with its own player. `startTicks` 0 sends no position, an empty `mediaSourceId` leaves the version to the session, `audioStreamIndex` -1 and `subtitleStreamIndex` -2 leave the tracks to it (subtitle -1 turns subtitles off). Ids are validated and everything rides as query parameters, the token only in the header; the outcome is sessionPlaySucceeded or sessionPlayFailed
    bool sendSessionPlay(const QString &sessionId, const QString &itemId, qint64 startTicks = 0,
                         const QString &mediaSourceId = {}, int audioStreamIndex = -1,
                         int subtitleStreamIndex = -2);
    // Update the signed-in user's favorite flag for one item. Only one write per
    // item may be in flight; 401 expires the session and all other failures
    // leave the displayed state unchanged. Replies after logout are ignored.
    bool setItemFavorite(const QString &itemId, bool favorite);
    // Mark/unmark a video as watched for the authenticated user. Deduplicate
    // writes by canonical GUID; the state changes only after a confirmed reply.
    // The endpoint requires userId on 12.4, not the legacy /Users/... route.
    bool setItemPlayed(const QString &itemId, bool played);
    // Takes back a Mark as Watched: back at `positionTicks`, the resume point the watched write cleared, and watched again only when `played` (a rewatch the server kept as played) (`POST /UserItems/{id}/UserData`, live-verified on 12.4). Shares the one-write-per-item rule of setItemPlayed; success emits itemPlayedUpdated(id, played) and then itemProgressUpdated, a failure itemPlayedUpdateFailed(id, played, status)
    bool restoreItemProgress(const QString &itemId, qint64 positionTicks, bool played = false);
    // Reads the user data of items again after a `UserDataChanged` hint (a playback of this or another device, a write from another session) and reports what the server has through itemFavoriteUpdated, itemPlayedUpdated and itemProgressUpdated, favorite first, then played, then progress as an Undo does, then the unplayed count of a series or a season, so every model that follows these signals shows it. The ids go in requests of `UserDataChunk` (`GET /Items?ids=`, which carries `UserData`); an id with a write of its own pending is left out, since that write's answer is newer. The server names an episode together with its season but not the series, so the series of the seasons and episodes that come back are read as well, once (a series page and a series card follow an episode that changed). A failed or invalid answer emits nothing and a 401 ends the session. Returns whether a request went out
    bool refreshUserData(const QStringList &itemIds);
    static constexpr int UserDataChunk = 100;
    // Remote subtitle search and download through the server's provider plugin (`RemoteSearch/Subtitles`); false without the policy, an invalid id/language or a session. A 401 expires the session and emits no remote*Failed signal, because the shell signs out and closes the player
    bool searchRemoteSubtitles(const QString &itemId, const QString &language);
    // The server answers the download before its refresh lists the file, and with 204 even when it could not save it: remoteSubtitleDownloaded comes once the item has one more external subtitle stream than before, remoteSubtitleNotSaved when none showed within the wait
    bool downloadRemoteSubtitle(const QString &itemId, const QString &subtitleId,
                                const QString &language = {});
    // Tests shorten the wait for the saved file (the defaults are RemoteSubtitleSavePollMs and RemoteSubtitleSaveAttempts)
    void setRemoteSubtitleSaveTiming(int intervalMs, int attempts);
    static constexpr int RemoteSubtitleSavePollMs = 1000;
    static constexpr int RemoteSubtitleSaveAttempts = 10;
    // The entries of one playlist (`GET /Playlists/{id}/Items`), paged: each item carries its `PlaylistItemId` (copies of one item share one), `playlistEntriesReady` carries the page and the `TotalRecordCount`. `startIndex` is 0 or more, `limit` 1 or more and is cut to MaxPlaylistPageSize. With `idsOnly` the request leaves out the fields, images and user data of the items (only their ids matter to the caller) and `limit` is cut to MaxPlaylistIdPageSize. Same channel rules as fetchItems; failures arrive as listingFailed("PlaylistEntries")
    bool fetchPlaylistEntries(const QString &playlistId, int startIndex, int limit, int channel = 0,
                              bool idsOnly = false);
    // One playlist in one request with no paging (`GET /Playlists/{id}`): whether every user may view it (`OpenAccess`), its shares as {userId, canEdit} (at most MaxPlaylistShares; one without a valid user id or a bool `CanEdit` is dropped) and the item ids of its entries in their order (copies of one item repeat its id; an invalid id is dropped; no count cap but the reply's 1 MiB, about 27,000 entries; a longer reply fails as listingFailed("Playlist") with the reason PlaylistTooLargeReason and the status 200, any other failure (a timeout included) with its own reason). A reply without a bool `OpenAccess` and the `Shares` and `ItemIds` arrays is invalid; a playlist the user may not view answers 404. Same channel rules as fetchItems; the outcome is playlistReady or listingFailed("Playlist")
    bool fetchPlaylist(const QString &playlistId, int channel = 0);
    // Who a playlist is shared with (`GET /Playlists/{id}/Users`), which the server answers to the playlist's owner only (403 to anyone else, inferred from its source): playlistUsersReady carries at most MaxPlaylistShares {userId, canEdit} (one without a valid user id or a bool `CanEdit` is dropped). Same channel rules as fetchItems; failures arrive as listingFailed("PlaylistUsers"), and a 401 re-checks the session with verifySession() instead of ending it
    bool fetchPlaylistUsers(const QString &playlistId, int channel = 0);
    // The share of one user (`GET /Playlists/{id}/Users/{userId}`): playlistUserReady carries its `CanEdit`, a reply without a bool `CanEdit` is invalid; a user the playlist is not shared with gets an error status (404 or 403, inferred). Same channel rules as fetchItems; failures arrive as listingFailed("PlaylistUser"), and a 401 re-checks the session as with fetchPlaylistUsers
    bool fetchPlaylistUser(const QString &playlistId, const QString &userId, int channel = 0);
    // The users of the server (`GET /Users?isDisabled=false`, which any signed-in user may call, read in the server's source and not observed; hidden users are listed too): usersReady carries at most MaxServerUsers {id, name}, each with a valid id and a name validUserName accepts (the others are dropped), shown as displayName makes it. The reply carries every user's policy and configuration, which are neither kept nor logged. Same channel rules as fetchItems; failures arrive as listingFailed("Users"), and a 401 re-checks the session with verifySession() instead of ending it, as with fetchPlaylistUsers
    bool fetchUsers(int channel = 0);
    // The playlist writes: no channel, one write per playlist in flight (a call for a playlist with a write pending returns false, whatever the spelling of its id; so does a second create while one is pending), the outcome comes as playlistWriteSucceeded or playlistWriteFailed. Every call returns false without a request when not authenticated or when its input is refused: an id that is not a Jellyfin id, a name that normalizedPlaylistName() refuses, more than MaxPlaylistWriteIds ids, an empty id list for add and remove, a negative index. A 401 expires the session and still ends with playlistWriteFailed(401). A create succeeds only on a 200 with a valid `Id`, every other write only on a 204: any other status, a 200 included, is a failure carrying that status. A failure with status 0 (transport error, timeout) may still have been applied by the server: a consumer reloads after any failure and never retries a create blindly. Writes in flight are dropped without any signal when the session ends (sessionExpired, credentialsCleared), so a consumer resets its per-write state on those signals, as with favorites. Create makes a private video playlist holding `itemIds` (may be empty): the new id comes back as `createdId`
    bool createPlaylist(const QString &name, const QStringList &itemIds);
    bool addToPlaylist(const QString &playlistId, const QStringList &itemIds);
    // `entryIds` are PlaylistItemIds, not item ids: the server removes every copy of an entry and ignores an unknown one
    bool removePlaylistEntries(const QString &playlistId, const QStringList &entryIds);
    // `newIndex` is sent as given: the caller clamps it to the playlist, the server answers 500 past the end
    bool movePlaylistEntry(const QString &playlistId, const QString &entryId, int newIndex);
    bool renamePlaylist(const QString &playlistId, const QString &name);
    // The owner's sharing writes: share with a user or change what the user may do (`POST /Playlists/{id}/Users/{userId}` with `CanEdit`), stop sharing with the user (`DELETE` of the same route), open the playlist to every user of the server or close it (`POST /Playlists/{id}` with `IsPublic` alone). Same rules and outcome signals as the other playlist writes
    bool sharePlaylist(const QString &playlistId, const QString &userId, bool canEdit);
    bool unsharePlaylist(const QString &playlistId, const QString &userId);
    bool setPlaylistPublic(const QString &playlistId, bool isPublic);
    // `DELETE /Items/{id}` removes any item for good, so the item is read first (`GET /Items/{id}`) and deleted only when its `Type` is exactly "Playlist" and its `CanDelete` is true: a playlist without that ends as playlistWriteFailed(Delete, 403) with no DELETE (the server answers 401 to a delete the user may not make, which would end the session); any other type, a failed read or an invalid reply ends as playlistWriteFailed(Delete) with the status of the read, and nothing is deleted. The playlist's write slot is held across both requests
    bool deletePlaylist(const QString &playlistId);
    // The token-free URL of one item image (`GET /Items/{itemId}/Images/{type}` has no `security` requirement in the 12.4 spec, so the URL carries no credentials and the image fetch may stay unauthenticated). `imageType` is one of the spec's ImageType names; `format` may be empty (the server negotiates) or one of "jpg", "gif", "png", "webp"; `tag` is an opaque alphanumeric cache buster. `imageIndex` picks one image of a type that holds several (a backdrop), 0 to MaxImageIndex, as the `imageIndex` query parameter, so the path stays the one isServerImageUrl accepts; -1 asks for the type's first. Invalid input yields an empty URL, never a partially valid one
    QUrl imageUrl(const QString &itemId, const QString &imageType, int maxWidth, const QString &tag,
                  int quality = 90, const QString &format = {}, int imageIndex = -1) const;
    // The token-free URL of one user's avatar: `GET /UserImage?userId=&tag=` answers anonymously (404 without an avatar) and takes no size: the page decodes at the size it needs. `tag` is the user's `PrimaryImageTag` (a cache buster, omitted from the URL when empty). An invalid id or tag yields an empty URL
    QUrl userImageUrl(const QString &userId, const QString &tag) const;
    // Whether `url` is one of the image URLs imageUrl() or userImageUrl() build for the server at `base`: same scheme, host and port, no credentials, and either the path `<base path>/Items/<id>/Images/<type>` with a valid id and type, or `<base path>/UserImage` with a query of only `userId` (valid id) and `tag` (valid). The one place that recognises what the builders produce, for the image fetcher's allowlist
    static bool isServerImageUrl(const QUrl &base, const QUrl &url);
    // An artwork URL of a metadata provider (TMDB, TheTVDB, OMDb, Fanart.tv, Cover Art Archive): https, no credentials or fragment, a known domain or its subdomain. Used only for the thumbnails of Identify and Edit Images, where the server hands out the provider's own image
    static bool isProviderImageUrl(const QUrl &url);
    // A server base URL connectToServer() takes: http or https, a host, no credentials, query, fragment, port 0 or dot segment
    static bool isValidServerUrl(const QUrl &url);
    // The redirects of the unauthenticated `GET /System/Info/Public` that the probe follows, at most MaxPublicRedirects: the same host, no TLS downgrade, a target that is again that endpoint. The Test of a server follows the same ones
    static constexpr int MaxPublicRedirects = 3;
    static bool allowedPublicRedirect(const QUrl &from, const QUrl &to);
    // The base URL of a `/System/Info/Public` URL that answered: its path without that suffix. Empty when it is not one
    static QUrl baseForPublicEndpoint(const QUrl &endpoint);
    // The users the server lists on its sign-in screen (`GET /Users/Public`, no credentials, so it works in any state after the probe except while probing): publicUsersReady carries at most MaxPublicUsers validated entries (the others are dropped), publicUsersFailed a transport or protocol failure. A new call supersedes a pending one. Returns false, without a request, before the probe succeeded
    bool fetchPublicUsers();
    // Whether the server has Quick Connect on (`GET /QuickConnect/Enabled`, a bare `true` or `false`, no credentials, so it works in any state after the probe except while probing): quickConnectEnabledReady carries the answer, false for a failed request or any other body. A new call supersedes a pending one. Returns false, without a request, before the probe succeeded
    bool fetchQuickConnectEnabled();
    // Signs another device in as the signed-in user with the code its Quick Connect screen shows (`POST /QuickConnect/Authorize?code=`, no `userId`, so the server takes the caller). `code` is 6 to 16 digits once its whitespace is gone, else the call is refused without a request; one call in flight. Success is a 200 with a bare `true` (quickConnectAuthorized); anything else is quickConnectAuthorizeFailed with the status (200 for another body, 0 for a transport error). The server answers 401 when Quick Connect is off, so a 401 does not end the session: it re-checks it (verifySession(), which ends it only when `/Users/Me` answers 401 too) and fails with 401. The code is never logged
    bool authorizeQuickConnect(const QString &code);
    // Forgot password, before sign-in: asks the server to start a reset for `username` (`POST /Users/ForgotPassword` with `EnteredUsername`), then redeems the PIN the user found (`POST /Users/ForgotPassword/Pin` with `Pin`), which becomes the password of the users it matches. Both are sent like authenticate(): only in the Ready state, with the device identity and no token, and only over a transport that may carry credentials (the PIN is a password), else refused without a request; one of the two in flight at a time. `username` is 1 to MaxUserNameChars characters, not blank; `pin` is trimmed and then 1 to MaxResetPinChars characters without a control or format character, and sent as typed otherwise. The start answers passwordResetStarted with `action` "PinCode" (with the `PinFile` path, at most MaxPinFileChars characters without a control or format character, and the expiry, invalid when it does not parse), "InNetworkRequired" or "ContactAdmin", which also stands for an unknown action and for a PinCode without a usable path or with an http(s) address instead of one; any other answer is passwordResetStartFailed with the status (0 for a transport error). The redeem answers passwordResetPinRedeemed with the names of the users reset (at most MaxResetUsers valid ones, at least one); `Success: false` fails like the server's 404 for a PIN no user has, any other answer with its status. Neither call touches a session, and neither the PIN nor a body is logged
    bool requestPasswordReset(const QString &username);
    bool redeemPasswordResetPin(const QString &pin);
    static constexpr int MaxResetPinChars = 64;
    static constexpr int MaxPinFileChars = 1024;
    static constexpr int MaxResetUsers = 20;
    // Changes the signed-in user's password (`POST /Users/Password?userId=` with the own id, so the server checks `current` for an administrator too, and `CurrentPw` and `NewPw` in the body; `current` is empty for a user without a password). Refused without a request unless isAdministrator() or canEditProfile(), for a value longer than MaxPasswordChars, for an administrator's empty new password (the server refuses it) and while a change is in flight; never retried. A 204 is passwordChanged (the server then signs the user's other devices out), after which hasPassword() tells whether `newPassword` was empty; anything else is passwordChangeFailed with the status, 403 for a wrong current password, which also counts toward the server's lockout of the account. A 401 is the token and ends the session (then passwordChangeFailed(401)). The passwords are never logged
    bool changePassword(const QString &current, const QString &newPassword);
    static constexpr int MaxPasswordChars = 4096;
    // The signed-in user's picture: uploads a local JPEG, PNG or WebP (at most 20 MiB, told apart by its signature, sent as base64 like uploadImage) to `POST /UserImage?userId=` with the own id, or removes it (`DELETE` of the same route). Same rights as changePassword; one write in flight, else refused without a request. A 204 is userImageChanged, and the session is checked again (verifySession(), once more after a check already on its way) so that userProfileRefreshed carries the new avatar tag; anything else is userImageChangeFailed with the status, and a 401 also ends the session
    bool uploadUserImage(const QUrl &fileUrl);
    bool deleteUserImage();
    // SyncPlay, watching together (the wire format is SyncPlayProtocol.h). The group list (`GET /SyncPlay/List`): syncPlayGroupsReady carries the valid groups, syncPlayGroupsFailed the status (0 for a transport error, an unusable reply keeps its 200). A newer call supersedes a pending one silently. Returns false, without a request, when not authenticated
    bool fetchSyncPlayGroups();
    // One group request, `POST /SyncPlay/<route>`, with a body SyncPlay::isValidRequest accepts for the route. The requests go out one at a time in call order (on separate connections a Ready could overtake the Buffering before it), at most MaxQueuedSyncPlayRequests waiting; each ends with syncPlayRequestFinished, `accepted` for a 204 (a 200 for New, which answers with the group). The server answers 204 and refuses on the socket (a group update to this session), so accepted means delivered; a user without SyncPlay access presumably gets a 403 *(not observed)*. A 401 expires the session; the requests waiting or in flight when the session ends are dropped without a signal. Returns false, without a request, when not authenticated, the body does not fit the route or the queue is full
    static constexpr int MaxQueuedSyncPlayRequests = 32;
    bool postSyncPlay(Kinefin::SyncPlay::Route route, const QJsonObject &body);
    // The server's time (`GET /GetUtcTime`) for the SyncPlay clock: utcTimeReady carries the server's reception and transmission times (ms since the epoch), utcTimeFailed the status. A newer call supersedes a pending one silently. Returns false, without a request, when not authenticated
    bool fetchUtcTime();

    // The streams a PlaybackInfo request asks the server for, so a lowered stream keeps the audio and subtitles that played; empty fields are left to the server. A `mediaSourceId` is the version to play: no other source of the reply is opened
    struct StreamChoice {
        QString mediaSourceId;
        std::optional<int> audioStreamIndex;
        // -1 asks for no subtitles
        std::optional<int> subtitleStreamIndex;
    };
    // Asks the server how to play `itemId` and emits playbackInfoReady with the chosen source (media URL without the token) or playbackInfoFailed. Everything goes in the JSON body (the query parameters of this route are deprecated in 12.4); `maxStreamingBitrate` must be sent, the server default is 8 Mbps. Exactly one of the two signals follows a request, except that a newer request, cancelPlaybackInfo(), disconnectFromServer() and a session lost elsewhere (a 401 on another call) end it with no signal of its own; a 401 on this very request emits sessionExpired and then playbackInfoFailed. A start past 0 with no `mediaSourceId` (a resume) plays the first listed source, the version in progress, when it can play at all. Returns false, without a request, when not authenticated or on invalid input
    bool requestPlaybackInfo(const QString &itemId, qint64 startTimeTicks,
                             const QJsonObject &deviceProfile,
                             qint64 maxStreamingBitrate = DefaultMaxStreamingBitrate,
                             const StreamChoice &streams = {});
    void cancelPlaybackInfo();
    // Optional skip-intro/recap/outro data. Stale replies are discarded.
    bool fetchMediaSegments(const QString &itemId);
    // Authenticated subtitle files are downloaded via Qt, never opened by mpv
    // over the network (which could forward player headers on redirects).
    // `extracted`: the server extracts the stream from the file on this request and sends nothing until done (142 to 159 s for 20 GB MKVs on 12.4), so the wait is minutes instead of seconds
    bool downloadExternalSubtitle(const QUrl &url, bool extracted = false);
    // Drops the subtitle download under way, if any: its answer is never signalled
    void cancelExternalSubtitle();
    // A font the server keeps attached to a media source (`GET /Videos/{id}/{sourceId}/Attachments/{index}`), by a URL from attachmentUrl() only: the same origin and path rules as the subtitle files, no redirect, at most MaxAttachmentBytes while it arrives and 60 s in all. attachmentDownloaded carries the bytes, unchecked, attachmentFailed a failure; a 401 expires the session. One download at a time: a newer one, or cancelAttachment(), drops the one in flight without a signal. Returns false, without a request, when not authenticated or for another URL
    static constexpr qint64 MaxAttachmentBytes = 20 * 1024 * 1024;
    bool downloadAttachment(const QUrl &url);
    void cancelAttachment();
    // The item being played (`GET /Items/{id}?userId=`): its title fields, chapters and trickplay metadata; a stale reply is dropped and a failed one is silent
    bool fetchPlaybackItem(const QString &itemId);
    // The bandwidth test before a stream from outside the server's network. fetchEndpointInfo (`GET /System/Endpoint`): endpointInfoReady carries whether the server counts this client as local and as in its network (JSON booleans only), endpointInfoFailed anything else. measureDownload (`GET /Playback/BitrateTest?size=`, 1 to MaxBitrateTestBytes): the body is counted and dropped as it arrives, never held or parsed; downloadMeasured carries the bytes and the milliseconds from the headers to the end, or to the step timeout (5 s) with the part that arrived by then when the step ran at least 1 s from the headers, downloadMeasureFailed a failure, a body shorter than `bytes` or longer than twice it, nothing of the body within the step timeout, or a step cut off before that second. Each keeps one request: a newer call, or cancelBandwidthTest(), drops the one in flight without a signal. A 401 expires the session. Both return false, without a request, when not authenticated or on an invalid size
    static constexpr int MaxBitrateTestBytes = 100'000'000;
    bool fetchEndpointInfo();
    bool measureDownload(int bytes);
    // Ends the download in flight as its own time limit does, so that what arrived counts: downloadMeasured follows when the step ran at least 1 s from the headers (downloadMeasureFailed when only the headers or nothing arrived, or when it was cut sooner); false, and no signal, when no download is in flight
    bool cutBandwidthStep();
    void cancelBandwidthTest();
    // For tests; the default is 5 s
    void setBandwidthStepTimeout(int milliseconds) { m_bandwidthStepTimeoutMs = milliseconds; }
    // Trickplay thumbnails are authenticated on the same origin and bounded in
    // size. Superseded image requests never update the currently playing item.
    bool fetchTrickplayTile(const QString &itemId, const QString &mediaSourceId, int width,
                            int tileIndex);
    // Queues one report for the server, one request at a time and in order (an old session's Stopped always precedes a new session's Start: a Stopped clears the now-playing state of the whole device session). A newer Progress replaces a queued one, a Stopped drops the queued Progress, only a Stopped is retried (once). Reports never emit a failure signal: playback must not depend on them. Returns false, without a request, when not authenticated or the report is invalid. A 401 expires the session and drops the queue; disconnectFromServer() drops it silently
    bool reportPlayback(const PlaybackReport &report);
    bool hasPendingPlaybackReports() const;
    // For tests; the default is 2 s
    void setPlaybackReportRetryDelay(std::chrono::milliseconds delay);
    // Announces this client to the server; sent automatically after every login, never retried
    bool reportCapabilities();
    // The `Authorization` header value the player must send with the media URL; empty unless authenticated. It carries the access token: never log it or put it in a URL, and check that the player does not forward it to another host on redirects
    QByteArray streamAuthorization() const;
    // The original file of an item (`GET /Items/{id}/Download`): the same token-free URL convention as the player, authenticated by streamAuthorization() and never by a query parameter. Empty unless authenticated or for an invalid id
    QUrl downloadUrl(const QString &itemId) const;
    // The static stream of an item (`GET /Videos/{id}/stream?static=true&mediaSourceId=`), token-free like downloadUrl: usable only with streamAuthorization(). Empty unless authenticated or for an invalid item id; an invalid media source id is left out
    QUrl streamUrl(const QString &itemId, const QString &mediaSourceId = QString()) const;
    // The static stream of an audio item (`GET /Audio/{id}/stream?static=true`), token-free like streamUrl and asked without a PlaybackInfo: the theme songs. Empty unless authenticated or for an invalid id
    QUrl audioStreamUrl(const QString &itemId) const;
    // Asks the server to refresh the metadata and images of an item or a library (`POST /Items/{id}/Refresh`, 204): Scan looks only for new and changed files, Missing fills in what is missing, ReplaceAll fetches everything again. Existing images and trickplay images are replaced only on request and never by a Scan. One request in flight; the outcome is itemRefreshFinished. Returns false without a request when not authenticated, on an invalid id or while another refresh is pending
    bool refreshItem(const QString &itemId, RefreshMode mode = RefreshMode::Missing,
                     bool replaceImages = false, bool regenerateTrickplay = false);
    // Creates a collection (`POST /Collections`) holding `itemIds` (may be empty), adds items to an existing one (`POST /Collections/{id}/Items?ids=`) and takes items out of one (`DELETE /Collections/{id}/Items?ids=`; the items stay in the library), each with at most MaxPlaylistWriteIds ids. Each needs canManageCollections(). One write in flight per collection, adds and removes alike (and one create at a time); the outcomes are collectionCreated/collectionCreateFailed, collectionItemsAdded/collectionItemsAddFailed and collectionItemsRemoved/collectionItemsRemoveFailed
    bool createCollection(const QString &name, const QStringList &itemIds);
    bool addToCollection(const QString &collectionId, const QStringList &itemIds);
    bool removeFromCollection(const QString &collectionId, const QStringList &itemIds);
    // Deletes one media item (`DELETE /Items/{id}`) after reading it back and finding `CanDelete`: an administrator only, and never a playlist or a collection. One delete in flight; the outcome is itemDeleted/itemDeleteFailed
    bool deleteItem(const QString &itemId);
    // Updates the metadata fields Kinefin edits: `Name`, `Overview`, `ProductionYear`, `OfficialRating`, `Genres`. The server overwrites every field of the item with the posted BaseItemDto, so the item is read first (`GET /Items/{id}?userId=`), the edits are merged into it and the whole object goes back (`POST /Items/{id}`) without `People`, which the server then leaves alone; a read that fails, or answers another item, posts nothing and ends in itemUpdateFailed with its status. Administrators only; unknown keys, invalid values and an empty map are refused. One update in flight per item; the outcome is itemUpdated/itemUpdateFailed
    bool updateItem(const QString &itemId, const QVariantMap &fields);
    // Identify: searches the metadata providers of one movie, series, collection or person (`POST /Items/RemoteSearch/{Movie|Series|BoxSet|Person}`) by its name, its year (Movie and Series only, never sent for the others) and the provider ids typed for it (`SearchInfo.ProviderIds`, which validProviderIds must accept; with ids the name may be empty), and applies the chosen RemoteSearchResult (`POST /Items/RemoteSearch/Apply/{itemId}?replaceAllImages=false`). Administrators only; results and provider ids are validated and capped. The outcomes are remoteSearchFinished/remoteSearchFailed and remoteSearchApplied/remoteSearchApplyFailed
    bool remoteSearch(const QString &itemId, const QString &type, const QString &name, int year,
                      const QVariantMap &providerIds = {});
    bool applyRemoteSearch(const QString &itemId, const QVariantMap &result);
    // The editor's choices for one item (`GET /Items/{id}/MetadataEditor`): the official ratings the server knows (`ParentalRatingOptions[].Name`, in its order, each trimmed, 1 to 64 characters on one line, without duplicates, at most MaxRatingOptions) and the providers whose id names the item or something it belongs to (`ExternalIdInfos`) as {key, name, type}: a key validProviderKey accepts, a name of at most 128 characters, and a type among Movie, Series, Season, Episode, BoxSet and Person or empty; without duplicate keys, at most MaxProviderOptions. Administrators only, one read per item in flight. The outcome is metadataEditorReady or metadataEditorFailed; a 401 expires the session and emits neither
    bool fetchMetadataEditor(const QString &itemId);
    // Split Versions: takes the versions Group Versions linked to an item apart again (`DELETE /Videos/{id}/AlternateSources`, 204), so each becomes an item of its own. Administrators only; one version write in flight. The outcome is versionsSplit or versionsSplitFailed; a 401 expires the session and emits neither
    bool splitVersions(const QString &itemId);
    // Group Versions: joins 2 to MaxMergeVersions videos into one item with several versions (`POST /Videos/MergeVersions?ids=`, 204; the server chooses the item that lists the others). Administrators only; every id valid and none twice in any spelling; it shares the one version write in flight with splitVersions. The outcome is versionsMerged or versionsMergeFailed with the ids as given; a 401 expires the session and emits neither
    bool mergeVersions(const QStringList &itemIds);
    // Edit Images: uploads a local JPEG, PNG or WebP (at most 20 MiB) as an image of `imageType`, or deletes one. The types are `Primary`, `Art`, `Banner`, `Disc`, `Logo`, `Thumb`, `Box`, `BoxRear` and `Menu` (index -1) and `Backdrop` and `Screenshot`, which hold several images (index 0 to MaxImageIndex; an upload takes -1 too, which adds the image after the others). Administrators only; the file is validated by its signature, read once and sent as base64, the only body 12.4 accepts. The outcomes are itemImageUpdated/itemImageUpdateFailed
    bool uploadImage(const QString &itemId, const QString &imageType, int index,
                     const QUrl &fileUrl);
    bool deleteImage(const QString &itemId, const QString &imageType, int index);
    // Puts image `index` of a type that holds several (`Backdrop`, `Screenshot`) at `newIndex`, where the server swaps the two (`POST /Items/{id}/Images/{type}/{index}/Index?newIndex=`, 204): both 0 to MaxImageIndex and different. Administrators only. The indexes of a type change under every write, so it is refused while another write of that type of the item is in flight (and a second is refused until it ends); the outcome is itemImageUpdated with `newIndex` or itemImageUpdateFailed with `index`
    bool moveImage(const QString &itemId, const QString &imageType, int index, int newIndex);
    // Edit Images, the images the item has now (`GET /Items/{id}/Images`, at most MaxItemImages of the editable types) as {imageType, imageIndex (-1 for a type with one image), imageTag (empty unless a valid cache tag), width, height, size}. Administrators only. Same channel rules as fetchItems; the outcome is itemImagesReady or listingFailed("ItemImages")
    bool fetchItemImages(const QString &itemId, int channel = 0);
    // Edit Images, provider side: the providers that offer images for an item (`GET /Items/{id}/RemoteImages/Providers`, at most MaxRemoteImageProviders) as {name, supportedImages}. Same channel rules as fetchItems; the outcome is remoteImageProvidersReady or listingFailed("RemoteImageProviders")
    bool fetchRemoteImageProviders(const QString &itemId, int channel = 0);
    // One page of the images the providers offer for an item (`GET /Items/{id}/RemoteImages`): `type` is an ImageType name, `limit` is cut to MaxRemoteImagesPerPage, `providerName` empty asks every provider (at most MaxRemoteImageNameChars characters). Each image is {offerId, provider, thumbnailUrl, width, height, language, rating (a score from 0 to 10, or a count of likes when ratingType is "Likes"), voteCount, ratingType} with every field validated and capped; `thumbnailUrl` is the server's preview (the image's own URL when it sends none), kept only when isProviderImageUrl accepts it (else empty), and the full-size URL reaches the caller in no other field: the client keeps it under `offerId` for this session. Same channel rules as fetchItems; the outcome is remoteImagesReady or listingFailed("RemoteImages")
    bool fetchRemoteImages(const QString &itemId, const QString &type, int startIndex, int limit,
                           const QString &providerName, bool allLanguages, int channel = 0);
    // Has the server download an offered image as the item's `type` image (`POST /Items/{id}/RemoteImages/Download`, 204; the route takes no provider name). Administrators only. It sends only the URL of an offer this session received for this very item and type, and refuses (false, no request) any other offer id, item or type, and every call once the session has ended. One write per item and type in flight: a download shares the lock of uploadImage, deleteImage and moveImage, and on a type with several images (Backdrop, Screenshot) any write refuses while another write of that type is out; the outcome is itemImageUpdated or itemImageUpdateFailed with index -1
    bool downloadRemoteImage(const QString &itemId, const QString &type, quint32 offerId);
    // Edit Subtitles: uploads a local srt, ass, ssa or vtt file (at most 2 MiB, UTF-8) as an external subtitle, or deletes one by its stream index. Administrators only; the outcomes are itemSubtitleUpdated/itemSubtitleUpdateFailed
    bool uploadSubtitle(const QString &itemId, const QUrl &fileUrl, const QString &language,
                        bool forced);
    bool deleteSubtitle(const QString &itemId, int index);
    // The file of one external text subtitle stream (`GET /Videos/{itemId}/{mediaSourceId}/Subtitles/{index}/0/Stream.{extension}`): the same token-free convention as downloadUrl(). Empty unless authenticated, for an invalid id, an index outside 0 to 9999 or an extension other than srt, ass, ssa or vtt
    QUrl subtitleFileUrl(const QString &itemId, const QString &mediaSourceId, int index,
                         const QString &extension) const;
    // The request the WebSocket component opens for `<base>/socket` (https→wss, ws only on a transport that may carry credentials): a fresh attempt asks every time, so the token is never copied anywhere. Empty and invalid unless authenticated. The token travels only in the `Authorization` header, never in a query parameter
    [[nodiscard]] QNetworkRequest webSocketRequest() const;
    // Re-checks a live session against the server (`GET /Users/Me`): a 401 expires it, anything else that fails is silent; a good reply for the session's own user refreshes userName(), userImageTag() and isAdministrator() and emits userProfileRefreshed, one for another user is treated like a 401. One request in flight at a time. Returns false when it cannot even be sent
    bool verifySession();
    // The most entries of the lists the account preference calls take from the server: a longer list fails the call
    static constexpr int MaxCultures = 1000;
    static constexpr int MaxDisplayPreferenceEntries = 256;
    // The signed-in user's whole `UserDto` (`GET /Users/Me`) for the preferences editor, unmodified (unknown fields, nulls and nested objects survive): the caller compares `Id` with the signed-in user. Dedicated family, so neither verifySession()'s outcome nor the listing signals are involved. A new call supersedes a pending one silently. Returns false, without a request, when not authenticated
    bool fetchCurrentUserConfiguration();
    // Replaces the current user's whole configuration (`POST /Users/Configuration`, the object as the JSON body, no user id: the token names the user). Success is 204 (200 is accepted too) and emits userConfigurationUpdated(), anything else userConfigurationUpdateFailed(); a reply that arrives after the session was lost emits nothing. A new call supersedes a pending one silently. Returns false, without a request, when not authenticated or when the object is empty or its body exceeds the response size cap
    bool updateCurrentUserConfiguration(const QJsonObject &configuration);
    // The server's language catalog (`GET /Localization/Cultures`): at most MaxCultures entries, else the call fails
    bool fetchCultures();
    // The `CustomPrefs` of the current user's web display preferences (`GET /DisplayPreferences/usersettings?userId=&client=emby`), values as the server sent them, at most MaxDisplayPreferenceEntries. Read only: nothing in this client ever writes display preferences
    bool fetchDisplayHomeSections();
    // Reattaches a persisted session without a password: only in the Ready state (the public identity probe succeeded), on a transport that may carry credentials, with a header-safe token. Emits loginSucceeded like a fresh login; the caller should follow with verifySession(), whose 401 expires it. Returns false, changing nothing, otherwise
    bool restoreSession(const QString &userId, const QString &token);
    // Whether credentials may be sent to the probed server (HTTPS, loopback, or the explicit insecure-HTTP opt-in): what restoreSession() and authenticate() require of the transport
    bool canSendCredentials() const;
    // A probed plain-HTTP server that is not loopback: KRunner sends no query there, since typed desktop text must not cross a network in the clear
    bool isPlainHttpRemote() const;
    void disconnectFromServer();
    // Drops the session in memory without disconnecting: the server stays probed (Ready), only the token goes. What Switch User needs: the sign-in page of the same server is next
    void forgetSession();
    // Sign Out: revokes the token on the server (`POST /Sessions/Logout`, 204), then forgets the session as forgetSession() does. The request is fire-and-forget with a short timeout (LogoutTimeoutMs) and outlives the session, so a server that does not answer never holds sign-out back and its outcome is never reported; nothing is sent without an authenticated session
    void logout();
    static constexpr int LogoutTimeoutMs = 3000;

    // Internal, only the WebSocket component flips it: remote media control is announced while an authenticated socket exists, and every socket entry re-posts the capabilities
    void setMediaControlAnnounced(bool announced);

    bool isAuthenticated() const;
    QUrl serverUrl() const;
    QString serverId() const;
    QString userId() const;
    // The signed-in user's name, as the server spells it so that a sign-in can send it back, and avatar tag as the server last reported them (login reply, then `/Users/Me`); empty when unknown or invalid (a name longer than MaxUserNameChars, with a line break or control character, or with no visible character, a tag outside letters, digits and '-'). Empty unless authenticated; a restored session knows neither until verifySession() answers. The name is remote text: show userDisplayName(), as plain text
    QString userName() const;
    // userName() as it is shown, see displayName(): each character that could reorder or hide text is U+FFFD, the white space is simplified
    QString userDisplayName() const;
    QString userImageTag() const;
    // `Policy.IsAdministrator` of the signed-in user as the server last reported it (login reply, then `/Users/Me`); false when unknown, absent or not a bool, and unless authenticated (a restored session knows it only once verifySession() answers). A convenience for hiding entries: the server enforces the rights
    bool isAdministrator() const;
    // The user's saved DisplayMissingEpisodes, kept by the session after its configuration is read: a list that asks for it when it opens (the episodes of a season) shows the episodes the server only knows of while it is on. A cleared session forgets it
    bool displayMissingEpisodes() const { return m_displayMissingEpisodes; }
    void setDisplayMissingEpisodes(bool display) { m_displayMissingEpisodes = display; }
    // `Policy.EnableContentDownloading` as the server last reported it (login reply, then `/Users/Me`); false when unknown, absent or not a bool, and unless authenticated. A convenience for hiding the download actions: the server enforces the route policy
    bool canDownload() const;
    // `Policy.EnableSubtitleManagement` of the signed-in user, false while unknown or without a session: the OpenSubtitles entry is hidden
    bool canManageSubtitles() const;
    // `Policy.EnableVideoPlaybackTranscoding` of the signed-in user, false while unknown or without a session: the Quality submenu is disabled
    bool canTranscode() const;
    // `Policy.EnableCollectionManagement` of the signed-in user, false while unknown, absent, not a bool or without a session: the collection writes are refused and their entries hidden. Administrators get no bypass, as on the server
    bool canManageCollections() const;
    // `Policy.EnableUserPreferenceAccess` of the signed-in user (login reply, then `/Users/Me`), false while unknown, absent, not a bool or without a session: with it, or as an administrator, the user may change the password and the picture
    bool canEditProfile() const;
    // `HasConfiguredPassword` of the signed-in user as the server last reported it: false only when the server said false, so the current password is asked for while it is unknown
    bool hasPassword() const;
    // `Policy.SyncPlayAccess` as the server last reported it (login reply, then `/Users/Me`): "CreateAndJoinGroups", "JoinGroups" or "None"; empty when unknown and unless authenticated
    QString syncPlayAccess() const;
    QString deviceId() const;
    QString deviceName() const;
    // For the credential store only (ServerCredentialSync): it is the one place allowed to put the token on disk. Empty unless authenticated; never log it
    QString accessToken() const;

  Q_SIGNALS:
    // The WebSocket drops a connection it accepted under the old value and opens a new one
    void ignoreCertificateErrorsChanged(bool ignore);
    void serverReady(const QString &serverId);
    // userName(), userImageTag(), isAdministrator() and canDownload() are already set when this fires
    void loginSucceeded(const QString &userId);
    // A `/Users/Me` reply for the current session's user: `userName` is the last known good name, `imageTag` empty when the user has no avatar
    void userProfileRefreshed(const QString &userId, const QString &userName,
                              const QString &imageTag);
    // The account preference calls: the failures carry the HTTP status (0 for a transport error) and a fixed English reason, a 401 also expires the session. None of them goes through requestFailed or listingFailed
    void currentUserConfigurationReady(const QJsonObject &user);
    void currentUserConfigurationFailed(int httpStatus, const QString &reason);
    void userConfigurationUpdated();
    void userConfigurationUpdateFailed(int httpStatus, const QString &reason);
    void culturesReady(const QJsonArray &cultures);
    void culturesFailed(int httpStatus, const QString &reason);
    void displayHomeSectionsReady(const QJsonObject &customPrefs);
    void displayHomeSectionsFailed(int httpStatus, const QString &reason);
    void publicUsersReady(const QList<Kinefin::PublicUser> &users);
    void publicUsersFailed(int httpStatus, const QString &reason);
    // Emitted when an existing access token left memory (401, logout, reconnect, destructor): the WebSocket component closes and stops. It also fires at teardown, so persistence must not forget on it (see ServerCredentialSync)
    void credentialsCleared();
    void quickConnectCodeReady(const QString &code);
    void quickConnectAwaitingApproval();
    void quickConnectEnabledReady(bool enabled);
    void quickConnectAuthorized();
    void quickConnectAuthorizeFailed(int httpStatus);
    void passwordResetStarted(const QString &action, const QString &pinFile,
                              const QDateTime &expires);
    void passwordResetStartFailed(int httpStatus);
    // `users` as they are shown, `loginNames` the same users as the server spells them, for the sign-in that follows
    void passwordResetPinRedeemed(const QStringList &users, const QStringList &loginNames);
    void passwordResetPinFailed(int httpStatus);
    void passwordChanged();
    void passwordChangeFailed(int httpStatus);
    void userImageChanged();
    void userImageChangeFailed(int httpStatus);
    void userViewsReady(const QJsonArray &items, int totalRecordCount);
    void requestFailed(int httpStatus, const QString &reason);
    // The server probe of connectToServer ended on a TLS certificate that failed verification (self-signed, expired, wrong host, untrusted): emitted instead of requestFailed, so a caller never takes it for a network failure
    void serverCertificateRejected();
    // A listing family failed (status 0 for a transport error): `family` is the fixed name of the fetcher ("Items", "Resume", "Latest", "NextUp", "Seasons", "Episodes", "Similar", "SpecialFeatures", "ItemCollections", "AdditionalParts", "LocalTrailers", "Intros", "ThemeMedia", "Genres", "Filters", "MovieRecommendations", "Suggestions", "Upcoming", "Studios", "PlaylistEntries", "Playlist", "PlaylistUsers", "PlaylistUser", "Users", "RemoteImages", "RemoteImageProviders", "ItemImages", "Sessions"), the reason a fixed English string; a 401 also expires the session. Listings never emit requestFailed (fetchUserViews, the libraries call, still does), so the Home page error stays about the libraries only. "FiltersLegacy" never emits it: legacyFiltersFailed is its failure
    void listingFailed(const QString &family, int httpStatus, const QString &reason, int channel);
    // `userId` is the user whose session ended (userId() is already empty by then)
    void sessionExpired(const QString &userId);
    // Emitted once when the last queued report was delivered or dropped and nothing is left to send; not after an abort
    void playbackReportsSettled();
    void playbackInfoReady(const Kinefin::PlaybackSource &source);
    void mediaSegmentsReady(const QString &itemId, const QJsonArray &segments);
    void externalSubtitleDownloaded(const QUrl &url, const QByteArray &bytes);
    void externalSubtitleFailed(const QUrl &url);
    void attachmentDownloaded(const QUrl &url, const QByteArray &bytes);
    void attachmentFailed(const QUrl &url);
    void playbackItemReady(const QString &itemId, const QJsonObject &item);
    void endpointInfoReady(bool isLocal, bool isInNetwork);
    void endpointInfoFailed();
    void downloadMeasured(qint64 bytes, qint64 elapsedMs);
    void downloadMeasureFailed();
    void trickplayTileReady(const QString &itemId, int width, int index, const QByteArray &jpeg);
    void trickplayTileFailed(const QString &itemId, int width, int index);
    // `reason` is a fixed English string: never a URL, a body or a path from the server
    void playbackInfoFailed(const QString &itemId, int httpStatus, const QString &reason);
    // The listing results: envelope families carry the items and the `TotalRecordCount` the server echoed, the two bare-array families (`/Items/Latest`, `/Sessions`) carry only the array; nothing here ever contains an access token or a server-provided error string
    void itemsReady(const QJsonArray &items, int totalRecordCount, int channel);
    // The search results carry the item and the language they were asked for, so a reply that arrives after the player moved on can be told apart
    void remoteSubtitlesReady(const QString &itemId, const QString &language,
                              const QJsonArray &subtitles);
    void remoteSubtitlesFailed(const QString &itemId, const QString &language, int httpStatus);
    void remoteSubtitleDownloaded(const QString &itemId, const QString &subtitleId);
    void remoteSubtitleDownloadFailed(const QString &itemId, const QString &subtitleId,
                                      int httpStatus);
    void remoteSubtitleNotSaved(const QString &itemId, const QString &subtitleId);
    void resumeItemsReady(const QJsonArray &items, int totalRecordCount, int channel);
    void latestItemsReady(const QJsonArray &items, int channel);
    void nextUpReady(const QJsonArray &items, int totalRecordCount, int channel);
    void seasonsReady(const QJsonArray &items, int totalRecordCount, int channel);
    void episodesReady(const QJsonArray &items, int totalRecordCount, int channel);
    void similarItemsReady(const QJsonArray &items, int totalRecordCount, int channel);
    void specialFeaturesReady(const QJsonArray &items, int channel);
    void itemCollectionsReady(const QJsonArray &items, int totalRecordCount, int channel);
    void additionalPartsReady(const QJsonArray &items, int totalRecordCount, int channel);
    void localTrailersReady(const QJsonArray &items, int channel);
    void introsReady(const QJsonArray &items, int totalRecordCount, int channel);
    // `itemId` as fetchThemeMedia was given it
    void themeMediaReady(const QString &itemId, const Kinefin::ThemeMedia &media, int channel);
    void genresReady(const QJsonArray &items, int totalRecordCount, int channel);
    void filtersReady(const QJsonObject &filters, int channel);
    void legacyFiltersReady(const QJsonObject &filters, int channel);
    // `httpStatus` is 0 for a transport error, 404 for a server without the endpoint; a 401 also expires the session. `reason` is a fixed English string
    void legacyFiltersFailed(int httpStatus, const QString &reason, int channel);
    // The recommendation categories as the server sent them (objects with `Items`, `RecommendationType`, `BaselineItemName`, `CategoryId`): the entries are not validated beyond being objects
    void movieRecommendationsReady(const QJsonArray &categories, int channel);
    void suggestionsReady(const QJsonArray &items, int totalRecordCount, int channel);
    void upcomingReady(const QJsonArray &items, int totalRecordCount, int channel);
    void studiosReady(const QJsonArray &items, int totalRecordCount, int channel);
    void personsReady(const QJsonArray &items, int totalRecordCount, int channel);
    void playlistEntriesReady(const QJsonArray &items, int totalRecordCount, int channel);
    // `playlistId` as fetchPlaylist was given it; `shares` holds {userId, canEdit} maps
    void playlistReady(const QString &playlistId, bool openAccess, const QVariantList &shares,
                       const QStringList &itemIds, int channel);
    // `shares` holds {userId, canEdit} maps
    void playlistUsersReady(const QString &playlistId, const QVariantList &shares, int channel);
    void playlistUserReady(const QString &playlistId, const QString &userId, bool canEdit,
                           int channel);
    // `users` holds {id, name} maps
    void usersReady(const QVariantList &users, int channel);
    // `createdId` is the new playlist's id for Create and empty otherwise (`playlistId` is empty for Create); `httpStatus` is 0 for a transport error, the status of the reply otherwise (so 200 for a create reply without a valid id, and for a delete that named no playlist), and 403 for a delete of a playlist the user may not delete
    void playlistWriteSucceeded(Kinefin::JellyfinClient::PlaylistOp op, const QString &playlistId,
                                const QString &createdId);
    void playlistWriteFailed(Kinefin::JellyfinClient::PlaylistOp op, const QString &playlistId,
                             int httpStatus);
    void sessionsReady(const QJsonArray &sessions, int channel);
    void syncPlayGroupsReady(const QList<Kinefin::SyncPlay::GroupInfo> &groups);
    void syncPlayGroupsFailed(int httpStatus);
    void syncPlayRequestFinished(Kinefin::SyncPlay::Route route, bool accepted, int httpStatus);
    void utcTimeReady(qint64 receptionMs, qint64 transmissionMs);
    void utcTimeFailed(int httpStatus);
    void sessionPlaystateSucceeded(const QString &sessionId, const QString &command);
    void sessionPlaystateFailed(const QString &sessionId, const QString &command, int httpStatus);
    void sessionCommandSucceeded(const QString &sessionId, const QString &name);
    void sessionCommandFailed(const QString &sessionId, const QString &name, int httpStatus);
    void sessionMessageSent(const QString &sessionId);
    void sessionMessageFailed(const QString &sessionId, int httpStatus);
    void sessionUserChanged(const QString &sessionId, const QString &userId, bool added);
    void sessionUserChangeFailed(const QString &sessionId, const QString &userId, bool added,
                                 int httpStatus);
    // `httpStatus` is 0 for a transport error; a 401 also expires the session
    void sessionPlaySucceeded(const QString &sessionId);
    void sessionPlayFailed(const QString &sessionId, int httpStatus);
    void itemFavoriteUpdated(const QString &itemId, bool favorite);
    void itemFavoriteUpdateFailed(const QString &itemId, bool favorite, int httpStatus);
    // A metadata refresh of one item: `ok` for a 204, `httpStatus` 0 for a transport error
    void itemRefreshFinished(const QString &itemId, bool ok, int httpStatus);
    // A collection created (its id and the validated name), items added to one or taken out of it, `itemIds` as the call was given them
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
    // A metadata write the server confirmed, or one it refused
    void itemUpdated(const QString &itemId);
    void itemUpdateFailed(const QString &itemId, int httpStatus);
    // Identify: the search results (name, year, provider, providerIds) or the outcome of the apply
    void remoteSearchFinished(const QString &itemId, const QVariantList &results);
    void remoteSearchFailed(const QString &itemId, int httpStatus);
    void remoteSearchApplied(const QString &itemId);
    void remoteSearchApplyFailed(const QString &itemId, int httpStatus);
    // The editor's choices of fetchMetadataEditor: the rating names and the providers, each {key, name, type}
    void metadataEditorReady(const QString &itemId, const QStringList &ratings,
                             const QVariantList &providers);
    void metadataEditorFailed(const QString &itemId, int httpStatus);
    // A split of an item's versions the server confirmed, or one it refused (0 for a transport error)
    void versionsSplit(const QString &itemId);
    void versionsSplitFailed(const QString &itemId, int httpStatus);
    // A Group Versions the server confirmed, or one it refused (0 for a transport error)
    void versionsMerged(const QStringList &itemIds);
    void versionsMergeFailed(const QStringList &itemIds, int httpStatus);
    // Edit Images, provider side: the providers (each {name, supportedImages}) and one page of their images (each {offerId, provider, thumbnailUrl, width, height, language, rating, voteCount, ratingType}); `total` is the server's count over all pages, `providers` the names it reports
    void remoteImageProvidersReady(const QString &itemId, const QVariantList &providers,
                                   int channel);
    void remoteImagesReady(const QString &itemId, const QString &type, int startIndex,
                           const QVariantList &images, int total, const QStringList &providers,
                           int channel);
    // The images an item has now, each {imageType, imageIndex, imageTag, width, height, size}
    void itemImagesReady(const QString &itemId, const QVariantList &images, int channel);
    // An image written, moved or deleted, or a refusal
    void itemImageUpdated(const QString &itemId, const QString &imageType, int index);
    void itemImageUpdateFailed(const QString &itemId, const QString &imageType, int index,
                               int httpStatus);
    // An external subtitle written or deleted, or a refusal
    void itemSubtitleUpdated(const QString &itemId);
    void itemSubtitleUpdateFailed(const QString &itemId, int httpStatus);
    void itemPlayedUpdated(const QString &itemId, bool played);
    void itemPlayedUpdateFailed(const QString &itemId, bool played, int httpStatus);
    // The saved position of an item the server confirmed, with its watched share (0 to 100)
    void itemProgressUpdated(const QString &itemId, qint64 positionTicks, double playedPercentage);
    // How many episodes of a series or a season are not watched, as the server's user data says (a write's answer or a refresh); only series and seasons carry it
    void itemUnplayedCountUpdated(const QString &itemId, int unplayedCount);

  private:
    bool requestUserData(const QStringList &itemIds, bool followSeries);
    enum class State {
        Disconnected,
        Probing,
        Ready,
        Authenticating,
        Authenticated,
        QuickStarting,
        QuickPending,
        QuickAuthenticating
    };

    void startProbe(const QUrl &endpoint, quint64 generation, int redirectCount);
    void invalidateSession();
    // The item's external subtitle streams (`MediaStreams` of `GET /Items/{id}?userId=`): how many, and their languages; nullopt when the item could not be read
    struct ExternalSubtitles {
        int count = 0;
        QStringList languages;
    };
    void countExternalSubtitles(const QString &itemId,
                                const std::function<void(std::optional<ExternalSubtitles>)> &done);
    void waitForSavedSubtitle(const QString &itemId, const QString &subtitleId, quint64 serial,
                              const ExternalSubtitles &before, const QString &language,
                              int attempt);
    void finishAuthentication(QNetworkReply *reply);
    // `/UserImage?userId=` of the signed-in user, and the outcome of a write to it
    QUrl userImageEndpoint() const;
    void finishUserImageWrite(QNetworkReply *finished);
    void exchangeQuickConnectSecret();
    void clearQuickConnectSecret();
    bool transportAllowsAuthentication() const;
    QByteArray identityAuthorization() const;
    QByteArray tokenAuthorization() const;
    void abortPending();
    void sendNextPlaybackReport();
    void sendNextSyncPlayRequest();
    void finishPlaybackReport(QNetworkReply *reply);
    void clearToken();
    void failProbe(int httpStatus, const QString &reason, bool certificateRejected = false);
    // The shared status handling of the account preference calls: true for a 200 (or a 204 when `allowNoContent`) without a transport error; otherwise false with the status and the fixed reason (`failure`, or "Authentication expired" after a 401 that also expired the session)
    bool acceptAccountReply(QNetworkReply *finished, bool allowNoContent, const QString &failure,
                            int *status, QString *reason);
    // The shared plumbing of the playlist writes: the one-per-playlist guard, the request and the outcome signals. `body` (JSON) rides only a POST
    bool sendPlaylistWrite(PlaylistOp op, const QString &playlistId, const QByteArray &method,
                           const QUrl &url, const QByteArray &body = {});
    // The request of a write whose slot is already taken
    void dispatchPlaylistWrite(PlaylistOp op, const QString &playlistId, const QByteArray &method,
                               const QUrl &url, const QByteArray &body);
    QUrl endpoint(const QString &path) const;
    QNetworkRequest requestFor(const QUrl &url, bool authenticated) const;
    // Runs `handler` when the reply ends, unless the session changed since; the reply is aborted when its body passes `maxBytes` (the response cap when 0): the requests whose bodies may be longer pass their own, and downloads of any size go through src/imagecache and src/downloads
    void attach(QNetworkReply *reply, quint64 generation,
                const std::function<void(QNetworkReply *)> &handler, qint64 maxBytes = 0);
    // The listing families: one request in flight per family; a new call of the same family aborts the pending one and arms a fresh serial so its late reply drops silently. `family` names are the fixed strings the fetchers pass
    static QString listingKey(const QString &family, int channel);
    quint64 supersedeListing(const QString &key);
    bool listingSuperseded(const QString &key, quint64 serial) const;
    // The shared response plumbing of the listing families: the status/401 handling with the fixed `listingFailed` emissions, then the envelope, bare-array or object paragraph of the endpoint. They return false (with the failure already emitted) whenever the reply is unusable; the fetcher then emits its Ready signal
    bool listingEnvelope(QNetworkReply *finished, const QString &family, int channel,
                         QJsonArray *items, int *total);
    bool listingArray(QNetworkReply *finished, const QString &family, int channel,
                      QJsonArray *items);
    bool listingObject(QNetworkReply *finished, const QString &family, int channel,
                       QJsonObject *object);
    // A 401 to a playlist sharing read: true, with the failure emitted and the session re-checked
    bool sharingReadRefused(QNetworkReply *finished, const QString &family, int channel);

    QNetworkAccessManager m_network;
    QSet<QNetworkReply *> m_pending;
    QSet<QString> m_favoritePending;
    QSet<QString> m_playedPending;
    // When this client last wrote the state of an item (ms since the epoch, by normalized id): the server echoes a write in a UserDataChanged, which a refresh must not read again
    QHash<QString, qint64> m_ownWrites;
    void noteOwnWrite(const QString &key);
    bool wroteRecently(const QString &key) const;
    QString m_refreshItemId;
    QSet<QString> m_collectionWrites;
    QString m_deletePending;
    QSet<QString> m_updatePending;
    QSet<QString> m_remoteSearchPending;
    QSet<QString> m_remoteSearchApplyPending;
    QSet<QString> m_metadataEditorPending;
    // The item of the version split or merge in flight, empty when none is
    QString m_versionWritePending;
    QSet<QString> m_imagePending;
    // The images the server offered in this session, by offer id (minted in order, so the first entry is the oldest): the only source of the URL downloadRemoteImage sends. Cleared when the session ends, the counter is not
    struct RemoteImageOffer {
        QString itemId;
        QString type;
        QString url;
    };
    QMap<quint32, RemoteImageOffer> m_remoteImageOffers;
    quint32 m_lastRemoteImageOffer = 0;
    QSet<QString> m_subtitlePending;
    QSet<QString> m_playlistPending;
    QUrl m_base;
    QString m_serverId;
    QString m_userId;
    bool m_displayMissingEpisodes = false;
    QString m_userName;
    QString m_userImageTag;
    bool m_isAdministrator = false;
    bool m_canDownload = false;
    bool m_canManageSubtitles = false;
    bool m_canTranscode = false;
    bool m_canManageCollections = false;
    bool m_canEditProfile = false;
    bool m_hasPassword = true;
    QString m_syncPlayAccess;
    QByteArray m_token;
    QByteArray m_quickConnectSecret;
    struct QueuedReport {
        PlaybackReport report;
        QByteArray body;
        int attempts = 0;
    };
    QList<QueuedReport>
        m_reportQueue; // the first one is in flight (m_reportBusy) or waits for its retry (timer active)
    bool m_reportBusy = false;
    QTimer m_reportRetryTimer;
    std::chrono::milliseconds m_reportRetryDelay{2000};
    QPointer<QNetworkReply> m_playbackReply;
    quint64 m_playbackSerial = 0;
    quint64 m_segmentsSerial = 0;
    quint64 m_subtitleSerial = 0;
    quint64 m_playbackItemSerial = 0;
    quint64 m_attachmentSerial = 0;
    quint64 m_endpointSerial = 0;
    quint64 m_measureSerial = 0;
    int m_bandwidthStepTimeoutMs = 5000;
    // The download in flight and its wait for the saved file; a newer download or another session ends it
    quint64 m_subtitleSaveSerial = 0;
    int m_subtitleSavePollMs = RemoteSubtitleSavePollMs;
    int m_subtitleSaveAttempts = RemoteSubtitleSaveAttempts;
    quint64 m_trickplayTileSerial = 0;
    quint64 m_syncPlayGroupsSerial = 0;
    quint64 m_utcTimeSerial = 0;
    QPointer<QNetworkReply> m_syncPlayGroupsReply;
    struct QueuedSyncPlayRequest {
        SyncPlay::Route route;
        QByteArray body;
    };
    // The first one is in flight while m_syncPlayBusy
    QList<QueuedSyncPlayRequest> m_syncPlayQueue;
    bool m_syncPlayBusy = false;
    QPointer<QNetworkReply> m_utcTimeReply;
    QPointer<QNetworkReply> m_subtitleReply;
    QPointer<QNetworkReply> m_attachmentReply;
    QPointer<QNetworkReply> m_endpointReply;
    QPointer<QNetworkReply> m_measureReply;
    std::shared_ptr<bool> m_measureTimedOut;
    QPointer<QNetworkReply> m_trickplayTileReply;
    QString m_deviceName;
    QString m_deviceId;
    QString m_version;
    quint64 m_generation = 0;
    State m_state = State::Disconnected;
    bool m_allowInsecureHttp = false;
    bool m_ignoreCertificateErrors = false;
    bool m_quickPollInFlight = false;
    // Flipped by the WebSocket component while an authenticated socket exists; `reportCapabilities()` carries it
    bool m_mediaControlAnnounced = false;
    bool m_verifyInFlight = false;
    bool m_quickConnectAuthorizePending = false;
    bool m_passwordResetPending = false;
    bool m_passwordChangePending = false;
    bool m_userImagePending = false;
    // A picture write ended while a session check was on its way: the check runs once more when that one lands
    bool m_reverifyRequested = false;
    // The listing families: `Items`, `Resume`, `Latest`, `NextUp`, `Seasons`, `Episodes`, `Similar`, `SpecialFeatures`, `ItemCollections`, `AdditionalParts`, `LocalTrailers`, `Intros`, `ThemeMedia`, `Genres`, `Filters`, `FiltersLegacy`, `MovieRecommendations`, `Suggestions`, `Upcoming`, `Studios`, `Persons`, `PlaylistEntries`, `Playlist`, `PlaylistUsers`, `PlaylistUser`, `Users`, `RemoteImages`, `RemoteImageProviders`, `ItemImages`, `Sessions`: the serial each accepted request holds and the reply of the one in flight (for supersede aborts)
    QHash<QString, quint64> m_listingSerials;
    QHash<QString, QPointer<QNetworkReply>> m_listingReplies;
};

} // namespace Kinefin
