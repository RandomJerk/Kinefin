// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// An in-process fake Jellyfin server and the helpers shared by the API client tests. Header-only on purpose: every test target includes it (KINEFIN_SOURCE_DIR must be defined for the fixtures)
#pragma once

#include "api/JellyfinClient.h"

#include "FakeSocketConnection.h"

#include <QDateTime>
#include <QFile>
#include <QHash>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkInterface>
#include <QPointer>
#include <QRegularExpression>
#include <QSet>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrlQuery>
#include <QtTest>

#include <algorithm>
#include <optional>

namespace {

// A valid 1x1 PNG, the body of every image route
const QByteArray kTinyPng =
    QByteArray::fromBase64("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNkYPhfDwAChwG"
                           "A60e6kgAAAABJRU5ErkJggg==");

inline QByteArray fixture(const QString &name)
{
    QFile file(QString::fromUtf8(KINEFIN_SOURCE_DIR) + QStringLiteral("/tests/fixtures/") + name
               + QStringLiteral(".json"));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

// A non-loopback IPv4 address of this machine, null when there is none: a server reached through it counts as another host
inline QHostAddress otherHostAddress()
{
    for (const QHostAddress &candidate : QNetworkInterface::allAddresses()) {
        if (candidate.protocol() == QAbstractSocket::IPv4Protocol && !candidate.isLoopback())
            return candidate;
    }
    return {};
}

class FakeJellyfin {
  public:
    FakeJellyfin()
    {
        listingFixtures.insert(QStringLiteral("Items"), QStringLiteral("items_page"));
        listingFixtures.insert(QStringLiteral("Resume"), QStringLiteral("user_items_resume"));
        listingFixtures.insert(QStringLiteral("Latest"), QStringLiteral("items_latest"));
        listingFixtures.insert(QStringLiteral("NextUp"), QStringLiteral("shows_next_up"));
        listingFixtures.insert(QStringLiteral("Seasons"), QStringLiteral("shows_seasons"));
        listingFixtures.insert(QStringLiteral("Episodes"), QStringLiteral("episodes_page"));
        listingFixtures.insert(QStringLiteral("Similar"), QStringLiteral("items_similar"));
        listingFixtures.insert(QStringLiteral("SpecialFeatures"),
                               QStringLiteral("items_special_features"));
        listingFixtures.insert(QStringLiteral("AdditionalParts"),
                               QStringLiteral("additional_parts"));
        listingFixtures.insert(QStringLiteral("LocalTrailers"), QStringLiteral("local_trailers"));
        listingFixtures.insert(QStringLiteral("ThemeMedia"), QStringLiteral("theme_media"));
        listingFixtures.insert(QStringLiteral("Genres"), QStringLiteral("genres_page"));
        listingFixtures.insert(QStringLiteral("Filters"), QStringLiteral("items_filters2"));
        listingFixtures.insert(QStringLiteral("FiltersLegacy"),
                               QStringLiteral("items_filters_legacy"));
        listingFixtures.insert(QStringLiteral("MovieRecommendations"),
                               QStringLiteral("movies_recommendations"));
        listingFixtures.insert(QStringLiteral("Suggestions"), QStringLiteral("items_page"));
        listingFixtures.insert(QStringLiteral("Upcoming"), QStringLiteral("shows_next_up"));
        listingFixtures.insert(QStringLiteral("Studios"), QStringLiteral("studios_page"));
        listingFixtures.insert(QStringLiteral("Persons"), QStringLiteral("persons_search"));
        listingFixtures.insert(QStringLiteral("Sessions"), QStringLiteral("sessions_list"));
        QObject::connect(&m_server, &QTcpServer::newConnection, &m_server, [this] {
            while (QTcpSocket *socket = m_server.nextPendingConnection()) {
                QObject::connect(socket, &QTcpSocket::readyRead, socket,
                                 [this, socket] { readRequest(socket); });
                QObject::connect(socket, &QTcpSocket::disconnected, socket, [this, socket] {
                    m_buffers.remove(socket);
                    for (qsizetype i = heldDownloads.size() - 1; i >= 0; --i) {
                        if (heldDownloads.at(i).socket == socket)
                            heldDownloads.removeAt(i);
                    }
                    // A later socket may be allocated at this address and must not inherit the WebSocket role
                    m_wsTaken.remove(socket);
                    socket->deleteLater();
                });
            }
        });
    }

    bool listen(const QHostAddress &address = QHostAddress::LocalHost)
    {
        return m_server.listen(address);
    }

    ~FakeJellyfin() { qDeleteAll(m_wsConnections); }

    QUrl url(const QString &base = QString()) const
    {
        return QUrl(QStringLiteral("http://127.0.0.1:%1%2").arg(m_server.serverPort()).arg(base));
    }

    // The login response body, with the access token substituted on later successful logins when rotation is on. With a user table, the body carries that user's token, id, name and avatar tag (the first user when `username` is empty or unknown)
    QByteArray authenticateBody(const QString &username = {}) const
    {
        auto document = QJsonDocument::fromJson(fixture(QStringLiteral("authenticate_success")));
        QJsonObject object = document.object();
        const FakeUser *found = userByName(username);
        const FakeUser *account = found ? found : (users.isEmpty() ? nullptr : &users.constFirst());
        QJsonObject policedUser = object.value(QStringLiteral("User")).toObject();
        QJsonObject policy = policedUser.value(QStringLiteral("Policy")).toObject();
        policy.insert(QStringLiteral("IsAdministrator"), administratorValue(account));
        policy.insert(QStringLiteral("EnableContentDownloading"), canDownloadValue());
        policy.insert(QStringLiteral("EnableSubtitleManagement"), canManageSubtitlesValue());
        policy.insert(QStringLiteral("EnableVideoPlaybackTranscoding"), canTranscode);
        policy.insert(QStringLiteral("EnableCollectionManagement"), canManageCollectionsValue());
        policy.insert(QStringLiteral("EnableUserPreferenceAccess"), canEditProfile);
        if (!syncPlayAccess.isEmpty())
            policy.insert(QStringLiteral("SyncPlayAccess"), syncPlayAccess);
        policedUser.insert(QStringLiteral("Policy"), policy);
        insertHasPassword(&policedUser);
        object.insert(QStringLiteral("User"), policedUser);
        if (account) {
            const FakeUser &user = *account;
            QJsonObject userObject = object.value(QStringLiteral("User")).toObject();
            userObject.insert(QStringLiteral("Id"), user.id);
            userObject.insert(QStringLiteral("Name"), user.name);
            userObject.remove(QStringLiteral("PrimaryImageTag"));
            if (!user.tag.isEmpty())
                userObject.insert(QStringLiteral("PrimaryImageTag"), user.tag);
            object.insert(QStringLiteral("User"), userObject);
            object.insert(QStringLiteral("AccessToken"), QString::fromUtf8(user.token));
        } else if (rotateSecondLoginToken && successfulLogins >= 2) {
            object.insert(QStringLiteral("AccessToken"), QString::fromUtf8(secondLoginToken));
        }
        document.setObject(object);
        return document.toJson(QJsonDocument::Compact);
    }

    // The user table: when not empty, a login names one of these (any password), /Users/Me answers by the token of the request, /Users/Public lists the visible ones and /UserImage serves the ones with a tag. Empty keeps the single fixture user
    struct FakeUser {
        QString id;
        QByteArray token;
        QString name;
        QString tag; // empty: no avatar (the field is absent and /UserImage answers 404)
        bool hidden = false;
        bool administrator = true;
    };
    QList<FakeUser> users;
    // `Policy.IsAdministrator` of the single fixture user (the login reply and /Users/Me); a user of the table has its own. `administratorRaw`, when set, replaces the value for everyone and is sent as is (an Undefined value leaves the field out)
    bool administrator = true;
    std::optional<QJsonValue> administratorRaw;
    QJsonValue administratorValue(const FakeUser *user) const
    {
        if (administratorRaw)
            return *administratorRaw;
        return user ? user->administrator : administrator;
    }
    // `Policy.EnableContentDownloading` of every user (the login reply and /Users/Me); `canDownloadRaw` replaces the value as is
    bool canDownload = true;
    std::optional<QJsonValue> canDownloadRaw;
    QJsonValue canDownloadValue() const
    {
        return canDownloadRaw ? *canDownloadRaw : QJsonValue(canDownload);
    }
    // `Policy.EnableSubtitleManagement` of every user (the login reply and /Users/Me); `canManageSubtitlesRaw` replaces the value as is
    bool canManageSubtitles = true;
    std::optional<QJsonValue> canManageSubtitlesRaw;
    QJsonValue canManageSubtitlesValue() const
    {
        return canManageSubtitlesRaw ? *canManageSubtitlesRaw : QJsonValue(canManageSubtitles);
    }
    // `Policy.EnableVideoPlaybackTranscoding` of every user: what the Quality submenu needs
    bool canTranscode = true;
    // `Policy.EnableCollectionManagement` of every user (the login reply and /Users/Me); `canManageCollectionsRaw` replaces the value as is
    bool canManageCollections = true;
    std::optional<QJsonValue> canManageCollectionsRaw;
    QJsonValue canManageCollectionsValue() const
    {
        return canManageCollectionsRaw ? *canManageCollectionsRaw
                                       : QJsonValue(canManageCollections);
    }
    // `Policy.EnableUserPreferenceAccess` of every user (the login reply and /Users/Me)
    bool canEditProfile = true;
    // `HasConfiguredPassword` of every user (the login reply and /Users/Me); `hasPasswordRaw` replaces the value as is (an Undefined value leaves the field out)
    bool hasPassword = true;
    std::optional<QJsonValue> hasPasswordRaw;
    void insertHasPassword(QJsonObject *user) const
    {
        const QJsonValue value = hasPasswordRaw ? *hasPasswordRaw : QJsonValue(hasPassword);
        if (value.isUndefined())
            user->remove(QStringLiteral("HasConfiguredPassword"));
        else
            user->insert(QStringLiteral("HasConfiguredPassword"), value);
    }
    // `Policy.SyncPlayAccess` of every user (the login reply and /Users/Me); empty leaves the field out
    QString syncPlayAccess;
    QJsonObject policyOf(const FakeUser *user) const
    {
        QJsonObject policy{
            {QStringLiteral("IsAdministrator"), administratorValue(user)},
            {QStringLiteral("EnableContentDownloading"), canDownloadValue()},
            {QStringLiteral("EnableSubtitleManagement"), canManageSubtitlesValue()},
            {QStringLiteral("EnableVideoPlaybackTranscoding"), canTranscode},
            {QStringLiteral("EnableCollectionManagement"), canManageCollectionsValue()},
            {QStringLiteral("EnableUserPreferenceAccess"), canEditProfile}};
        if (!syncPlayAccess.isEmpty())
            policy.insert(QStringLiteral("SyncPlayAccess"), syncPlayAccess);
        return policy;
    }
    // Tokens /Users/Me answers 401 to (the per-user deny switch)
    QSet<QByteArray> deniedUsersMeTokens;
    const FakeUser *userByName(const QString &name) const
    {
        for (const FakeUser &user : users) {
            if (user.name == name)
                return &user;
        }
        return nullptr;
    }
    const FakeUser *userByToken(const QByteArray &token) const
    {
        for (const FakeUser &user : users) {
            if (user.token == token)
                return &user;
        }
        return nullptr;
    }
    // /Users/Public: a status or a raw body replaces the generated list
    int publicUsersRequests = 0;
    QByteArray lastPublicUsersAuth;
    int publicUsersStatus = 200;
    QByteArray publicUsersRawBody;
    // /UserImage
    int userImageRequests = 0;
    QByteArray lastUserImageRoute;
    QByteArray lastUserImageAuth;
    // POST and DELETE /UserImage: 401 without the session token; a POST reads its body as base64 like 12.4 and answers 400 to one that does not decode strictly, decodes to nothing or is not of an image/* type. A write that gets `userImageWriteStatus` 204 gives the token's user of the table a new avatar tag (a POST) or takes it away (a DELETE), the fixture user through `userImageTag`, which /Users/Me reports. Every write is logged as "METHOD route|content type", every accepted POST body decoded
    int userImageWriteStatus = 204;
    QString userImageTag;
    QList<QByteArray> userImageWrites;
    QList<QByteArray> userImageUploadBodies;
    int userImageSerial = 0;

    int publicInfoRequests = 0;
    // TLS ClientHellos received on the plain port: a real HTTP server closes on them, and so does this one
    int tlsAttempts = 0;
    QByteArray lastPublicInfoAuth;
    bool invalidIdentity = false;
    bool denyLogin = false;
    bool denyViews = false;
    bool redirectPublicOffHost = false;
    bool relocatePublicOnSameHost = false;
    // GET /System/Info/Public gets no answer, so a test of the server stays under way until the client gives up
    bool holdPublicInfo = false;
    // When above 0, GET /System/Info/Public answers the headers of a 100 MB body and then streams it, `publicInfoStreamChunk` bytes every `publicInfoStreamEveryMs` ms (`publicInfoStreamed` counts what was sent), until the client closes the connection: a server that streams or drips without end
    int publicInfoStreamChunk = 0;
    int publicInfoStreamEveryMs = 100;
    qint64 publicInfoStreamed = 0;
    bool redirectViewsOffHost = false;
    bool holdViews = false;
    // A body to answer /UserViews with instead of the fixture
    QByteArray viewsRawBody;
    // Also what GET /QuickConnect/Enabled answers (`false`), unless a status (other than 200) or a raw body replaces it; `holdQuickConnectEnabled` keeps the answer back until releaseHeld()
    bool disableQuickConnect = false;
    int quickConnectEnabledStatus = 200;
    QByteArray quickConnectEnabledRawBody;
    bool holdQuickConnectEnabled = false;
    int quickEnabledRequests = 0;
    QByteArray lastQuickEnabledAuth;
    // POST /QuickConnect/Authorize: 401 without the session token or with `disableQuickConnect` (as 12.4 answers then), else this status, with the bare `true` of 12.4 for a 200 unless a raw body replaces it; every route is logged, query included
    int quickConnectAuthorizeStatus = 200;
    QByteArray quickConnectAuthorizeRawBody;
    QList<QByteArray> quickConnectAuthorizeRoutes;
    // POST /Users/ForgotPassword answers the forgot_password_pin fixture (a status other than 200 or a raw body replaces it); POST /Users/ForgotPassword/Pin answers forgot_password_redeemed when the body's `Pin` is `resetPin`, else 404 (a raw body replaces the success). Bodies and Authorization headers are logged in order
    int forgotPasswordStatus = 200;
    QByteArray forgotPasswordRawBody;
    QString resetPin = QStringLiteral("1A-2B-3C-4D");
    QByteArray resetPinRawBody;
    QList<QByteArray> forgotPasswordBodies;
    QList<QByteArray> resetPinBodies;
    QByteArray lastPasswordResetAuth;
    // POST /Users/Password: 401 without the session token, else this status, and a 204 sets `hasPassword` from `NewPw`; every request is logged as route, then body
    int passwordChangeStatus = 204;
    QList<QPair<QByteArray, QByteArray>> passwordChanges;
    bool invalidQuickConnectCode = false;
    bool rejectQuickConnectStatus = false;
    bool mismatchQuickConnectSecret = false;
    bool approveQuickConnect = false;
    bool denyQuickConnectExchange = false;
    bool holdQuickConnectPoll = false;
    int quickInitiationRequests = 0;
    int quickStatusRequests = 0;
    int quickExchangeRequests = 0;
    QByteArray lastQuickExchangeBody;
    QByteArray lastQuickExchangeAuth;
    QByteArray lastQuickPollAuth;
    QString lastQuickPollSecret;
    int viewRequests = 0;
    // Images: GET .../Images/... answers a 1x1 PNG, or imageStatus, or a redirect off the host
    int imageRequests = 0;
    int imageStatus = 200;
    bool redirectImages = false;
    QByteArray imageBody; // overrides the PNG when not empty
    // An image of its own for one item: keyed "<item id>/<image type>" (Primary, Backdrop, Thumb), then by "<item id>", and "user" for the avatars; the documentation screenshots use it
    QHash<QString, QByteArray> imageBodies;
    QByteArray lastImageRoute;
    // Every image route asked for, in order
    QList<QByteArray> imageRoutes;
    QByteArray lastImageAuth;
    QByteArray lastImageCookie;
    // GET /Items/{id}/Download: a deterministic body per id, Range/If-Range honoured unless a knob says otherwise
    int downloadRequests = 0;
    QByteArray lastDownloadRoute;
    QByteArray lastDownloadAuth;
    QByteArray lastDownloadRange;
    QByteArray lastDownloadIfRange;
    int downloadStatus = 0;
    bool redirectDownload = false;
    bool holdDownload = false;
    bool downloadIgnoreRange = false;
    QByteArray downloadBody;
    // The HTTP ETag header, independent of the item's own MediaSources ETag; empty sends none, and Last-Modified then serves as the validator
    QByteArray downloadEtag = QByteArrayLiteral("\"etag-1\"");
    QByteArray downloadLastModified;
    // Answers 206 even without a Range header (from byte 0)
    bool downloadForce206 = false;
    // GET /Videos/{id}/stream...: a renderer's range probe answers 206 with one byte, or `streamStatus` when set, any other request `streamBody` (one byte when empty), and none at all while `holdStreams`; the requests and their Authorization headers are logged
    int streamStatus = 0;
    bool holdStreams = false;
    QByteArray streamBody;
    QList<QByteArray> streamRoutes;
    QList<QByteArray> streamAuthorizations;
    // GET /Audio/{id}/stream...: `audioStreamBody` (silentWav(120) when empty); the requests and their Authorization headers are logged
    QByteArray audioStreamBody;
    QList<QByteArray> audioStreamRoutes;
    QList<QByteArray> audioStreamAuthorizations;
    // Shifts the start of every 206 by this many bytes and says so in Content-Range
    qint64 downloadStartShift = 0;
    // The totals of the next 206 Content-Range headers, one per request, instead of the real size
    QList<qint64> downloadClaimedTotals;
    // Sends no Content-Length, so the body ends with the connection
    bool downloadOmitLength = false;
    // Remote subtitle search/download through the server plugin
    QByteArray remoteSubtitleSearchBody = "[]";
    int remoteSubtitleSearchStatus = 0;
    int remoteSubtitleDownloadStatus = 204;
    QList<QByteArray> remoteSubtitleSearches;
    QList<QByteArray> remoteSubtitleDownloads;
    // The item's external subtitle streams as `fields=MediaStreams` lists them; -1 serves no such route (the item cannot be read). A 2xx download adds one, unless the server could not save it, and only after that many reads, as 12.4's queued refresh does
    int externalSubtitleStreams = -1;
    bool remoteSubtitleSaves = true;
    int remoteSubtitleVisibleAfterReads = 0;
    int mediaStreamsReads = 0;
    QByteArray mediaStreamsRoute; // the request line's target of the last of those reads
    struct HeldDownload {
        QTcpSocket *socket = nullptr;
        int status = 0;
        QByteArray body;
        QByteArray extra;
    };
    QList<HeldDownload> heldDownloads;
    QByteArray downloadBodyFor(const QByteArray &id) const
    {
        if (!downloadBody.isEmpty())
            return downloadBody;
        QByteArray body(64 * 1024, '\0');
        for (qsizetype i = 0; i < body.size(); ++i)
            body[i] = id.at(i % id.size());
        return body;
    }
    void releaseDownloads()
    {
        const QList<HeldDownload> held = heldDownloads;
        heldDownloads.clear();
        for (const HeldDownload &entry : held)
            respondBytes(entry.socket, entry.status, entry.body, entry.extra);
    }
    // Every plain HTTP request that was parsed, whatever the route (a refused image request must leave this at 0)
    int requestCount = 0;
    QByteArray lastViewsAuth;
    QByteArray lastViewsRoute;
    QByteArray lastLoginAuth;
    QByteArray lastLoginBody;
    // PlaybackInfo: the fixture to answer with, or a status / raw body override
    QString playbackInfoFixture = QStringLiteral("playbackinfo_direct");
    int playbackInfoStatus = 0;
    QByteArray playbackInfoRawBody;
    bool holdPlaybackInfo = false;
    bool redirectPlaybackInfo = false;
    int playbackInfoRequests = 0;
    QByteArray lastPlaybackInfoRoute;
    QByteArray lastPlaybackInfoAuth;
    QByteArray lastPlaybackInfoBody;
    QByteArray lastPlaybackInfoContentType;
    // Optional player endpoints, with controllable failure and redirect responses.
    int mediaSegmentsRequests = 0;
    int mediaSegmentsStatus = 200;
    QByteArray mediaSegmentsBody = "{\"Items\":[]}";
    QByteArray mediaSegmentsAuth;
    int subtitleDownloadRequests = 0;
    QByteArray subtitleDownloadAuth;
    QByteArray subtitleDownloadBody = "1\n00:00:00,000 --> 00:00:01,000\nHello\n";
    int subtitleDownloadStatus = 200;
    bool redirectSubtitleDownload = false;
    // The request line's target of every subtitle download
    QList<QByteArray> subtitleDownloadRoutes;
    // Holds the subtitle downloads until releaseSubtitleDownloads()
    bool holdSubtitleDownload = false;
    qsizetype heldSubtitleCount() const { return m_heldSubtitles.size(); }
    void releaseSubtitleDownloads()
    {
        const auto held = m_heldSubtitles;
        m_heldSubtitles.clear();
        for (const QPointer<QTcpSocket> &socket : held) {
            if (socket)
                respondSubtitleDownload(socket);
        }
    }
    // GET /Videos/{id}/{sourceId}/Attachments/{index}: 401 without the session token, else the body of that index from `attachmentBodies` (404 without one), `attachmentStatus` when non-zero, a 302 off-host with `redirectAttachments`, nothing until releaseAttachments() while `holdAttachments`; every route and its Authorization header are logged
    QHash<int, QByteArray> attachmentBodies;
    int attachmentStatus = 0;
    bool redirectAttachments = false;
    bool holdAttachments = false;
    QList<QByteArray> attachmentRoutes;
    QList<QByteArray> attachmentAuthorizations;
    qsizetype heldAttachmentCount() const { return m_heldAttachments.size(); }
    void releaseAttachments()
    {
        const auto held = m_heldAttachments;
        m_heldAttachments.clear();
        for (const auto &[socket, route] : held) {
            if (socket)
                respondAttachment(socket, route);
        }
    }
    int trickplayMetadataRequests = 0;
    // The request line's target of the last playback item request
    QByteArray trickplayMetadataRoute;
    QByteArray trickplayMetadataBody = "{\"Trickplay\":{}}";
    int trickplayMetadataStatus = 200;
    int trickplayTileRequests = 0;
    QByteArray trickplayTileAuth;
    QByteArray trickplayTileBody = QByteArray::fromHex("ffd8ffe00010ffd9");
    int trickplayTileStatus = 200;
    // The bandwidth test: both routes answer 401 without the session token; GET /System/Endpoint answers `IsLocal` and `IsInNetwork` (in the network, as a real server counts the loopback) unless a status (non-zero) or a raw body replaces it; GET /Playback/BitrateTest?size= answers `size` bytes plus `bitrateTestExtra` (the server's pooled buffer can be longer), 400 for a size out of 1 to 100,000,000, `bitrateTestStatus` when non-zero, nothing while `holdBitrateTest`, and the headers with only `bitrateTestStallAfter` bytes of the body when it is not negative. Every route of both is logged with its Authorization header
    bool endpointInNetwork = true;
    int endpointStatus = 0;
    QByteArray endpointRawBody;
    // GET /System/Endpoint gets no answer (with the session token), so the bandwidth test stays on its first step
    bool holdEndpoint = false;
    QList<QByteArray> endpointRoutes;
    QList<QByteArray> endpointAuthorizations;
    int bitrateTestStatus = 0;
    int bitrateTestExtra = 0;
    bool holdBitrateTest = false;
    int bitrateTestStallAfter = -1;
    QList<QByteArray> bitrateTestRoutes;
    QList<QByteArray> bitrateTestAuthorizations;
    // Playback reports: an ordered log of what arrived, a status for all of them, an optional different status for the first Stopped, and a hold that keeps the answers back until releaseHeld()
    struct ReportLog {
        QByteArray route;
        QByteArray body;
        QByteArray auth;
        QByteArray contentType;
    };
    QList<ReportLog> reportLog;
    int reportStatus = 204;
    // Remote playstate commands, `POST /Sessions/{id}/Playing/<Command>` (Seek with its query): the full route and the Authorization header of each
    QList<QByteArray> remoteCommandRoutes;
    QList<QByteArray> remoteCommandAuthorizations;
    int remoteCommandStatus = 204;
    bool redirectRemoteCommands = false;
    bool holdRemoteCommands = false;
    // `POST /Sessions/{id}/Command`, a general command for another session: the route, the body and the Authorization header of each, answered sessionCommandStatus
    QList<QByteArray> sessionCommandRoutes;
    QList<QByteArray> sessionCommandBodies;
    QList<QByteArray> sessionCommandAuthorizations;
    int sessionCommandStatus = 204;
    // `POST /Sessions/{id}/Message`, a text for another session's screen: the route and the body of each, answered sessionMessageStatus
    QList<QByteArray> sessionMessageRoutes;
    QList<QByteArray> sessionMessageBodies;
    int sessionMessageStatus = 204;
    // `POST` and `DELETE /Sessions/{id}/User/{userId}`, a user who watches along: "<method> <route>" of each, answered sessionUserStatus
    QList<QByteArray> sessionUserRequests;
    int sessionUserStatus = 204;
    // `POST /Sessions/{id}/Playing?playCommand=...`, an item started on another session: the full route with its query and the Authorization header of each, answered sessionPlayStatus
    QList<QByteArray> sessionPlayRoutes;
    QList<QByteArray> sessionPlayAuthorizations;
    int sessionPlayStatus = 204;
    // SyncPlay: `GET /SyncPlay/List` answers syncPlayListStatus with syncPlayListBody (the syncplay_group_list fixture when empty), `GET /GetUtcTime` utcTimeStatus with utcTimeBody (the get_utc_time fixture when empty); every `POST /SyncPlay/<route>` is recorded and answers syncPlayStatus, New with the syncplay_group fixture when that is 200
    int syncPlayListStatus = 200;
    QByteArray syncPlayListBody;
    int syncPlayListRequests = 0;
    int utcTimeStatus = 200;
    QByteArray utcTimeBody;
    int utcTimeRequests = 0;
    // `GET /GetUtcTime` answers with the current time (for tests that time commands)
    bool utcTimeNow = false;
    int syncPlayStatus = 204;
    // SyncPlay posts are answered on releaseHeld() (with reportStatus)
    bool holdSyncPlay = false;
    struct SyncPlayRequest {
        QString route;
        QJsonObject body;
        QByteArray authorization;
        QByteArray contentType;
    };
    QList<SyncPlayRequest> syncPlayRequests;
    struct FavoriteWrite {
        QByteArray method;
        QByteArray route;
        QByteArray authorization;
    };
    QList<FavoriteWrite> favoriteWrites;
    int favoriteWriteStatus = 200;
    QByteArray favoriteWriteRawBody;
    bool holdFavoriteWrites = false;
    bool redirectFavoriteWrites = false;
    struct PlayedWrite {
        QByteArray method;
        QByteArray route;
        QByteArray authorization;
    };
    QList<PlayedWrite> playedWrites;
    int playedWriteStatus = 200;
    QByteArray playedWriteRawBody;
    bool holdPlayedWrites = false;
    bool redirectPlayedWrites = false;
    // POST /UserItems/{id}/UserData (the Undo of Mark as Watched): the route and the JSON body of each, answered with the user data it sets, or `playedWriteStatus`
    struct UserDataWrite {
        QByteArray route;
        QJsonObject body;
    };
    QList<UserDataWrite> userDataWrites;
    // Answered instead of the user data the write sets, when not empty
    QByteArray userDataRawBody;
    int firstStoppedStatus = 0;
    int stoppedRequests = 0;
    bool holdReports = false;
    bool redirectReports = false;
    int capabilitiesRequests = 0;
    QByteArray lastCapabilitiesBody;
    QByteArray lastCapabilitiesAuth;
    // POST /Sessions/Logout: the Authorization of every request in arrival order, answered 204 (401 without the token of a session) and never revoking it, since the fake reissues fixed tokens; `holdLogout` leaves them unanswered, as a server that does not answer
    QList<QByteArray> logoutAuthorizations;
    bool holdLogout = false;
    // WebSocket upgrade: the attempt is recorded at the header boundary before any accept decision, so tests assert the handshake itself (`Token` only, never `api_key` or a query)
    int upgradeAttempts = 0;
    QString lastSocketRoute;
    QByteArray lastSocketAuth;
    // Everything after the '?' of the upgrade request line; must stay empty
    QString lastSocketQuery;
    // 0 accepts the 101; otherwise the upgrade is answered with this status as plain HTTP
    int socketUpgradeStatus = 0;
    // Keep the TCP connection open but answer nothing: the client-side connect timeout shape
    bool holdSocketUpgrade = false;
    // Login tokens: the fixture one on the first success, a different one on later successes
    bool rotateSecondLoginToken = false;
    QByteArray secondLoginToken = "f7f7f7f7f7f7f7f7f7f7f7f7f7f7f7f7";
    int successfulLogins = 0;
    // GET /Users/Me (the session re-verification): counts and identity, with a deny switch
    int usersMeRequests = 0;
    QByteArray lastUsersMeAuth;
    bool denyUsersMe = false;
    // GET /Users/Me: a status (non-zero) or a raw body replaces the generated user, after the deny switches
    int usersMeStatus = 0;
    QByteArray usersMeRawBody;
    // GET /Users/Me is answered as it would be at once (the deny switches, a status, a raw body or the user as it is when the request arrives), but only on releaseHeld()
    bool holdUsersMe = false;
    // The account preference routes: POST /Users/Configuration, GET /Localization/Cultures and GET /DisplayPreferences/usersettings. Every request to them is logged; `holdAccount` keeps the answers back until releaseHeld(); a status (non-zero) or a raw body replaces the default answer of a route
    struct AccountCall {
        QByteArray method;
        QByteArray route;
        QByteArray auth;
        QByteArray contentType;
        QByteArray body;
    };
    QList<AccountCall> accountCalls;
    bool holdAccount = false;
    int userConfigurationStatus = 204;
    int culturesStatus = 0;
    QByteArray culturesRawBody;
    int displayPreferencesStatus = 0;
    QByteArray displayPreferencesRawBody;
    // Called before GET /Users/Me is answered (so a test can change usersMeRawBody per request) and with the body of a POST /Users/Configuration before its answer (so a test can store it, or end the session in the middle of the write)
    std::function<void()> onUsersMe;
    std::function<void(const QByteArray &)> onUserConfigurationPost;
    // Every plain HTTP request in arrival order, method and route (the whole-client check that a route is never written to)
    QList<QPair<QByteArray, QByteArray>> requestLog;

    // The listing routes (fetchItems and family). `holdFirstListings` holds that many next listing replies suppressed until releaseHeld(), `holdListings` holds every one of them, `denyListings` answers 401, `redirectListings` answers 302 off-host. The family (a key of the two last* hashes) is classified from the route fragment, so a test can assert the exact query the client sent. Fixture bodies come from `listingFixtures` (the ctor fills the defaults; a test may override a family)
    int holdFirstListings = 0;
    bool holdListings = false;
    // Families whose requests are held like holdListings does, the others are answered
    QSet<QString> heldFamilies;
    bool denyListings = false;
    bool redirectListings = false;
    QHash<QString, QString> listingFixtures;
    // Raw body per family, overriding the fixture when set (like playbackInfoRawBody)
    QHash<QString, QByteArray> listingRawBody;
    int listingRequests = 0;
    // Status per family answered instead of the body (a 5xx for a failing page)
    QHash<QString, int> listingStatus;
    // When >= 0 the Items family is generated from startIndex/limit: `generatedItemTotal` is the TotalRecordCount, `generatedAvailable` (when >= 0) the rows that really exist, so a page past it comes back short; ids, names and image tags follow the row index
    int generatedItemTotal = -1;
    int generatedAvailable = -1;
    // When >= 0 the Resume family is generated from startIndex/limit like the Items family: this is the TotalRecordCount
    int generatedResumeTotal = -1;
    // When >= 0 the Episodes family is generated from startIndex/limit, like generatedItemTotal does for Items: this is the TotalRecordCount
    int generatedEpisodeTotal = -1;
    QList<QByteArray> itemsRoutes;       // every Items request in arrival order
    QList<QByteArray> refreshRequests;   // every POST /Items/{id}/Refresh route in arrival order
    QList<QByteArray> collectionCreates; // every POST /Collections body in arrival order
    QList<QByteArray> collectionAdds; // every POST /Collections/{id}/Items route in arrival order
    QList<QByteArray>
        collectionRemoves; // every DELETE /Collections/{id}/Items route in arrival order
    QSet<QString>
        deletableMedia; // ids whose GET /Items/{id} answers its itemsById entry and whose DELETE answers 204
    QList<QByteArray> mediaDeletes; // every DELETE /Items/{id} of a deletable media item
    QList<QByteArray> itemUpdates;  // every POST /Items/{id} metadata body in arrival order
    QList<QByteArray>
        remoteSearchBodies; // every POST /Items/RemoteSearch/{type} body (Movie, Series, BoxSet, Person)
    QList<QByteArray> remoteSearchRoutes;  // and its route
    QList<QByteArray> remoteSearchApplies; // every POST /Items/RemoteSearch/Apply/{id} body
    QList<QByteArray> imageUploads;        // route, content type and size of every image POST
    QList<QByteArray> imageDeletes;        // every image DELETE route
    QList<QByteArray> subtitleUploads;     // every POST /Videos/{id}/Subtitles body
    QList<QByteArray> subtitleDeletes;     // every DELETE /Videos/{id}/Subtitles/{index} route
    // The decoded body of every image POST the fake accepts: like 12.4 it reads the body as base64, and answers 400 to one that does not decode strictly, decodes to nothing or is not of an image/* type
    QList<QByteArray> imageUploadBodies;
    // The read of an item before a metadata update (`GET /Items/{id}?userId=` without `fields`), by lower-case id without dashes: the JSON object answered for it; every such route is logged, and `editableItemStatus` (non-zero) replaces the answer
    QHash<QString, QByteArray> editableItems;
    QList<QByteArray> editableItemReads;
    int editableItemStatus = 0;
    // Provider images: GET /Items/{id}/RemoteImages/Providers and GET /Items/{id}/RemoteImages answer their status with the remote_image_providers and remote_images fixtures unless a test sets a body, POST .../RemoteImages/Download answers its status; each request is logged with its query, `holdRemoteImages` keeps the two GET answers back until releaseHeld()
    int remoteImageProvidersStatus = 200;
    int remoteImagesStatus = 200;
    int remoteImageDownloadStatus = 204;
    QByteArray remoteImageProvidersBody;
    QByteArray remoteImagesBody;
    bool holdRemoteImages = false;
    QList<QByteArray> remoteImageProviderRoutes; // every providers route
    QList<QByteArray> remoteImageRoutes;         // every images route, query included
    QList<QByteArray> remoteImageDownloads;      // every download route, query included
    // The images of an item: GET /Items/{id}/Images answers its status with the item_images fixture unless a test sets a body, `holdItemImages` keeps the answer back until releaseHeld(); POST .../Images/{type}/{index}/Index answers imageWriteStatus and is logged (query included) instead of counting as an upload
    int itemImagesStatus = 200;
    QByteArray itemImagesBody;
    bool holdItemImages = false;
    QList<QByteArray> itemImageRoutes; // every image list route
    QList<QByteArray> imageMoves;      // every image move route, query included
    // The status of the newer write routes, a success unless a test says otherwise
    int imageWriteStatus = 204;
    int subtitleWriteStatus = 204;
    int refreshStatus = 204;
    int itemUpdateStatus = 204;
    int collectionCreateStatus = 200;
    int collectionAddStatus = 204;
    int collectionRemoveStatus = 204;
    // A create or an add to a collection is logged but left unanswered until releaseHeld(), which answers it with `reportStatus`
    bool holdCollectionWrites = false;
    int remoteSearchStatus = 200;
    int remoteSearchApplyStatus = 204;
    // When set, a remote search answers the headers of a 100 MB body and then streams it, 256 kB every 150 ms (`remoteSearchStreamed` counts what was sent), until the client closes the connection: a server that streams without end
    bool remoteSearchStreams = false;
    qint64 remoteSearchStreamed = 0;
    QByteArray remoteSearchResults = // the answer of a remote search unless a test overrides it
        QByteArrayLiteral("[{\"Name\":\"Arcturus\",\"ProductionYear\":2012,"
                          "\"SearchProviderName\":\"TMDB\",\"ProviderIds\":{\"Tmdb\":\"123\"}}]");
    // DELETE /Videos/{id}/AlternateSources (Split Versions) and POST /Videos/MergeVersions?ids= (Group Versions) answer `versionWriteStatus`; each is logged as "METHOD route"
    int versionWriteStatus = 204;
    QList<QByteArray> versionWrites;
    // GET /Items/{id}/MetadataEditor answers its status with the metadata_editor fixture unless a test sets a body; every route is logged
    int metadataEditorStatus = 200;
    QByteArray metadataEditorBody;
    QList<QByteArray> metadataEditorRequests;
    // A test's own answer to an Items request, from its route: a status of 0 passes to the other answers
    std::function<std::pair<int, QByteArray>(const QByteArray &route)> itemsResponder;
    // Items by lower-case id, each a JSON object: when not empty, an Items request with `ids=` answers the entries it finds (an empty envelope when none), whatever the listing fixture says
    QHash<QString, QByteArray> itemsById;
    // A search answers by the one type it asks for: `includeItemTypes` value -> fixture name. Only a request with a searchTerm is answered this way
    QHash<QString, QString> itemsByType;
    // The credits of a person answer by the `includeItemTypes` a request with `personIds` asks for ("Movie,Series", "Episode"): the items it lists, sliced by startIndex and limit, with the whole list as TotalRecordCount. Any person id gets them
    QHash<QString, QJsonArray> personItems;
    // A genre rail answers by the one genre id it asks for: `genreIds` value -> fixture name. Only a request with a genreIds is answered this way
    QHash<QString, QString> itemsByGenre;
    // When >= 0 the Genres family is generated from startIndex/limit: this is the TotalRecordCount
    int generatedGenreTotal = -1;
    // An ids= answer in the reverse of the order asked: the server does not promise to keep it
    bool reverseIdsAnswer = false;
    // The first this many generated episodes are played
    int generatedEpisodesPlayed = 0;
    QHash<QString, QByteArray> lastListingRoute;     // family -> "path?query"
    QHash<QString, QList<QByteArray>> listingRoutes; // family -> every route in arrival order
    QHash<QString, QByteArray> lastListingAuth;      // family -> the Authorization header

    // The playlist routes over an in-memory store, answering as the 12.4 server did (every one answers 401 to an Authorization without the token of the session): create answers 200 `{Id}`; entries carry a `PlaylistItemId` and the copies of one item share it, so removing it removes every copy; a move names the entry, an unknown entry is a silent 204 and an index past the end answers 500; removing an unknown entry is a silent 204; rename and delete answer 204. `GET /Playlists/{id}` answers `OpenAccess`, `Shares` and the `ItemIds` of the entries, and 404 to a user who neither owns the playlist nor has it shared, unless it is open to all. A write for an unknown playlist answers 404, a create without a name 400, and a rename, `IsPublic`, add, remove or move by a user who neither owns the playlist nor has a CanEdit share 403. `GET /Items/{id}` answers the item's `Type` (a playlist, with its `CanDelete`, or an entry of `typedItems`), 404 otherwise
    struct FakePlaylistEntry {
        QString entryId;
        QString itemId;
    };
    struct FakePlaylistShare {
        QString userId;
        bool canEdit = false;
    };
    struct FakePlaylist {
        QString id;
        QString name;
        QList<FakePlaylistEntry> entries;
        bool openAccess = false;
        // Empty: the user who asks (a seeded playlist); a create sets the `UserId` it posted
        QString ownerId{};
        QList<FakePlaylistShare> shares{};
    };
    struct PlaylistRequest {
        QByteArray method;
        QByteArray route;
        QByteArray body;
        QByteArray authorization;
        QByteArray contentType;
    };
    QList<FakePlaylist> playlists;
    // Every request to a /Playlists route, and every DELETE /Items/{id}, in arrival order
    QList<PlaylistRequest> playlistRequests;
    // Not 0: every write (not the entries read) answers with this status and leaves the store alone
    int playlistWriteStatus = 0;
    // Writes are applied on arrival but answered on releasePlaylistWrites()
    bool holdPlaylistWrites = false;
    // When not empty, the body of the 200 a create answers instead of `{Id}` (the playlist is still created)
    QByteArray playlistCreateRawBody;
    // Not playlists: item id -> Type, answered by GET /Items/{id} (a DELETE of one still answers 404)
    QHash<QString, QString> typedItems;
    // GET /Items/{id}: a non-zero status, or a non-empty raw body, replaces the answer
    int playlistItemStatus = 0;
    // The `CanDelete` GET /Items/{id} answers for a playlist (a media delete reads its own item too)
    bool playlistsDeletable = true;
    QByteArray playlistItemRawBody;
    // Writes are applied, then the connection is closed with no answer (a transport error for the client)
    bool dropPlaylistWrites = false;
    qsizetype heldPlaylistCount() const { return m_heldPlaylistWrites.size(); }
    // Not 0: every read of a known playlist (`GET /Playlists/{id}` and its entries `GET /Playlists/{id}/Items`) answers with this status
    int playlistEntriesStatus = 0;
    // Not 0: the paged entries read of a known playlist (`GET /Playlists/{id}/Items`) answers with this status, the read of the playlist itself is not touched
    int playlistPageStatus = 0;
    // Not 0: the `TotalRecordCount` of the paged entries read, in place of the number of entries the store holds (a count past the bound an add reads, or one the server does not keep)
    int playlistPagesTotal = 0;
    // Not negative: the read of the playlist itself (`GET /Playlists/{id}`) sends its headers and this many bytes of its body, then goes silent with the connection open (a stalled read)
    qint64 playlistReadStallAfter = -1;
    // Reads of a known playlist (the playlist and its entries) are answered on releasePlaylistEntries()
    bool holdPlaylistEntries = false;
    // When not empty, the body of the 200 `GET /Playlists/{id}` answers for a playlist the user may view
    QByteArray playlistRawBody;
    // Not 0: the sharing reads of a known playlist (`GET /Playlists/{id}/Users` and `.../Users/{userId}`) answer with this status
    int playlistUsersStatus = 0;
    // When not empty, the body of the 200 `GET /Playlists/{id}/Users/{userId}` answers for a share that exists
    QByteArray playlistUserRawBody;
    // The sharing reads are answered one at a time, oldest first, on releaseFirstPlaylistShareRead()
    bool holdPlaylistShareReads = false;
    qsizetype heldPlaylistShareReadCount() const { return m_heldPlaylistShareReads.size(); }
    void releaseFirstPlaylistShareRead()
    {
        if (m_heldPlaylistShareReads.isEmpty())
            return;
        const HeldPlaylistWrite read = m_heldPlaylistShareReads.takeFirst();
        if (read.socket)
            respond(read.socket, read.status, read.body);
    }
    // The users of the server, `GET /Users?isDisabled=false`: the users_list fixture unless a test sets a body, or the status when it is not 200; every route is logged with its query
    int usersListStatus = 200;
    QByteArray usersListRawBody;
    // Sent as the Content-Encoding of the users listing when not empty (the body is then the test's own compressed bytes)
    QByteArray usersListContentEncoding;
    QList<QByteArray> usersListRoutes;
    qsizetype heldPlaylistEntriesCount() const { return m_heldPlaylistEntries.size(); }

    void releasePlaylistEntries()
    {
        const auto held = m_heldPlaylistEntries;
        m_heldPlaylistEntries.clear();
        for (const auto &read : held) {
            if (read.socket)
                respond(read.socket, read.status, read.body);
        }
    }

    void releasePlaylistWrites()
    {
        const auto held = m_heldPlaylistWrites;
        m_heldPlaylistWrites.clear();
        for (const auto &write : held) {
            if (write.socket)
                respond(write.socket, write.status, write.body);
        }
    }

    // A playlist made without a request: its id
    QString seedPlaylist(const QString &name, const QStringList &itemIds)
    {
        FakePlaylist playlist{newFakeId(QLatin1Char('b')), name, {}};
        appendPlaylistItems(&playlist, itemIds);
        playlists.append(playlist);
        return playlist.id;
    }

    FakePlaylist *playlistById(const QString &id)
    {
        for (FakePlaylist &playlist : playlists) {
            if (playlist.id.compare(id, Qt::CaseInsensitive) == 0)
                return &playlist;
        }
        return nullptr;
    }

    // The entry id of an item in a playlist, empty when it is not there
    QString entryIdOf(const QString &playlistId, const QString &itemId)
    {
        if (const FakePlaylist *playlist = playlistById(playlistId)) {
            for (const FakePlaylistEntry &entry : playlist->entries) {
                if (entry.itemId == itemId)
                    return entry.entryId;
            }
        }
        return {};
    }

    // The item ids of a playlist in order
    QStringList playlistItemIds(const QString &playlistId)
    {
        QStringList ids;
        if (const FakePlaylist *playlist = playlistById(playlistId)) {
            for (const FakePlaylistEntry &entry : playlist->entries)
                ids.append(entry.itemId);
        }
        return ids;
    }

    // The most recent accepted WebSocket connection (nullptr until one handshake completes)
    FakeSocketConnection *lastConnection() const
    {
        return m_wsConnections.isEmpty() ? nullptr : m_wsConnections.constLast();
    }

    // How many replies are being held; a test waits for it before releasing, as the request may not have reached the server yet
    qsizetype heldCount() const { return m_held.size() + m_heldUsersMe.size(); }

    // `snapshotItemsReads` answers each /Items read from the state at request time, but only on releaseSnapshots(): a read the server served before a concurrent write was applied, delivered after that write's answer
    bool snapshotItemsReads = false;
    qsizetype snapshotCount() const { return m_snapshots.size(); }

    void releaseSnapshots()
    {
        const auto snapshots = m_snapshots;
        m_snapshots.clear();
        for (const auto &snapshot : snapshots) {
            if (snapshot.first)
                respond(snapshot.first, 200, snapshot.second);
        }
    }

    void releaseHeld()
    {
        const auto held = m_held;
        m_held.clear();
        for (const QPointer<QTcpSocket> &socket : held) {
            if (socket)
                respond(socket, reportStatus, {});
        }
        const auto answers = m_heldUsersMe;
        m_heldUsersMe.clear();
        for (const HeldAnswer &answer : answers) {
            if (answer.socket)
                respond(answer.socket, answer.status, answer.body);
        }
    }

    // The listing-family fragment of a request route, or "" when it is not one. The specific fragments come first so `/Items/Latest` never reads as the generic /Items
    static QString classifyListingRoute(const QByteArray &route)
    {
        if (route.contains("/UserItems/Resume?"))
            return QStringLiteral("Resume");
        if (route.contains("/Items/Latest?"))
            return QStringLiteral("Latest");
        if (route.contains("/Shows/NextUp?"))
            return QStringLiteral("NextUp");
        if (route.contains("/Seasons?"))
            return QStringLiteral("Seasons");
        if (route.contains("/Episodes?"))
            return QStringLiteral("Episodes");
        if (route.contains("/Similar?"))
            return QStringLiteral("Similar");
        if (route.contains("/SpecialFeatures?"))
            return QStringLiteral("SpecialFeatures");
        // `/Items/{id}/Collections?`, never the POST `/Collections?` that creates one
        if (route.contains("/Items/") && route.contains("/Collections?"))
            return QStringLiteral("ItemCollections");
        if (route.contains("/AdditionalParts?"))
            return QStringLiteral("AdditionalParts");
        if (route.contains("/LocalTrailers?"))
            return QStringLiteral("LocalTrailers");
        if (route.contains("/Intros?"))
            return QStringLiteral("Intros");
        if (route.contains("/ThemeMedia?"))
            return QStringLiteral("ThemeMedia");
        if (route.contains("/Genres?"))
            return QStringLiteral("Genres");
        if (route.contains("/Filters2?"))
            return QStringLiteral("Filters");
        if (route.contains("/Items/Filters?"))
            return QStringLiteral("FiltersLegacy");
        if (route.contains("/Movies/Recommendations?"))
            return QStringLiteral("MovieRecommendations");
        if (route.contains("/Items/Suggestions?"))
            return QStringLiteral("Suggestions");
        if (route.contains("/Shows/Upcoming?"))
            return QStringLiteral("Upcoming");
        if (route.contains("/Studios?"))
            return QStringLiteral("Studios");
        if (route.contains("/Persons?"))
            return QStringLiteral("Persons");
        if (route.endsWith("/Sessions") || route.contains("/Sessions?"))
            return QStringLiteral("Sessions");
        if (route.contains("/Items?"))
            return QStringLiteral("Items");
        return {};
    }

    // The full query of a captured listing request: tests dissect it with QUrlQuery
    static QUrlQuery capturedListingQuery(const QByteArray &route)
    {
        QByteArray full = QByteArrayLiteral("http://127.0.0.1");
        full += route;
        return QUrlQuery(QUrl::fromEncoded(full));
    }

  private:
    bool m_subtitleSavePending = false;
    int m_subtitleReadsUntilVisible = 0;
    struct HeldPlaylistWrite {
        QPointer<QTcpSocket> socket;
        int status = 204;
        QByteArray body;
    };
    struct HeldAnswer {
        QPointer<QTcpSocket> socket;
        int status = 200;
        QByteArray body;
    };

    QString newFakeId(QChar fill)
    {
        return QString::number(++m_nextFakeId, 16).rightJustified(32, fill);
    }

    // The copies of one item share the entry id of its first one
    void appendPlaylistItems(FakePlaylist *playlist, const QStringList &itemIds)
    {
        for (const QString &itemId : itemIds) {
            QString entryId;
            for (const FakePlaylistEntry &entry : std::as_const(playlist->entries)) {
                if (entry.itemId == itemId)
                    entryId = entry.entryId;
            }
            playlist->entries.append(
                {entryId.isEmpty() ? newFakeId(QLatin1Char('c')) : entryId, itemId});
        }
    }

    // The playlist listing (`includeItemTypes=Playlist`) over the store, by name, paged by `limit`
    QByteArray playlistsListingBody(const QByteArray &route) const
    {
        QList<FakePlaylist> sorted = playlists;
        std::sort(sorted.begin(), sorted.end(), [](const FakePlaylist &a, const FakePlaylist &b) {
            return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
        });
        const QUrlQuery query = capturedListingQuery(route);
        const int limit = query.hasQueryItem(QStringLiteral("limit"))
                              ? query.queryItemValue(QStringLiteral("limit")).toInt()
                              : int(sorted.size());
        QJsonArray items;
        for (qsizetype row = 0; row < sorted.size() && row < limit; ++row)
            items.append(
                QJsonObject{{QStringLiteral("Id"), sorted.at(row).id},
                            {QStringLiteral("Name"), sorted.at(row).name},
                            {QStringLiteral("Type"), QStringLiteral("Playlist")},
                            {QStringLiteral("MediaType"), QStringLiteral("Video")},
                            {QStringLiteral("ChildCount"), int(sorted.at(row).entries.size())}});
        return QJsonDocument(QJsonObject{{QStringLiteral("Items"), items},
                                         {QStringLiteral("StartIndex"), 0},
                                         {QStringLiteral("TotalRecordCount"), int(sorted.size())}})
            .toJson(QJsonDocument::Compact);
    }

    QJsonObject playlistEntryJson(const FakePlaylistEntry &entry) const
    {
        const QByteArray raw = itemsById.value(entry.itemId.toLower());
        QJsonObject item = raw.isEmpty()
                               ? QJsonObject{{QStringLiteral("Id"), entry.itemId},
                                             {QStringLiteral("Name"),
                                              QString(QStringLiteral("Item ") + entry.itemId)},
                                             {QStringLiteral("Type"), QStringLiteral("Movie")}}
                               : QJsonDocument::fromJson(raw).object();
        item.insert(QStringLiteral("PlaylistItemId"), entry.entryId);
        return item;
    }

    // The user whose token an Authorization header carries: one of the user table, else the fixture user
    QString sessionUserId(const QByteArray &authorization) const
    {
        const qsizetype tokenAt = authorization.indexOf("Token=\"");
        const QByteArray token =
            tokenAt < 0 ? QByteArray() : authorization.mid(tokenAt + 7).split('"').value(0);
        if (const FakeUser *user = userByToken(token))
            return user->id;
        return QStringLiteral("d5ed5d4e2e5447b58e9f2b6f7bd5c96a");
    }

    // Whether an Authorization header carries the token the fake issued to the session
    bool hasSessionToken(const QByteArray &authorization) const
    {
        const qsizetype tokenAt = authorization.indexOf("Token=\"");
        if (tokenAt < 0)
            return false;
        const QByteArray token = authorization.mid(tokenAt + 7).split('"').value(0);
        if (token.isEmpty())
            return false;
        if (!users.isEmpty())
            return userByToken(token) != nullptr;
        if (rotateSecondLoginToken && successfulLogins >= 2)
            return token == secondLoginToken;
        return token
               == QJsonDocument::fromJson(fixture(QStringLiteral("authenticate_success")))
                      .object()
                      .value(QStringLiteral("AccessToken"))
                      .toString()
                      .toUtf8();
    }

    // Answers a write, now or on releasePlaylistWrites()
    void answerPlaylistWrite(QTcpSocket *socket, int status, const QByteArray &body = {})
    {
        if (dropPlaylistWrites)
            socket->disconnectFromHost();
        else if (holdPlaylistWrites)
            m_heldPlaylistWrites.append({socket, status, body});
        else
            respond(socket, status, body);
    }

    // GET/POST /Items/{id}/RemoteSearch/Subtitles/{language|id}; false when the request is another route
    bool handleRemoteSubtitleRoute(QTcpSocket *socket, const QByteArray &method,
                                   const QByteArray &route, const QByteArray &authorization)
    {
        const QList<QByteArray> parts = route.split('?').first().split('/');
        const qsizetype at = parts.indexOf("RemoteSearch");
        if (at < 2 || at + 2 >= parts.size() || parts.at(at + 1) != "Subtitles")
            return false;
        if (!hasSessionToken(authorization)) {
            respond(socket, 401, {});
            return true;
        }
        if (method == "GET") {
            remoteSubtitleSearches.append(parts.last());
            if (remoteSubtitleSearchStatus != 0) {
                respond(socket, remoteSubtitleSearchStatus, {});
                return true;
            }
            respondBytes(socket, 200, remoteSubtitleSearchBody,
                         "Content-Type: application/json\r\n");
            return true;
        }
        if (method == "POST") {
            remoteSubtitleDownloads.append(parts.last());
            if (remoteSubtitleDownloadStatus / 100 == 2 && remoteSubtitleSaves) {
                m_subtitleSavePending = true;
                m_subtitleReadsUntilVisible = remoteSubtitleVisibleAfterReads;
            }
            respond(socket, remoteSubtitleDownloadStatus, {});
            return true;
        }
        return false;
    }

    // GET /Items/{id}/RemoteImages/Providers, GET /Items/{id}/RemoteImages and POST /Items/{id}/RemoteImages/Download; false when the request is another route
    bool handleRemoteImageRoute(QTcpSocket *socket, const QByteArray &method,
                                const QByteArray &route, const QByteArray &authorization)
    {
        const QByteArray path = route.split('?').first();
        const bool providers = method == "GET" && path.endsWith("/RemoteImages/Providers");
        const bool images = method == "GET" && path.endsWith("/RemoteImages");
        const bool download = method == "POST" && path.endsWith("/RemoteImages/Download");
        if (!providers && !images && !download)
            return false;
        if (!hasSessionToken(authorization)) {
            respond(socket, 401, {});
            return true;
        }
        if (download) {
            remoteImageDownloads.append(route);
            respond(socket, remoteImageDownloadStatus, {});
            return true;
        }
        (providers ? remoteImageProviderRoutes : remoteImageRoutes).append(route);
        if (holdRemoteImages) {
            m_held.append(socket);
            return true;
        }
        const int status = providers ? remoteImageProvidersStatus : remoteImagesStatus;
        QByteArray body = providers ? remoteImageProvidersBody : remoteImagesBody;
        if (body.isEmpty())
            body = fixture(providers ? QStringLiteral("remote_image_providers")
                                     : QStringLiteral("remote_images"));
        respond(socket, status, status == 200 ? body : QByteArray());
        return true;
    }

    // GET /Items/{id}/Images and POST /Items/{id}/Images/{type}/{index}/Index; false when the request is another route
    bool handleItemImagesRoute(QTcpSocket *socket, const QByteArray &method,
                               const QByteArray &route, const QByteArray &authorization)
    {
        const QByteArray path = route.split('?').first();
        const bool list = method == "GET" && path.contains("/Items/") && path.endsWith("/Images");
        const bool move = method == "POST" && path.contains("/Images/") && path.endsWith("/Index");
        if (!list && !move)
            return false;
        if (!hasSessionToken(authorization)) {
            respond(socket, 401, {});
            return true;
        }
        if (move) {
            imageMoves.append(route);
            respond(socket, imageWriteStatus, {});
            return true;
        }
        itemImageRoutes.append(route);
        if (holdItemImages) {
            m_held.append(socket);
            return true;
        }
        QByteArray body =
            itemImagesBody.isEmpty() ? fixture(QStringLiteral("item_images")) : itemImagesBody;
        respond(socket, itemImagesStatus, itemImagesStatus == 200 ? body : QByteArray());
        return true;
    }

    // GET /Items/{id}/Download; false when the request is another route
    bool handleDownloadRoute(QTcpSocket *socket, const QByteArray &method, const QByteArray &route,
                             const QByteArray &range, const QByteArray &ifRange,
                             const QByteArray &authorization)
    {
        if (method != "GET")
            return false;
        const QList<QByteArray> parts = route.split('?').first().split('/');
        if (parts.size() < 4 || parts.at(parts.size() - 3) != "Items" || parts.last() != "Download")
            return false;
        const QByteArray id = parts.at(parts.size() - 2);
        if (id.size() != 32 || !std::all_of(id.cbegin(), id.cend(), [](char c) {
                return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
            }))
            return false;
        ++downloadRequests;
        lastDownloadRoute = route;
        lastDownloadAuth = authorization;
        lastDownloadRange = range;
        lastDownloadIfRange = ifRange;
        if (!hasSessionToken(authorization)) {
            respond(socket, 401, {});
            return true;
        }
        if (downloadStatus != 0) {
            respond(socket, downloadStatus, {});
            return true;
        }
        if (redirectDownload) {
            respond(socket, 302, {}, "Location: https://unexpected.invalid/Items/x/Download\r\n");
            return true;
        }
        QByteArray body = downloadBodyFor(id);
        QByteArray extra;
        if (!downloadEtag.isEmpty())
            extra += "ETag: " + downloadEtag + "\r\n";
        if (!downloadLastModified.isEmpty())
            extra += "Last-Modified: " + downloadLastModified + "\r\n";
        extra += "Accept-Ranges: bytes\r\n";
        const QByteArray validator = downloadEtag.isEmpty() ? downloadLastModified : downloadEtag;
        const bool ifRangeMismatch =
            !range.isEmpty() && !ifRange.isEmpty() && !validator.isEmpty() && ifRange != validator;
        if (!downloadForce206 && (range.isEmpty() || downloadIgnoreRange || ifRangeMismatch)) {
            answerDownload(socket, 200, body, extra);
            return true;
        }
        qint64 start = 0;
        if (!range.isEmpty()) {
            const QByteArray spec = range.mid(range.indexOf("bytes=") + 6);
            if (!range.startsWith("bytes=") || !spec.endsWith('-')) {
                answerDownload(socket, 416, {}, extra);
                return true;
            }
            bool ok = false;
            start = spec.chopped(1).toLongLong(&ok);
            if (!ok || start < 0) {
                answerDownload(socket, 416, {}, extra);
                return true;
            }
        }
        const qint64 total = body.size();
        if (start >= total) {
            extra += "Content-Range: bytes */" + QByteArray::number(total) + "\r\n";
            answerDownload(socket, 416, {}, extra);
            return true;
        }
        start = qBound<qint64>(0, start + downloadStartShift, total - 1);
        const qint64 claimed =
            downloadClaimedTotals.isEmpty() ? total : downloadClaimedTotals.takeFirst();
        extra += "Content-Range: bytes " + QByteArray::number(start) + "-"
                 + QByteArray::number(total - 1) + "/" + QByteArray::number(claimed) + "\r\n";
        answerDownload(socket, 206, body.mid(start), extra);
        return true;
    }

    void answerDownload(QTcpSocket *socket, int status, const QByteArray &body,
                        const QByteArray &extra)
    {
        if (holdDownload) {
            heldDownloads.append({socket, status, body, extra});
            return;
        }
        if (downloadOmitLength) {
            socket->write("HTTP/1.1 " + QByteArray::number(status) + " Response\r\n"
                          + "Content-Type: application/octet-stream\r\n" + extra
                          + "Connection: close\r\n\r\n" + body);
            socket->disconnectFromHost();
            return;
        }
        respondBytes(socket, status, body, extra);
    }

    // The sharing routes of a playlist, with 12.4's rules: the owner (any user for a seeded playlist) reads the shares and shares; one share is read by its own user, the owner, or anyone when the playlist is open to all, and an unknown one answers 404; a share goes away by the owner or a user with a CanEdit share; anyone else gets 403
    void handlePlaylistShareRoute(QTcpSocket *socket, const QByteArray &method,
                                  const QList<QByteArray> &rest, const QJsonObject &json,
                                  const QByteArray &authorization, FakePlaylist *playlist)
    {
        const QString caller = sessionUserId(authorization);
        const auto same = [](const QString &a, const QString &b) {
            return a.compare(b, Qt::CaseInsensitive) == 0;
        };
        const bool owner = playlist->ownerId.isEmpty() || same(playlist->ownerId, caller);
        const auto shareOf = [&](const QString &userId) -> FakePlaylistShare * {
            for (FakePlaylistShare &share : playlist->shares) {
                if (same(share.userId, userId))
                    return &share;
            }
            return nullptr;
        };
        const auto answerRead = [this, socket](int status, const QByteArray &answer) {
            if (holdPlaylistShareReads)
                m_heldPlaylistShareReads.append({socket, status, answer});
            else
                respond(socket, status, answer);
        };
        if (method == "GET" && playlistUsersStatus != 0) {
            answerRead(playlistUsersStatus, {});
            return;
        }
        if (rest.size() == 2) {
            if (method != "GET" || !owner) {
                if (method == "GET")
                    answerRead(403, {});
                else
                    respond(socket, 405, {});
                return;
            }
            QJsonArray shares;
            for (const FakePlaylistShare &share : std::as_const(playlist->shares))
                shares.append(QJsonObject{{QStringLiteral("UserId"), share.userId},
                                          {QStringLiteral("CanEdit"), share.canEdit}});
            answerRead(200, QJsonDocument(shares).toJson(QJsonDocument::Compact));
            return;
        }
        const QString userId = QString::fromUtf8(rest.at(2));
        FakePlaylistShare *share = shareOf(userId);
        if (method == "GET") {
            if (!playlist->openAccess && !owner && !same(userId, caller)) {
                answerRead(403, {});
            } else if (!share) {
                answerRead(404, {});
            } else if (!playlistUserRawBody.isEmpty()) {
                answerRead(200, playlistUserRawBody);
            } else {
                answerRead(200,
                           QJsonDocument(QJsonObject{{QStringLiteral("UserId"), share->userId},
                                                     {QStringLiteral("CanEdit"), share->canEdit}})
                               .toJson(QJsonDocument::Compact));
            }
            return;
        }
        if (method == "POST") {
            if (!owner) {
                answerPlaylistWrite(socket, 403);
                return;
            }
            const bool canEdit = json.value(QStringLiteral("CanEdit")).toBool(false);
            if (share)
                share->canEdit = canEdit;
            else
                playlist->shares.append({userId, canEdit});
            answerPlaylistWrite(socket, 204);
            return;
        }
        if (method == "DELETE") {
            const FakePlaylistShare *mine = shareOf(caller);
            if (!owner && !(mine && mine->canEdit)) {
                answerPlaylistWrite(socket, 403);
                return;
            }
            if (!share) {
                answerPlaylistWrite(socket, 404);
                return;
            }
            playlist->shares.removeIf(
                [&](const FakePlaylistShare &each) { return same(each.userId, userId); });
            answerPlaylistWrite(socket, 204);
            return;
        }
        respond(socket, 405, {});
    }

    // The /Playlists routes and DELETE /Items/{id}; false when the request is none of them
    bool handlePlaylistRoute(QTcpSocket *socket, const QByteArray &method, const QByteArray &route,
                             const QByteArray &body, const QByteArray &authorization,
                             const QByteArray &contentType)
    {
        const QList<QByteArray> parts = route.split('?').first().split('/');
        const qsizetype at = parts.indexOf("Playlists");
        const bool itemRoute = at < 0 && parts.size() >= 2 && parts.at(parts.size() - 2) == "Items"
                               && !parts.contains("Users");
        const bool deleteItem = itemRoute && method == "DELETE";
        // The listing routes under /Items/ (Latest, Filters, ...) are not ids: a GUID is 32 hex digits, dashed or not
        const QByteArray lastPart = parts.last();
        const bool getItem = itemRoute && method == "GET" && lastPart.size() >= 32
                             && lastPart.size() <= 36
                             && std::all_of(lastPart.cbegin(), lastPart.cend(), [](char c) {
                                    return (c >= '0' && c <= '9') || c == '-'
                                           || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
                                });
        if (at < 0 && !deleteItem && !getItem)
            return false;
        if ((deleteItem || getItem) && !hasSessionToken(authorization)) {
            respond(socket, 401, {});
            return true;
        }
        const QString mediaId = lastPart.size() >= 32
                                    ? QString::fromUtf8(lastPart).remove(QLatin1Char('-')).toLower()
                                    : QString();
        if (deleteItem && deletableMedia.contains(mediaId)) {
            mediaDeletes.append(route);
            respond(socket, 204, {});
            return true;
        }
        if (getItem && editableItems.contains(mediaId) && !route.contains("fields=")) {
            editableItemReads.append(route);
            if (editableItemStatus != 0)
                respond(socket, editableItemStatus, {});
            else
                respond(socket, 200, editableItems.value(mediaId));
            return true;
        }
        if (getItem && deletableMedia.contains(mediaId)) {
            respond(socket, 200, itemsById.value(mediaId));
            return true;
        }
        if (!hasSessionToken(authorization)) {
            respond(socket, 401, {});
            return true;
        }
        const QList<QByteArray> rest = at < 0 ? QList<QByteArray>() : parts.mid(at + 1);
        const bool read = method == "GET";
        playlistRequests.append({method, route, body, authorization, contentType});
        if (getItem) {
            const QString id = QString::fromUtf8(lastPart);
            const FakePlaylist *playlist = playlistById(id);
            const QString type = playlist ? QStringLiteral("Playlist") : typedItems.value(id);
            if (playlistItemStatus != 0)
                respond(socket, playlistItemStatus, {});
            else if (!playlistItemRawBody.isEmpty())
                respond(socket, 200, playlistItemRawBody);
            else if (type.isEmpty())
                respond(socket, 404, {});
            else {
                QJsonObject item{{QStringLiteral("Id"), id},
                                 {QStringLiteral("Name"), QStringLiteral("Item")},
                                 {QStringLiteral("Type"), type}};
                if (playlist)
                    item.insert(QStringLiteral("CanDelete"), playlistsDeletable);
                respond(socket, 200, QJsonDocument(item).toJson(QJsonDocument::Compact));
            }
            return true;
        }
        if (!read && playlistWriteStatus != 0) {
            answerPlaylistWrite(socket, playlistWriteStatus);
            return true;
        }
        const QUrlQuery query = capturedListingQuery(route);
        const QJsonObject json = QJsonDocument::fromJson(body).object();
        if (deleteItem) {
            const QString id = QString::fromUtf8(parts.last());
            for (qsizetype i = 0; i < playlists.size(); ++i) {
                if (playlists.at(i).id.compare(id, Qt::CaseInsensitive) == 0) {
                    playlists.removeAt(i);
                    answerPlaylistWrite(socket, 204);
                    return true;
                }
            }
            answerPlaylistWrite(socket, 404);
            return true;
        }
        if (rest.isEmpty() && method == "POST") {
            const QString name = json.value(QStringLiteral("Name")).toString();
            if (name.isEmpty()) {
                answerPlaylistWrite(socket, 400);
                return true;
            }
            QStringList ids;
            for (const QJsonValue &id : json.value(QStringLiteral("Ids")).toArray())
                ids.append(id.toString());
            const QString id = seedPlaylist(name, ids);
            playlistById(id)->ownerId = json.value(QStringLiteral("UserId")).toString();
            answerPlaylistWrite(socket, 200,
                                playlistCreateRawBody.isEmpty()
                                    ? QJsonDocument(QJsonObject{{QStringLiteral("Id"), id}})
                                          .toJson(QJsonDocument::Compact)
                                    : playlistCreateRawBody);
            return true;
        }
        if (rest.isEmpty()
            || (rest.size() != 1 && rest.size() != 2 && rest.size() != 3 && rest.size() != 5))
            return false;
        FakePlaylist *playlist = playlistById(QString::fromUtf8(rest.at(0)));
        if (!playlist) {
            if (read)
                respond(socket, 404, {});
            else
                answerPlaylistWrite(socket, 404);
            return true;
        }
        if (rest.size() == 1 && read) {
            const QString user = sessionUserId(authorization);
            const auto isUser = [&user](const QString &id) {
                return id.compare(user, Qt::CaseInsensitive) == 0;
            };
            const bool shared = std::any_of(
                playlist->shares.cbegin(), playlist->shares.cend(),
                [&isUser](const FakePlaylistShare &share) { return isUser(share.userId); });
            if (!playlist->openAccess && !playlist->ownerId.isEmpty() && !isUser(playlist->ownerId)
                && !shared) {
                respond(socket, 404, {});
                return true;
            }
            if (playlistEntriesStatus != 0) {
                respond(socket, playlistEntriesStatus, {});
                return true;
            }
            QJsonArray shares;
            for (const FakePlaylistShare &share : std::as_const(playlist->shares))
                shares.append(QJsonObject{{QStringLiteral("UserId"), share.userId},
                                          {QStringLiteral("CanEdit"), share.canEdit}});
            QJsonArray itemIds;
            for (const FakePlaylistEntry &entry : std::as_const(playlist->entries))
                itemIds.append(entry.itemId);
            const QJsonObject answerObject{{QStringLiteral("OpenAccess"), playlist->openAccess},
                                           {QStringLiteral("Shares"), shares},
                                           {QStringLiteral("ItemIds"), itemIds}};
            const QByteArray answer =
                playlistRawBody.isEmpty()
                    ? QJsonDocument(answerObject).toJson(QJsonDocument::Compact)
                    : playlistRawBody;
            if (playlistReadStallAfter >= 0)
                socket->write(QByteArray(
                    "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: "
                    + QByteArray::number(answer.size()) + "\r\n\r\n"
                    + answer.left(playlistReadStallAfter)));
            else if (holdPlaylistEntries)
                m_heldPlaylistEntries.append({socket, 200, answer});
            else
                respond(socket, 200, answer);
            return true;
        }
        // Every other write needs the owner or a CanEdit share (inferred from the server's source)
        const bool shareRoute = (rest.size() == 2 || rest.size() == 3) && rest.at(1) == "Users";
        if (!read && !shareRoute) {
            const QString caller = sessionUserId(authorization);
            const auto isCaller = [&caller](const QString &id) {
                return id.compare(caller, Qt::CaseInsensitive) == 0;
            };
            const bool mayEdit = playlist->ownerId.isEmpty() || isCaller(playlist->ownerId)
                                 || std::any_of(playlist->shares.cbegin(), playlist->shares.cend(),
                                                [&isCaller](const FakePlaylistShare &share) {
                                                    return share.canEdit && isCaller(share.userId);
                                                });
            if (!mayEdit) {
                answerPlaylistWrite(socket, 403);
                return true;
            }
        }
        if (rest.size() == 1 && method == "POST") {
            if (json.value(QStringLiteral("Name")).isString())
                playlist->name = json.value(QStringLiteral("Name")).toString();
            if (json.value(QStringLiteral("IsPublic")).isBool())
                playlist->openAccess = json.value(QStringLiteral("IsPublic")).toBool();
            answerPlaylistWrite(socket, 204);
            return true;
        }
        if ((rest.size() == 2 || rest.size() == 3) && rest.at(1) == "Users") {
            handlePlaylistShareRoute(socket, method, rest, json, authorization, playlist);
            return true;
        }
        if (rest.size() == 2 && rest.at(1) == "Items") {
            if (read) {
                if (playlistEntriesStatus != 0 || playlistPageStatus != 0) {
                    respond(socket,
                            playlistEntriesStatus != 0 ? playlistEntriesStatus : playlistPageStatus,
                            {});
                    return true;
                }
                const int start = query.queryItemValue(QStringLiteral("startIndex")).toInt();
                const int limit = query.queryItemValue(QStringLiteral("limit")).toInt();
                QJsonArray items;
                for (qsizetype row = start; row < start + limit && row < playlist->entries.size();
                     ++row)
                    items.append(playlistEntryJson(playlist->entries.at(row)));
                const QByteArray page =
                    QJsonDocument(
                        QJsonObject{{QStringLiteral("Items"), items},
                                    {QStringLiteral("StartIndex"), start},
                                    {QStringLiteral("TotalRecordCount"),
                                     playlistPagesTotal != 0 ? playlistPagesTotal
                                                             : int(playlist->entries.size())}})
                        .toJson(QJsonDocument::Compact);
                if (holdPlaylistEntries)
                    m_heldPlaylistEntries.append({socket, 200, page});
                else
                    respond(socket, 200, page);
                return true;
            }
            if (method == "POST") {
                appendPlaylistItems(playlist,
                                    query.queryItemValue(QStringLiteral("ids"), QUrl::FullyDecoded)
                                        .split(QLatin1Char(','), Qt::SkipEmptyParts));
                answerPlaylistWrite(socket, 204);
                return true;
            }
            if (method == "DELETE") {
                const QStringList entryIds =
                    query.queryItemValue(QStringLiteral("entryIds"), QUrl::FullyDecoded)
                        .split(QLatin1Char(','), Qt::SkipEmptyParts);
                playlist->entries.removeIf([&entryIds](const FakePlaylistEntry &entry) {
                    return entryIds.contains(entry.entryId);
                });
                answerPlaylistWrite(socket, 204);
                return true;
            }
        }
        if (rest.size() == 5 && rest.at(1) == "Items" && rest.at(3) == "Move" && method == "POST") {
            const QString entryId = QString::fromUtf8(rest.at(2));
            const int newIndex = rest.at(4).toInt();
            qsizetype from = -1;
            for (qsizetype i = 0; i < playlist->entries.size() && from < 0; ++i) {
                if (playlist->entries.at(i).entryId == entryId)
                    from = i;
            }
            if (from < 0) {
                answerPlaylistWrite(socket, 204);
            } else if (newIndex >= playlist->entries.size()) {
                answerPlaylistWrite(socket, 500);
            } else {
                playlist->entries.move(from, newIndex);
                answerPlaylistWrite(socket, 204);
            }
            return true;
        }
        return false;
    }

    QByteArray generatedGenresBody(const QByteArray &route) const
    {
        const QUrlQuery query = capturedListingQuery(route);
        const int start = query.queryItemValue(QStringLiteral("startIndex")).toInt();
        const int limit = query.queryItemValue(QStringLiteral("limit")).toInt();
        QJsonArray items;
        for (int row = start; row < start + limit && row < generatedGenreTotal; ++row) {
            items.append(QJsonObject{
                {QStringLiteral("Id"), QStringLiteral("%1").arg(row + 1, 32, 16, QLatin1Char('d'))},
                {QStringLiteral("Name"), QStringLiteral("Genre %1").arg(row + 1)},
                {QStringLiteral("Type"), QStringLiteral("Genre")}});
        }
        return QJsonDocument(QJsonObject{{QStringLiteral("Items"), items},
                                         {QStringLiteral("StartIndex"), start},
                                         {QStringLiteral("TotalRecordCount"), generatedGenreTotal}})
            .toJson(QJsonDocument::Compact);
    }

    QByteArray generatedEpisodesBody(const QByteArray &route) const
    {
        const QUrlQuery query = capturedListingQuery(route);
        const int start = query.queryItemValue(QStringLiteral("startIndex")).toInt();
        const int limit = query.queryItemValue(QStringLiteral("limit")).toInt();
        QJsonArray items;
        for (int row = start; row < start + limit && row < generatedEpisodeTotal; ++row) {
            items.append(QJsonObject{
                {QStringLiteral("Id"), QStringLiteral("%1").arg(row + 1, 32, 16, QLatin1Char('e'))},
                {QStringLiteral("Name"), QStringLiteral("Episode %1").arg(row + 1)},
                {QStringLiteral("Type"), QStringLiteral("Episode")},
                {QStringLiteral("SeriesId"), QStringLiteral("aa11bb22cc33dd44ee55ff6677889900")},
                {QStringLiteral("ParentIndexNumber"), 1},
                {QStringLiteral("IndexNumber"), row + 1},
                {QStringLiteral("RunTimeTicks"), qint64(18'000'000'000)},
                {QStringLiteral("UserData"),
                 QJsonObject{{QStringLiteral("Played"), row < generatedEpisodesPlayed}}},
                {QStringLiteral("ImageTags"),
                 QJsonObject{{QStringLiteral("Primary"), QStringLiteral("ep%1").arg(row)}}}});
        }
        return QJsonDocument(
                   QJsonObject{{QStringLiteral("Items"), items},
                               {QStringLiteral("StartIndex"), start},
                               {QStringLiteral("TotalRecordCount"), generatedEpisodeTotal}})
            .toJson(QJsonDocument::Compact);
    }

    QByteArray itemsByIdBody(const QByteArray &route) const
    {
        const QStringList ids = capturedListingQuery(route)
                                    .queryItemValue(QStringLiteral("ids"))
                                    .split(QLatin1Char(','));
        QJsonArray items;
        for (const QString &id : ids) {
            const QByteArray raw = itemsById.value(id.toLower());
            if (!raw.isEmpty())
                items.append(QJsonDocument::fromJson(raw).object());
        }
        if (reverseIdsAnswer) {
            QJsonArray reversed;
            for (qsizetype i = items.size() - 1; i >= 0; --i)
                reversed.append(items.at(i));
            items = reversed;
        }
        return QJsonDocument(QJsonObject{{QStringLiteral("Items"), items},
                                         {QStringLiteral("StartIndex"), 0},
                                         {QStringLiteral("TotalRecordCount"), items.size()}})
            .toJson(QJsonDocument::Compact);
    }

    static QByteArray generatedItemsBody(const QByteArray &route, int total, int available)
    {
        const QUrlQuery query(QUrl(QString::fromUtf8(route)));
        const int start = query.queryItemValue(QStringLiteral("startIndex")).toInt();
        const int limit = query.queryItemValue(QStringLiteral("limit")).toInt();
        QJsonArray items;
        for (int row = start; row < start + limit && row < available; ++row) {
            // A 32-digit hex id built from the row index
            items.append(QJsonObject{
                {QStringLiteral("Id"), QStringLiteral("%1").arg(row + 1, 32, 16, QLatin1Char('0'))},
                {QStringLiteral("Name"), QStringLiteral("Item %1").arg(row)},
                {QStringLiteral("Type"), QStringLiteral("Movie")},
                {QStringLiteral("ProductionYear"), 2000 + row % 25},
                {QStringLiteral("ImageTags"),
                 QJsonObject{{QStringLiteral("Primary"), QStringLiteral("tag%1").arg(row)}}}});
        }
        return QJsonDocument(QJsonObject{{QStringLiteral("Items"), items},
                                         {QStringLiteral("StartIndex"), start},
                                         {QStringLiteral("TotalRecordCount"), total}})
            .toJson(QJsonDocument::Compact);
    }

    QByteArray personItemsBody(const QByteArray &route) const
    {
        const QUrlQuery query = capturedListingQuery(route);
        const QJsonArray all =
            personItems.value(query.queryItemValue(QStringLiteral("includeItemTypes")));
        const int start = std::max(0, query.queryItemValue(QStringLiteral("startIndex")).toInt());
        const int limit = query.hasQueryItem(QStringLiteral("limit"))
                              ? query.queryItemValue(QStringLiteral("limit")).toInt()
                              : int(all.size());
        QJsonArray items;
        for (int row = start; row < start + limit && row < all.size(); ++row)
            items.append(all.at(row));
        return QJsonDocument(QJsonObject{{QStringLiteral("Items"), items},
                                         {QStringLiteral("StartIndex"), start},
                                         {QStringLiteral("TotalRecordCount"), int(all.size())}})
            .toJson(QJsonDocument::Compact);
    }

    // A mono 8-bit WAV of silence at 8 kHz: mpv plays it at its own pace, so a theme song lasts as long as a test needs
    static QByteArray silentWav(int seconds)
    {
        const quint32 samples = 8000u * quint32(seconds);
        QByteArray wav;
        const auto add32 = [&wav](quint32 value) {
            for (int shift = 0; shift < 32; shift += 8)
                wav.append(char((value >> shift) & 0xff));
        };
        const auto add16 = [&wav](quint16 value) {
            wav.append(char(value & 0xff));
            wav.append(char(value >> 8));
        };
        wav.append("RIFF");
        add32(36 + samples);
        wav.append("WAVEfmt ");
        add32(16);
        add16(1);    // PCM
        add16(1);    // mono
        add32(8000); // sample rate
        add32(8000); // byte rate
        add16(1);    // block align
        add16(8);    // bits per sample
        wav.append("data");
        add32(samples);
        wav.append(QByteArray(qsizetype(samples), char(0x80)));
        return wav;
    }

    static void respondBytes(QTcpSocket *socket, int status, const QByteArray &body,
                             const QByteArray &extraHeaders = {})
    {
        QByteArray result = "HTTP/1.1 " + QByteArray::number(status)
                            + (status == 200 ? " OK\r\n" : " Response\r\n");
        result += "Content-Type: application/octet-stream\r\nContent-Length: "
                  + QByteArray::number(body.size()) + "\r\n";
        result += extraHeaders + "Connection: close\r\n\r\n" + body;
        socket->write(result);
        socket->disconnectFromHost();
    }

    void respondAttachment(QTcpSocket *socket, const QByteArray &route) const
    {
        const int index = route.mid(route.lastIndexOf('/') + 1).toInt();
        if (redirectAttachments)
            respond(socket, 302, {}, "Location: https://unexpected.invalid/font.ttf\r\n");
        else if (attachmentStatus != 0)
            respondBytes(socket, attachmentStatus, {});
        else if (!attachmentBodies.contains(index))
            respondBytes(socket, 404, {});
        else
            respondBytes(socket, 200, attachmentBodies.value(index));
    }

    // The answer to GET /Users/Me, kept as it is until releaseHeld() while `holdUsersMe`
    void answerUsersMe(QTcpSocket *socket, int status, const QByteArray &body)
    {
        if (holdUsersMe)
            m_heldUsersMe.append({socket, status, body});
        else
            respond(socket, status, body);
    }

    void respondSubtitleDownload(QTcpSocket *socket) const
    {
        if (redirectSubtitleDownload)
            respond(socket, 302, {}, "Location: https://unexpected.invalid/leak.srt\r\n");
        else
            respond(socket, subtitleDownloadStatus,
                    subtitleDownloadStatus == 200 ? subtitleDownloadBody : QByteArray());
    }

    static void respond(QTcpSocket *socket, int status, const QByteArray &body,
                        const QByteArray &extraHeaders = {})
    {
        QByteArray result = "HTTP/1.1 " + QByteArray::number(status)
                            + (status == 200 ? " OK\r\n" : " Response\r\n");
        result += "Content-Type: application/json\r\nContent-Length: "
                  + QByteArray::number(body.size()) + "\r\n";
        result += extraHeaders + "Connection: close\r\n\r\n" + body;
        socket->write(result);
        socket->disconnectFromHost();
    }

    void readRequest(QTcpSocket *socket)
    {
        // Once a WebSocket handshake is accepted, the bytes belong to the frame parser
        if (FakeSocketConnection *connection = m_wsTaken.value(socket)) {
            connection->drain();
            return;
        }
        if (m_wsTaken.contains(socket))
            return;
        QByteArray &input = m_buffers[socket];
        input.append(socket->readAll());
        if (input.startsWith('\x16')) {
            ++tlsAttempts;
            m_buffers.remove(socket);
            socket->disconnectFromHost();
            return;
        }
        const qsizetype end = input.indexOf("\r\n\r\n");
        if (end < 0)
            return;
        const QByteArray headers = input.left(end + 2);
        const QList<QByteArray> lines = headers.split('\n');
        int contentLength = 0;
        QByteArray authorization;
        QByteArray cookie;
        QByteArray contentType;
        QByteArray websocketKey;
        QByteArray range;
        QByteArray ifRange;
        bool upgradeRequest = false;
        for (const QByteArray &raw : lines) {
            const QByteArray line = raw.trimmed();
            if (line.toLower().startsWith("content-length:"))
                contentLength = line.mid(15).trimmed().toInt();
            if (line.toLower().startsWith("authorization:"))
                authorization = line.mid(14).trimmed();
            if (line.toLower().startsWith("cookie:"))
                cookie = line.mid(7).trimmed();
            if (line.toLower().startsWith("content-type:"))
                contentType = line.mid(13).trimmed();
            if (line.toLower().startsWith("range:"))
                range = line.mid(6).trimmed();
            if (line.toLower().startsWith("if-range:"))
                ifRange = line.mid(9).trimmed();
            if (line.toLower().startsWith("sec-websocket-key:"))
                websocketKey = line.mid(18).trimmed();
            if (line.toLower().startsWith("upgrade:")
                && line.mid(8).trimmed().toLower() == "websocket")
                upgradeRequest = true;
        }
        if (contentLength < 0 || contentLength > 65536) {
            respond(socket, 413, {});
            return;
        }
        const qsizetype bodyStart = end + 4;
        if (input.size() - bodyStart < contentLength)
            return;
        const QByteArray route = lines.constFirst().trimmed().split(' ').value(1);
        const QByteArray method = lines.constFirst().trimmed().split(' ').value(0);
        const QByteArray body = input.mid(bodyStart, contentLength);
        m_buffers.remove(socket);
        ++requestCount;
        requestLog.append({method, route});
        if (upgradeRequest) {
            // Guard first so bytes arriving while the handshake is written can never leak back into the HTTP parser
            m_wsTaken.insert(socket, nullptr);
            ++upgradeAttempts;
            lastSocketRoute = QString::fromUtf8(route);
            lastSocketAuth = authorization;
            const qsizetype query = route.indexOf('?');
            lastSocketQuery =
                query < 0 ? QString() : QString::fromUtf8(route.mid(qsizetype(query) + 1));
            if (holdSocketUpgrade)
                return;
            if (socketUpgradeStatus != 0) {
                respond(socket, socketUpgradeStatus, {},
                        "Location: http://127.0.0.1:9/socket-relocated\r\n");
                return;
            }
            auto *connection = new FakeSocketConnection(socket, websocketKey);
            m_wsTaken.insert(socket, connection);
            m_wsConnections.append(connection);
            return;
        }
        if (method == "GET" && route.endsWith("/System/Info/Public")) {
            ++publicInfoRequests;
            lastPublicInfoAuth = authorization;
            if (holdPublicInfo)
                return;
            if (publicInfoStreamChunk > 0) {
                const auto send = [this, socket] {
                    socket->write(QByteArray(publicInfoStreamChunk, ' '));
                    publicInfoStreamed += publicInfoStreamChunk;
                };
                socket->write(
                    QByteArrayLiteral("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n"
                                      "Content-Length: 100000000\r\n\r\n"));
                send();
                auto *timer = new QTimer(socket);
                QObject::connect(timer, &QTimer::timeout, socket, send);
                timer->start(publicInfoStreamEveryMs);
                return;
            }
            if (redirectPublicOffHost) {
                respond(socket, 302, {},
                        "Location: https://unexpected.invalid/System/Info/Public\r\n");
            } else if (relocatePublicOnSameHost && route.startsWith("/jellyfin/")) {
                respond(socket, 302, {}, "Location: /jellyfin-proxy/System/Info/Public\r\n");
            } else if (invalidIdentity) {
                respond(socket, 200, "{\"Id\":null}");
            } else {
                respond(socket, 200, fixture(QStringLiteral("system_info_public")));
            }
            return;
        }
        if (method == "POST" && route.endsWith("/Users/AuthenticateByName")) {
            lastLoginAuth = authorization;
            lastLoginBody = body;
            if (!QJsonDocument::fromJson(body).isObject()) {
                respond(socket, 400, {});
            } else if (denyLogin) {
                respond(socket, 401, {});
            } else {
                const QString username = QJsonDocument::fromJson(body)
                                             .object()
                                             .value(QStringLiteral("Username"))
                                             .toString();
                if (!users.isEmpty() && !userByName(username)) {
                    respond(socket, 401, {});
                    return;
                }
                ++successfulLogins;
                respond(socket, 200, authenticateBody(username));
            }
            return;
        }
        if (method == "POST" && route.endsWith("/QuickConnect/Initiate")) {
            ++quickInitiationRequests;
            if (disableQuickConnect) {
                respond(socket, 401, {});
            } else if (invalidQuickConnectCode) {
                respond(socket, 200, "{\"Code\":\"AB12CD\"}");
            } else {
                respond(socket, 200, fixture(QStringLiteral("quick_connect_initiate")));
            }
            return;
        }
        if (method == "GET" && route.endsWith("/QuickConnect/Enabled")) {
            ++quickEnabledRequests;
            lastQuickEnabledAuth = authorization;
            if (holdQuickConnectEnabled) {
                m_held.append(socket);
                return;
            }
            if (quickConnectEnabledStatus != 200)
                respond(socket, quickConnectEnabledStatus, {});
            else if (!quickConnectEnabledRawBody.isEmpty())
                respond(socket, 200, quickConnectEnabledRawBody);
            else
                respond(socket, 200, disableQuickConnect ? "false" : "true");
            return;
        }
        if (method == "POST" && route.contains("/QuickConnect/Authorize")) {
            quickConnectAuthorizeRoutes.append(route);
            if (!hasSessionToken(authorization) || disableQuickConnect)
                respond(socket, 401, {});
            else if (quickConnectAuthorizeStatus != 200)
                respond(socket, quickConnectAuthorizeStatus, {});
            else
                respond(socket, 200,
                        quickConnectAuthorizeRawBody.isEmpty() ? QByteArray("true")
                                                               : quickConnectAuthorizeRawBody);
            return;
        }
        if (method == "GET" && route.contains("/QuickConnect/Connect?")) {
            ++quickStatusRequests;
            lastQuickPollAuth = authorization;
            const QUrl fullUrl =
                QUrl::fromEncoded(QByteArray(QByteArray("http://127.0.0.1") + route));
            lastQuickPollSecret = QUrlQuery(fullUrl).queryItemValue(QStringLiteral("secret"));
            if (holdQuickConnectPoll)
                return;
            if (rejectQuickConnectStatus
                || lastQuickPollSecret != QStringLiteral("fixture-quick-secret")) {
                respond(socket, 404, {});
            } else if (mismatchQuickConnectSecret) {
                respond(socket, 200, "{\"Authenticated\":true,\"Secret\":\"wrong-secret\"}");
            } else if (approveQuickConnect) {
                respond(socket, 200, fixture(QStringLiteral("quick_connect_approved")));
            } else {
                respond(socket, 200, fixture(QStringLiteral("quick_connect_pending")));
            }
            return;
        }
        if (method == "POST" && route.contains("/Users/Password")) {
            if (!hasSessionToken(authorization)) {
                respond(socket, 401, {});
                return;
            }
            passwordChanges.append({route, body});
            if (passwordChangeStatus == 204)
                hasPassword = !QJsonDocument::fromJson(body)
                                   .object()
                                   .value(QStringLiteral("NewPw"))
                                   .toString()
                                   .isEmpty();
            respond(socket, passwordChangeStatus, {});
            return;
        }
        if (method == "POST" && route.endsWith("/Users/ForgotPassword/Pin")) {
            resetPinBodies.append(body);
            lastPasswordResetAuth = authorization;
            const QString pin =
                QJsonDocument::fromJson(body).object().value(QStringLiteral("Pin")).toString();
            if (pin != resetPin)
                respond(socket, 404, {});
            else
                respond(socket, 200,
                        resetPinRawBody.isEmpty()
                            ? fixture(QStringLiteral("forgot_password_redeemed"))
                            : resetPinRawBody);
            return;
        }
        if (method == "POST" && route.endsWith("/Users/ForgotPassword")) {
            forgotPasswordBodies.append(body);
            lastPasswordResetAuth = authorization;
            if (forgotPasswordStatus != 200)
                respond(socket, forgotPasswordStatus, {});
            else
                respond(socket, 200,
                        forgotPasswordRawBody.isEmpty()
                            ? fixture(QStringLiteral("forgot_password_pin"))
                            : forgotPasswordRawBody);
            return;
        }
        if (method == "POST" && route.endsWith("/Users/AuthenticateWithQuickConnect")) {
            ++quickExchangeRequests;
            lastQuickExchangeBody = body;
            lastQuickExchangeAuth = authorization;
            if (denyQuickConnectExchange
                || QJsonDocument::fromJson(body).object().value(QStringLiteral("Secret")).toString()
                       != QStringLiteral("fixture-quick-secret")) {
                respond(socket, 401, {});
            } else {
                ++successfulLogins;
                respond(socket, 200, authenticateBody());
            }
            return;
        }
        if (method == "GET" && route.endsWith("/Users/Me")) {
            ++usersMeRequests;
            lastUsersMeAuth = authorization;
            if (onUsersMe)
                onUsersMe();
            const qsizetype tokenAt = authorization.indexOf("Token=\"");
            const QByteArray token =
                tokenAt < 0 ? QByteArray() : authorization.mid(tokenAt + 7).split('"').value(0);
            if (denyUsersMe || deniedUsersMeTokens.contains(token)) {
                answerUsersMe(socket, 401, {});
            } else if (usersMeStatus != 0) {
                answerUsersMe(socket, usersMeStatus, {});
            } else if (!usersMeRawBody.isEmpty()) {
                answerUsersMe(socket, 200, usersMeRawBody);
            } else if (!users.isEmpty()) {
                const FakeUser *user = userByToken(token);
                if (!user) {
                    answerUsersMe(socket, 401, {});
                    return;
                }
                QJsonObject me{{QStringLiteral("Id"), user->id},
                               {QStringLiteral("Name"), user->name},
                               {QStringLiteral("Policy"), policyOf(user)},
                               {QStringLiteral("Configuration"), QJsonObject()}};
                if (!user->tag.isEmpty())
                    me.insert(QStringLiteral("PrimaryImageTag"), user->tag);
                insertHasPassword(&me);
                answerUsersMe(socket, 200, QJsonDocument(me).toJson(QJsonDocument::Compact));
            } else {
                QJsonObject me{
                    {QStringLiteral("Id"), QStringLiteral("d5ed5d4e2e5447b58e9f2b6f7bd5c96a")},
                    {QStringLiteral("Name"), QStringLiteral("demo")},
                    {QStringLiteral("Policy"), policyOf(nullptr)},
                    {QStringLiteral("Configuration"), QJsonObject()}};
                if (!userImageTag.isEmpty())
                    me.insert(QStringLiteral("PrimaryImageTag"), userImageTag);
                insertHasPassword(&me);
                answerUsersMe(socket, 200, QJsonDocument(me).toJson(QJsonDocument::Compact));
            }
            return;
        }
        // `/Users` itself, never the sharing route `/Playlists/{id}/Users`
        if (method == "GET" && route.split('?').first().endsWith("/Users")
            && !route.contains("/Playlists/")) {
            if (!hasSessionToken(authorization)) {
                respond(socket, 401, {});
                return;
            }
            usersListRoutes.append(route);
            if (usersListStatus != 200)
                respond(socket, usersListStatus, {});
            else
                respond(socket, 200,
                        usersListRawBody.isEmpty() ? fixture(QStringLiteral("users_list"))
                                                   : usersListRawBody,
                        usersListContentEncoding.isEmpty()
                            ? QByteArray()
                            : "Content-Encoding: " + usersListContentEncoding + "\r\n");
            return;
        }
        if (method == "GET" && route.endsWith("/Users/Public")) {
            ++publicUsersRequests;
            lastPublicUsersAuth = authorization;
            if (publicUsersStatus != 200) {
                respond(socket, publicUsersStatus, {});
            } else if (!publicUsersRawBody.isEmpty()) {
                respond(socket, 200, publicUsersRawBody);
            } else {
                QJsonArray list;
                for (const FakeUser &user : users) {
                    if (user.hidden)
                        continue;
                    QJsonObject entry{{QStringLiteral("Id"), user.id},
                                      {QStringLiteral("Name"), user.name},
                                      {QStringLiteral("HasPassword"), true}};
                    if (!user.tag.isEmpty())
                        entry.insert(QStringLiteral("PrimaryImageTag"), user.tag);
                    list.append(entry);
                }
                respond(socket, 200, QJsonDocument(list).toJson(QJsonDocument::Compact));
            }
            return;
        }
        if ((method == "POST" || method == "DELETE")
            && (route.contains("/UserImage?") || route.endsWith("/UserImage"))) {
            if (!hasSessionToken(authorization)) {
                respond(socket, 401, {});
                return;
            }
            userImageWrites.append(method + ' ' + route + '|' + contentType);
            if (method == "POST") {
                const QByteArray::FromBase64Result decoded =
                    QByteArray::fromBase64Encoding(body, QByteArray::AbortOnBase64DecodingErrors);
                if (!decoded || decoded.decoded.isEmpty() || !contentType.startsWith("image/")) {
                    respond(socket, 400, {});
                    return;
                }
                userImageUploadBodies.append(decoded.decoded);
            }
            if (userImageWriteStatus == 204) {
                const QString tag = method == "POST"
                                        ? QStringLiteral("avatar%1").arg(++userImageSerial)
                                        : QString();
                const qsizetype tokenAt = authorization.indexOf("Token=\"");
                const QByteArray token = authorization.mid(tokenAt + 7).split('"').value(0);
                bool inTable = false;
                for (FakeUser &user : users) {
                    if (user.token == token) {
                        user.tag = tag;
                        inTable = true;
                    }
                }
                if (!inTable)
                    userImageTag = tag;
            }
            respond(socket, userImageWriteStatus, {});
            return;
        }
        if (method == "GET" && (route.contains("/UserImage?") || route.endsWith("/UserImage"))) {
            ++userImageRequests;
            lastUserImageRoute = route;
            lastUserImageAuth = authorization;
            const QString id = capturedListingQuery(route).queryItemValue(QStringLiteral("userId"));
            bool hasAvatar = true;
            if (!users.isEmpty()) {
                hasAvatar = false;
                for (const FakeUser &user : users)
                    hasAvatar = hasAvatar || (user.id == id && !user.tag.isEmpty());
            }
            if (hasAvatar)
                respond(socket, 200, imageBodies.value(QStringLiteral("user"), kTinyPng),
                        "Cache-Control: public, max-age=31536000\r\n");
            else
                respond(socket, 404, {});
            return;
        }
        if ((method == "POST" && route.endsWith("/Users/Configuration"))
            || (method == "GET" && route.endsWith("/Localization/Cultures"))
            || route.contains("/DisplayPreferences/")) {
            accountCalls.append({method, route, authorization, contentType, body});
            if (holdAccount) {
                m_held.append(socket);
                return;
            }
            if (method == "POST") {
                if (onUserConfigurationPost)
                    onUserConfigurationPost(body);
                respond(socket, userConfigurationStatus, {});
            } else if (route.contains("/Localization/Cultures")) {
                if (culturesStatus != 0)
                    respond(socket, culturesStatus, {});
                else
                    respond(socket, 200,
                            culturesRawBody.isEmpty()
                                ? QByteArrayLiteral(
                                      "[{\"Name\":\"English\",\"DisplayName\":\"English\","
                                      "\"TwoLetterISOLanguageName\":\"en\","
                                      "\"ThreeLetterISOLanguageName\":\"eng\"},"
                                      "{\"Name\":\"Italian\",\"DisplayName\":\"Italian\","
                                      "\"TwoLetterISOLanguageName\":\"it\","
                                      "\"ThreeLetterISOLanguageName\":\"ita\"}]")
                                : culturesRawBody);
            } else if (displayPreferencesStatus != 0) {
                respond(socket, displayPreferencesStatus, {});
            } else {
                respond(socket, 200,
                        displayPreferencesRawBody.isEmpty()
                            ? QByteArrayLiteral(
                                  "{\"Id\":\"usersettings\",\"Client\":\"emby\","
                                  "\"CustomPrefs\":{\"homesection0\":\"smalllibrarytiles\","
                                  "\"homesection1\":\"resume\"}}")
                            : displayPreferencesRawBody);
            }
            return;
        }
        if (handleRemoteSubtitleRoute(socket, method, route, authorization))
            return;
        if (handleRemoteImageRoute(socket, method, route, authorization))
            return;
        if (handleItemImagesRoute(socket, method, route, authorization))
            return;
        if (handleDownloadRoute(socket, method, route, range, ifRange, authorization))
            return;
        if (method == "GET" && route.contains("/Audio/") && route.contains("/stream")) {
            audioStreamRoutes.append(route);
            audioStreamAuthorizations.append(authorization);
            respondBytes(socket, 200, audioStreamBody.isEmpty() ? silentWav(120) : audioStreamBody);
            return;
        }
        if (method == "GET" && route.contains("/Videos/") && route.contains("/stream")) {
            streamRoutes.append(route);
            streamAuthorizations.append(authorization);
            if (holdStreams)
                return;
            if (streamStatus != 0)
                respond(socket, streamStatus, {});
            else if (range.startsWith("bytes=0-0"))
                respondBytes(socket, 206, "x", "Content-Range: bytes 0-0/1000\r\n");
            else
                respondBytes(socket, 200, streamBody.isEmpty() ? QByteArray("x") : streamBody);
            return;
        }
        // The client's item reads (`GET /Items/{id}?userId=&fields=`), before GET /Items/{id} of the playlist routes
        if (method == "GET" && route.contains("/Items/") && route.contains("userId=")
            && route.contains("fields=MediaStreams")) {
            if (externalSubtitleStreams < 0) {
                respond(socket, 404, {});
                return;
            }
            ++mediaStreamsReads;
            mediaStreamsRoute = route;
            if (m_subtitleSavePending && m_subtitleReadsUntilVisible-- <= 0) {
                m_subtitleSavePending = false;
                ++externalSubtitleStreams;
            }
            QJsonArray streams{QJsonObject{{QStringLiteral("Type"), QStringLiteral("Video")},
                                           {QStringLiteral("Index"), 0}},
                               QJsonObject{{QStringLiteral("Type"), QStringLiteral("Subtitle")},
                                           {QStringLiteral("Index"), 1},
                                           {QStringLiteral("IsExternal"), false}}};
            for (int index = 0; index < externalSubtitleStreams; ++index)
                streams.append(QJsonObject{{QStringLiteral("Type"), QStringLiteral("Subtitle")},
                                           {QStringLiteral("Index"), 2 + index},
                                           {QStringLiteral("IsExternal"), true}});
            respondBytes(socket, 200,
                         QJsonDocument(QJsonObject{{QStringLiteral("MediaStreams"), streams}})
                             .toJson(QJsonDocument::Compact),
                         "Content-Type: application/json\r\n");
            return;
        }
        if (method == "GET" && route.contains("/Items/") && route.contains("userId=")
            && route.contains("fields=Trickplay")) {
            ++trickplayMetadataRequests;
            trickplayMetadataRoute = route;
            respond(socket, trickplayMetadataStatus,
                    trickplayMetadataStatus == 200 ? trickplayMetadataBody : QByteArray());
            return;
        }
        // Before the listing routes: `/Playlists/{id}/Items?` would read as the Items family
        if (handlePlaylistRoute(socket, method, route, body, authorization, contentType))
            return;
        // The listing routes classify by fragment; `listingFamily` keeps the order so the more specific fragments win (/Items/Latest before /Items, /Sessions before the POST-only playback routes never match a GET)
        const QString listingFamily = classifyListingRoute(route);
        if (method == "GET" && !listingFamily.isEmpty()) {
            ++listingRequests;
            lastListingRoute.insert(listingFamily, route);
            listingRoutes[listingFamily].append(route);
            lastListingAuth.insert(listingFamily, authorization);
            if (listingFamily == QLatin1String("Items"))
                itemsRoutes.append(route);
            if (listingFamily == QLatin1String("Items") && snapshotItemsReads) {
                m_snapshots.append({socket, itemsByIdBody(route)});
                return;
            }
            if (holdListings || heldFamilies.contains(listingFamily) || holdFirstListings-- > 0) {
                m_held.append(socket);
                return;
            }
            const std::pair<int, QByteArray> custom =
                listingFamily == QLatin1String("Items") && itemsResponder
                    ? itemsResponder(route)
                    : std::pair<int, QByteArray>{};
            if (listingStatus.contains(listingFamily)) {
                respond(socket, listingStatus.value(listingFamily), {});
            } else if (custom.first != 0) {
                respond(socket, custom.first, custom.second);
            } else if (listingFamily == QLatin1String("Items")
                       && route.contains("includeItemTypes=Playlist") && !denyListings
                       && !redirectListings) {
                respond(socket, 200, playlistsListingBody(route));
            } else if (listingFamily == QLatin1String("Episodes") && generatedEpisodeTotal >= 0
                       && !denyListings && !redirectListings) {
                respond(socket, 200, generatedEpisodesBody(route));
            } else if (listingFamily == QLatin1String("Items") && route.contains("genreIds=")
                       && itemsByGenre.contains(capturedListingQuery(route).queryItemValue(
                           QStringLiteral("genreIds"), QUrl::FullyDecoded))) {
                respond(socket, 200,
                        fixture(itemsByGenre.value(capturedListingQuery(route).queryItemValue(
                            QStringLiteral("genreIds"), QUrl::FullyDecoded))));
            } else if (listingFamily == QLatin1String("Genres") && generatedGenreTotal >= 0
                       && !denyListings && !redirectListings) {
                respond(socket, 200, generatedGenresBody(route));
            } else if (listingFamily == QLatin1String("Items") && route.contains("personIds=")
                       && personItems.contains(capturedListingQuery(route).queryItemValue(
                           QStringLiteral("includeItemTypes")))
                       && !denyListings && !redirectListings) {
                respond(socket, 200, personItemsBody(route));
            } else if (listingFamily == QLatin1String("Items") && route.contains("searchTerm=")
                       && itemsByType.contains(capturedListingQuery(route).queryItemValue(
                           QStringLiteral("includeItemTypes")))) {
                respond(socket, 200,
                        fixture(itemsByType.value(capturedListingQuery(route).queryItemValue(
                            QStringLiteral("includeItemTypes")))));
            } else if (listingFamily == QLatin1String("Items") && !itemsById.isEmpty()
                       && route.contains("ids=") && !denyListings && !redirectListings) {
                respond(socket, 200, itemsByIdBody(route));
            } else if (listingFamily == QLatin1String("Items") && generatedItemTotal >= 0
                       && !denyListings && !redirectListings) {
                respond(socket, 200,
                        generatedItemsBody(route, generatedItemTotal,
                                           generatedAvailable >= 0 ? generatedAvailable
                                                                   : generatedItemTotal));
            } else if (listingFamily == QLatin1String("Resume") && generatedResumeTotal >= 0
                       && !denyListings && !redirectListings) {
                respond(socket, 200,
                        generatedItemsBody(route, generatedResumeTotal, generatedResumeTotal));
            } else if (redirectListings) {
                respond(socket, 302, {},
                        QByteArrayLiteral("Location: https://unexpected.invalid/") + route.mid(1)
                            + QByteArrayLiteral("\r\n"));
            } else if (denyListings) {
                respond(socket, 401, {});
            } else if (listingRawBody.contains(listingFamily)) {
                respond(socket, 200, listingRawBody.value(listingFamily));
            } else if (listingFamily == QLatin1String("Intros")
                       && !listingFixtures.contains(listingFamily)) {
                // A server without an intros plugin, until a test names the `intros` fixture: every new playback asks for them
                respond(
                    socket, 200,
                    QByteArrayLiteral("{\"Items\":[],\"TotalRecordCount\":0,\"StartIndex\":0}"));
            } else if (listingFamily == QLatin1String("ItemCollections")
                       && !listingFixtures.contains(listingFamily)) {
                // No item belongs to a collection until a test names the `item_collections` fixture: a row on every details page would move the other tests' focus and screenshots
                respond(
                    socket, 200,
                    QByteArrayLiteral("{\"Items\":[],\"TotalRecordCount\":0,\"StartIndex\":0}"));
            } else {
                respond(socket, 200, fixture(listingFixtures.value(listingFamily)));
            }
            return;
        }
        if (method == "POST" && route.endsWith("/Sessions/Capabilities/Full")) {
            ++capabilitiesRequests;
            lastCapabilitiesBody = body;
            lastCapabilitiesAuth = authorization;
            respond(socket, 204, {});
            return;
        }
        if (method == "POST" && route.endsWith("/Sessions/Logout")) {
            logoutAuthorizations.append(authorization);
            if (!holdLogout)
                respond(socket, hasSessionToken(authorization) ? 204 : 401, {});
            return;
        }
        if (method == "GET" && route.contains("/Items/") && route.endsWith("/MetadataEditor")) {
            if (!hasSessionToken(authorization)) {
                respond(socket, 401, {});
                return;
            }
            metadataEditorRequests.append(route);
            if (metadataEditorStatus != 200)
                respond(socket, metadataEditorStatus, {});
            else
                respond(socket, 200,
                        metadataEditorBody.isEmpty() ? fixture(QStringLiteral("metadata_editor"))
                                                     : metadataEditorBody);
            return;
        }
        if (method == "POST" && route.contains("/Items/RemoteSearch/Apply/")) {
            if (!hasSessionToken(authorization)) {
                respond(socket, 401, {});
                return;
            }
            remoteSearchApplies.append(body);
            respond(socket, remoteSearchApplyStatus, {});
            return;
        }
        if ((method == "POST" || method == "DELETE") && route.contains("/Items/")
            && route.contains("/Images/")) {
            if (!hasSessionToken(authorization)) {
                respond(socket, 401, {});
                return;
            }
            if (method == "POST") {
                imageUploads.append(route + '|' + contentType + '|'
                                    + QByteArray::number(body.size()));
                const QByteArray::FromBase64Result decoded =
                    QByteArray::fromBase64Encoding(body, QByteArray::AbortOnBase64DecodingErrors);
                if (!decoded || decoded.decoded.isEmpty() || !contentType.startsWith("image/")) {
                    respond(socket, 400, {});
                    return;
                }
                imageUploadBodies.append(decoded.decoded);
            } else {
                imageDeletes.append(route);
            }
            respond(socket, imageWriteStatus, {});
            return;
        }
        if (method == "POST" && route.contains("/Videos/") && route.endsWith("/Subtitles")) {
            if (!hasSessionToken(authorization)) {
                respond(socket, 401, {});
                return;
            }
            subtitleUploads.append(body);
            respond(socket, subtitleWriteStatus, {});
            return;
        }
        if ((method == "DELETE" && route.contains("/Videos/")
             && route.endsWith("/AlternateSources"))
            || (method == "POST" && route.contains("/Videos/MergeVersions?"))) {
            if (!hasSessionToken(authorization)) {
                respond(socket, 401, {});
                return;
            }
            versionWrites.append(method + ' ' + route);
            respond(socket, versionWriteStatus, {});
            return;
        }
        if (method == "DELETE" && route.contains("/Videos/") && route.contains("/Subtitles/")) {
            if (!hasSessionToken(authorization)) {
                respond(socket, 401, {});
                return;
            }
            subtitleDeletes.append(route);
            respond(socket, subtitleWriteStatus, {});
            return;
        }
        if (method == "POST"
            && (route.contains("/Items/RemoteSearch/Movie")
                || route.contains("/Items/RemoteSearch/Series")
                || route.contains("/Items/RemoteSearch/BoxSet")
                || route.contains("/Items/RemoteSearch/Person"))) {
            if (!hasSessionToken(authorization)) {
                respond(socket, 401, {});
                return;
            }
            remoteSearchRoutes.append(route);
            remoteSearchBodies.append(body);
            if (remoteSearchStreams) {
                const auto send = [this, socket] {
                    socket->write(QByteArray(256 * 1024, ' '));
                    remoteSearchStreamed += 256 * 1024;
                };
                socket->write(
                    QByteArrayLiteral("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n"
                                      "Content-Length: 100000000\r\n\r\n"));
                send();
                auto *timer = new QTimer(socket);
                QObject::connect(timer, &QTimer::timeout, socket, send);
                timer->start(150);
                return;
            }
            respond(socket, remoteSearchStatus, remoteSearchResults);
            return;
        }
        if (method == "POST" && route.contains("/Items/") && route.contains("/Refresh?")) {
            if (!hasSessionToken(authorization)) {
                respond(socket, 401, {});
                return;
            }
            refreshRequests.append(route);
            respond(socket, refreshStatus, {});
            return;
        }
        if (method == "POST" && route.contains("/Items/")) {
            const QByteArray tail = route.mid(route.indexOf("/Items/") + 7);
            if (!tail.contains('/') && !tail.contains('?')) {
                if (!hasSessionToken(authorization)) {
                    respond(socket, 401, {});
                    return;
                }
                itemUpdates.append(body);
                respond(socket, itemUpdateStatus, {});
                return;
            }
        }
        if (method == "POST" && route.endsWith("/Collections")) {
            if (!hasSessionToken(authorization)) {
                respond(socket, 401, {});
                return;
            }
            collectionCreates.append(body);
            if (holdCollectionWrites) {
                m_held.append(socket);
                return;
            }
            respond(socket, collectionCreateStatus,
                    QByteArrayLiteral("{\"Id\":\"11112222333344445555666677778888\"}"));
            return;
        }
        if (method == "POST" && route.contains("/Collections/") && route.contains("/Items?")) {
            if (!hasSessionToken(authorization)) {
                respond(socket, 401, {});
                return;
            }
            collectionAdds.append(route);
            if (holdCollectionWrites) {
                m_held.append(socket);
                return;
            }
            respond(socket, collectionAddStatus, {});
            return;
        }
        if (method == "DELETE" && route.contains("/Collections/") && route.contains("/Items?")) {
            if (!hasSessionToken(authorization)) {
                respond(socket, 401, {});
                return;
            }
            collectionRemoves.append(route);
            respond(socket, collectionRemoveStatus, {});
            return;
        }
        if ((method == "POST" || method == "DELETE") && route.contains("/UserFavoriteItems/")) {
            favoriteWrites.append({method, route, authorization});
            if (holdFavoriteWrites) {
                m_held.append(socket);
                return;
            }
            if (redirectFavoriteWrites) {
                respond(socket, 302, {}, "Location: https://unexpected.invalid/favorite\r\n");
                return;
            }
            if (favoriteWriteStatus != 200 && favoriteWriteStatus != 204) {
                respond(socket, favoriteWriteStatus, {});
                return;
            }
            const QByteArray encodedId = route.split('/').last();
            const QString id = QString::fromUtf8(encodedId).toLower();
            const bool isFavorite = method == "POST";
            if (itemsById.contains(id)) {
                QJsonObject item = QJsonDocument::fromJson(itemsById.value(id)).object();
                QJsonObject userData = item.value(QStringLiteral("UserData")).toObject();
                userData.insert(QStringLiteral("IsFavorite"), isFavorite);
                item.insert(QStringLiteral("UserData"), userData);
                itemsById.insert(id, QJsonDocument(item).toJson(QJsonDocument::Compact));
            }
            if (favoriteWriteStatus == 204) {
                respond(socket, 204, {});
            } else if (!favoriteWriteRawBody.isEmpty()) {
                respond(socket, 200, favoriteWriteRawBody);
            } else {
                respond(socket, 200,
                        QJsonDocument(QJsonObject{{QStringLiteral("ItemId"), id},
                                                  {QStringLiteral("IsFavorite"), isFavorite}})
                            .toJson(QJsonDocument::Compact));
            }
            return;
        }
        if ((method == "POST" || method == "DELETE") && route.contains("/UserPlayedItems/")) {
            playedWrites.append({method, route, authorization});
            if (holdPlayedWrites) {
                m_held.append(socket);
                return;
            }
            if (redirectPlayedWrites) {
                respond(socket, 302, {}, "Location: https://unexpected.invalid/played\r\n");
                return;
            }
            if (playedWriteStatus != 200 && playedWriteStatus != 204) {
                respond(socket, playedWriteStatus, {});
                return;
            }
            const QString id =
                QString::fromUtf8(route.split('?').first().split('/').last()).toLower();
            const bool isPlayed = method == "POST";
            if (itemsById.contains(id)) {
                QJsonObject item = QJsonDocument::fromJson(itemsById.value(id)).object();
                QJsonObject userData = item.value(QStringLiteral("UserData")).toObject();
                userData.insert(QStringLiteral("Played"), isPlayed);
                userData.insert(QStringLiteral("PlaybackPositionTicks"), 0);
                userData.insert(QStringLiteral("PlayedPercentage"), isPlayed ? 100 : 0);
                item.insert(QStringLiteral("UserData"), userData);
                itemsById.insert(id, QJsonDocument(item).toJson(QJsonDocument::Compact));
            }
            if (playedWriteStatus == 204) {
                respond(socket, 204, {});
            } else if (!playedWriteRawBody.isEmpty()) {
                respond(socket, 200, playedWriteRawBody);
            } else {
                respond(socket, 200,
                        QJsonDocument(QJsonObject{{QStringLiteral("ItemId"), id},
                                                  {QStringLiteral("Played"), isPlayed}})
                            .toJson(QJsonDocument::Compact));
            }
            return;
        }
        if (method == "POST" && route.contains("/UserItems/")
            && route.split('?').first().endsWith("/UserData")) {
            const QJsonObject data = QJsonDocument::fromJson(body).object();
            userDataWrites.append({route, data});
            if (playedWriteStatus != 200 && playedWriteStatus != 204) {
                respond(socket, playedWriteStatus, {});
                return;
            }
            if (!userDataRawBody.isEmpty()) {
                respond(socket, 200, userDataRawBody);
                return;
            }
            const QList<QByteArray> parts = route.split('?').first().split('/');
            const QString id = QString::fromUtf8(parts.at(parts.size() - 2)).toLower();
            respond(socket, 200,
                    QJsonDocument(QJsonObject{{QStringLiteral("ItemId"), id},
                                              {QStringLiteral("Played"),
                                               data.value(QStringLiteral("Played"))},
                                              {QStringLiteral("PlaybackPositionTicks"),
                                               data.value(QStringLiteral("PlaybackPositionTicks"))},
                                              {QStringLiteral("PlayedPercentage"), 25.0}})
                        .toJson(QJsonDocument::Compact));
            return;
        }
        if (method == "POST"
            && (route.endsWith("/Sessions/Playing") || route.endsWith("/Sessions/Playing/Progress")
                || route.endsWith("/Sessions/Playing/Stopped"))) {
            reportLog.append({route, body, authorization, contentType});
            const bool stopped = route.endsWith("/Stopped");
            if (stopped)
                ++stoppedRequests;
            if (holdReports) {
                m_held.append(socket);
                return;
            }
            if (redirectReports) {
                respond(socket, 302, {},
                        "Location: https://unexpected.invalid/Sessions/Playing\r\n");
            } else if (stopped && stoppedRequests == 1 && firstStoppedStatus != 0) {
                respond(socket, firstStoppedStatus, {});
            } else {
                respond(socket, reportStatus, {});
            }
            return;
        }
        static const QRegularExpression playstateRoute(
            QStringLiteral("/Sessions/[^/?]+/Playing/[A-Za-z]+(\\?.*)?$"));
        if (method == "POST" && playstateRoute.match(QString::fromUtf8(route)).hasMatch()) {
            remoteCommandRoutes.append(route);
            remoteCommandAuthorizations.append(authorization);
            if (holdRemoteCommands)
                m_held.append(socket);
            else if (redirectRemoteCommands)
                respond(socket, 302, {}, "Location: https://unexpected.invalid/remote\r\n");
            else
                respond(socket, remoteCommandStatus, {});
            return;
        }
        if (method == "POST" && route.contains("/Sessions/") && route.endsWith("/Command")) {
            sessionCommandRoutes.append(route);
            sessionCommandBodies.append(body);
            sessionCommandAuthorizations.append(authorization);
            respond(socket, hasSessionToken(authorization) ? sessionCommandStatus : 401, {});
            return;
        }
        if (method == "POST" && route.contains("/Sessions/") && route.endsWith("/Message")) {
            sessionMessageRoutes.append(route);
            sessionMessageBodies.append(body);
            respond(socket, hasSessionToken(authorization) ? sessionMessageStatus : 401, {});
            return;
        }
        static const QRegularExpression sessionUserRoute(
            QStringLiteral("/Sessions/[^/?]+/User/[^/?]+$"));
        if ((method == "POST" || method == "DELETE")
            && sessionUserRoute.match(QString::fromUtf8(route)).hasMatch()) {
            sessionUserRequests.append(method + ' ' + route);
            respond(socket, hasSessionToken(authorization) ? sessionUserStatus : 401, {});
            return;
        }
        if (method == "POST" && route.contains("/Sessions/") && route.contains("/Playing?")) {
            sessionPlayRoutes.append(route);
            sessionPlayAuthorizations.append(authorization);
            respond(socket, sessionPlayStatus, {});
            return;
        }
        if (method == "GET" && route.endsWith("/SyncPlay/List")) {
            ++syncPlayListRequests;
            respond(socket, syncPlayListStatus,
                    syncPlayListBody.isEmpty() ? fixture(QStringLiteral("syncplay_group_list"))
                                               : syncPlayListBody);
            return;
        }
        if (method == "GET" && route.endsWith("/GetUtcTime")) {
            ++utcTimeRequests;
            if (utcTimeNow && utcTimeStatus == 200) {
                const QString now = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
                respond(
                    socket, 200,
                    QJsonDocument(QJsonObject{{QStringLiteral("RequestReceptionTime"), now},
                                              {QStringLiteral("ResponseTransmissionTime"), now}})
                        .toJson(QJsonDocument::Compact));
                return;
            }
            respond(socket, utcTimeStatus,
                    utcTimeBody.isEmpty() ? fixture(QStringLiteral("get_utc_time")) : utcTimeBody);
            return;
        }
        if (method == "POST" && route.contains("/SyncPlay/")) {
            const QString name = QString::fromUtf8(route.mid(route.lastIndexOf('/') + 1));
            syncPlayRequests.append(
                {name, QJsonDocument::fromJson(body).object(), authorization, contentType});
            if (holdSyncPlay) {
                m_held.append(socket);
                return;
            }
            const bool groupReply = syncPlayStatus == 200 && name == QLatin1String("New");
            respond(socket, syncPlayStatus,
                    groupReply ? fixture(QStringLiteral("syncplay_group")) : QByteArray());
            return;
        }
        if (method == "GET" && route.endsWith("/System/Endpoint")) {
            endpointRoutes.append(route);
            endpointAuthorizations.append(authorization);
            if (holdEndpoint && hasSessionToken(authorization))
                return;
            if (!hasSessionToken(authorization))
                respond(socket, 401, {});
            else if (endpointStatus != 0)
                respond(socket, endpointStatus, {});
            else if (!endpointRawBody.isEmpty())
                respond(socket, 200, endpointRawBody);
            else
                respond(
                    socket, 200,
                    QJsonDocument(QJsonObject{{QStringLiteral("IsLocal"), false},
                                              {QStringLiteral("IsInNetwork"), endpointInNetwork}})
                        .toJson(QJsonDocument::Compact));
            return;
        }
        if (method == "GET" && route.contains("/Playback/BitrateTest")) {
            bitrateTestRoutes.append(route);
            bitrateTestAuthorizations.append(authorization);
            if (!hasSessionToken(authorization)) {
                respondBytes(socket, 401, {});
                return;
            }
            if (holdBitrateTest)
                return;
            const qint64 size =
                capturedListingQuery(route).queryItemValue(QStringLiteral("size")).toLongLong();
            if (bitrateTestStatus != 0)
                respondBytes(socket, bitrateTestStatus, {});
            else if (size < 1 || size > 100'000'000)
                respondBytes(socket, 400, {});
            else if (bitrateTestStallAfter >= 0)
                socket->write(QByteArray(
                    "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Length: "
                    + QByteArray::number(size) + "\r\n\r\n"
                    + QByteArray(qMin<qint64>(bitrateTestStallAfter, size), '\x5a')));
            else
                respondBytes(socket, 200, QByteArray(size + bitrateTestExtra, '\x5a'));
            return;
        }
        if (method == "GET" && route.contains("/MediaSegments/")) {
            ++mediaSegmentsRequests;
            mediaSegmentsAuth = authorization;
            // As 12.4 does: a comma-joined list of segment types is a 400, one parameter per type is not
            if (route.contains("includeSegmentTypes=Intro%2C")
                || route.contains("includeSegmentTypes=Intro,")) {
                respond(socket, 400, QByteArray());
                return;
            }
            respond(socket, mediaSegmentsStatus,
                    mediaSegmentsStatus == 200 ? mediaSegmentsBody : QByteArray());
            return;
        }
        if (method == "GET" && route.contains("/Videos/") && route.contains("/Attachments/")) {
            attachmentRoutes.append(route);
            attachmentAuthorizations.append(authorization);
            if (!hasSessionToken(authorization))
                respond(socket, 401, {});
            else if (holdAttachments)
                m_heldAttachments.append({socket, route});
            else
                respondAttachment(socket, route);
            return;
        }
        if (method == "GET" && route.contains("/Videos/") && route.contains("/Subtitles/")) {
            ++subtitleDownloadRequests;
            subtitleDownloadAuth = authorization;
            subtitleDownloadRoutes.append(route);
            if (holdSubtitleDownload)
                m_heldSubtitles.append(socket);
            else
                respondSubtitleDownload(socket);
            return;
        }
        if (method == "GET" && route.contains("/Videos/") && route.contains("/Trickplay/")) {
            ++trickplayTileRequests;
            trickplayTileAuth = authorization;
            respond(socket, trickplayTileStatus,
                    trickplayTileStatus == 200 ? trickplayTileBody : QByteArray());
            return;
        }
        if (method == "POST" && route.endsWith("/PlaybackInfo")) {
            ++playbackInfoRequests;
            lastPlaybackInfoRoute = route;
            lastPlaybackInfoAuth = authorization;
            lastPlaybackInfoBody = body;
            lastPlaybackInfoContentType = contentType;
            if (holdPlaybackInfo)
                return;
            if (redirectPlaybackInfo) {
                respond(socket, 302, {},
                        "Location: https://unexpected.invalid/Items/x/PlaybackInfo\r\n");
            } else if (playbackInfoStatus != 0) {
                respond(socket, playbackInfoStatus, {});
            } else if (!playbackInfoRawBody.isEmpty()) {
                respond(socket, 200, playbackInfoRawBody);
            } else {
                respond(socket, 200, fixture(playbackInfoFixture));
            }
            return;
        }
        if (method == "GET" && route.contains("/UserViews?")) {
            ++viewRequests;
            lastViewsAuth = authorization;
            lastViewsRoute = route;
            if (holdViews)
                return;
            if (redirectViewsOffHost) {
                respond(socket, 302, {}, "Location: https://unexpected.invalid/UserViews\r\n");
            } else if (denyViews) {
                respond(socket, 401, {});
            } else {
                respond(socket, 200,
                        viewsRawBody.isEmpty() ? fixture(QStringLiteral("user_views"))
                                               : viewsRawBody);
            }
            return;
        }
        if (method == "GET" && route.contains("/Images/")) {
            ++imageRequests;
            lastImageRoute = route;
            imageRoutes.append(route);
            lastImageAuth = authorization;
            lastImageCookie = cookie;
            if (redirectImages) {
                respond(socket, 302, {}, "Location: https://unexpected.invalid/image.png\r\n");
            } else if (imageStatus != 200) {
                respond(socket, imageStatus, {});
            } else {
                // Cache-Control mirrors what the server sends for a tagged image
                respond(socket, 200, itemImage(route),
                        "Cache-Control: public, max-age=31536000\r\n");
            }
            return;
        }
        respond(socket, 404, {});
    }

    // The body of an image request: the one set for the item and type, else the generic one
    QByteArray itemImage(const QByteArray &route) const
    {
        const QString path = QString::fromLatin1(route.left(route.indexOf('?')));
        const qsizetype itemAt = path.indexOf(QStringLiteral("/Items/"));
        const qsizetype typeAt = path.indexOf(QStringLiteral("/Images/"));
        if (itemAt >= 0 && typeAt > itemAt) {
            const QString id = path.mid(itemAt + 7, typeAt - itemAt - 7);
            const QString type = path.mid(typeAt + 8).section(QLatin1Char('/'), 0, 0);
            if (imageBodies.contains(id + QLatin1Char('/') + type))
                return imageBodies.value(id + QLatin1Char('/') + type);
            if (imageBodies.contains(id))
                return imageBodies.value(id);
        }
        return imageBody.isEmpty() ? kTinyPng : imageBody;
    }

    // The server comes last so it is destroyed first: its child sockets may still emit `disconnected` while it dies, and the slots touch the members above
    QHash<QTcpSocket *, QByteArray> m_buffers;
    QHash<QTcpSocket *, FakeSocketConnection *> m_wsTaken;
    QList<QPointer<QTcpSocket>> m_held;
    QList<QPointer<QTcpSocket>> m_heldSubtitles;
    QList<std::pair<QPointer<QTcpSocket>, QByteArray>> m_heldAttachments;
    QList<QPair<QPointer<QTcpSocket>, QByteArray>> m_snapshots;
    QList<HeldPlaylistWrite> m_heldPlaylistWrites;
    QList<HeldPlaylistWrite> m_heldPlaylistEntries;
    QList<HeldPlaylistWrite> m_heldPlaylistShareReads;
    QList<HeldAnswer> m_heldUsersMe;
    quint64 m_nextFakeId = 0;
    QTcpServer m_server;
    QList<FakeSocketConnection *> m_wsConnections;
};

inline bool prepare(Kinefin::JellyfinClient &client, const FakeJellyfin &server)
{
    if (!client.setDeviceIdentity(QStringLiteral("Kinefin test"), QStringLiteral("stable-test-id"),
                                  QStringLiteral("0.0.1")))
        return false;
    return client.connectToServer(server.url(QStringLiteral("/jellyfin")));
}

const QString kPlayItem = QStringLiteral("c7dd3b1ac7dd3b1a9d42f2ab74f8a1b9");
// The second version of kPlayItem in twoVersionsPlaybackInfo
const QString kPlayVersion = QStringLiteral("a1b2c3d4e5f60718293a4b5c6d7e8f90");

// A PlaybackInfo reply for kPlayItem with two versions, as Jellyfin 12.4 lists them: its own file (the item id as source id) first, then kPlayVersion; both direct-play, unless `firstTranscodes` (the first one then only transcodes)
inline QByteArray twoVersionsPlaybackInfo(bool firstTranscodes = false)
{
    QJsonObject reply =
        QJsonDocument::fromJson(fixture(QStringLiteral("playbackinfo_direct"))).object();
    const QJsonObject direct =
        reply.value(QStringLiteral("MediaSources")).toArray().at(0).toObject();
    QJsonObject own = direct;
    own.insert(QStringLiteral("Id"), kPlayItem);
    own.insert(QStringLiteral("Name"), QStringLiteral("Director's Cut"));
    if (firstTranscodes) {
        const QJsonObject transcode =
            QJsonDocument::fromJson(fixture(QStringLiteral("playbackinfo_transcode")))
                .object()
                .value(QStringLiteral("MediaSources"))
                .toArray()
                .at(0)
                .toObject();
        own.insert(QStringLiteral("SupportsDirectPlay"), false);
        own.insert(QStringLiteral("SupportsDirectStream"), false);
        own.insert(QStringLiteral("TranscodingUrl"),
                   transcode.value(QStringLiteral("TranscodingUrl"))
                       .toString()
                       .replace(QStringLiteral("c1b2a3d4e5f6071829304a5b6c7d8e9f"), kPlayItem));
    }
    QJsonObject version = direct;
    version.insert(QStringLiteral("Id"), kPlayVersion);
    version.insert(QStringLiteral("Name"), QStringLiteral("Theatrical"));
    reply.insert(QStringLiteral("MediaSources"), QJsonArray{own, version});
    return QJsonDocument(reply).toJson(QJsonDocument::Compact);
}

// The access token of tests/fixtures/authenticate_success.json
const QByteArray kFixtureToken = "f2f4b7c1ee8a4d0bb2a5f9d1f9e0e2ab";
const QByteArray kTokenField = QByteArray("Token=\"") + kFixtureToken + QByteArray("\"");

// Connects and logs in; QTRY_* macros cannot live in a helper that returns a value
inline bool login(Kinefin::JellyfinClient &client, const FakeJellyfin &server)
{
    QSignalSpy ready(&client, &Kinefin::JellyfinClient::serverReady);
    QSignalSpy loggedIn(&client, &Kinefin::JellyfinClient::loginSucceeded);
    const bool prepared = prepare(client, server);
    if (!prepared)
        qWarning() << "login: prepare failed";
    if (!QTest::qWaitFor([&] { return ready.size() == 1; }, 5000)) {
        qWarning() << "login: serverReady never arrived; prepared =" << prepared
                   << "requests seen by the fake:" << server.upgradeAttempts << server.viewRequests
                   << server.capabilitiesRequests;
        return false;
    }
    if (!client.authenticate(QStringLiteral("fixture-user"), QStringLiteral("fixture-password"))) {
        qWarning() << "login: authenticate refused by the client";
        return false;
    }
    if (!QTest::qWaitFor([&] { return loggedIn.size() == 1; }, 5000)) {
        qWarning() << "login: loginSucceeded never arrived; authenticated"
                   << client.isAuthenticated()
                   << "logins seen by the fake:" << server.successfulLogins;
        return false;
    }
    return true;
}

// A valid direct-play response plus a padding field: the only thing wrong with it is its size
inline QByteArray paddedPlaybackInfo(int paddingBytes)
{
    QJsonObject object =
        QJsonDocument::fromJson(fixture(QStringLiteral("playbackinfo_direct"))).object();
    object.insert(QStringLiteral("Padding"), QString(paddingBytes, QLatin1Char('a')));
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

} // namespace
