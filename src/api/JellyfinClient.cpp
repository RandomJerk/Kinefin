// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "JellyfinClient.h"

#include "api/DisplayName.h"

#include <QDate>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QLoggingCategory>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSslError>
#include <QStringConverter>
#include <QUrlQuery>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <string>
#include <utility>

Q_LOGGING_CATEGORY(apiLog, "kinefin.api")

namespace Kinefin {
namespace {
// The unplayed episode count of a series or a season in a user data object: a whole number from 0 to 1,000,000, else -1
int unplayedCountOf(const QJsonObject &userData)
{
    const QJsonValue value = userData.value(QStringLiteral("UnplayedItemCount"));
    if (!value.isDouble())
        return -1;
    const double count = value.toDouble();
    return count >= 0 && count <= 1'000'000 && count == std::floor(count) ? int(count) : -1;
}

constexpr int MaxResponseBytes = 1'048'576;
// A bit rate test step that is cut short (by its time limit or by the open's budget) counts what arrived only when it ran at least this long from the headers: a few bytes of the first burst over a few milliseconds say nothing of the connection
constexpr qint64 MinCutMeasureMs = 1000;
// A trickplay tile is a JPEG of a whole grid of thumbnails: above the response cap, so it passes its own to attach
constexpr int MaxTrickplayTileBytes = 2 * 1024 * 1024;
constexpr int MaxRecommendationCategories = 20;
constexpr int MaxRecommendationItems = 100;
constexpr int MaxSuggestions = 100;
constexpr int MaxUpcomingEpisodes = 100;
// The server asks the provider (OpenSubtitles) while the request waits and sends nothing meanwhile: the usual 15 s transfer timeout is too short for that round trip
constexpr int RemoteSubtitleTimeoutMs = 60'000;
const QString publicSuffix = QStringLiteral("/System/Info/Public");

bool validServerUrl(const QUrl &url)
{
    // A dot segment, even percent-encoded, would let a reverse proxy resolve the base to another app on the same origin
    const QStringList segments = url.path(QUrl::FullyDecoded).split(QLatin1Char('/'));
    return url.isValid() && !url.isRelative()
           && (url.scheme() == QLatin1String("http") || url.scheme() == QLatin1String("https"))
           && !url.host().isEmpty() && url.userName().isEmpty() && url.password().isEmpty()
           && !url.hasQuery() && !url.hasFragment() && url.port(-1) != 0
           && !segments.contains(QLatin1String(".")) && !segments.contains(QLatin1String(".."));
}

bool validHeaderField(const QString &field)
{
    if (field.isEmpty() || field.size() > 128)
        return false;
    for (const QChar c : field) {
        if (c.unicode() < 0x20 || c.unicode() == 0x7f || c == QLatin1Char('"')
            || c == QLatin1Char('\\'))
            return false;
    }
    return true;
}

QUrl normalizedBase(QUrl url)
{
    QString path = url.path();
    while (path.endsWith(QLatin1Char('/')))
        path.chop(1);
    url.setPath(path);
    return url;
}

bool isLoopback(const QUrl &url)
{
    if (url.host().compare(QLatin1String("localhost"), Qt::CaseInsensitive) == 0)
        return true;
    QHostAddress address;
    return address.setAddress(url.host()) && address.isLoopback();
}

bool parseObject(QNetworkReply *reply, QJsonObject *object)
{
    const QByteArray bytes = reply->read(MaxResponseBytes + 1);
    if (bytes.size() > MaxResponseBytes)
        return false;
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(bytes, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject())
        return false;
    *object = document.object();
    return true;
}

bool parseArray(QNetworkReply *reply, QJsonArray *array)
{
    const QByteArray bytes = reply->read(MaxResponseBytes + 1);
    if (bytes.size() > MaxResponseBytes)
        return false;
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(bytes, &error);
    if (error.error != QJsonParseError::NoError || !document.isArray())
        return false;
    // Every entry must be an object: a bare array of anything else is malformed contract
    for (const QJsonValue &value : document.array()) {
        if (!value.isObject())
            return false;
    }
    *array = document.array();
    return true;
}

// A bare JSON boolean, which parseObject and parseArray refuse: at most 16 bytes, exactly `true` or `false` once trimmed
bool parseBareBool(QNetworkReply *reply, bool *value)
{
    const QByteArray bytes = reply->read(17);
    if (bytes.size() > 16)
        return false;
    const QByteArray word = bytes.trimmed();
    if (word != "true" && word != "false")
        return false;
    *value = word == "true";
    return true;
}

// The query token vocabularies: exactly the 12.4 OpenAPI enums (ItemFields, BaseItemKind, ImageType) plus the upstream ItemFilter enum the `filters` parameter rides (the spec leaves it a plain string). A member outside its set is refused without a request
bool isValidTokenFromSet(const QString &token, std::initializer_list<QStringView> set)
{
    for (QStringView name : set) {
        if (QStringView(token.constData(), qsizetype(token.size())) == name)
            return true;
    }
    return false;
}

bool isValidItemFieldToken(const QString &token)
{
    return isValidTokenFromSet(token, {
                                          u"AirTime",
                                          u"CanDelete",
                                          u"CanDownload",
                                          u"ChannelInfo",
                                          u"Chapters",
                                          u"Trickplay",
                                          u"ChildCount",
                                          u"CumulativeRunTimeTicks",
                                          u"CustomRating",
                                          u"DateCreated",
                                          u"DateLastMediaAdded",
                                          u"DisplayPreferencesId",
                                          u"Etag",
                                          u"ExternalUrls",
                                          u"Genres",
                                          u"ItemCounts",
                                          u"MediaSourceCount",
                                          u"MediaSources",
                                          u"OriginalTitle",
                                          u"Overview",
                                          u"ParentId",
                                          u"Path",
                                          u"People",
                                          u"PlayAccess",
                                          u"ProductionLocations",
                                          u"ProviderIds",
                                          u"PrimaryImageAspectRatio",
                                          u"RecursiveItemCount",
                                          u"Settings",
                                          u"SeriesStudio",
                                          u"SortName",
                                          u"SpecialEpisodeNumbers",
                                          u"Studios",
                                          u"Taglines",
                                          u"Tags",
                                          u"RemoteTrailers",
                                          u"MediaStreams",
                                          u"SeasonUserData",
                                          u"DateLastRefreshed",
                                          u"DateLastSaved",
                                          u"RefreshState",
                                          u"ChannelImage",
                                          u"EnableMediaSourceDisplay",
                                          u"Width",
                                          u"Height",
                                          u"ExtraIds",
                                          u"LocalTrailerCount",
                                          u"IsHD",
                                          u"SpecialFeatureCount",
                                      });
}

bool isValidBaseItemKindToken(const QString &token)
{
    return isValidTokenFromSet(token, {
                                          u"AggregateFolder",
                                          u"Audio",
                                          u"AudioBook",
                                          u"BasePluginFolder",
                                          u"Book",
                                          u"BoxSet",
                                          u"Channel",
                                          u"ChannelFolderItem",
                                          u"CollectionFolder",
                                          u"Episode",
                                          u"Folder",
                                          u"Genre",
                                          u"ManualPlaylistsFolder",
                                          u"Movie",
                                          u"LiveTvChannel",
                                          u"LiveTvProgram",
                                          u"MusicAlbum",
                                          u"MusicArtist",
                                          u"MusicGenre",
                                          u"MusicVideo",
                                          u"Person",
                                          u"Photo",
                                          u"PhotoAlbum",
                                          u"Playlist",
                                          u"PlaylistsFolder",
                                          u"Program",
                                          u"Recording",
                                          u"Season",
                                          u"Series",
                                          u"Studio",
                                          u"Trailer",
                                          u"TvChannel",
                                          u"TvProgram",
                                          u"UserRootFolder",
                                          u"UserView",
                                          u"Video",
                                          u"Year",
                                      });
}

bool isValidItemFilterToken(const QString &token)
{
    return isValidTokenFromSet(token, {
                                          u"IsFolder",
                                          u"IsNotFolder",
                                          u"IsUnplayed",
                                          u"IsPlayed",
                                          u"IsFavorite",
                                          u"IsResumable",
                                          u"Likes",
                                          u"Dislikes",
                                          u"IsFavoriteOrLikes",
                                      });
}

bool isValidSortOrderToken(const QString &token)
{
    return token == QLatin1String("Ascending") || token == QLatin1String("Descending");
}

bool isValidSortByToken(const QString &token)
{
    // The spec leaves sortBy a free string; the shape rule keeps query injection out
    if (token.isEmpty() || token.size() > 64)
        return false;
    for (const QChar c : token) {
        if (!c.isLetterOrNumber() && c != QLatin1Char('_'))
            return false;
    }
    return true;
}

bool isValidImageTypeToken(const QString &token)
{
    return isValidTokenFromSet(token, {
                                          u"Primary",
                                          u"Art",
                                          u"Backdrop",
                                          u"Banner",
                                          u"Logo",
                                          u"Thumb",
                                          u"Disc",
                                          u"Box",
                                          u"Screenshot",
                                          u"Menu",
                                          u"Chapter",
                                          u"BoxRear",
                                          u"Profile",
                                      });
}

bool isValidImageFormatToken(const QString &token)
{
    return token == QLatin1String("jpg") || token == QLatin1String("gif")
           || token == QLatin1String("png") || token == QLatin1String("webp");
}

bool isValidImageTagToken(const QString &token)
{
    if (token.size() > 64)
        return false;
    for (const QChar c : token) {
        if (!c.isLetterOrNumber() && c != QLatin1Char('-'))
            return false;
    }
    return true;
}

// The avatar tag of a user: ASCII letters, digits and '-' only, so it is safe in a URL and in a cache key
bool isValidUserImageTag(QStringView tag)
{
    if (tag.isEmpty() || tag.size() > 64)
        return false;
    for (const QChar character : tag) {
        const char16_t c = character.unicode();
        const bool allowed = (c >= u'0' && c <= u'9') || (c >= u'a' && c <= u'z')
                             || (c >= u'A' && c <= u'Z') || c == u'-';
        if (!allowed)
            return false;
    }
    return true;
}

// A user name from the server as it is sent back to it (the sign-in form, the stored session), so it keeps every character: bounded, with no control character, and one that shows as something (see displayName); empty when it does not qualify. Remote text: shown as plain text, through displayName
QString validUserName(const QJsonValue &value)
{
    const QString name = value.toString();
    if (name.size() > MaxUserNameChars)
        return {};
    for (const QChar c : name) {
        const char16_t u = c.unicode();
        if (u < 0x20 || (u >= 0x7f && u <= 0x9f) || u == 0x2028 || u == 0x2029)
            return {};
    }
    return displayName(name).isEmpty() ? QString() : name;
}

QString validUserImageTag(const QJsonValue &value)
{
    const QString tag = value.toString();
    return isValidUserImageTag(tag) ? tag : QString();
}

// `Policy.IsAdministrator` of a UserDto: false when the policy or the flag is absent or the flag is not a bool
bool userIsAdministrator(const QJsonObject &user)
{
    const QJsonValue flag =
        user.value(QStringLiteral("Policy")).toObject().value(QStringLiteral("IsAdministrator"));
    return flag.isBool() && flag.toBool();
}

// `Policy.EnableContentDownloading` of a UserDto: false when the policy or the flag is absent or the flag is not a bool
bool userCanDownload(const QJsonObject &user)
{
    const QJsonValue flag = user.value(QStringLiteral("Policy"))
                                .toObject()
                                .value(QStringLiteral("EnableContentDownloading"));
    return flag.isBool() && flag.toBool();
}

// `Policy.EnableSubtitleManagement` of a UserDto: false when absent or not a bool
bool userCanManageSubtitles(const QJsonObject &user)
{
    const QJsonValue flag = user.value(QStringLiteral("Policy"))
                                .toObject()
                                .value(QStringLiteral("EnableSubtitleManagement"));
    return flag.isBool() && flag.toBool();
}

// `Policy.EnableVideoPlaybackTranscoding` of a UserDto: false when absent or not a bool
bool userCanTranscode(const QJsonObject &user)
{
    const QJsonValue flag = user.value(QStringLiteral("Policy"))
                                .toObject()
                                .value(QStringLiteral("EnableVideoPlaybackTranscoding"));
    return flag.isBool() && flag.toBool();
}

// `Policy.EnableCollectionManagement` of a UserDto: false when absent or not a bool
bool userCanManageCollections(const QJsonObject &user)
{
    const QJsonValue flag = user.value(QStringLiteral("Policy"))
                                .toObject()
                                .value(QStringLiteral("EnableCollectionManagement"));
    return flag.isBool() && flag.toBool();
}

// `Policy.EnableUserPreferenceAccess` of a UserDto: false when absent or not a bool
bool userCanEditProfile(const QJsonObject &user)
{
    const QJsonValue flag = user.value(QStringLiteral("Policy"))
                                .toObject()
                                .value(QStringLiteral("EnableUserPreferenceAccess"));
    return flag.isBool() && flag.toBool();
}

// `HasConfiguredPassword` of a UserDto: only a bool false says there is none, so the current password is asked for whenever it is unclear
bool userHasPassword(const QJsonObject &user)
{
    const QJsonValue flag = user.value(QStringLiteral("HasConfiguredPassword"));
    return !flag.isBool() || flag.toBool();
}

// `Policy.SyncPlayAccess` of a UserDto: one of the three values the server knows, else empty
QString userSyncPlayAccess(const QJsonObject &user)
{
    const QString access = user.value(QStringLiteral("Policy"))
                               .toObject()
                               .value(QStringLiteral("SyncPlayAccess"))
                               .toString();
    return access == QLatin1String("CreateAndJoinGroups") || access == QLatin1String("JoinGroups")
                   || access == QLatin1String("None")
               ? access
               : QString();
}

// Splits a comma-separated query value into tokens, refusing empty members
bool splitTokenList(const QString &value, QList<QString> *tokens)
{
    *tokens = value.split(QLatin1Char(','), Qt::KeepEmptyParts);
    for (const QString &token : *tokens) {
        if (token.isEmpty() || token.trimmed() != token)
            return false;
    }
    return true;
}

// Aborts a request whose body passes `maxBytes` while it arrives: the transfer timeout counts only silence, so without this a server could stream a body without end into memory; the read buffer is held just past the cap (unless the caller already limited it further), so a stalled event loop cannot let the HTTP thread buffer more; the aborted reply is marked, since an abort alone looks like a timeout or any other cancel
void capDownload(QNetworkReply *reply, qint64 maxBytes)
{
    if (reply->readBufferSize() == 0 || reply->readBufferSize() > maxBytes + 1)
        reply->setReadBufferSize(maxBytes + 1);
    // A body announced past the cap ends at once: with the read buffer held at the cap, Qt hands a longer body over only when the transfer times out
    QObject::connect(reply, &QNetworkReply::metaDataChanged, reply, [reply, maxBytes] {
        const QVariant length = reply->header(QNetworkRequest::ContentLengthHeader);
        if (length.isValid() && length.toLongLong() > maxBytes) {
            reply->setProperty("capExceeded", true);
            reply->abort();
        }
    });
    QObject::connect(reply, &QNetworkReply::downloadProgress, reply,
                     [reply, maxBytes](qint64 received, qint64) {
                         if (received > maxBytes) {
                             reply->setProperty("capExceeded", true);
                             reply->abort();
                         }
                     });
}

// Whether the body of a reply that capDownload watched passed `maxBytes`: the cap aborted it (marked), or the whole body was already in when the check ran
bool passedCap(QNetworkReply *reply, qint64 maxBytes)
{
    return reply->property("capExceeded").toBool()
           || (reply->error() == QNetworkReply::NoError && reply->bytesAvailable() > maxBytes);
}

// Qt warns about any POST without a content type, an empty one included
QNetworkReply *postEmpty(QNetworkAccessManager &network, QNetworkRequest request)
{
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    return network.post(request, QByteArray());
}

QNetworkReply *postJson(QNetworkAccessManager &network, QNetworkRequest request,
                        const QJsonObject &body)
{
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    return network.post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
}

// A list of Jellyfin ids for a playlist call: at most MaxPlaylistWriteIds, each valid, and not empty unless `allowEmpty`
bool validPlaylistIds(const QStringList &ids, bool allowEmpty)
{
    if ((ids.isEmpty() && !allowEmpty) || ids.size() > MaxPlaylistWriteIds)
        return false;
    for (const QString &id : ids) {
        if (!isValidJellyfinId(id))
            return false;
    }
    return true;
}

// The key a playlist id is tracked by: a GUID may be written dashed or dashless, and in either case
QString playlistKey(const QString &playlistId)
{
    return QString(playlistId).remove(QLatin1Char('-')).toLower();
}

// The provider ids of a RemoteSearchResult: a few identifier names, each a bounded value
bool validProviderKey(const QString &key)
{
    static const QRegularExpression pattern(QStringLiteral("\\A[A-Za-z][A-Za-z0-9_]{0,63}\\z"));
    return pattern.match(key).hasMatch();
}

bool validProviderIds(const QVariantMap &ids)
{
    if (ids.isEmpty() || ids.size() > 8)
        return false;
    for (auto it = ids.cbegin(); it != ids.cend(); ++it) {
        if (!validProviderKey(it.key()) || !it.value().canConvert<QString>())
            return false;
        const QString value = it.value().toString();
        if (value.isEmpty() || value.size() > 128)
            return false;
    }
    return true;
}

// Text of the MetadataEditor reply or a remote search result: trimmed, 1 to `limit` characters on one line with no control character and no refused character (see isRefusedNameCharacter), else empty
QString metadataEditorText(const QJsonValue &value, int limit)
{
    const QString text = value.toString().trimmed();
    if (text.isEmpty() || text.size() > limit)
        return {};
    for (const char32_t c : text.toStdU32String()) {
        const QChar::Category category = QChar::category(c);
        if (category == QChar::Other_Control || category == QChar::Separator_Line
            || category == QChar::Separator_Paragraph || isRefusedNameCharacter(c))
            return {};
    }
    return text;
}

// The rating names and the providers of a MetadataEditorInfo, see fetchMetadataEditor
void parseMetadataEditor(const QJsonObject &info, QStringList *ratings, QVariantList *providers)
{
    for (const QJsonValue &entry : info.value(QStringLiteral("ParentalRatingOptions")).toArray()) {
        if (ratings->size() == MaxRatingOptions)
            break;
        const QString name = metadataEditorText(entry.toObject().value(QStringLiteral("Name")), 64);
        if (!name.isEmpty() && !ratings->contains(name))
            ratings->append(name);
    }
    static const QStringList kinds{QStringLiteral("Movie"),  QStringLiteral("Series"),
                                   QStringLiteral("Season"), QStringLiteral("Episode"),
                                   QStringLiteral("BoxSet"), QStringLiteral("Person")};
    QSet<QString> keys;
    for (const QJsonValue &entry : info.value(QStringLiteral("ExternalIdInfos")).toArray()) {
        if (providers->size() == MaxProviderOptions)
            break;
        const QJsonObject object = entry.toObject();
        const QString key = object.value(QStringLiteral("Key")).toString();
        const QString name = metadataEditorText(object.value(QStringLiteral("Name")), 128);
        if (!validProviderKey(key) || name.isEmpty() || keys.contains(key))
            continue;
        keys.insert(key);
        const QString type = object.value(QStringLiteral("Type")).toString();
        providers->append(
            QVariantMap{{QStringLiteral("key"), key},
                        {QStringLiteral("name"), name},
                        {QStringLiteral("type"), kinds.contains(type) ? type : QString()}});
    }
}

constexpr qint64 MaxImageBytes = 20LL * 1024 * 1024;

// The image types the editor writes
bool isEditableImageType(const QString &type)
{
    static const QStringList types{
        QStringLiteral("Primary"), QStringLiteral("Backdrop"),  QStringLiteral("Logo"),
        QStringLiteral("Banner"),  QStringLiteral("Thumb"),     QStringLiteral("Disc"),
        QStringLiteral("Art"),     QStringLiteral("Box"),       QStringLiteral("BoxRear"),
        QStringLiteral("Menu"),    QStringLiteral("Screenshot")};
    return types.contains(type);
}

// A backdrop and a screenshot hold several images told apart by an index, every other type holds one
bool imageTypeHasIndex(const QString &type)
{
    return type == QLatin1String("Backdrop") || type == QLatin1String("Screenshot");
}

// A write on an image of a type with several images moves the others: while one is out, no other write on that type of the item goes out, since the server's order of the two would decide which image it touches
bool imageWriteInFlight(const QSet<QString> &pending, const QString &itemId, const QString &type)
{
    if (!imageTypeHasIndex(type))
        return false;
    const QString prefix = itemId + QLatin1Char('|') + type + QLatin1Char('|');
    return std::ranges::any_of(pending,
                               [&prefix](const QString &key) { return key.startsWith(prefix); });
}

// The image types Jellyfin accepts here; `appending` lets a type with several images take -1, which a write sends without an index (the server adds the image after the others)
bool validImageTarget(const QString &type, int index, bool appending = false)
{
    if (!isEditableImageType(type))
        return false;
    if (!imageTypeHasIndex(type))
        return index == -1;
    return (index >= 0 && index <= MaxImageIndex) || (appending && index == -1);
}

constexpr int MaxRemoteImageOffers = 1000;
constexpr int MaxRemoteImageUrlChars = 2048;
const QString remoteImagesFamily = QStringLiteral("RemoteImages");
const QString remoteImageProvidersFamily = QStringLiteral("RemoteImageProviders");
const QString itemImagesFamily = QStringLiteral("ItemImages");

QString normalizedItemId(const QString &itemId)
{
    return QString(itemId).remove(QLatin1Char('-')).toLower();
}

// A query value percent-encoded in full: QUrlQuery leaves '+' as it is, which the server reads as a space
QString encodedQueryValue(const QString &value)
{
    return QString::fromLatin1(QUrl::toPercentEncoding(value));
}

// A provider name of a reply: at most MaxRemoteImageNameChars characters, else empty
QString remoteImageProviderName(const QJsonValue &value)
{
    const QString name = value.toString();
    return name.size() <= MaxRemoteImageNameChars ? name : QString();
}

// The language of a provider image: letters and hyphens, at most 16, else empty
QString remoteImageLanguage(const QJsonValue &value)
{
    const QString language = value.toString();
    if (language.size() > 16)
        return {};
    for (const QChar c : language) {
        const bool letter = (c >= QLatin1Char('a') && c <= QLatin1Char('z'))
                            || (c >= QLatin1Char('A') && c <= QLatin1Char('Z'));
        if (!letter && c != QLatin1Char('-'))
            return {};
    }
    return language;
}

// A whole number of a reply held to 0..max (anything that is not a number is 0)
int clampedCount(const QJsonValue &value, int max)
{
    return int(qBound(0.0, std::floor(value.toDouble()), double(max)));
}

// One image of a RemoteImages reply as the caller sees it (without its offer id), with the full-size URL in `url` for the offer store alone. False when the entry has no usable URL: it could not be downloaded anyway
bool remoteImageEntry(const QJsonObject &object, QString *url, QVariantMap *entry)
{
    const auto field = [&object](QLatin1String name) { return object.value(name); };
    *url = field(QLatin1String("Url")).toString();
    const QUrl full(*url);
    if (url->isEmpty() || url->size() > MaxRemoteImageUrlChars || !full.isValid()
        || (full.scheme() != QLatin1String("http") && full.scheme() != QLatin1String("https"))
        || full.host().isEmpty())
        return false;
    // The preview is the server's thumbnail, else the image itself, and only an https URL on a provider domain is handed out
    QString preview = field(QLatin1String("ThumbnailUrl")).toString();
    if (preview.isEmpty())
        preview = *url;
    const QUrl thumbnail(preview);
    const bool previewOk =
        preview.size() <= MaxRemoteImageUrlChars && JellyfinClient::isProviderImageUrl(thumbnail);
    const QString ratingType = field(QLatin1String("RatingType")).toString();
    entry->clear();
    entry->insert(QStringLiteral("provider"),
                  remoteImageProviderName(field(QLatin1String("ProviderName"))));
    entry->insert(QStringLiteral("thumbnailUrl"),
                  previewOk ? thumbnail.toString(QUrl::FullyEncoded) : QString());
    entry->insert(QStringLiteral("width"), clampedCount(field(QLatin1String("Width")), 65535));
    entry->insert(QStringLiteral("height"), clampedCount(field(QLatin1String("Height")), 65535));
    entry->insert(QStringLiteral("language"),
                  remoteImageLanguage(field(QLatin1String("Language"))));
    // A score is out of 10, a count of likes is a whole number held to what a page can show
    const double rating = field(QLatin1String("CommunityRating")).toDouble();
    const bool likes = ratingType == QLatin1String("Likes");
    entry->insert(QStringLiteral("rating"),
                  likes ? qBound(0.0, std::floor(rating), 1e6) : qBound(0.0, rating, 10.0));
    entry->insert(QStringLiteral("voteCount"),
                  clampedCount(field(QLatin1String("VoteCount")), std::numeric_limits<int>::max()));
    const bool knownRatingType = ratingType == QLatin1String("Score") || likes;
    entry->insert(QStringLiteral("ratingType"), knownRatingType ? ratingType : QString());
    return true;
}

// One ImageInfo of an item's image list as the caller sees it. False for an entry the editor cannot address: a type it does not write (the chapter images of a movie go this way) or a type with several images that has no valid index. The file path of the server is never copied
bool itemImageEntry(const QJsonObject &object, QVariantMap *entry)
{
    const QString type = object.value(QLatin1String("ImageType")).toString();
    if (!isEditableImageType(type))
        return false;
    int index = -1;
    if (imageTypeHasIndex(type)) {
        const QJsonValue value = object.value(QLatin1String("ImageIndex"));
        const double raw = value.toDouble(-1);
        if (!value.isDouble() || raw != std::floor(raw) || raw < 0 || raw > MaxImageIndex)
            return false;
        index = int(raw);
    }
    const QString tag = object.value(QLatin1String("ImageTag")).toString();
    const bool validTag = !tag.isEmpty() && isValidImageTagToken(tag);
    const int width = clampedCount(object.value(QLatin1String("Width")), 65535);
    const int height = clampedCount(object.value(QLatin1String("Height")), 65535);
    const double size = std::floor(object.value(QLatin1String("Size")).toDouble());
    entry->clear();
    entry->insert(QStringLiteral("imageType"), type);
    entry->insert(QStringLiteral("imageIndex"), index);
    entry->insert(QStringLiteral("imageTag"), validTag ? tag : QString());
    entry->insert(QStringLiteral("width"), width);
    entry->insert(QStringLiteral("height"), height);
    entry->insert(QStringLiteral("size"), qlonglong(qBound(0.0, size, 1e13)));
    return true;
}

// The MIME type of the image data, told apart by its signature; empty when it is not a JPEG, PNG or WebP
QString imageMimeType(const QByteArray &data)
{
    if (data.size() >= 3 && static_cast<uchar>(data.at(0)) == 0xff
        && static_cast<uchar>(data.at(1)) == 0xd8 && static_cast<uchar>(data.at(2)) == 0xff)
        return QStringLiteral("image/jpeg");
    if (data.size() >= 8 && data.left(8) == QByteArray::fromHex("89504e470d0a1a0a"))
        return QStringLiteral("image/png");
    if (data.size() >= 12 && data.left(4) == "RIFF" && data.mid(8, 4) == "WEBP")
        return QStringLiteral("image/webp");
    return {};
}

// The body of an image POST: a local JPEG, PNG or WebP of at most MaxImageBytes, read once and told apart by its signature, then base64, because 12.4 reads the body of SetItemImage and PostUserImage through GetFromBase64Stream
bool readImageUpload(const QUrl &fileUrl, QByteArray *base64Body, QString *mime)
{
    if (!fileUrl.isLocalFile())
        return false;
    QFile file(fileUrl.toLocalFile());
    if (!file.open(QIODevice::ReadOnly) || file.size() <= 0 || file.size() > MaxImageBytes)
        return false;
    const QByteArray data = file.read(MaxImageBytes + 1);
    if (data.size() > MaxImageBytes)
        return false;
    const QString type = imageMimeType(data);
    if (type.isEmpty())
        return false;
    *base64Body = data.toBase64();
    *mime = type;
    return true;
}

// A create has no playlist yet: it takes one slot of its own, which no id can collide with
QString playlistWriteKey(bool isCreate, const QString &playlistId)
{
    return isCreate ? QStringLiteral("+create") : playlistKey(playlistId);
}
} // namespace

bool JellyfinClient::isValidServerUrl(const QUrl &url)
{
    return validServerUrl(url);
}

// Public discovery is unauthenticated, so a scheme/port upgrade is safe on the same hostname. Never accept a different host or a TLS downgrade
bool JellyfinClient::allowedPublicRedirect(const QUrl &from, const QUrl &to)
{
    if (!validServerUrl(to) || from.host().compare(to.host(), Qt::CaseInsensitive) != 0)
        return false;
    if (from.scheme() == QLatin1String("https") && to.scheme() != QLatin1String("https"))
        return false;
    return to.path().endsWith(publicSuffix);
}

QUrl JellyfinClient::baseForPublicEndpoint(const QUrl &endpoint)
{
    if (!validServerUrl(endpoint) || !endpoint.path().endsWith(publicSuffix))
        return {};
    QUrl url(endpoint);
    QString path = url.path();
    path.chop(publicSuffix.size());
    url.setPath(path);
    return normalizedBase(url);
}

bool isValidHeaderField(const QString &field)
{
    return validHeaderField(field);
}

bool isValidFilterText(const QString &text)
{
    if (text.isEmpty() || text.size() > MaxFilterValueChars)
        return false;
    for (const QChar c : text) {
        const char16_t u = c.unicode();
        if (u < 0x20 || (u >= 0x7f && u <= 0x9f) || u == 0x2028 || u == 0x2029 || u == u'|')
            return false;
    }
    return true;
}

QString normalizedPlaylistName(const QString &name)
{
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty() || !QStringView(trimmed).isValidUtf16())
        return {};
    qsizetype codePoints = 0;
    bool visible = false;
    for (qsizetype i = 0; i < trimmed.size(); ++i) {
        char32_t cp = trimmed.at(i).unicode();
        if (QChar::isHighSurrogate(cp) && i + 1 < trimmed.size()) {
            cp = QChar::surrogateToUcs4(trimmed.at(i), trimmed.at(i + 1));
            ++i;
        }
        if (++codePoints > MaxPlaylistNameChars)
            return {};
        switch (QChar::category(cp)) {
        case QChar::Other_Control:
        case QChar::Other_Format:
        case QChar::Other_Surrogate:
        case QChar::Other_NotAssigned:
        case QChar::Separator_Line:
        case QChar::Separator_Paragraph:
            return {};
        default:
            break;
        }
        if (QChar::isNonCharacter(cp))
            return {};
        visible = visible || !QChar::isSpace(cp);
    }
    return visible ? trimmed : QString();
}

ThemeMedia parseThemeMedia(const QJsonObject &reply)
{
    const auto read = [](const QJsonValue &value, QStringList *ids, QString *ownerId) {
        const QJsonObject result = value.toObject();
        if (const QString owner = result.value(QStringLiteral("OwnerId")).toString();
            isValidJellyfinId(owner))
            *ownerId = owner;
        const QJsonArray items = result.value(QStringLiteral("Items")).toArray();
        for (const QJsonValue &item : items) {
            if (ids->size() >= MaxThemeMediaIds)
                break;
            const QString id = item.toObject().value(QStringLiteral("Id")).toString();
            if (isValidJellyfinId(id) && !ids->contains(id))
                ids->append(id);
        }
    };
    ThemeMedia media;
    read(reply.value(QStringLiteral("ThemeSongsResult")), &media.songIds, &media.songOwnerId);
    read(reply.value(QStringLiteral("ThemeVideosResult")), &media.videoIds, &media.videoOwnerId);
    return media;
}

JellyfinClient::JellyfinClient(QObject *parent) : QObject(parent)
{
    m_reportRetryTimer.setSingleShot(true);
    connect(&m_reportRetryTimer, &QTimer::timeout, this, [this] { sendNextPlaybackReport(); });
    connect(this, &JellyfinClient::loginSucceeded, this, [this] { reportCapabilities(); });
    // Every request of the client goes through m_network. The error is accepted only while the setting is on; otherwise it is remembered, so a reply that ends in an error afterwards is told from a plain failure
    connect(&m_network, &QNetworkAccessManager::sslErrors, this, [this](QNetworkReply *reply) {
        if (m_ignoreCertificateErrors)
            reply->ignoreSslErrors();
        else
            reply->setProperty("certificateRejected", true);
    });
}

JellyfinClient::~JellyfinClient()
{
    disconnectFromServer();
}

bool JellyfinClient::setDeviceIdentity(const QString &name, const QString &id,
                                       const QString &version)
{
    if (m_state == State::Authenticating || m_state == State::Authenticated
        || m_state == State::QuickStarting || m_state == State::QuickPending
        || m_state == State::QuickAuthenticating || !validHeaderField(name) || !validHeaderField(id)
        || !validHeaderField(version))
        return false;
    m_deviceName = name;
    m_deviceId = id;
    m_version = version;
    return true;
}

void JellyfinClient::setIgnoreCertificateErrors(bool ignore)
{
    if (ignore == m_ignoreCertificateErrors)
        return;
    m_ignoreCertificateErrors = ignore;
    // A kept-alive connection accepted with an invalid certificate would carry the next requests without a new handshake: off, the pool starts over
    if (!ignore)
        m_network.clearConnectionCache();
    Q_EMIT ignoreCertificateErrorsChanged(ignore);
}

void JellyfinClient::setAllowInsecureHttp(bool allowed)
{
    // This opt-in is scoped to the current server and resets on disconnect
    if (m_state == State::Disconnected || m_state == State::Probing || m_state == State::Ready)
        m_allowInsecureHttp = allowed;
}

bool JellyfinClient::connectToServer(const QUrl &baseUrl)
{
    if (!validServerUrl(baseUrl))
        return false;
    disconnectFromServer();
    m_base = normalizedBase(baseUrl);
    m_state = State::Probing;
    startProbe(endpoint(publicSuffix), m_generation, 0);
    return true;
}

void JellyfinClient::startProbe(const QUrl &url, quint64 generation, int redirects)
{
    // The sslErrors of the manager (see the constructor) fire only for a certificate that failed verification, never for a port that does not speak TLS
    QNetworkReply *reply = m_network.get(requestFor(url, false));
    attach(reply, generation, [this, generation, redirects](QNetworkReply *finished) {
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (finished->error() != QNetworkReply::NoError
            && finished->property("certificateRejected").toBool()) {
            failProbe(0, QStringLiteral("Server certificate rejected"), true);
            return;
        }
        const QVariant redirect = finished->attribute(QNetworkRequest::RedirectionTargetAttribute);
        if (status >= 300 && status < 400 && redirect.isValid()) {
            const QUrl target = finished->url().resolved(redirect.toUrl());
            if (redirects >= MaxPublicRedirects
                || !allowedPublicRedirect(finished->url(), target)) {
                failProbe(status, QStringLiteral("Unsafe or excessive server redirect"));
                return;
            }
            startProbe(target, generation, redirects + 1);
            return;
        }
        if (status != 200 || finished->error() != QNetworkReply::NoError) {
            failProbe(status, QStringLiteral("Server identification request failed"));
            return;
        }
        QJsonObject data;
        if (!parseObject(finished, &data)
            || data.value(QStringLiteral("Id")).toString().trimmed().isEmpty()) {
            failProbe(status, QStringLiteral("Invalid Jellyfin server identity"));
            return;
        }
        const QUrl resolvedBase = baseForPublicEndpoint(finished->url());
        if (resolvedBase.isEmpty()) {
            failProbe(status, QStringLiteral("Invalid resolved API base"));
            return;
        }
        m_base = resolvedBase;
        m_serverId = data.value(QStringLiteral("Id")).toString();
        m_state = State::Ready;
        Q_EMIT serverReady(m_serverId);
    });
}

bool JellyfinClient::transportAllowsAuthentication() const
{
    return m_base.scheme() == QLatin1String("https") || isLoopback(m_base) || m_allowInsecureHttp;
}

QByteArray JellyfinClient::identityAuthorization() const
{
    return QByteArray("MediaBrowser Client=\"Kinefin\", Device=\"") + m_deviceName.toUtf8()
           + "\", DeviceId=\"" + m_deviceId.toUtf8() + "\", Version=\"" + m_version.toUtf8() + "\"";
}

QByteArray JellyfinClient::tokenAuthorization() const
{
    return identityAuthorization() + ", Token=\"" + m_token + "\"";
}

bool JellyfinClient::authenticate(const QString &username, const QString &password)
{
    // An empty password is valid: the server signs in an account that has none when `Pw` is empty
    if (m_state != State::Ready || m_deviceId.isEmpty() || username.isEmpty())
        return false;
    if (!transportAllowsAuthentication()) {
        Q_EMIT requestFailed(
            0, QStringLiteral("Credentials require HTTPS or an explicit insecure-HTTP opt-in"));
        return false;
    }
    m_state = State::Authenticating;
    const QJsonObject data{{QStringLiteral("Username"), username},
                           {QStringLiteral("Pw"), password}};
    QNetworkRequest request =
        requestFor(endpoint(QStringLiteral("/Users/AuthenticateByName")), false);
    request.setRawHeader("Authorization", identityAuthorization());
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    QNetworkReply *reply =
        m_network.post(request, QJsonDocument(data).toJson(QJsonDocument::Compact));
    attach(reply, m_generation,
           [this](QNetworkReply *finished) { finishAuthentication(finished); });
    return true;
}

bool JellyfinClient::initiateQuickConnect()
{
    if (m_state != State::Ready || m_deviceId.isEmpty())
        return false;
    // Both the eventual bearer token and the Quick Connect secret are credentials
    if (!transportAllowsAuthentication()) {
        Q_EMIT requestFailed(
            0, QStringLiteral("Quick Connect requires HTTPS or an explicit insecure-HTTP opt-in"));
        return false;
    }
    m_state = State::QuickStarting;
    QNetworkRequest request = requestFor(endpoint(QStringLiteral("/QuickConnect/Initiate")), false);
    request.setRawHeader("Authorization", identityAuthorization());
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    QNetworkReply *reply = m_network.post(request, QByteArrayLiteral("{}"));
    attach(reply, m_generation, [this](QNetworkReply *finished) {
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status != 200 || finished->error() != QNetworkReply::NoError) {
            m_state = State::Ready;
            Q_EMIT requestFailed(status, QStringLiteral("Quick Connect initiation failed"));
            return;
        }
        QJsonObject data;
        if (!parseObject(finished, &data)) {
            m_state = State::Ready;
            Q_EMIT requestFailed(status,
                                 QStringLiteral("Invalid Quick Connect initiation response"));
            return;
        }
        const QString code = data.value(QStringLiteral("Code")).toString();
        const QString secret = data.value(QStringLiteral("Secret")).toString();
        const QJsonValue approved = data.value(QStringLiteral("Authenticated"));
        if (!validHeaderField(code) || code.size() > 32 || !validHeaderField(secret)
            || (!approved.isUndefined() && !approved.isBool()) || approved.toBool()) {
            m_state = State::Ready;
            Q_EMIT requestFailed(status, QStringLiteral("Invalid Quick Connect pairing identity"));
            return;
        }
        m_quickConnectSecret = secret.toUtf8();
        m_state = State::QuickPending;
        // Expose only the short user-facing pairing code, never the secret
        Q_EMIT quickConnectCodeReady(code);
    });
    return true;
}

bool JellyfinClient::pollQuickConnect()
{
    if (m_state != State::QuickPending || m_quickPollInFlight || m_quickConnectSecret.isEmpty())
        return false;
    QUrl url = endpoint(QStringLiteral("/QuickConnect/Connect"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("secret"), QString::fromUtf8(m_quickConnectSecret));
    url.setQuery(query);
    m_quickPollInFlight = true;
    QNetworkReply *reply = m_network.get(requestFor(url, false));
    attach(reply, m_generation, [this](QNetworkReply *finished) {
        m_quickPollInFlight = false;
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status != 200 || finished->error() != QNetworkReply::NoError) {
            cancelQuickConnect();
            Q_EMIT requestFailed(status, QStringLiteral("Quick Connect status request failed"));
            return;
        }
        QJsonObject data;
        if (!parseObject(finished, &data)
            || !data.value(QStringLiteral("Authenticated")).isBool()) {
            cancelQuickConnect();
            Q_EMIT requestFailed(status, QStringLiteral("Invalid Quick Connect status response"));
            return;
        }
        const QJsonValue echoedSecret = data.value(QStringLiteral("Secret"));
        if (!echoedSecret.isUndefined()
            && (!echoedSecret.isString()
                || echoedSecret.toString().toUtf8() != m_quickConnectSecret)) {
            cancelQuickConnect();
            Q_EMIT requestFailed(status,
                                 QStringLiteral("Mismatched Quick Connect pairing identity"));
            return;
        }
        if (!data.value(QStringLiteral("Authenticated")).toBool()) {
            Q_EMIT quickConnectAwaitingApproval();
            return;
        }
        exchangeQuickConnectSecret();
    });
    return true;
}

void JellyfinClient::exchangeQuickConnectSecret()
{
    if (m_state != State::QuickPending || m_quickConnectSecret.isEmpty())
        return;
    m_state = State::QuickAuthenticating;
    QNetworkRequest request =
        requestFor(endpoint(QStringLiteral("/Users/AuthenticateWithQuickConnect")), false);
    request.setRawHeader("Authorization", identityAuthorization());
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    const QJsonObject data{{QStringLiteral("Secret"), QString::fromUtf8(m_quickConnectSecret)}};
    QNetworkReply *reply =
        m_network.post(request, QJsonDocument(data).toJson(QJsonDocument::Compact));
    attach(reply, m_generation,
           [this](QNetworkReply *finished) { finishAuthentication(finished); });
}

void JellyfinClient::finishAuthentication(QNetworkReply *finished)
{
    const bool quick = m_state == State::QuickAuthenticating;
    const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    clearQuickConnectSecret();
    m_state = State::Ready;
    if (status != 200 || finished->error() != QNetworkReply::NoError) {
        Q_EMIT requestFailed(status, quick ? QStringLiteral("Quick Connect authentication failed")
                                           : QStringLiteral("Authentication failed"));
        return;
    }
    QJsonObject result;
    if (!parseObject(finished, &result)) {
        Q_EMIT requestFailed(status, QStringLiteral("Invalid authentication response"));
        return;
    }
    const QString token = result.value(QStringLiteral("AccessToken")).toString();
    const QJsonObject user = result.value(QStringLiteral("User")).toObject();
    const QString userId = user.value(QStringLiteral("Id")).toString();
    const QString reportedServerId = result.value(QStringLiteral("ServerId")).toString();
    if (token.isEmpty() || userId.isEmpty() || reportedServerId != m_serverId
        || !validHeaderField(token)) {
        Q_EMIT requestFailed(status, QStringLiteral("Invalid authentication identity"));
        return;
    }
    m_token = token.toUtf8();
    m_userId = userId;
    m_userName = validUserName(user.value(QStringLiteral("Name")));
    m_userImageTag = validUserImageTag(user.value(QStringLiteral("PrimaryImageTag")));
    m_isAdministrator = userIsAdministrator(user);
    m_canDownload = userCanDownload(user);
    m_canManageSubtitles = userCanManageSubtitles(user);
    m_canTranscode = userCanTranscode(user);
    m_canManageCollections = userCanManageCollections(user);
    m_canEditProfile = userCanEditProfile(user);
    m_hasPassword = userHasPassword(user);
    m_syncPlayAccess = userSyncPlayAccess(user);
    m_state = State::Authenticated;
    Q_EMIT loginSucceeded(m_userId);
}

void JellyfinClient::cancelQuickConnect()
{
    if (m_state != State::QuickStarting && m_state != State::QuickPending
        && m_state != State::QuickAuthenticating)
        return;
    abortPending();
    clearQuickConnectSecret();
    m_state = State::Ready;
}

bool JellyfinClient::isQuickConnectPending() const
{
    return m_state == State::QuickStarting || m_state == State::QuickPending
           || m_state == State::QuickAuthenticating;
}

void JellyfinClient::clearQuickConnectSecret()
{
    m_quickConnectSecret.fill('\0');
    m_quickConnectSecret.clear();
    m_quickPollInFlight = false;
}

namespace {
// The image types a card can show, one tag per type, like jellyfin-web asks for them
void addImageTypeParameters(QUrlQuery &wire, const QString &extraType = QString())
{
    wire.addQueryItem(QStringLiteral("enableImageTypes"),
                      extraType.isEmpty()
                          ? QStringLiteral("Primary,Backdrop,Thumb")
                          : QString(QStringLiteral("Primary,Backdrop,Thumb,") + extraType));
    wire.addQueryItem(QStringLiteral("imageTypeLimit"), QStringLiteral("1"));
}

// A text of a pipe-delimited filter list, percent-encoded here once: QUrlQuery keeps a %XX of its input as it is, so a '%' or '+' of the text must already be escaped
QString encodedText(const QString &text)
{
    return QString::fromLatin1(QUrl::toPercentEncoding(text));
}

// The server-side library filters of an `ItemQuery`: AND between the parameters, OR inside each list the server reads. Everything here was checked by validListingQuery
void addLibraryFilterParameters(QUrlQuery &wire, const ItemQuery &query)
{
    const auto addTrue = [&wire](const char *name, bool set) {
        if (set)
            wire.addQueryItem(QLatin1String(name), QStringLiteral("true"));
    };
    addTrue("hasSubtitles", query.hasSubtitles);
    addTrue("hasTrailer", query.hasTrailer);
    addTrue("hasSpecialFeature", query.hasSpecialFeature);
    addTrue("hasThemeSong", query.hasThemeSong);
    addTrue("hasThemeVideo", query.hasThemeVideo);
    if (query.isHd.has_value())
        wire.addQueryItem(QStringLiteral("isHd"),
                          *query.isHd ? QStringLiteral("true") : QStringLiteral("false"));
    addTrue("is4K", query.is4K);
    addTrue("is3D", query.is3D);
    if (!query.videoTypes.isEmpty())
        wire.addQueryItem(QStringLiteral("videoTypes"), query.videoTypes.join(QLatin1Char(',')));
    if (!query.seriesStatus.isEmpty())
        wire.addQueryItem(QStringLiteral("seriesStatus"),
                          query.seriesStatus.join(QLatin1Char(',')));
    // Ids are joined with commas: 12.4 ignores a '|' between ids and returns the whole scope (live, 2026-11-19), while tags and ratings take '|'
    if (!query.studioIds.isEmpty())
        wire.addQueryItem(QStringLiteral("studioIds"), query.studioIds.join(QLatin1Char(',')));
    if (!query.tags.isEmpty())
        wire.addQueryItem(QStringLiteral("tags"), encodedText(query.tags.join(QLatin1Char('|'))));
    if (!query.officialRatings.isEmpty())
        wire.addQueryItem(QStringLiteral("officialRatings"),
                          encodedText(query.officialRatings.join(QLatin1Char('|'))));
    if (!query.years.isEmpty()) {
        QStringList years;
        for (const int year : query.years)
            years.append(QString::number(year));
        wire.addQueryItem(QStringLiteral("years"), years.join(QLatin1Char(',')));
    }
    if (query.parentIndexNumber >= 0)
        wire.addQueryItem(QStringLiteral("parentIndexNumber"),
                          QString::number(query.parentIndexNumber));
    addTrue("isMissing", query.isMissing);
    addTrue("isUnaired", query.isUnaired);
}

// Whether a listing of items can hold episodes: `includeItemTypes` names the type, or the listing asks for videos of any type
bool asksForEpisodes(const ItemQuery &query)
{
    if (query.includeItemTypes.isEmpty())
        return query.mediaTypes.split(QLatin1Char(',')).contains(QStringLiteral("Video"));
    return query.includeItemTypes.split(QLatin1Char(','), Qt::SkipEmptyParts)
        .contains(QStringLiteral("Episode"));
}

// The /Items query of one item listing, or when `query.itemIds` is set an ids= resolution that carries only the ids and the fields (the details-refresh form): documented by ItemQuery. `userId` rides along on every listing call
QUrlQuery listingQuery(const ItemQuery &query, const QString &userId)
{
    QUrlQuery wire;
    if (!query.itemIds.isEmpty()) {
        wire.addQueryItem(QStringLiteral("ids"), query.itemIds.join(QLatin1Char(',')));
    } else {
        if (!query.parentId.isEmpty())
            wire.addQueryItem(QStringLiteral("parentId"), query.parentId);
        if (!query.includeItemTypes.isEmpty())
            wire.addQueryItem(QStringLiteral("includeItemTypes"), query.includeItemTypes);
        if (!query.excludeItemTypes.isEmpty())
            wire.addQueryItem(QStringLiteral("excludeItemTypes"), query.excludeItemTypes);
        if (!query.mediaTypes.isEmpty())
            wire.addQueryItem(QStringLiteral("mediaTypes"), query.mediaTypes);
        // Comma-joined like studioIds: 12.4 ignores a '|' between genre ids
        if (!query.genreIds.isEmpty())
            wire.addQueryItem(QStringLiteral("genreIds"), query.genreIds.join(QLatin1Char(',')));
        if (!query.personIds.isEmpty())
            wire.addQueryItem(QStringLiteral("personIds"), query.personIds.join(QLatin1Char(',')));
        addLibraryFilterParameters(wire, query);
        // The episodes the server only knows of (missing and unaired ones) have no media: a listing that can hold episodes leaves them out, unless a filter asks for them. The server applies the filter before it pages, so totals and pages count real episodes only; Latest and NextUp never list them and need no filter
        if (!query.isMissing && !query.isUnaired && asksForEpisodes(query))
            wire.addQueryItem(QStringLiteral("isMissing"), QStringLiteral("false"));
        if (!query.searchTerm.isEmpty())
            // Encoded here, once: QUrlQuery keeps a %XX of its input as it is, so a typed "%25" must already be "%2525"
            wire.addQueryItem(QStringLiteral("searchTerm"),
                              QString::fromLatin1(QUrl::toPercentEncoding(query.searchTerm)));
        if (!query.sortBy.isEmpty()) {
            wire.addQueryItem(QStringLiteral("sortBy"), query.sortBy);
            wire.addQueryItem(QStringLiteral("sortOrder"), query.sortOrder.isEmpty()
                                                               ? QStringLiteral("Ascending")
                                                               : query.sortOrder);
        }
        if (query.recursive)
            wire.addQueryItem(QStringLiteral("recursive"), QStringLiteral("true"));
        if (!query.filters.isEmpty())
            wire.addQueryItem(QStringLiteral("filters"), query.filters);
        if (query.startIndex >= 0)
            wire.addQueryItem(QStringLiteral("startIndex"), QString::number(query.startIndex));
        if (query.limit >= 0)
            wire.addQueryItem(QStringLiteral("limit"), QString::number(query.limit));
    }
    QStringList fields = query.fields;
    if (query.cardImages) {
        // What a card shows besides the images: the aspect ratio and the date the New badge needs
        for (const QString &field :
             {QStringLiteral("PrimaryImageAspectRatio"), QStringLiteral("DateCreated")}) {
            if (!fields.contains(field))
                fields.append(field);
        }
    }
    if (!fields.isEmpty())
        wire.addQueryItem(QStringLiteral("fields"), fields.join(QLatin1Char(',')));
    if (query.cardImages)
        addImageTypeParameters(wire, query.cardImageType);
    wire.addQueryItem(QStringLiteral("userId"), userId);
    return wire;
}

void addRowImageParameters(QUrlQuery &wire, const QString &extraFields = QString())
{
    wire.addQueryItem(QStringLiteral("fields"),
                      QStringLiteral("PrimaryImageAspectRatio") + extraFields);
    addImageTypeParameters(wire);
}

// A comma-separated list of BaseItemKind tokens
bool validKindList(const QString &kinds)
{
    QList<QString> tokens;
    if (!splitTokenList(kinds, &tokens))
        return false;
    for (const QString &token : tokens) {
        if (!isValidBaseItemKindToken(token))
            return false;
    }
    return true;
}

// A bounded list of tokens that all belong to `set`
bool validTokenList(const QStringList &list, std::initializer_list<QStringView> set)
{
    if (list.size() > MaxFilterValues)
        return false;
    for (const QString &token : list) {
        if (!isValidTokenFromSet(token, set))
            return false;
    }
    return true;
}

// The library filter members of an `ItemQuery`: bounded lists, whitelisted tokens, valid ids and texts, and no contradiction (Played with Unplayed, SD with 4K)
bool validLibraryFilters(const ItemQuery &query)
{
    if (!validTokenList(query.videoTypes, {u"BluRay", u"Dvd"})
        || !validTokenList(query.seriesStatus, {u"Continuing", u"Ended", u"Unreleased"}))
        return false;
    for (const QStringList &list : {query.tags, query.officialRatings}) {
        if (list.size() > MaxFilterValues)
            return false;
        for (const QString &text : list) {
            if (!isValidFilterText(text))
                return false;
        }
    }
    if (query.years.size() > MaxFilterValues)
        return false;
    for (const int year : query.years) {
        if (year < 1 || year > 9999)
            return false;
    }
    if (query.studioIds.size() > MaxFilterValues)
        return false;
    for (const QString &id : query.studioIds) {
        if (!isValidJellyfinId(id))
            return false;
    }
    if (query.parentIndexNumber < -1 || query.parentIndexNumber > 9999)
        return false;
    return !(query.isHd.has_value() && !*query.isHd && query.is4K);
}

// Validates an `ItemQuery` against the token vocabularies. Kept with the helpers because both fetchItems and tests rely on the refusal semantics
bool validListingQuery(const ItemQuery &query)
{
    QList<QString> tokens;
    if (!validLibraryFilters(query))
        return false;
    if (!query.parentId.isEmpty() && !isValidJellyfinId(query.parentId))
        return false;
    for (const QString &value : {query.includeItemTypes, query.excludeItemTypes}) {
        if (!value.isEmpty() && !validKindList(value))
            return false;
    }
    static const QStringList mediaTypes{QStringLiteral("Video"), QStringLiteral("Audio"),
                                        QStringLiteral("Photo"), QStringLiteral("Book")};
    if (!query.mediaTypes.isEmpty()) {
        const QStringList wanted = query.mediaTypes.split(QLatin1Char(','));
        if (!std::all_of(wanted.cbegin(), wanted.cend(),
                         [](const QString &type) { return mediaTypes.contains(type); }))
            return false;
    }
    for (const QString &id : query.itemIds) {
        if (!isValidJellyfinId(id))
            return false;
    }
    if (query.genreIds.size() > MaxGenreIds)
        return false;
    for (const QString &id : query.genreIds) {
        if (!isValidJellyfinId(id))
            return false;
    }
    if (query.personIds.size() > MaxPersonIds)
        return false;
    for (const QString &id : query.personIds) {
        if (!isValidJellyfinId(id))
            return false;
    }
    if (!query.cardImageType.isEmpty()
        && !isValidTokenFromSet(query.cardImageType, {u"Banner", u"Disc", u"Logo"}))
        return false;
    if (!query.searchTerm.isEmpty() && query.searchTerm.size() > 512)
        return false;
    if (!query.sortBy.isEmpty()) {
        if (!splitTokenList(query.sortBy, &tokens))
            return false;
        for (const QString &token : tokens) {
            if (!isValidSortByToken(token))
                return false;
        }
    }
    if (!query.sortOrder.isEmpty() && !isValidSortOrderToken(query.sortOrder))
        return false;
    if (query.startIndex < -1 || query.limit < -1)
        return false;
    if (!query.filters.isEmpty()) {
        if (!splitTokenList(query.filters, &tokens))
            return false;
        for (const QString &token : tokens) {
            if (!isValidItemFilterToken(token))
                return false;
        }
        if (tokens.contains(QStringLiteral("IsPlayed"))
            && tokens.contains(QStringLiteral("IsUnplayed")))
            return false;
    }
    for (const QString &field : query.fields) {
        if (!isValidItemFieldToken(field))
            return false;
    }
    return true;
}

// The wire form of an Items listing query. The server reads a literal '+' as a space: a typed term such as "C++" must reach it as %2B (a space is already %20)
QString encodedItemsQuery(const ItemQuery &query, const QString &userId)
{
    QString encoded = listingQuery(query, userId).toString(QUrl::FullyEncoded);
    encoded.replace(QLatin1Char('+'), QStringLiteral("%2B"));
    return encoded;
}
} // namespace

int JellyfinClient::itemsQueryChars(const ItemQuery &query) const
{
    return encodedItemsQuery(query, m_userId).size();
}

bool JellyfinClient::fetchItems(const ItemQuery &query, int channel)
{
    if (m_state != State::Authenticated || !validListingQuery(query))
        return false;
    const QString encodedQuery = encodedItemsQuery(query, m_userId);
    // A bound on the whole URL, refused before the pending request of the channel is touched
    if (encodedQuery.size() > MaxItemsQueryChars)
        return false;
    const QString family = QStringLiteral("Items");
    const QString key = listingKey(family, channel);
    const quint64 serial = supersedeListing(key);
    QUrl url = endpoint(QStringLiteral("/Items"));
    url.setQuery(encodedQuery);
    QNetworkReply *reply = m_network.get(requestFor(url, true));
    m_listingReplies.insert(key, reply);
    attach(reply, m_generation, [this, family, key, channel, serial](QNetworkReply *finished) {
        if (listingSuperseded(key, serial))
            return;
        QJsonArray items;
        int total = 0;
        if (!listingEnvelope(finished, family, channel, &items, &total))
            return;
        Q_EMIT itemsReady(items, total, channel);
    });
    return true;
}

bool JellyfinClient::fetchResumeItems(int limit, int channel, int startIndex)
{
    if (m_state != State::Authenticated || limit <= 0 || startIndex < -1)
        return false;
    const QString family = QStringLiteral("Resume");
    const QString key = listingKey(family, channel);
    const quint64 serial = supersedeListing(key);
    QUrl url = endpoint(QStringLiteral("/UserItems/Resume"));
    QUrlQuery wire;
    wire.addQueryItem(QStringLiteral("mediaTypes"), QStringLiteral("Video"));
    addRowImageParameters(wire, QStringLiteral(",DateCreated"));
    if (startIndex >= 0)
        wire.addQueryItem(QStringLiteral("startIndex"), QString::number(startIndex));
    wire.addQueryItem(QStringLiteral("limit"), QString::number(limit));
    wire.addQueryItem(QStringLiteral("userId"), m_userId);
    url.setQuery(wire);
    QNetworkReply *reply = m_network.get(requestFor(url, true));
    m_listingReplies.insert(key, reply);
    attach(reply, m_generation, [this, family, key, channel, serial](QNetworkReply *finished) {
        if (listingSuperseded(key, serial))
            return;
        QJsonArray items;
        int total = 0;
        if (!listingEnvelope(finished, family, channel, &items, &total))
            return;
        Q_EMIT resumeItemsReady(items, total, channel);
    });
    return true;
}

bool JellyfinClient::fetchLatestItems(const QString &parentId, int limit, int channel,
                                      std::optional<bool> isPlayed)
{
    if (m_state != State::Authenticated || limit <= 0
        || (!parentId.isEmpty() && !isValidJellyfinId(parentId)))
        return false;
    const QString family = QStringLiteral("Latest");
    const QString key = listingKey(family, channel);
    const quint64 serial = supersedeListing(key);
    QUrl url = endpoint(QStringLiteral("/Items/Latest"));
    QUrlQuery wire;
    if (!parentId.isEmpty())
        wire.addQueryItem(QStringLiteral("parentId"), parentId);
    if (isPlayed)
        wire.addQueryItem(QStringLiteral("isPlayed"),
                          *isPlayed ? QStringLiteral("true") : QStringLiteral("false"));
    addRowImageParameters(wire, QStringLiteral(",DateCreated"));
    wire.addQueryItem(QStringLiteral("limit"), QString::number(limit));
    wire.addQueryItem(QStringLiteral("userId"), m_userId);
    url.setQuery(wire);
    QNetworkReply *reply = m_network.get(requestFor(url, true));
    m_listingReplies.insert(key, reply);
    attach(reply, m_generation, [this, family, key, channel, serial](QNetworkReply *finished) {
        if (listingSuperseded(key, serial))
            return;
        QJsonArray items;
        if (!listingArray(finished, family, channel, &items))
            return;
        Q_EMIT latestItemsReady(items, channel);
    });
    return true;
}

bool JellyfinClient::fetchNextUp(const QString &seriesId, const QString &parentId,
                                 const QString &nextUpDateCutoff, bool enableRewatching, int limit,
                                 int channel)
{
    const QDate cutoff = nextUpDateCutoff.isEmpty()
                             ? QDate{}
                             : QDate::fromString(nextUpDateCutoff, QStringLiteral("yyyy-MM-dd"));
    if (m_state != State::Authenticated || limit <= 0
        || (!seriesId.isEmpty() && !isValidJellyfinId(seriesId))
        || (!parentId.isEmpty() && !isValidJellyfinId(parentId))
        || (!nextUpDateCutoff.isEmpty() && !cutoff.isValid()))
        return false;
    const QString family = QStringLiteral("NextUp");
    const QString key = listingKey(family, channel);
    const quint64 serial = supersedeListing(key);
    QUrl url = endpoint(QStringLiteral("/Shows/NextUp"));
    QUrlQuery wire;
    if (!seriesId.isEmpty())
        wire.addQueryItem(QStringLiteral("seriesId"), seriesId);
    if (!parentId.isEmpty())
        wire.addQueryItem(QStringLiteral("parentId"), parentId);
    if (cutoff.isValid())
        wire.addQueryItem(QStringLiteral("nextUpDateCutoff"), cutoff.toString(u"yyyy-MM-dd"));
    wire.addQueryItem(QStringLiteral("enableRewatching"),
                      enableRewatching ? QStringLiteral("true") : QStringLiteral("false"));
    // One series is the details page asking for its next episode, which shows the overview
    addRowImageParameters(wire, seriesId.isEmpty() ? QString() : QStringLiteral(",Overview"));
    wire.addQueryItem(QStringLiteral("limit"), QString::number(limit));
    wire.addQueryItem(QStringLiteral("userId"), m_userId);
    url.setQuery(wire);
    QNetworkReply *reply = m_network.get(requestFor(url, true));
    m_listingReplies.insert(key, reply);
    attach(reply, m_generation, [this, family, key, channel, serial](QNetworkReply *finished) {
        if (listingSuperseded(key, serial))
            return;
        QJsonArray items;
        int total = 0;
        if (!listingEnvelope(finished, family, channel, &items, &total))
            return;
        Q_EMIT nextUpReady(items, total, channel);
    });
    return true;
}

bool JellyfinClient::fetchSeasons(const QString &seriesId, int channel)
{
    if (m_state != State::Authenticated || !isValidJellyfinId(seriesId))
        return false;
    const QString family = QStringLiteral("Seasons");
    const QString key = listingKey(family, channel);
    const quint64 serial = supersedeListing(key);
    QUrl url = endpoint(QStringLiteral("/Shows/") + seriesId + QStringLiteral("/Seasons"));
    QUrlQuery wire;
    addImageTypeParameters(wire);
    wire.addQueryItem(QStringLiteral("userId"), m_userId);
    url.setQuery(wire);
    QNetworkReply *reply = m_network.get(requestFor(url, true));
    m_listingReplies.insert(key, reply);
    attach(reply, m_generation, [this, family, key, channel, serial](QNetworkReply *finished) {
        if (listingSuperseded(key, serial))
            return;
        QJsonArray items;
        int total = 0;
        if (!listingEnvelope(finished, family, channel, &items, &total))
            return;
        Q_EMIT seasonsReady(items, total, channel);
    });
    return true;
}

bool JellyfinClient::fetchEpisodes(const QString &seriesId, const QString &seasonId, int startIndex,
                                   int limit, int channel, bool forRuleScan, bool withVirtual)
{
    if (m_state != State::Authenticated || !isValidJellyfinId(seriesId)
        || (!seasonId.isEmpty() && !isValidJellyfinId(seasonId)) || startIndex < -1 || limit < -1)
        return false;
    const QString family = QStringLiteral("Episodes");
    const QString key = listingKey(family, channel);
    const quint64 serial = supersedeListing(key);
    QUrl url = endpoint(QStringLiteral("/Shows/") + seriesId + QStringLiteral("/Episodes"));
    QUrlQuery wire;
    if (!seasonId.isEmpty())
        wire.addQueryItem(QStringLiteral("seasonId"), seasonId);
    if (startIndex >= 0)
        wire.addQueryItem(QStringLiteral("startIndex"), QString::number(startIndex));
    if (limit >= 0)
        wire.addQueryItem(QStringLiteral("limit"), QString::number(limit));
    wire.addQueryItem(QStringLiteral("fields"),
                      forRuleScan ? QStringLiteral("DateCreated") : QStringLiteral("Overview"));
    // The route lists the episodes the server only knows of for everyone, DisplayMissingEpisodes or not
    if (!withVirtual)
        wire.addQueryItem(QStringLiteral("isMissing"), QStringLiteral("false"));
    addImageTypeParameters(wire);
    wire.addQueryItem(QStringLiteral("userId"), m_userId);
    url.setQuery(wire);
    QNetworkReply *reply = m_network.get(requestFor(url, true));
    m_listingReplies.insert(key, reply);
    attach(reply, m_generation, [this, family, key, channel, serial](QNetworkReply *finished) {
        if (listingSuperseded(key, serial))
            return;
        QJsonArray items;
        int total = 0;
        if (!listingEnvelope(finished, family, channel, &items, &total))
            return;
        Q_EMIT episodesReady(items, total, channel);
    });
    return true;
}

bool JellyfinClient::fetchSimilarItems(const QString &itemId, int limit, int channel)
{
    if (m_state != State::Authenticated || !isValidJellyfinId(itemId) || limit <= 0)
        return false;
    const QString family = QStringLiteral("Similar");
    const QString key = listingKey(family, channel);
    const quint64 serial = supersedeListing(key);
    QUrl url = endpoint(QStringLiteral("/Items/") + itemId + QStringLiteral("/Similar"));
    QUrlQuery wire;
    wire.addQueryItem(QStringLiteral("limit"), QString::number(limit));
    wire.addQueryItem(QStringLiteral("userId"), m_userId);
    url.setQuery(wire);
    QNetworkReply *reply = m_network.get(requestFor(url, true));
    m_listingReplies.insert(key, reply);
    attach(reply, m_generation, [this, family, key, channel, serial](QNetworkReply *finished) {
        if (listingSuperseded(key, serial))
            return;
        QJsonArray items;
        int total = 0;
        if (!listingEnvelope(finished, family, channel, &items, &total))
            return;
        Q_EMIT similarItemsReady(items, total, channel);
    });
    return true;
}

bool JellyfinClient::fetchSpecialFeatures(const QString &itemId, int channel)
{
    if (m_state != State::Authenticated || !isValidJellyfinId(itemId))
        return false;
    const QString family = QStringLiteral("SpecialFeatures");
    const QString key = listingKey(family, channel);
    const quint64 serial = supersedeListing(key);
    QUrl url = endpoint(QStringLiteral("/Items/") + itemId + QStringLiteral("/SpecialFeatures"));
    QUrlQuery wire;
    wire.addQueryItem(QStringLiteral("userId"), m_userId);
    url.setQuery(wire);
    QNetworkReply *reply = m_network.get(requestFor(url, true));
    m_listingReplies.insert(key, reply);
    attach(reply, m_generation, [this, family, key, channel, serial](QNetworkReply *finished) {
        if (listingSuperseded(key, serial))
            return;
        QJsonArray items;
        if (!listingArray(finished, family, channel, &items))
            return;
        Q_EMIT specialFeaturesReady(items, channel);
    });
    return true;
}

bool JellyfinClient::fetchItemCollections(const QString &itemId, int limit, int channel)
{
    if (m_state != State::Authenticated || !isValidJellyfinId(itemId) || limit <= 0)
        return false;
    const QString family = QStringLiteral("ItemCollections");
    const QString key = listingKey(family, channel);
    const quint64 serial = supersedeListing(key);
    QUrl url = endpoint(QStringLiteral("/Items/") + itemId + QStringLiteral("/Collections"));
    QUrlQuery wire;
    wire.addQueryItem(QStringLiteral("limit"), QString::number(limit));
    wire.addQueryItem(QStringLiteral("userId"), m_userId);
    url.setQuery(wire);
    QNetworkReply *reply = m_network.get(requestFor(url, true));
    m_listingReplies.insert(key, reply);
    attach(reply, m_generation, [this, family, key, channel, serial](QNetworkReply *finished) {
        if (listingSuperseded(key, serial))
            return;
        QJsonArray items;
        int total = 0;
        if (!listingEnvelope(finished, family, channel, &items, &total))
            return;
        Q_EMIT itemCollectionsReady(items, total, channel);
    });
    return true;
}

bool JellyfinClient::fetchAdditionalParts(const QString &itemId, int channel)
{
    if (m_state != State::Authenticated || !isValidJellyfinId(itemId))
        return false;
    const QString family = QStringLiteral("AdditionalParts");
    const QString key = listingKey(family, channel);
    const quint64 serial = supersedeListing(key);
    QUrl url = endpoint(QStringLiteral("/Videos/") + itemId + QStringLiteral("/AdditionalParts"));
    QUrlQuery wire;
    wire.addQueryItem(QStringLiteral("userId"), m_userId);
    url.setQuery(wire);
    QNetworkReply *reply = m_network.get(requestFor(url, true));
    m_listingReplies.insert(key, reply);
    attach(reply, m_generation, [this, family, key, channel, serial](QNetworkReply *finished) {
        if (listingSuperseded(key, serial))
            return;
        QJsonArray items;
        int total = 0;
        if (!listingEnvelope(finished, family, channel, &items, &total))
            return;
        Q_EMIT additionalPartsReady(items, total, channel);
    });
    return true;
}

bool JellyfinClient::fetchLocalTrailers(const QString &itemId, int channel)
{
    if (m_state != State::Authenticated || !isValidJellyfinId(itemId))
        return false;
    const QString family = QStringLiteral("LocalTrailers");
    const QString key = listingKey(family, channel);
    const quint64 serial = supersedeListing(key);
    QUrl url = endpoint(QStringLiteral("/Items/") + itemId + QStringLiteral("/LocalTrailers"));
    QUrlQuery wire;
    wire.addQueryItem(QStringLiteral("userId"), m_userId);
    url.setQuery(wire);
    QNetworkReply *reply = m_network.get(requestFor(url, true));
    m_listingReplies.insert(key, reply);
    attach(reply, m_generation, [this, family, key, channel, serial](QNetworkReply *finished) {
        if (listingSuperseded(key, serial))
            return;
        QJsonArray items;
        if (!listingArray(finished, family, channel, &items))
            return;
        Q_EMIT localTrailersReady(items, channel);
    });
    return true;
}

bool JellyfinClient::fetchIntros(const QString &itemId, int channel)
{
    if (m_state != State::Authenticated || !isValidJellyfinId(itemId))
        return false;
    const QString family = QStringLiteral("Intros");
    const QString key = listingKey(family, channel);
    const quint64 serial = supersedeListing(key);
    QUrl url = endpoint(QStringLiteral("/Items/") + itemId + QStringLiteral("/Intros"));
    QUrlQuery wire;
    wire.addQueryItem(QStringLiteral("userId"), m_userId);
    url.setQuery(wire);
    QNetworkReply *reply = m_network.get(requestFor(url, true));
    m_listingReplies.insert(key, reply);
    attach(reply, m_generation, [this, family, key, channel, serial](QNetworkReply *finished) {
        if (listingSuperseded(key, serial))
            return;
        QJsonArray items;
        int total = 0;
        if (!listingEnvelope(finished, family, channel, &items, &total))
            return;
        Q_EMIT introsReady(items, total, channel);
    });
    return true;
}

bool JellyfinClient::fetchThemeMedia(const QString &itemId, int channel)
{
    if (m_state != State::Authenticated || !isValidJellyfinId(itemId))
        return false;
    const QString family = QStringLiteral("ThemeMedia");
    const QString key = listingKey(family, channel);
    const quint64 serial = supersedeListing(key);
    QUrl url = endpoint(QStringLiteral("/Items/") + itemId + QStringLiteral("/ThemeMedia"));
    QUrlQuery wire;
    wire.addQueryItem(QStringLiteral("userId"), m_userId);
    wire.addQueryItem(QStringLiteral("inheritFromParent"), QStringLiteral("true"));
    wire.addQueryItem(QStringLiteral("sortBy"), QStringLiteral("Random"));
    url.setQuery(wire);
    QNetworkReply *reply = m_network.get(requestFor(url, true));
    m_listingReplies.insert(key, reply);
    attach(reply, m_generation,
           [this, family, key, itemId, channel, serial](QNetworkReply *finished) {
               if (listingSuperseded(key, serial))
                   return;
               QJsonObject result;
               if (!listingObject(finished, family, channel, &result))
                   return;
               Q_EMIT themeMediaReady(itemId, parseThemeMedia(result), channel);
           });
    return true;
}

bool JellyfinClient::fetchGenres(const QString &parentId, int startIndex, int limit,
                                 const QString &includeItemTypes, int channel)
{
    if (m_state != State::Authenticated || (!parentId.isEmpty() && !isValidJellyfinId(parentId))
        || startIndex < -1 || limit < -1
        || (!includeItemTypes.isEmpty() && !validKindList(includeItemTypes)))
        return false;
    const QString family = QStringLiteral("Genres");
    const QString key = listingKey(family, channel);
    const quint64 serial = supersedeListing(key);
    QUrl url = endpoint(QStringLiteral("/Genres"));
    QUrlQuery wire;
    if (!parentId.isEmpty())
        wire.addQueryItem(QStringLiteral("parentId"), parentId);
    if (!includeItemTypes.isEmpty())
        wire.addQueryItem(QStringLiteral("includeItemTypes"), includeItemTypes);
    if (startIndex >= 0)
        wire.addQueryItem(QStringLiteral("startIndex"), QString::number(startIndex));
    if (limit >= 0)
        wire.addQueryItem(QStringLiteral("limit"), QString::number(limit));
    wire.addQueryItem(QStringLiteral("userId"), m_userId);
    url.setQuery(wire);
    QNetworkReply *reply = m_network.get(requestFor(url, true));
    m_listingReplies.insert(key, reply);
    attach(reply, m_generation, [this, family, key, channel, serial](QNetworkReply *finished) {
        if (listingSuperseded(key, serial))
            return;
        QJsonArray items;
        int total = 0;
        if (!listingEnvelope(finished, family, channel, &items, &total))
            return;
        Q_EMIT genresReady(items, total, channel);
    });
    return true;
}

bool JellyfinClient::fetchFilters(const QString &parentId, const QString &includeItemTypes,
                                  int channel)
{
    if (m_state != State::Authenticated || (!parentId.isEmpty() && !isValidJellyfinId(parentId))
        || (!includeItemTypes.isEmpty() && !validKindList(includeItemTypes)))
        return false;
    const QString family = QStringLiteral("Filters");
    const QString key = listingKey(family, channel);
    const quint64 serial = supersedeListing(key);
    QUrl url = endpoint(QStringLiteral("/Items/Filters2"));
    QUrlQuery wire;
    if (!parentId.isEmpty())
        wire.addQueryItem(QStringLiteral("parentId"), parentId);
    if (!includeItemTypes.isEmpty()) {
        // The kinds of a library sit below its folders: ask the whole tree
        wire.addQueryItem(QStringLiteral("includeItemTypes"), includeItemTypes);
        wire.addQueryItem(QStringLiteral("recursive"), QStringLiteral("true"));
    }
    wire.addQueryItem(QStringLiteral("userId"), m_userId);
    url.setQuery(wire);
    QNetworkReply *reply = m_network.get(requestFor(url, true));
    m_listingReplies.insert(key, reply);
    attach(reply, m_generation, [this, family, key, channel, serial](QNetworkReply *finished) {
        if (listingSuperseded(key, serial))
            return;
        QJsonObject filters;
        if (!listingObject(finished, family, channel, &filters))
            return;
        Q_EMIT filtersReady(filters, channel);
    });
    return true;
}

bool JellyfinClient::fetchLegacyFilters(const QString &parentId, const QString &includeItemTypes,
                                        int channel)
{
    if (m_state != State::Authenticated || (!parentId.isEmpty() && !isValidJellyfinId(parentId))
        || (!includeItemTypes.isEmpty() && !validKindList(includeItemTypes)))
        return false;
    const QString family = QStringLiteral("FiltersLegacy");
    const QString key = listingKey(family, channel);
    const quint64 serial = supersedeListing(key);
    QUrl url = endpoint(QStringLiteral("/Items/Filters"));
    QUrlQuery wire;
    if (!parentId.isEmpty())
        wire.addQueryItem(QStringLiteral("parentId"), parentId);
    if (!includeItemTypes.isEmpty())
        wire.addQueryItem(QStringLiteral("includeItemTypes"), includeItemTypes);
    wire.addQueryItem(QStringLiteral("userId"), m_userId);
    url.setQuery(wire);
    QNetworkReply *reply = m_network.get(requestFor(url, true));
    m_listingReplies.insert(key, reply);
    attach(reply, m_generation, [this, key, channel, serial](QNetworkReply *finished) {
        if (listingSuperseded(key, serial))
            return;
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401) {
            invalidateSession();
            Q_EMIT legacyFiltersFailed(status, QStringLiteral("Authentication expired"), channel);
            return;
        }
        if (status != 200 || finished->error() != QNetworkReply::NoError) {
            Q_EMIT legacyFiltersFailed(status, QStringLiteral("Listing request failed"), channel);
            return;
        }
        QJsonObject filters;
        if (!parseObject(finished, &filters)) {
            Q_EMIT legacyFiltersFailed(status, QStringLiteral("Invalid listing response"), channel);
            return;
        }
        Q_EMIT legacyFiltersReady(filters, channel);
    });
    return true;
}

bool JellyfinClient::fetchMovieRecommendations(const QString &parentId, int categoryLimit,
                                               int itemLimit, int channel)
{
    if (m_state != State::Authenticated || (!parentId.isEmpty() && !isValidJellyfinId(parentId))
        || categoryLimit < 1 || categoryLimit > MaxRecommendationCategories || itemLimit < 1
        || itemLimit > MaxRecommendationItems)
        return false;
    const QString family = QStringLiteral("MovieRecommendations");
    const QString key = listingKey(family, channel);
    const quint64 serial = supersedeListing(key);
    QUrl url = endpoint(QStringLiteral("/Movies/Recommendations"));
    QUrlQuery wire;
    if (!parentId.isEmpty())
        wire.addQueryItem(QStringLiteral("parentId"), parentId);
    wire.addQueryItem(QStringLiteral("categoryLimit"), QString::number(categoryLimit));
    wire.addQueryItem(QStringLiteral("itemLimit"), QString::number(itemLimit));
    wire.addQueryItem(QStringLiteral("fields"),
                      QStringLiteral("PrimaryImageAspectRatio,DateCreated"));
    wire.addQueryItem(QStringLiteral("userId"), m_userId);
    url.setQuery(wire);
    QNetworkReply *reply = m_network.get(requestFor(url, true));
    m_listingReplies.insert(key, reply);
    attach(reply, m_generation, [this, family, key, channel, serial](QNetworkReply *finished) {
        if (listingSuperseded(key, serial))
            return;
        QJsonArray categories;
        if (!listingArray(finished, family, channel, &categories))
            return;
        Q_EMIT movieRecommendationsReady(categories, channel);
    });
    return true;
}

bool JellyfinClient::fetchSuggestions(const QString &type, int startIndex, int limit, int channel)
{
    if (m_state != State::Authenticated || !isValidBaseItemKindToken(type) || startIndex < -1
        || limit < 1 || limit > MaxSuggestions)
        return false;
    const QString family = QStringLiteral("Suggestions");
    const QString key = listingKey(family, channel);
    const quint64 serial = supersedeListing(key);
    QUrl url = endpoint(QStringLiteral("/Items/Suggestions"));
    QUrlQuery wire;
    wire.addQueryItem(QStringLiteral("type"), type);
    if (startIndex >= 0)
        wire.addQueryItem(QStringLiteral("startIndex"), QString::number(startIndex));
    wire.addQueryItem(QStringLiteral("limit"), QString::number(limit));
    // The route does not count by default, and the envelope check needs a TotalRecordCount
    wire.addQueryItem(QStringLiteral("enableTotalRecordCount"), QStringLiteral("true"));
    wire.addQueryItem(QStringLiteral("userId"), m_userId);
    url.setQuery(wire);
    QNetworkReply *reply = m_network.get(requestFor(url, true));
    m_listingReplies.insert(key, reply);
    attach(reply, m_generation, [this, family, key, channel, serial](QNetworkReply *finished) {
        if (listingSuperseded(key, serial))
            return;
        QJsonArray items;
        int total = 0;
        if (!listingEnvelope(finished, family, channel, &items, &total))
            return;
        Q_EMIT suggestionsReady(items, total, channel);
    });
    return true;
}

bool JellyfinClient::fetchUpcomingEpisodes(const QString &parentId, int startIndex, int limit,
                                           int channel)
{
    if (m_state != State::Authenticated || (!parentId.isEmpty() && !isValidJellyfinId(parentId))
        || startIndex < -1 || limit < 1 || limit > MaxUpcomingEpisodes)
        return false;
    const QString family = QStringLiteral("Upcoming");
    const QString key = listingKey(family, channel);
    const quint64 serial = supersedeListing(key);
    QUrl url = endpoint(QStringLiteral("/Shows/Upcoming"));
    QUrlQuery wire;
    if (!parentId.isEmpty())
        wire.addQueryItem(QStringLiteral("parentId"), parentId);
    addRowImageParameters(wire, QStringLiteral(",DateCreated"));
    if (startIndex >= 0)
        wire.addQueryItem(QStringLiteral("startIndex"), QString::number(startIndex));
    wire.addQueryItem(QStringLiteral("limit"), QString::number(limit));
    wire.addQueryItem(QStringLiteral("userId"), m_userId);
    url.setQuery(wire);
    QNetworkReply *reply = m_network.get(requestFor(url, true));
    m_listingReplies.insert(key, reply);
    attach(reply, m_generation, [this, family, key, channel, serial](QNetworkReply *finished) {
        if (listingSuperseded(key, serial))
            return;
        QJsonArray items;
        int total = 0;
        if (!listingEnvelope(finished, family, channel, &items, &total))
            return;
        Q_EMIT upcomingReady(items, total, channel);
    });
    return true;
}

bool JellyfinClient::fetchStudios(const QString &parentId, const QString &includeItemTypes,
                                  int startIndex, int limit, int channel)
{
    if (m_state != State::Authenticated || (!parentId.isEmpty() && !isValidJellyfinId(parentId))
        || startIndex < -1 || limit < -1
        || (!includeItemTypes.isEmpty() && !validKindList(includeItemTypes)))
        return false;
    const QString family = QStringLiteral("Studios");
    const QString key = listingKey(family, channel);
    const quint64 serial = supersedeListing(key);
    QUrl url = endpoint(QStringLiteral("/Studios"));
    QUrlQuery wire;
    if (!parentId.isEmpty())
        wire.addQueryItem(QStringLiteral("parentId"), parentId);
    if (!includeItemTypes.isEmpty())
        wire.addQueryItem(QStringLiteral("includeItemTypes"), includeItemTypes);
    if (startIndex >= 0)
        wire.addQueryItem(QStringLiteral("startIndex"), QString::number(startIndex));
    if (limit >= 0)
        wire.addQueryItem(QStringLiteral("limit"), QString::number(limit));
    addRowImageParameters(wire);
    wire.addQueryItem(QStringLiteral("userId"), m_userId);
    url.setQuery(wire);
    QNetworkReply *reply = m_network.get(requestFor(url, true));
    m_listingReplies.insert(key, reply);
    attach(reply, m_generation, [this, family, key, channel, serial](QNetworkReply *finished) {
        if (listingSuperseded(key, serial))
            return;
        QJsonArray items;
        int total = 0;
        if (!listingEnvelope(finished, family, channel, &items, &total))
            return;
        Q_EMIT studiosReady(items, total, channel);
    });
    return true;
}

bool JellyfinClient::fetchPersons(const QString &searchTerm, int limit, int channel)
{
    if (m_state != State::Authenticated || searchTerm.isEmpty() || searchTerm.size() > 512
        || limit <= 0 || limit > 100)
        return false;
    const QString family = QStringLiteral("Persons");
    const QString key = listingKey(family, channel);
    const quint64 serial = supersedeListing(key);
    QUrl url = endpoint(QStringLiteral("/Persons"));
    QUrlQuery wire;
    // Encoded once here, as in listingQuery: QUrlQuery keeps a %XX of its input as it is
    wire.addQueryItem(QStringLiteral("searchTerm"),
                      QString::fromLatin1(QUrl::toPercentEncoding(searchTerm)));
    wire.addQueryItem(QStringLiteral("limit"), QString::number(limit));
    wire.addQueryItem(QStringLiteral("fields"), QStringLiteral("PrimaryImageAspectRatio"));
    wire.addQueryItem(QStringLiteral("enableImages"), QStringLiteral("true"));
    wire.addQueryItem(QStringLiteral("enableImageTypes"), QStringLiteral("Primary"));
    wire.addQueryItem(QStringLiteral("imageTypeLimit"), QStringLiteral("1"));
    wire.addQueryItem(QStringLiteral("userId"), m_userId);
    // The server reads a literal '+' as a space, as in encodedItemsQuery
    QString encoded = wire.toString(QUrl::FullyEncoded);
    encoded.replace(QLatin1Char('+'), QStringLiteral("%2B"));
    url.setQuery(encoded);
    QNetworkReply *reply = m_network.get(requestFor(url, true));
    m_listingReplies.insert(key, reply);
    attach(reply, m_generation, [this, family, key, channel, serial](QNetworkReply *finished) {
        if (listingSuperseded(key, serial))
            return;
        QJsonArray items;
        int total = 0;
        if (!listingEnvelope(finished, family, channel, &items, &total))
            return;
        Q_EMIT personsReady(items, total, channel);
    });
    return true;
}

bool JellyfinClient::fetchSessions(bool controllableByUserOnly, int channel)
{
    if (m_state != State::Authenticated)
        return false;
    const QString family = QStringLiteral("Sessions");
    const QString key = listingKey(family, channel);
    const quint64 serial = supersedeListing(key);
    QUrl url = endpoint(QStringLiteral("/Sessions"));
    QUrlQuery wire;
    if (controllableByUserOnly)
        wire.addQueryItem(QStringLiteral("controllableByUserId"), m_userId);
    url.setQuery(wire);
    QNetworkReply *reply = m_network.get(requestFor(url, true));
    m_listingReplies.insert(key, reply);
    attach(reply, m_generation, [this, family, key, channel, serial](QNetworkReply *finished) {
        if (listingSuperseded(key, serial))
            return;
        QJsonArray sessions;
        if (!listingArray(finished, family, channel, &sessions))
            return;
        Q_EMIT sessionsReady(sessions, channel);
    });
    return true;
}

bool JellyfinClient::fetchPlaylistEntries(const QString &playlistId, int startIndex, int limit,
                                          int channel, bool idsOnly)
{
    if (m_state != State::Authenticated || !isValidJellyfinId(playlistId)
        || !isValidJellyfinId(m_userId) || startIndex < 0 || limit <= 0)
        return false;
    const QString family = QStringLiteral("PlaylistEntries");
    const QString key = listingKey(family, channel);
    const quint64 serial = supersedeListing(key);
    QUrl url = endpoint(QStringLiteral("/Playlists/") + playlistId + QStringLiteral("/Items"));
    QUrlQuery wire;
    wire.addQueryItem(QStringLiteral("startIndex"), QString::number(startIndex));
    const int mostPerPage = idsOnly ? MaxPlaylistIdPageSize : MaxPlaylistPageSize;
    wire.addQueryItem(QStringLiteral("limit"), QString::number(qMin(limit, mostPerPage)));
    if (idsOnly) {
        wire.addQueryItem(QStringLiteral("enableImages"), QStringLiteral("false"));
        wire.addQueryItem(QStringLiteral("enableUserData"), QStringLiteral("false"));
    } else {
        addRowImageParameters(wire, QStringLiteral(",DateCreated"));
    }
    wire.addQueryItem(QStringLiteral("userId"), m_userId);
    url.setQuery(wire);
    QNetworkReply *reply = m_network.get(requestFor(url, true));
    m_listingReplies.insert(key, reply);
    attach(reply, m_generation, [this, family, key, channel, serial](QNetworkReply *finished) {
        if (listingSuperseded(key, serial))
            return;
        QJsonArray items;
        int total = 0;
        if (!listingEnvelope(finished, family, channel, &items, &total))
            return;
        Q_EMIT playlistEntriesReady(items, total, channel);
    });
    return true;
}

bool JellyfinClient::fetchPlaylist(const QString &playlistId, int channel)
{
    if (m_state != State::Authenticated || !isValidJellyfinId(playlistId))
        return false;
    const QString family = QStringLiteral("Playlist");
    const QString key = listingKey(family, channel);
    const quint64 serial = supersedeListing(key);
    const QUrl url = endpoint(QStringLiteral("/Playlists/") + playlistId);
    QNetworkReply *reply = m_network.get(requestFor(url, true));
    m_listingReplies.insert(key, reply);
    attach(reply, m_generation,
           [this, family, key, playlistId, channel, serial](QNetworkReply *finished) {
               if (listingSuperseded(key, serial))
                   return;
               // A reply past the cap is told from any other failure (a timeout ends canceled too), so that an add can read the entries page by page
               if (finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200
                   && passedCap(finished, MaxResponseBytes)) {
                   Q_EMIT listingFailed(family, 200, QString(PlaylistTooLargeReason), channel);
                   return;
               }
               QJsonObject playlist;
               if (!listingObject(finished, family, channel, &playlist))
                   return;
               const QJsonValue openAccess = playlist.value(QStringLiteral("OpenAccess"));
               const QJsonValue shares = playlist.value(QStringLiteral("Shares"));
               const QJsonValue entries = playlist.value(QStringLiteral("ItemIds"));
               if (!openAccess.isBool() || !shares.isArray() || !entries.isArray()) {
                   const int status =
                       finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                   Q_EMIT listingFailed(family, status, QStringLiteral("Invalid listing response"),
                                        channel);
                   return;
               }
               QVariantList shareList;
               for (const QJsonValue &value : shares.toArray()) {
                   if (shareList.size() >= MaxPlaylistShares)
                       break;
                   const QJsonObject share = value.toObject();
                   const QString userId = share.value(QStringLiteral("UserId")).toString();
                   const QJsonValue canEdit = share.value(QStringLiteral("CanEdit"));
                   if (isValidJellyfinId(userId) && canEdit.isBool())
                       shareList.append(QVariantMap{{QStringLiteral("userId"), userId},
                                                    {QStringLiteral("canEdit"), canEdit.toBool()}});
               }
               QStringList itemIds;
               for (const QJsonValue &value : entries.toArray()) {
                   const QString id = value.toString();
                   if (isValidJellyfinId(id))
                       itemIds.append(id);
               }
               Q_EMIT playlistReady(playlistId, openAccess.toBool(), shareList, itemIds, channel);
           });
    return true;
}

bool JellyfinClient::fetchPlaylistUsers(const QString &playlistId, int channel)
{
    if (m_state != State::Authenticated || !isValidJellyfinId(playlistId))
        return false;
    const QString family = QStringLiteral("PlaylistUsers");
    const QString key = listingKey(family, channel);
    const quint64 serial = supersedeListing(key);
    const QUrl url =
        endpoint(QStringLiteral("/Playlists/") + playlistId + QStringLiteral("/Users"));
    QNetworkReply *reply = m_network.get(requestFor(url, true));
    m_listingReplies.insert(key, reply);
    attach(reply, m_generation,
           [this, family, key, playlistId, channel, serial](QNetworkReply *finished) {
               if (listingSuperseded(key, serial) || sharingReadRefused(finished, family, channel))
                   return;
               QJsonArray entries;
               if (!listingArray(finished, family, channel, &entries))
                   return;
               QVariantList shares;
               for (const QJsonValue &value : std::as_const(entries)) {
                   if (shares.size() >= MaxPlaylistShares)
                       break;
                   const QJsonObject share = value.toObject();
                   const QString userId = share.value(QStringLiteral("UserId")).toString();
                   const QJsonValue canEdit = share.value(QStringLiteral("CanEdit"));
                   if (isValidJellyfinId(userId) && canEdit.isBool())
                       shares.append(QVariantMap{{QStringLiteral("userId"), userId},
                                                 {QStringLiteral("canEdit"), canEdit.toBool()}});
               }
               Q_EMIT playlistUsersReady(playlistId, shares, channel);
           });
    return true;
}

bool JellyfinClient::fetchPlaylistUser(const QString &playlistId, const QString &userId,
                                       int channel)
{
    if (m_state != State::Authenticated || !isValidJellyfinId(playlistId)
        || !isValidJellyfinId(userId))
        return false;
    const QString family = QStringLiteral("PlaylistUser");
    const QString key = listingKey(family, channel);
    const quint64 serial = supersedeListing(key);
    const QUrl url =
        endpoint(QStringLiteral("/Playlists/") + playlistId + QStringLiteral("/Users/") + userId);
    QNetworkReply *reply = m_network.get(requestFor(url, true));
    m_listingReplies.insert(key, reply);
    attach(reply, m_generation,
           [this, family, key, playlistId, userId, channel, serial](QNetworkReply *finished) {
               if (listingSuperseded(key, serial) || sharingReadRefused(finished, family, channel))
                   return;
               QJsonObject share;
               if (!listingObject(finished, family, channel, &share))
                   return;
               const QJsonValue canEdit = share.value(QStringLiteral("CanEdit"));
               if (!canEdit.isBool()) {
                   const int status =
                       finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                   Q_EMIT listingFailed(family, status, QStringLiteral("Invalid listing response"),
                                        channel);
                   return;
               }
               Q_EMIT playlistUserReady(playlistId, userId, canEdit.toBool(), channel);
           });
    return true;
}

bool JellyfinClient::sharingReadRefused(QNetworkReply *finished, const QString &family, int channel)
{
    const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status != 401)
        return false;
    // What 12.4 answers a user who may not read the shares or the user list is not observed: a 401 ends the session only when /Users/Me refuses the token too
    verifySession();
    Q_EMIT listingFailed(family, status, QStringLiteral("Listing request refused"), channel);
    return true;
}

bool JellyfinClient::fetchUsers(int channel)
{
    if (m_state != State::Authenticated)
        return false;
    const QString family = QStringLiteral("Users");
    const QString key = listingKey(family, channel);
    const quint64 serial = supersedeListing(key);
    QUrl url = endpoint(QStringLiteral("/Users"));
    QUrlQuery wire;
    wire.addQueryItem(QStringLiteral("isDisabled"), QStringLiteral("false"));
    url.setQuery(wire);
    QNetworkReply *reply = m_network.get(requestFor(url, true));
    m_listingReplies.insert(key, reply);
    attach(reply, m_generation, [this, family, key, channel, serial](QNetworkReply *finished) {
        if (listingSuperseded(key, serial) || sharingReadRefused(finished, family, channel))
            return;
        // Every entry carries the user's policy and configuration: only the id and the name are kept
        QJsonArray entries;
        if (!listingArray(finished, family, channel, &entries))
            return;
        QVariantList users;
        for (const QJsonValue &value : std::as_const(entries)) {
            if (users.size() >= MaxServerUsers)
                break;
            const QJsonObject user = value.toObject();
            const QString id = user.value(QStringLiteral("Id")).toString();
            const QString name = displayName(validUserName(user.value(QStringLiteral("Name"))));
            if (isValidJellyfinId(id) && !name.isEmpty())
                users.append(
                    QVariantMap{{QStringLiteral("id"), id}, {QStringLiteral("name"), name}});
        }
        Q_EMIT usersReady(users, channel);
    });
    return true;
}

bool JellyfinClient::createPlaylist(const QString &name, const QStringList &itemIds)
{
    const QString trimmed = normalizedPlaylistName(name);
    if (!isAuthenticated() || trimmed.isEmpty() || !validPlaylistIds(itemIds, true)
        || !isValidJellyfinId(m_userId))
        return false;
    const QJsonObject body{{QStringLiteral("Name"), trimmed},
                           {QStringLiteral("Ids"), QJsonArray::fromStringList(itemIds)},
                           {QStringLiteral("UserId"), m_userId},
                           {QStringLiteral("MediaType"), QStringLiteral("Video")},
                           {QStringLiteral("IsPublic"), false}};
    return sendPlaylistWrite(PlaylistOp::Create, {}, QByteArrayLiteral("POST"),
                             endpoint(QStringLiteral("/Playlists")),
                             QJsonDocument(body).toJson(QJsonDocument::Compact));
}

bool JellyfinClient::addToPlaylist(const QString &playlistId, const QStringList &itemIds)
{
    if (!isAuthenticated() || !isValidJellyfinId(playlistId) || !validPlaylistIds(itemIds, false)
        || !isValidJellyfinId(m_userId))
        return false;
    QUrl url = endpoint(QStringLiteral("/Playlists/") + playlistId + QStringLiteral("/Items"));
    QUrlQuery wire;
    wire.addQueryItem(QStringLiteral("ids"), itemIds.join(QLatin1Char(',')));
    wire.addQueryItem(QStringLiteral("userId"), m_userId);
    url.setQuery(wire);
    return sendPlaylistWrite(PlaylistOp::Add, playlistId, QByteArrayLiteral("POST"), url);
}

bool JellyfinClient::removePlaylistEntries(const QString &playlistId, const QStringList &entryIds)
{
    if (!isAuthenticated() || !isValidJellyfinId(playlistId) || !validPlaylistIds(entryIds, false))
        return false;
    QUrl url = endpoint(QStringLiteral("/Playlists/") + playlistId + QStringLiteral("/Items"));
    QUrlQuery wire;
    wire.addQueryItem(QStringLiteral("entryIds"), entryIds.join(QLatin1Char(',')));
    url.setQuery(wire);
    return sendPlaylistWrite(PlaylistOp::Remove, playlistId, QByteArrayLiteral("DELETE"), url);
}

bool JellyfinClient::movePlaylistEntry(const QString &playlistId, const QString &entryId,
                                       int newIndex)
{
    if (!isAuthenticated() || !isValidJellyfinId(playlistId) || !isValidJellyfinId(entryId)
        || newIndex < 0)
        return false;
    const QUrl url = endpoint(QStringLiteral("/Playlists/") + playlistId + QStringLiteral("/Items/")
                              + entryId + QStringLiteral("/Move/") + QString::number(newIndex));
    return sendPlaylistWrite(PlaylistOp::Move, playlistId, QByteArrayLiteral("POST"), url);
}

bool JellyfinClient::renamePlaylist(const QString &playlistId, const QString &name)
{
    const QString trimmed = normalizedPlaylistName(name);
    if (!isAuthenticated() || !isValidJellyfinId(playlistId) || trimmed.isEmpty())
        return false;
    const QJsonObject body{{QStringLiteral("Name"), trimmed}};
    return sendPlaylistWrite(PlaylistOp::Rename, playlistId, QByteArrayLiteral("POST"),
                             endpoint(QStringLiteral("/Playlists/") + playlistId),
                             QJsonDocument(body).toJson(QJsonDocument::Compact));
}

bool JellyfinClient::sharePlaylist(const QString &playlistId, const QString &userId, bool canEdit)
{
    if (!isAuthenticated() || !isValidJellyfinId(playlistId) || !isValidJellyfinId(userId))
        return false;
    const QJsonObject body{{QStringLiteral("CanEdit"), canEdit}};
    return sendPlaylistWrite(
        PlaylistOp::Share, playlistId, QByteArrayLiteral("POST"),
        endpoint(QStringLiteral("/Playlists/") + playlistId + QStringLiteral("/Users/") + userId),
        QJsonDocument(body).toJson(QJsonDocument::Compact));
}

bool JellyfinClient::unsharePlaylist(const QString &playlistId, const QString &userId)
{
    if (!isAuthenticated() || !isValidJellyfinId(playlistId) || !isValidJellyfinId(userId))
        return false;
    return sendPlaylistWrite(
        PlaylistOp::Unshare, playlistId, QByteArrayLiteral("DELETE"),
        endpoint(QStringLiteral("/Playlists/") + playlistId + QStringLiteral("/Users/") + userId));
}

bool JellyfinClient::setPlaylistPublic(const QString &playlistId, bool isPublic)
{
    if (!isAuthenticated() || !isValidJellyfinId(playlistId))
        return false;
    // Only `IsPublic`: the route leaves the name, the entries and the shares alone when they are absent (inferred from the server's source; `playlistEdits` in tests/test_jellyfin_live.cpp checks the name and the entries)
    const QJsonObject body{{QStringLiteral("IsPublic"), isPublic}};
    return sendPlaylistWrite(PlaylistOp::SetPublic, playlistId, QByteArrayLiteral("POST"),
                             endpoint(QStringLiteral("/Playlists/") + playlistId),
                             QJsonDocument(body).toJson(QJsonDocument::Compact));
}

bool JellyfinClient::deletePlaylist(const QString &playlistId)
{
    if (!isAuthenticated() || !isValidJellyfinId(playlistId) || !isValidJellyfinId(m_userId))
        return false;
    // DELETE /Items/{id} removes any item and cannot be undone: the id is read first and must name a playlist, the slot is held across both requests
    const QString key = playlistWriteKey(false, playlistId);
    if (m_playlistPending.contains(key))
        return false;
    m_playlistPending.insert(key);
    QUrl url = endpoint(QStringLiteral("/Items/") + playlistId);
    QUrlQuery wire;
    wire.addQueryItem(QStringLiteral("userId"), m_userId);
    // The route answers every field by default (inferred): asked for in case it does not
    wire.addQueryItem(QStringLiteral("fields"), QStringLiteral("CanDelete"));
    url.setQuery(wire);
    QNetworkReply *reply = m_network.get(requestFor(url, true));
    attach(reply, m_generation, [this, playlistId, key](QNetworkReply *finished) {
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        QJsonObject item;
        const bool isPlaylist =
            status == 200 && finished->error() == QNetworkReply::NoError
            && parseObject(finished, &item)
            && item.value(QStringLiteral("Type")).toString() == QLatin1String("Playlist")
            && playlistKey(item.value(QStringLiteral("Id")).toString()) == playlistKey(playlistId);
        // The server answers a DELETE the user may not make with 401, which would end the session: only a playlist it says the user can delete is deleted
        const bool deletable = isPlaylist && item.value(QStringLiteral("CanDelete")).toBool(false);
        if (deletable) {
            dispatchPlaylistWrite(PlaylistOp::Delete, playlistId, QByteArrayLiteral("DELETE"),
                                  endpoint(QStringLiteral("/Items/") + playlistId), {});
            return;
        }
        m_playlistPending.remove(key);
        if (status == 401)
            invalidateSession();
        Q_EMIT playlistWriteFailed(PlaylistOp::Delete, playlistId, isPlaylist ? 403 : status);
    });
    return true;
}

bool JellyfinClient::sendPlaylistWrite(PlaylistOp op, const QString &playlistId,
                                       const QByteArray &method, const QUrl &url,
                                       const QByteArray &body)
{
    const QString key = playlistWriteKey(op == PlaylistOp::Create, playlistId);
    if (m_playlistPending.contains(key))
        return false;
    m_playlistPending.insert(key);
    dispatchPlaylistWrite(op, playlistId, method, url, body);
    return true;
}

void JellyfinClient::dispatchPlaylistWrite(PlaylistOp op, const QString &playlistId,
                                           const QByteArray &method, const QUrl &url,
                                           const QByteArray &body)
{
    const QString key = playlistWriteKey(op == PlaylistOp::Create, playlistId);
    QNetworkRequest request = requestFor(url, true);
    QNetworkReply *reply = nullptr;
    if (method == "POST") {
        request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        reply = m_network.post(request, body);
    } else {
        reply = m_network.sendCustomRequest(request, method);
    }
    attach(reply, m_generation, [this, op, playlistId, key](QNetworkReply *finished) {
        m_playlistPending.remove(key);
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401)
            invalidateSession();
        // Only the documented status counts: 200 with a body for a create, 204 for every other write
        const int expected = op == PlaylistOp::Create ? 200 : 204;
        bool ok = finished->error() == QNetworkReply::NoError && status == expected;
        QString createdId;
        if (ok && op == PlaylistOp::Create) {
            QJsonObject data;
            createdId = parseObject(finished, &data) ? data.value(QStringLiteral("Id")).toString()
                                                     : QString();
            ok = isValidJellyfinId(createdId);
        }
        if (ok)
            Q_EMIT playlistWriteSucceeded(op, playlistId, createdId);
        else
            Q_EMIT playlistWriteFailed(op, playlistId, status);
    });
}

bool JellyfinClient::sendSessionPlaystate(const QString &sessionId, const QString &command,
                                          qint64 seekPositionTicks)
{
    static const QStringList commands{
        QStringLiteral("Pause"),         QStringLiteral("Unpause"),   QStringLiteral("Stop"),
        QStringLiteral("PreviousTrack"), QStringLiteral("NextTrack"), QStringLiteral("Rewind"),
        QStringLiteral("FastForward"),   QStringLiteral("Seek")};
    const bool seek = command == QLatin1String("Seek");
    if (m_state != State::Authenticated || !isValidJellyfinId(sessionId)
        || !commands.contains(command)
        || (seek ? seekPositionTicks < 0 || seekPositionTicks > MaxSessionSeekTicks
                 : seekPositionTicks != -1))
        return false;
    QUrl url =
        endpoint(QStringLiteral("/Sessions/") + sessionId + QStringLiteral("/Playing/") + command);
    if (seek)
        url.setQuery(QStringLiteral("seekPositionTicks=") + QString::number(seekPositionTicks));
    QNetworkReply *reply = postEmpty(m_network, requestFor(url, true));
    attach(reply, m_generation, [this, sessionId, command](QNetworkReply *finished) {
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401)
            invalidateSession();
        if ((status == 204 || status == 200) && finished->error() == QNetworkReply::NoError)
            Q_EMIT sessionPlaystateSucceeded(sessionId, command);
        else
            Q_EMIT sessionPlaystateFailed(sessionId, command, status);
    });
    return true;
}

const QStringList &JellyfinClient::sessionCommandNames()
{
    static const QStringList names{QStringLiteral("Mute"),
                                   QStringLiteral("Unmute"),
                                   QStringLiteral("ToggleMute"),
                                   QStringLiteral("VolumeUp"),
                                   QStringLiteral("VolumeDown"),
                                   QStringLiteral("SetAudioStreamIndex"),
                                   QStringLiteral("SetSubtitleStreamIndex"),
                                   QStringLiteral("ToggleFullscreen")};
    return names;
}

bool JellyfinClient::sendSessionCommand(const QString &sessionId, const QString &name,
                                        const QVariantMap &arguments)
{
    if (m_state != State::Authenticated || !isValidJellyfinId(sessionId)
        || !sessionCommandNames().contains(name))
        return false;
    const bool audio = name == QLatin1String("SetAudioStreamIndex");
    const bool subtitles = name == QLatin1String("SetSubtitleStreamIndex");
    QJsonObject wireArguments;
    if (audio || subtitles) {
        bool ok = false;
        const int index = arguments.value(QStringLiteral("Index")).toString().toInt(&ok);
        if (arguments.size() != 1 || !ok || index < (subtitles ? -1 : 0) || index > 1024)
            return false;
        wireArguments.insert(QStringLiteral("Index"), QString::number(index));
    } else if (!arguments.isEmpty()) {
        return false;
    }
    const QUrl url =
        endpoint(QStringLiteral("/Sessions/") + sessionId + QStringLiteral("/Command"));
    QNetworkReply *reply = postJson(
        m_network, requestFor(url, true),
        QJsonObject{{QStringLiteral("Name"), name}, {QStringLiteral("Arguments"), wireArguments}});
    attach(reply, m_generation, [this, sessionId, name](QNetworkReply *finished) {
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401)
            invalidateSession();
        if ((status == 204 || status == 200) && finished->error() == QNetworkReply::NoError)
            Q_EMIT sessionCommandSucceeded(sessionId, name);
        else
            Q_EMIT sessionCommandFailed(sessionId, name, status);
    });
    return true;
}

bool JellyfinClient::sendSessionMessage(const QString &sessionId, const QString &text)
{
    const QString trimmed = text.trimmed();
    if (m_state != State::Authenticated || !isValidJellyfinId(sessionId) || trimmed.isEmpty()
        || trimmed.size() > MaxSessionMessageChars)
        return false;
    const QUrl url =
        endpoint(QStringLiteral("/Sessions/") + sessionId + QStringLiteral("/Message"));
    QNetworkReply *reply = postJson(m_network, requestFor(url, true),
                                    QJsonObject{{QStringLiteral("Header"), userDisplayName()},
                                                {QStringLiteral("Text"), trimmed}});
    attach(reply, m_generation, [this, sessionId](QNetworkReply *finished) {
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401)
            invalidateSession();
        if ((status == 204 || status == 200) && finished->error() == QNetworkReply::NoError)
            Q_EMIT sessionMessageSent(sessionId);
        else
            Q_EMIT sessionMessageFailed(sessionId, status);
    });
    return true;
}

bool JellyfinClient::setSessionUser(const QString &sessionId, const QString &userId, bool add)
{
    if (m_state != State::Authenticated || !isValidJellyfinId(sessionId)
        || !isValidJellyfinId(userId))
        return false;
    const QUrl url =
        endpoint(QStringLiteral("/Sessions/") + sessionId + QStringLiteral("/User/") + userId);
    QNetworkReply *reply =
        add ? postEmpty(m_network, requestFor(url, true))
            : m_network.sendCustomRequest(requestFor(url, true), QByteArrayLiteral("DELETE"));
    attach(reply, m_generation, [this, sessionId, userId, add](QNetworkReply *finished) {
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401)
            invalidateSession();
        if ((status == 204 || status == 200) && finished->error() == QNetworkReply::NoError)
            Q_EMIT sessionUserChanged(sessionId, userId, add);
        else
            Q_EMIT sessionUserChangeFailed(sessionId, userId, add, status);
    });
    return true;
}

bool JellyfinClient::sendSessionPlay(const QString &sessionId, const QString &itemId,
                                     qint64 startTicks, const QString &mediaSourceId,
                                     int audioStreamIndex, int subtitleStreamIndex)
{
    if (m_state != State::Authenticated || !isValidJellyfinId(sessionId)
        || !isValidJellyfinId(itemId) || startTicks < 0
        || (!mediaSourceId.isEmpty() && !isValidJellyfinId(mediaSourceId)) || audioStreamIndex < -1
        || subtitleStreamIndex < -2)
        return false;
    QUrl url = endpoint(QStringLiteral("/Sessions/") + sessionId + QStringLiteral("/Playing"));
    QUrlQuery wire;
    wire.addQueryItem(QStringLiteral("playCommand"), QStringLiteral("PlayNow"));
    wire.addQueryItem(QStringLiteral("itemIds"), itemId);
    if (startTicks > 0)
        wire.addQueryItem(QStringLiteral("startPositionTicks"), QString::number(startTicks));
    if (!mediaSourceId.isEmpty())
        wire.addQueryItem(QStringLiteral("mediaSourceId"), mediaSourceId);
    if (audioStreamIndex >= 0)
        wire.addQueryItem(QStringLiteral("audioStreamIndex"), QString::number(audioStreamIndex));
    if (subtitleStreamIndex >= -1)
        wire.addQueryItem(QStringLiteral("subtitleStreamIndex"),
                          QString::number(subtitleStreamIndex));
    url.setQuery(wire);
    QNetworkReply *reply = postEmpty(m_network, requestFor(url, true));
    attach(reply, m_generation, [this, sessionId](QNetworkReply *finished) {
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401)
            invalidateSession();
        if ((status == 204 || status == 200) && finished->error() == QNetworkReply::NoError)
            Q_EMIT sessionPlaySucceeded(sessionId);
        else
            Q_EMIT sessionPlayFailed(sessionId, status);
    });
    return true;
}

bool JellyfinClient::fetchSyncPlayGroups()
{
    if (m_state != State::Authenticated)
        return false;
    // The serial moves first: an abort may finish the old reply at once, and it must find itself superseded
    const quint64 serial = ++m_syncPlayGroupsSerial;
    if (m_syncPlayGroupsReply)
        m_syncPlayGroupsReply->abort();
    QNetworkReply *reply =
        m_network.get(requestFor(endpoint(QStringLiteral("/SyncPlay/List")), true));
    m_syncPlayGroupsReply = reply;
    attach(reply, m_generation, [this, serial](QNetworkReply *finished) {
        if (serial != m_syncPlayGroupsSerial)
            return;
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401)
            invalidateSession();
        QJsonArray array;
        if (status != 200 || finished->error() != QNetworkReply::NoError
            || !parseArray(finished, &array)) {
            Q_EMIT syncPlayGroupsFailed(status);
            return;
        }
        Q_EMIT syncPlayGroupsReady(
            SyncPlay::parseGroupList(array).value_or(QList<SyncPlay::GroupInfo>()));
    });
    return true;
}

bool JellyfinClient::postSyncPlay(SyncPlay::Route route, const QJsonObject &body)
{
    if (m_state != State::Authenticated || !SyncPlay::isValidRequest(route, body)
        || m_syncPlayQueue.size() >= MaxQueuedSyncPlayRequests)
        return false;
    m_syncPlayQueue.append({route, QJsonDocument(body).toJson(QJsonDocument::Compact)});
    if (!m_syncPlayBusy)
        sendNextSyncPlayRequest();
    return true;
}

void JellyfinClient::sendNextSyncPlayRequest()
{
    if (m_syncPlayQueue.isEmpty() || m_state != State::Authenticated)
        return;
    m_syncPlayBusy = true;
    const SyncPlay::Route route = m_syncPlayQueue.constFirst().route;
    QNetworkRequest request =
        requestFor(endpoint(QStringLiteral("/SyncPlay/") + SyncPlay::routeName(route)), true);
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    QNetworkReply *reply = m_network.post(request, m_syncPlayQueue.constFirst().body);
    attach(reply, m_generation, [this, route](QNetworkReply *finished) {
        m_syncPlayQueue.removeFirst();
        m_syncPlayBusy = false;
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        // The session's end empties the queue: nothing is sent after it
        if (status == 401)
            invalidateSession();
        const bool delivered = status == 204 || (status == 200 && route == SyncPlay::Route::New);
        Q_EMIT syncPlayRequestFinished(
            route, delivered && finished->error() == QNetworkReply::NoError, status);
        if (!m_syncPlayBusy)
            sendNextSyncPlayRequest();
    });
}

bool JellyfinClient::fetchUtcTime()
{
    if (m_state != State::Authenticated)
        return false;
    // The serial moves first: an abort may finish the old reply at once, and it must find itself superseded
    const quint64 serial = ++m_utcTimeSerial;
    if (m_utcTimeReply)
        m_utcTimeReply->abort();
    QNetworkReply *reply = m_network.get(requestFor(endpoint(QStringLiteral("/GetUtcTime")), true));
    m_utcTimeReply = reply;
    attach(reply, m_generation, [this, serial](QNetworkReply *finished) {
        if (serial != m_utcTimeSerial)
            return;
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401)
            invalidateSession();
        QJsonObject object;
        std::optional<SyncPlay::UtcTime> time;
        if (status == 200 && finished->error() == QNetworkReply::NoError
            && parseObject(finished, &object))
            time = SyncPlay::parseUtcTime(object);
        if (time)
            Q_EMIT utcTimeReady(time->receptionMs, time->transmissionMs);
        else
            Q_EMIT utcTimeFailed(status);
    });
    return true;
}

bool JellyfinClient::setItemFavorite(const QString &itemId, bool favorite)
{
    if (!isAuthenticated() || !isValidJellyfinId(itemId))
        return false;
    // A GUID may be written dashed or dashless, and in either case.
    const QString key = QString(itemId).remove(QLatin1Char('-')).toLower();
    if (m_favoritePending.contains(key))
        return false;
    m_favoritePending.insert(key);

    const QNetworkRequest request =
        requestFor(endpoint(QStringLiteral("/UserFavoriteItems/") + itemId), true);
    QNetworkReply *reply = favorite
                               ? postEmpty(m_network, request)
                               : m_network.sendCustomRequest(request, QByteArrayLiteral("DELETE"));
    attach(reply, m_generation, [this, itemId, key, favorite](QNetworkReply *finished) {
        m_favoritePending.remove(key);
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401) {
            invalidateSession();
            return;
        }
        bool valid = finished->error() == QNetworkReply::NoError && status == 204;
        if (status == 200 && finished->error() == QNetworkReply::NoError) {
            QJsonObject data;
            if (parseObject(finished, &data) && data.value(QStringLiteral("IsFavorite")).isBool()
                && data.value(QStringLiteral("IsFavorite")).toBool() == favorite) {
                const QJsonValue id = data.value(QStringLiteral("ItemId"));
                valid = id.isUndefined()
                        || (id.isString()
                            && QString(id.toString()).remove(QLatin1Char('-')).toLower() == key);
            }
        }
        if (valid) {
            noteOwnWrite(key);
            Q_EMIT itemFavoriteUpdated(itemId, favorite);
        } else {
            Q_EMIT itemFavoriteUpdateFailed(itemId, favorite, status);
        }
    });
    return true;
}

bool JellyfinClient::setItemPlayed(const QString &itemId, bool played)
{
    if (!isAuthenticated() || !isValidJellyfinId(itemId) || !isValidJellyfinId(m_userId))
        return false;
    const QString key = QString(itemId).remove(QLatin1Char('-')).toLower();
    if (m_playedPending.contains(key))
        return false;
    m_playedPending.insert(key);

    QUrl url = endpoint(QStringLiteral("/UserPlayedItems/") + itemId);
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("userId"), m_userId);
    url.setQuery(query);
    const QNetworkRequest request = requestFor(url, true);
    QNetworkReply *reply = played
                               ? postEmpty(m_network, request)
                               : m_network.sendCustomRequest(request, QByteArrayLiteral("DELETE"));
    attach(reply, m_generation, [this, itemId, key, played](QNetworkReply *finished) {
        m_playedPending.remove(key);
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401) {
            invalidateSession();
            return;
        }
        // Jellyfin 12.4 answers 200 with UserItemDataDto; accept empty 204 too,
        // but never treat a 200 with a malformed/mismatching body as success.
        bool valid = finished->error() == QNetworkReply::NoError && status == 204;
        // A series or a season says how many of its episodes are left
        int unplayed = -1;
        if (status == 200 && finished->error() == QNetworkReply::NoError) {
            QJsonObject data;
            if (parseObject(finished, &data) && data.value(QStringLiteral("Played")).isBool()
                && data.value(QStringLiteral("Played")).toBool() == played) {
                const QJsonValue id = data.value(QStringLiteral("ItemId"));
                valid = id.isUndefined()
                        || (id.isString()
                            && QString(id.toString()).remove(QLatin1Char('-')).toLower() == key);
                unplayed = unplayedCountOf(data);
            }
        }
        if (valid) {
            noteOwnWrite(key);
            Q_EMIT itemPlayedUpdated(itemId, played);
            if (unplayed >= 0)
                Q_EMIT itemUnplayedCountUpdated(itemId, unplayed);
        } else {
            Q_EMIT itemPlayedUpdateFailed(itemId, played, status);
        }
    });
    return true;
}

bool JellyfinClient::restoreItemProgress(const QString &itemId, qint64 positionTicks, bool played)
{
    constexpr qint64 maxTicks = 24LL * 3600 * 10'000'000;
    if (!isAuthenticated() || !isValidJellyfinId(itemId) || !isValidJellyfinId(m_userId)
        || positionTicks <= 0 || positionTicks > maxTicks)
        return false;
    const QString key = QString(itemId).remove(QLatin1Char('-')).toLower();
    if (m_playedPending.contains(key))
        return false;
    m_playedPending.insert(key);

    QUrl url = endpoint(QStringLiteral("/UserItems/") + itemId + QStringLiteral("/UserData"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("userId"), m_userId);
    url.setQuery(query);
    QNetworkRequest request = requestFor(url, true);
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    const QJsonObject body{{QStringLiteral("Played"), played},
                           {QStringLiteral("PlaybackPositionTicks"), positionTicks}};
    QNetworkReply *reply =
        m_network.post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
    attach(reply, m_generation, [this, itemId, key, played](QNetworkReply *finished) {
        m_playedPending.remove(key);
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401) {
            invalidateSession();
            return;
        }
        // 12.4 answers 200 with the UserItemDataDto it saved: only that, for this item, in the asked watched state and with a position, counts
        QJsonObject data;
        const bool parsed = status == 200 && finished->error() == QNetworkReply::NoError
                            && parseObject(finished, &data);
        const QJsonValue id = data.value(QStringLiteral("ItemId"));
        const double position = data.value(QStringLiteral("PlaybackPositionTicks")).toDouble(-1);
        const bool valid =
            parsed && data.value(QStringLiteral("Played")).isBool()
            && data.value(QStringLiteral("Played")).toBool() == played && position > 0
            && position <= maxTicks
            && (id.isUndefined()
                || (id.isString()
                    && QString(id.toString()).remove(QLatin1Char('-')).toLower() == key));
        if (!valid) {
            Q_EMIT itemPlayedUpdateFailed(itemId, played, status);
            return;
        }
        const double percentage = data.value(QStringLiteral("PlayedPercentage")).toDouble(0);
        noteOwnWrite(key);
        Q_EMIT itemPlayedUpdated(itemId, played);
        Q_EMIT itemProgressUpdated(itemId, qint64(position),
                                   percentage >= 0 && percentage <= 100 ? percentage : 0);
    });
    return true;
}

bool JellyfinClient::refreshUserData(const QStringList &itemIds)
{
    return requestUserData(itemIds, true);
}

void JellyfinClient::noteOwnWrite(const QString &key)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    // Old entries go before the table can grow
    if (m_ownWrites.size() > 256) {
        for (auto it = m_ownWrites.begin(); it != m_ownWrites.end();)
            it = now - it.value() > 10'000 ? m_ownWrites.erase(it) : std::next(it);
    }
    m_ownWrites.insert(key, now);
}

bool JellyfinClient::wroteRecently(const QString &key) const
{
    const auto found = m_ownWrites.constFind(key);
    return found != m_ownWrites.constEnd()
           && QDateTime::currentMSecsSinceEpoch() - found.value() < 4000;
}

bool JellyfinClient::requestUserData(const QStringList &itemIds, bool followSeries)
{
    if (!isAuthenticated() || !isValidJellyfinId(m_userId))
        return false;
    QStringList ids;
    QSet<QString> seen;
    for (const QString &id : itemIds) {
        const QString key = QString(id).remove(QLatin1Char('-')).toLower();
        if (!isValidJellyfinId(id) || seen.contains(key) || m_playedPending.contains(key)
            || m_favoritePending.contains(key) || wroteRecently(key))
            continue;
        seen.insert(key);
        ids.append(id);
    }
    bool asked = false;
    for (qsizetype at = 0; at < ids.size(); at += UserDataChunk) {
        const QStringList chunk = ids.mid(at, UserDataChunk);
        QUrl url = endpoint(QStringLiteral("/Items"));
        QUrlQuery wire;
        wire.addQueryItem(QStringLiteral("ids"), chunk.join(QLatin1Char(',')));
        wire.addQueryItem(QStringLiteral("userId"), m_userId);
        url.setQuery(wire);
        QNetworkReply *reply = m_network.get(requestFor(url, true));
        attach(reply, m_generation, [this, seen, followSeries](QNetworkReply *finished) {
            const int status =
                finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (status == 401) {
                invalidateSession();
                return;
            }
            QJsonObject data;
            if (status != 200 || finished->error() != QNetworkReply::NoError
                || !parseObject(finished, &data) || !data.value(QStringLiteral("Items")).isArray())
                return;
            constexpr qint64 maxTicks = 24LL * 3600 * 10'000'000;
            QStringList series;
            QSet<QString> done;
            for (const QJsonValue &value : data.value(QStringLiteral("Items")).toArray()) {
                const QJsonObject item = value.toObject();
                const QString id = item.value(QStringLiteral("Id")).toString();
                const QString key = QString(id).remove(QLatin1Char('-')).toLower();
                const QJsonValue userData = item.value(QStringLiteral("UserData"));
                // Only what was asked for, and only a row that has user data: a write that started since the request is newer than this answer
                if (!isValidJellyfinId(id) || !seen.contains(key) || !userData.isObject()
                    || m_playedPending.contains(key) || m_favoritePending.contains(key)
                    || wroteRecently(key))
                    continue;
                // A row repeated in the answer is read once
                if (done.contains(key))
                    continue;
                done.insert(key);
                const QString type = item.value(QStringLiteral("Type")).toString();
                const QString seriesId = item.value(QStringLiteral("SeriesId")).toString();
                if (followSeries
                    && (type == QLatin1String("Episode") || type == QLatin1String("Season"))
                    && series.size() < UserDataChunk && isValidJellyfinId(seriesId)
                    && !seen.contains(QString(seriesId).remove(QLatin1Char('-')).toLower())
                    && !series.contains(seriesId))
                    series.append(seriesId);
                const QJsonObject state = userData.toObject();
                const QJsonValue played = state.value(QStringLiteral("Played"));
                const QJsonValue favorite = state.value(QStringLiteral("IsFavorite"));
                const double position =
                    state.value(QStringLiteral("PlaybackPositionTicks")).toDouble(0);
                const double percentage =
                    state.value(QStringLiteral("PlayedPercentage")).toDouble(0);
                if (favorite.isBool())
                    Q_EMIT itemFavoriteUpdated(id, favorite.toBool());
                if (!played.isBool())
                    continue;
                Q_EMIT itemPlayedUpdated(id, played.toBool());
                if (position > 0 && position <= double(maxTicks))
                    Q_EMIT itemProgressUpdated(id, qint64(position),
                                               percentage >= 0 && percentage <= 100 ? percentage
                                                                                    : 0);
                const int unplayed = unplayedCountOf(state);
                if (unplayed >= 0)
                    Q_EMIT itemUnplayedCountUpdated(id, unplayed);
            }
            if (!series.isEmpty())
                requestUserData(series, false);
        });
        asked = true;
    }
    return asked;
}

bool JellyfinClient::searchRemoteSubtitles(const QString &itemId, const QString &language)
{
    static const QRegularExpression languagePattern(QStringLiteral("\\A[A-Za-z]{2,3}\\z"));
    if (!isAuthenticated() || !canManageSubtitles() || !isValidJellyfinId(itemId)
        || !languagePattern.match(language).hasMatch())
        return false;
    const QUrl url = endpoint(QStringLiteral("/Items/") + itemId
                              + QStringLiteral("/RemoteSearch/Subtitles/") + language);
    QNetworkRequest request = requestFor(url, true);
    request.setTransferTimeout(RemoteSubtitleTimeoutMs);
    QNetworkReply *reply = m_network.get(request);
    attach(reply, m_generation, [this, itemId, language](QNetworkReply *finished) {
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401) {
            invalidateSession();
            return;
        }
        if (finished->error() != QNetworkReply::NoError || status != 200) {
            Q_EMIT remoteSubtitlesFailed(itemId, language, status);
            return;
        }
        QJsonArray subtitles;
        if (!parseArray(finished, &subtitles)) {
            Q_EMIT remoteSubtitlesFailed(itemId, language, status);
            return;
        }
        Q_EMIT remoteSubtitlesReady(itemId, language, subtitles);
    });
    return true;
}

bool JellyfinClient::downloadRemoteSubtitle(const QString &itemId, const QString &subtitleId,
                                            const QString &language)
{
    const auto safeId = [](const QString &id) {
        // A path segment of dots alone would be a dot segment of the route
        if (id.isEmpty() || id.size() > 128 || id == QLatin1String(".")
            || id == QLatin1String(".."))
            return false;
        return std::all_of(id.cbegin(), id.cend(), [](QChar character) {
            const char16_t value = character.unicode();
            return (value >= u'0' && value <= u'9') || (value >= u'a' && value <= u'z')
                   || (value >= u'A' && value <= u'Z') || value == u'-' || value == u'_'
                   || value == u'.';
        });
    };
    if (!isAuthenticated() || !canManageSubtitles() || !isValidJellyfinId(itemId)
        || !safeId(subtitleId))
        return false;
    const quint64 serial = ++m_subtitleSaveSerial;
    // The count before the download is what a saved file adds one to; an item that cannot be read leaves the 2xx as the only answer
    countExternalSubtitles(itemId, [this, itemId, subtitleId, serial,
                                    language](std::optional<ExternalSubtitles> before) {
        if (serial != m_subtitleSaveSerial)
            return;
        const QUrl url = endpoint(QStringLiteral("/Items/") + itemId
                                  + QStringLiteral("/RemoteSearch/Subtitles/") + subtitleId);
        QNetworkRequest request = requestFor(url, true);
        request.setTransferTimeout(RemoteSubtitleTimeoutMs);
        QNetworkReply *reply = postEmpty(m_network, request);
        attach(reply, m_generation,
               [this, itemId, subtitleId, serial, before, language](QNetworkReply *finished) {
                   // A newer download took over: this one's answer is nobody's
                   if (serial != m_subtitleSaveSerial)
                       return;
                   const int status =
                       finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                   if (status == 401) {
                       invalidateSession();
                       return;
                   }
                   if (finished->error() != QNetworkReply::NoError
                       || (status != 200 && status != 204)) {
                       Q_EMIT remoteSubtitleDownloadFailed(itemId, subtitleId, status);
                       return;
                   }
                   if (!before) {
                       Q_EMIT remoteSubtitleDownloaded(itemId, subtitleId);
                       return;
                   }
                   waitForSavedSubtitle(itemId, subtitleId, serial, *before, language, 1);
               });
    });
    return true;
}

void JellyfinClient::setRemoteSubtitleSaveTiming(int intervalMs, int attempts)
{
    m_subtitleSavePollMs = std::max(1, intervalMs);
    m_subtitleSaveAttempts = std::max(1, attempts);
}

void JellyfinClient::countExternalSubtitles(
    const QString &itemId, const std::function<void(std::optional<ExternalSubtitles>)> &done)
{
    QUrl url = endpoint(QStringLiteral("/Items/") + itemId);
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("userId"), m_userId);
    query.addQueryItem(QStringLiteral("fields"), QStringLiteral("MediaStreams"));
    url.setQuery(query);
    QNetworkReply *reply = m_network.get(requestFor(url, true));
    attach(reply, m_generation, [this, done](QNetworkReply *finished) {
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401) {
            invalidateSession();
            return;
        }
        QJsonObject item;
        if (status != 200 || finished->error() != QNetworkReply::NoError
            || !parseObject(finished, &item)) {
            done(std::nullopt);
            return;
        }
        ExternalSubtitles found;
        for (const QJsonValue &value : item.value(QStringLiteral("MediaStreams")).toArray()) {
            const QJsonObject stream = value.toObject();
            if (stream.value(QStringLiteral("Type")).toString() == QLatin1String("Subtitle")
                && stream.value(QStringLiteral("IsExternal")).toBool()) {
                ++found.count;
                found.languages << stream.value(QStringLiteral("Language")).toString().toLower();
            }
        }
        done(found);
    });
}

void JellyfinClient::waitForSavedSubtitle(const QString &itemId, const QString &subtitleId,
                                          quint64 serial, const ExternalSubtitles &before,
                                          const QString &language, int attempt)
{
    const quint64 generation = m_generation;
    QTimer::singleShot(
        m_subtitleSavePollMs, this,
        [this, itemId, subtitleId, serial, before, language, attempt, generation] {
            if (serial != m_subtitleSaveSerial || generation != m_generation || !isAuthenticated())
                return;
            countExternalSubtitles(itemId, [this, itemId, subtitleId, serial, before, language,
                                            attempt](std::optional<ExternalSubtitles> now) {
                if (serial != m_subtitleSaveSerial)
                    return;
                if (now && now->count > before.count) {
                    Q_EMIT remoteSubtitleDownloaded(itemId, subtitleId);
                } else if (attempt < m_subtitleSaveAttempts) {
                    waitForSavedSubtitle(itemId, subtitleId, serial, before, language, attempt + 1);
                } else if (!language.isEmpty() && before.languages.contains(language.toLower())) {
                    // The server names a downloaded file after the video and its language: one more in a language the item has replaces that file, and the count stays (inferred from 12.4's naming)
                    Q_EMIT remoteSubtitleDownloaded(itemId, subtitleId);
                } else {
                    Q_EMIT remoteSubtitleNotSaved(itemId, subtitleId);
                }
            });
        });
}

QUrl JellyfinClient::imageUrl(const QString &itemId, const QString &imageType, int maxWidth,
                              const QString &tag, int quality, const QString &format,
                              int imageIndex) const
{
    if (m_base.isEmpty() || !isValidJellyfinId(itemId) || !isValidImageTypeToken(imageType)
        || maxWidth <= 0 || maxWidth > 4096 || quality < 1 || quality > 100
        || (!format.isEmpty() && !isValidImageFormatToken(format))
        || (!tag.isEmpty() && !isValidImageTagToken(tag)) || imageIndex < -1
        || imageIndex > MaxImageIndex)
        return {};
    QUrl url =
        endpoint(QStringLiteral("/Items/") + itemId + QStringLiteral("/Images/") + imageType);
    QUrlQuery wire;
    wire.addQueryItem(QStringLiteral("maxWidth"), QString::number(maxWidth));
    wire.addQueryItem(QStringLiteral("quality"), QString::number(quality));
    if (!tag.isEmpty())
        wire.addQueryItem(QStringLiteral("tag"), tag);
    if (!format.isEmpty())
        wire.addQueryItem(QStringLiteral("format"), format);
    if (imageIndex >= 0)
        wire.addQueryItem(QStringLiteral("imageIndex"), QString::number(imageIndex));
    url.setQuery(wire);
    return url;
}

QUrl JellyfinClient::userImageUrl(const QString &userId, const QString &tag) const
{
    if (m_base.isEmpty() || !isValidJellyfinId(userId)
        || (!tag.isEmpty() && !isValidUserImageTag(tag)))
        return {};
    QUrl url = endpoint(QStringLiteral("/UserImage"));
    QUrlQuery wire;
    wire.addQueryItem(QStringLiteral("userId"), userId);
    if (!tag.isEmpty())
        wire.addQueryItem(QStringLiteral("tag"), tag);
    url.setQuery(wire);
    return url;
}

bool JellyfinClient::isServerImageUrl(const QUrl &base, const QUrl &url)
{
    if (base.isEmpty() || !url.isValid() || url.scheme() != base.scheme()
        || url.host().compare(base.host(), Qt::CaseInsensitive) != 0
        || url.port(-1) != base.port(-1) || !url.userInfo().isEmpty() || url.hasFragment())
        return false;
    QString basePath = base.path(QUrl::FullyDecoded);
    while (basePath.endsWith(QLatin1Char('/')))
        basePath.chop(1);
    // An encoded slash or backslash would let a decoded path pretend to a different structure than the one the server routes
    const QString encoded = url.path(QUrl::FullyEncoded).toLower();
    if (encoded.contains(QStringLiteral("%2f")) || encoded.contains(QStringLiteral("%5c")))
        return false;
    const QString path = url.path(QUrl::FullyDecoded);
    if (path == basePath + QStringLiteral("/UserImage")) {
        // Exactly the query userImageUrl() writes: a valid userId and an optional valid tag, nothing else, nothing twice
        bool hasUser = false;
        bool hasTag = false;
        for (const auto &[key, value] : QUrlQuery(url).queryItems(QUrl::FullyDecoded)) {
            if (key == QLatin1String("userId") && !hasUser && isValidJellyfinId(value))
                hasUser = true;
            else if (key == QLatin1String("tag") && !hasTag && isValidUserImageTag(value))
                hasTag = true;
            else
                return false;
        }
        return hasUser;
    }
    if (!path.startsWith(basePath + QStringLiteral("/Items/")))
        return false;
    const QStringList parts = path.mid(basePath.size() + 1).split(QLatin1Char('/'));
    return parts.size() == 4 && parts.at(0) == QLatin1String("Items")
           && isValidJellyfinId(parts.at(1)) && parts.at(2) == QLatin1String("Images")
           && isValidImageTypeToken(parts.at(3));
}

bool JellyfinClient::isProviderImageUrl(const QUrl &url)
{
    if (!url.isValid() || url.scheme() != QLatin1String("https") || url.host().isEmpty()
        || !url.userInfo().isEmpty() || url.hasFragment()
        || (url.port(-1) != -1 && url.port(-1) != 443))
        return false;
    static const QStringList domains{QStringLiteral("tmdb.org"), QStringLiteral("thetvdb.com"),
                                     QStringLiteral("omdbapi.com"), QStringLiteral("fanart.tv"),
                                     QStringLiteral("coverartarchive.org")};
    const QString host = url.host().toLower();
    for (const QString &domain : domains) {
        if (host == domain || host.endsWith(QLatin1Char('.') + domain))
            return true;
    }
    return false;
}

bool JellyfinClient::fetchPublicUsers()
{
    if (m_state == State::Disconnected || m_state == State::Probing)
        return false;
    const QString family = QStringLiteral("PublicUsers");
    const quint64 serial = supersedeListing(family);
    QNetworkReply *reply =
        m_network.get(requestFor(endpoint(QStringLiteral("/Users/Public")), false));
    m_listingReplies.insert(family, reply);
    attach(reply, m_generation, [this, family, serial](QNetworkReply *finished) {
        if (listingSuperseded(family, serial))
            return;
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status != 200 || finished->error() != QNetworkReply::NoError) {
            Q_EMIT publicUsersFailed(status, QStringLiteral("Public users request failed"));
            return;
        }
        QJsonArray entries;
        if (!parseArray(finished, &entries)) {
            Q_EMIT publicUsersFailed(status, QStringLiteral("Invalid public users response"));
            return;
        }
        QList<PublicUser> users;
        for (const QJsonValue &entry : entries) {
            if (users.size() >= MaxPublicUsers)
                break;
            const QJsonObject object = entry.toObject();
            const QString id = object.value(QStringLiteral("Id")).toString();
            const QString name = validUserName(object.value(QStringLiteral("Name")));
            if (!isValidJellyfinId(id) || name.isEmpty())
                continue;
            users.append(
                {id, name, validUserImageTag(object.value(QStringLiteral("PrimaryImageTag")))});
        }
        Q_EMIT publicUsersReady(users);
    });
    return true;
}

bool JellyfinClient::fetchQuickConnectEnabled()
{
    if (m_state == State::Disconnected || m_state == State::Probing)
        return false;
    const QString family = QStringLiteral("QuickConnectEnabled");
    const quint64 serial = supersedeListing(family);
    QNetworkReply *reply =
        m_network.get(requestFor(endpoint(QStringLiteral("/QuickConnect/Enabled")), false));
    m_listingReplies.insert(family, reply);
    attach(reply, m_generation, [this, family, serial](QNetworkReply *finished) {
        if (listingSuperseded(family, serial))
            return;
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        bool enabled = false;
        const bool answered = status == 200 && finished->error() == QNetworkReply::NoError
                              && parseBareBool(finished, &enabled);
        Q_EMIT quickConnectEnabledReady(answered && enabled);
    });
    return true;
}

bool JellyfinClient::authorizeQuickConnect(const QString &code)
{
    QString digits = code;
    digits.remove(QRegularExpression(QStringLiteral("\\s")));
    static const QRegularExpression shape(QStringLiteral("\\A[0-9]{6,16}\\z"));
    if (m_state != State::Authenticated || m_quickConnectAuthorizePending
        || !shape.match(digits).hasMatch())
        return false;
    QUrl url = endpoint(QStringLiteral("/QuickConnect/Authorize"));
    QUrlQuery wire;
    // The code signs a device in as this user: never log this URL, redactSecrets does not mask `code`
    wire.addQueryItem(QStringLiteral("code"), digits);
    url.setQuery(wire);
    m_quickConnectAuthorizePending = true;
    QNetworkReply *reply = postEmpty(m_network, requestFor(url, true));
    attach(reply, m_generation, [this](QNetworkReply *finished) {
        m_quickConnectAuthorizePending = false;
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        // 12.4 answers 401 when Quick Connect is off: the session is ended only when it really expired
        if (status == 401) {
            verifySession();
            Q_EMIT quickConnectAuthorizeFailed(status);
            return;
        }
        bool authorized = false;
        if (status == 200 && finished->error() == QNetworkReply::NoError
            && parseBareBool(finished, &authorized) && authorized)
            Q_EMIT quickConnectAuthorized();
        else
            Q_EMIT quickConnectAuthorizeFailed(status);
    });
    return true;
}

namespace {
// Whether text holds a C0 or C1 control character, a line or paragraph separator, or a format character such as a bidirectional override, which would show the text reordered
bool hasControlCharacter(QStringView text)
{
    return std::any_of(text.begin(), text.end(), [](QChar c) {
        const char16_t u = c.unicode();
        return u < 0x20 || (u >= 0x7f && u <= 0x9f) || u == 0x2028 || u == 0x2029
               || c.category() == QChar::Other_Format;
    });
}
} // namespace

bool JellyfinClient::requestPasswordReset(const QString &username)
{
    if (m_state != State::Ready || m_deviceId.isEmpty() || m_passwordResetPending
        || username.trimmed().isEmpty() || username.size() > MaxUserNameChars
        || !transportAllowsAuthentication())
        return false;
    QNetworkRequest request = requestFor(endpoint(QStringLiteral("/Users/ForgotPassword")), false);
    request.setRawHeader("Authorization", identityAuthorization());
    m_passwordResetPending = true;
    QNetworkReply *reply =
        postJson(m_network, request, QJsonObject{{QStringLiteral("EnteredUsername"), username}});
    attach(reply, m_generation, [this](QNetworkReply *finished) {
        m_passwordResetPending = false;
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        QJsonObject result;
        if (status != 200 || finished->error() != QNetworkReply::NoError
            || !parseObject(finished, &result)) {
            Q_EMIT passwordResetStartFailed(status);
            return;
        }
        QString action = result.value(QStringLiteral("Action")).toString();
        QString pinFile = result.value(QStringLiteral("PinFile")).toString();
        // A path on the server is shown, never opened: an address in its place is no path
        if (pinFile.size() > MaxPinFileChars || hasControlCharacter(pinFile)
            || pinFile.startsWith(QLatin1String("http://"), Qt::CaseInsensitive)
            || pinFile.startsWith(QLatin1String("https://"), Qt::CaseInsensitive))
            pinFile.clear();
        if (action != QLatin1String("InNetworkRequired")
            && (action != QLatin1String("PinCode") || pinFile.isEmpty()))
            action = QStringLiteral("ContactAdmin");
        if (action != QLatin1String("PinCode")) {
            Q_EMIT passwordResetStarted(action, QString(), QDateTime());
            return;
        }
        const QDateTime expires = QDateTime::fromString(
            result.value(QStringLiteral("PinExpirationDate")).toString(), Qt::ISODateWithMs);
        Q_EMIT passwordResetStarted(action, pinFile, expires);
    });
    return true;
}

bool JellyfinClient::redeemPasswordResetPin(const QString &pin)
{
    const QString trimmed = pin.trimmed();
    if (m_state != State::Ready || m_deviceId.isEmpty() || m_passwordResetPending
        || trimmed.isEmpty() || trimmed.size() > MaxResetPinChars || hasControlCharacter(trimmed)
        || !transportAllowsAuthentication())
        return false;
    QNetworkRequest request =
        requestFor(endpoint(QStringLiteral("/Users/ForgotPassword/Pin")), false);
    request.setRawHeader("Authorization", identityAuthorization());
    m_passwordResetPending = true;
    // The PIN becomes the password: never log this body, redactSecrets does not mask `Pin`
    QNetworkReply *reply =
        postJson(m_network, request, QJsonObject{{QStringLiteral("Pin"), trimmed}});
    attach(reply, m_generation, [this](QNetworkReply *finished) {
        m_passwordResetPending = false;
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        QJsonObject result;
        if (status != 200 || finished->error() != QNetworkReply::NoError
            || !parseObject(finished, &result)) {
            Q_EMIT passwordResetPinFailed(status);
            return;
        }
        const QJsonValue success = result.value(QStringLiteral("Success"));
        if (success.isBool() && !success.toBool()) {
            Q_EMIT passwordResetPinFailed(404);
            return;
        }
        QStringList users;
        QStringList loginNames;
        for (const QJsonValue &name : result.value(QStringLiteral("UsersReset")).toArray()) {
            if (users.size() >= MaxResetUsers)
                break;
            const QString valid = validUserName(name);
            if (valid.isEmpty())
                continue;
            users.append(displayName(valid));
            loginNames.append(valid);
        }
        if (!success.isBool() || users.isEmpty()) {
            Q_EMIT passwordResetPinFailed(status);
            return;
        }
        Q_EMIT passwordResetPinRedeemed(users, loginNames);
    });
    return true;
}

bool JellyfinClient::changePassword(const QString &current, const QString &newPassword)
{
    if (m_state != State::Authenticated || m_passwordChangePending
        || !(isAdministrator() || canEditProfile()) || current.size() > MaxPasswordChars
        || newPassword.size() > MaxPasswordChars || (isAdministrator() && newPassword.isEmpty()))
        return false;
    // The own id makes the server check the current password of an administrator too, which it skips without one
    QUrl url = endpoint(QStringLiteral("/Users/Password"));
    QUrlQuery wire;
    wire.addQueryItem(QStringLiteral("userId"), m_userId);
    url.setQuery(wire);
    m_passwordChangePending = true;
    QNetworkReply *reply = postJson(m_network, requestFor(url, true),
                                    QJsonObject{{QStringLiteral("CurrentPw"), current},
                                                {QStringLiteral("NewPw"), newPassword}});
    attach(reply, m_generation,
           [this, hasPassword = !newPassword.isEmpty()](QNetworkReply *finished) {
               m_passwordChangePending = false;
               const int status =
                   finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
               // A wrong current password is a 403: a 401 is the token
               if (status == 401)
                   invalidateSession();
               if (status == 204 && finished->error() == QNetworkReply::NoError) {
                   // The server takes an empty new password as no password at all
                   m_hasPassword = hasPassword;
                   Q_EMIT passwordChanged();
               } else {
                   Q_EMIT passwordChangeFailed(status);
               }
           });
    return true;
}

bool JellyfinClient::fetchUserViews()
{
    if (m_state != State::Authenticated)
        return false;
    QUrl url = endpoint(QStringLiteral("/UserViews"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("userId"), m_userId);
    // Without it 12.4 leaves out the libraries the user hid from Home (MyMediaExcludes): they are still libraries, only the Home tiles drop them, on the client
    query.addQueryItem(QStringLiteral("includeHidden"), QStringLiteral("true"));
    url.setQuery(query);
    QNetworkReply *reply = m_network.get(requestFor(url, true));
    attach(reply, m_generation, [this](QNetworkReply *finished) {
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401) {
            invalidateSession();
            Q_EMIT requestFailed(status, QStringLiteral("Authentication expired"));
            return;
        }
        if (status != 200 || finished->error() != QNetworkReply::NoError) {
            Q_EMIT requestFailed(status, QStringLiteral("Library request failed"));
            return;
        }
        QJsonObject data;
        if (!parseObject(finished, &data) || !data.value(QStringLiteral("Items")).isArray()
            || !data.value(QStringLiteral("TotalRecordCount")).isDouble()) {
            Q_EMIT requestFailed(status, QStringLiteral("Invalid library response"));
            return;
        }
        const int total = data.value(QStringLiteral("TotalRecordCount")).toInt(-1);
        const QJsonArray items = data.value(QStringLiteral("Items")).toArray();
        if (total < items.size()) {
            Q_EMIT requestFailed(status, QStringLiteral("Invalid library pagination"));
            return;
        }
        Q_EMIT userViewsReady(items, total);
    });
    return true;
}

bool JellyfinClient::requestPlaybackInfo(const QString &itemId, qint64 startTimeTicks,
                                         const QJsonObject &deviceProfile,
                                         qint64 maxStreamingBitrate, const StreamChoice &streams)
{
    if (m_state != State::Authenticated || !isValidJellyfinId(itemId) || startTimeTicks < 0
        || maxStreamingBitrate <= 0 || deviceProfile.isEmpty())
        return false;
    if ((!streams.mediaSourceId.isEmpty() && !isValidJellyfinId(streams.mediaSourceId))
        || (streams.audioStreamIndex && *streams.audioStreamIndex < 0)
        || (streams.subtitleStreamIndex && *streams.subtitleStreamIndex < -1))
        return false;
    cancelPlaybackInfo();
    const quint64 serial = m_playbackSerial;
    QJsonObject body{{QStringLiteral("UserId"), m_userId},
                     {QStringLiteral("StartTimeTicks"), startTimeTicks},
                     {QStringLiteral("MaxStreamingBitrate"), maxStreamingBitrate},
                     {QStringLiteral("DeviceProfile"), deviceProfile}};
    if (!streams.mediaSourceId.isEmpty())
        body.insert(QStringLiteral("MediaSourceId"), streams.mediaSourceId);
    if (streams.audioStreamIndex)
        body.insert(QStringLiteral("AudioStreamIndex"), *streams.audioStreamIndex);
    if (streams.subtitleStreamIndex)
        body.insert(QStringLiteral("SubtitleStreamIndex"), *streams.subtitleStreamIndex);
    QNetworkRequest request = requestFor(
        endpoint(QStringLiteral("/Items/") + itemId + QStringLiteral("/PlaybackInfo")), true);
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    QNetworkReply *reply =
        m_network.post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
    m_playbackReply = reply;
    const QString wanted = streams.mediaSourceId;
    // On Jellyfin 12.4 the version in progress is listed first, and the resume point is its own
    const bool resume = startTimeTicks > 0 && wanted.isEmpty();
    attach(reply, m_generation, [this, serial, itemId, wanted, resume](QNetworkReply *finished) {
        if (serial != m_playbackSerial)
            return;
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401) {
            invalidateSession();
            Q_EMIT playbackInfoFailed(itemId, status, QStringLiteral("Authentication expired"));
            return;
        }
        if (status != 200 || finished->error() != QNetworkReply::NoError) {
            Q_EMIT playbackInfoFailed(itemId, status, QStringLiteral("Playback request failed"));
            return;
        }
        QJsonObject data;
        if (!parseObject(finished, &data)) {
            Q_EMIT playbackInfoFailed(itemId, status, QStringLiteral("Invalid playback response"));
            return;
        }
        const SourceSelection selection =
            selectPlaybackSource(data, itemId, m_base, m_token, wanted, resume);
        if (!selection.source) {
            Q_EMIT playbackInfoFailed(itemId, status, selection.failure);
            return;
        }
        Q_EMIT playbackInfoReady(*selection.source);
    });
    return true;
}

bool JellyfinClient::fetchMediaSegments(const QString &itemId)
{
    if (m_state != State::Authenticated || !isValidJellyfinId(itemId))
        return false;
    const quint64 serial = ++m_segmentsSerial;
    QUrl url = endpoint(QStringLiteral("/MediaSegments/") + itemId);
    QUrlQuery query;
    // One parameter per type: 12.4 answers 400 to the comma-joined list (live, 2026-11-19)
    for (const char *type : {"Intro", "Recap", "Outro"})
        query.addQueryItem(QStringLiteral("includeSegmentTypes"), QString::fromLatin1(type));
    url.setQuery(query);
    QNetworkReply *reply = m_network.get(requestFor(url, true));
    attach(reply, m_generation, [this, itemId, serial](QNetworkReply *finished) {
        if (serial != m_segmentsSerial)
            return;
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401) {
            invalidateSession();
            return;
        }
        if (status != 200 || finished->error() != QNetworkReply::NoError)
            return; // Older servers without MediaSegments simply offer no Skip button.
        QJsonObject root;
        if (!parseObject(finished, &root))
            return;
        const QJsonArray raw = root.value(QStringLiteral("Items")).toArray();
        QJsonArray safe;
        for (const QJsonValue &entry : raw) {
            if (safe.size() == 100)
                break;
            const QJsonObject item = entry.toObject();
            const QString type = item.value(QStringLiteral("Type")).toString();
            if (type != QLatin1String("Intro") && type != QLatin1String("Recap")
                && type != QLatin1String("Outro"))
                continue;
            const qint64 start = item.value(QStringLiteral("StartTicks")).toVariant().toLongLong();
            const qint64 end = item.value(QStringLiteral("EndTicks")).toVariant().toLongLong();
            if (start < 0 || end <= start || end > 24LL * 60 * 60 * 10'000'000)
                continue;
            safe.append(QJsonObject{{QStringLiteral("type"), type},
                                    {QStringLiteral("start"), start},
                                    {QStringLiteral("end"), end}});
        }
        Q_EMIT mediaSegmentsReady(itemId, safe);
    });
    return true;
}

namespace {
// The API must never use the access token on an untrusted or redirected URL.
// Subtitle URLs are supplied solely by MediaSourceSelection after it has
// stripped token query parameters and validated the relative route.
bool allowedPlayerFile(const QUrl &base, const QUrl &url)
{
    QString prefix = base.path();
    while (prefix.endsWith(QLatin1Char('/')))
        prefix.chop(1);
    prefix += QStringLiteral("/Videos/");
    return url.isValid() && url.scheme() == base.scheme()
           && url.host().compare(base.host(), Qt::CaseInsensitive) == 0 && url.port() == base.port()
           && url.userInfo().isEmpty() && !url.hasQuery() && !url.hasFragment()
           && url.path().startsWith(prefix) && !url.path().contains(QStringLiteral("/../"));
}
} // namespace

bool JellyfinClient::downloadExternalSubtitle(const QUrl &url, bool extracted)
{
    if (m_state != State::Authenticated || !allowedPlayerFile(m_base, url)
        || !url.path().contains(QStringLiteral("/Subtitles/")))
        return false;
    const quint64 serial = ++m_subtitleSerial;
    if (m_subtitleReply)
        m_subtitleReply->abort();
    QNetworkRequest request = requestFor(url, true);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::ManualRedirectPolicy);
    if (extracted)
        request.setTransferTimeout(5 * 60 * 1000);
    QNetworkReply *reply = m_network.get(request);
    m_subtitleReply = reply;
    // The transfer timeout counts only silence: a server trickling bytes meets the total
    QTimer::singleShot(extracted ? 6 * 60 * 1000 : 60 * 1000, reply, [reply] { reply->abort(); });
    attach(reply, m_generation, [this, url, serial](QNetworkReply *finished) {
        if (serial != m_subtitleSerial)
            return;
        m_subtitleReply.clear();
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401) {
            invalidateSession();
            return;
        }
        if (status != 200 || finished->error() != QNetworkReply::NoError
            || finished->bytesAvailable() > 1024 * 1024) {
            Q_EMIT externalSubtitleFailed(url);
            return;
        }
        const QByteArray bytes = finished->read(1024 * 1024 + 1);
        if (bytes.isEmpty() || bytes.size() > 1024 * 1024 || bytes.contains('\0')) {
            Q_EMIT externalSubtitleFailed(url);
            return;
        }
        Q_EMIT externalSubtitleDownloaded(url, bytes);
    });
    return true;
}

void JellyfinClient::cancelExternalSubtitle()
{
    ++m_subtitleSerial;
    if (m_subtitleReply)
        m_subtitleReply->abort();
}

bool JellyfinClient::downloadAttachment(const QUrl &url)
{
    if (m_state != State::Authenticated || !allowedPlayerFile(m_base, url)
        || !url.path().contains(QStringLiteral("/Attachments/")))
        return false;
    const quint64 serial = ++m_attachmentSerial;
    if (m_attachmentReply)
        m_attachmentReply->abort();
    QNetworkReply *reply = m_network.get(requestFor(url, true));
    m_attachmentReply = reply;
    // The total time bounds a server trickling bytes
    QTimer::singleShot(60 * 1000, reply, [reply] { reply->abort(); });
    attach(
        reply, m_generation,
        [this, url, serial](QNetworkReply *finished) {
            if (serial != m_attachmentSerial)
                return;
            m_attachmentReply.clear();
            const int status =
                finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (status == 401) {
                invalidateSession();
                return;
            }
            if (status != 200 || finished->error() != QNetworkReply::NoError
                || finished->bytesAvailable() > MaxAttachmentBytes) {
                Q_EMIT attachmentFailed(url);
                return;
            }
            const QByteArray bytes = finished->read(MaxAttachmentBytes + 1);
            if (bytes.isEmpty() || bytes.size() > MaxAttachmentBytes) {
                Q_EMIT attachmentFailed(url);
                return;
            }
            Q_EMIT attachmentDownloaded(url, bytes);
        },
        MaxAttachmentBytes);
    return true;
}

void JellyfinClient::cancelAttachment()
{
    ++m_attachmentSerial;
    if (m_attachmentReply)
        m_attachmentReply->abort();
}

bool JellyfinClient::fetchPlaybackItem(const QString &itemId)
{
    if (m_state != State::Authenticated || !isValidJellyfinId(itemId))
        return false;
    const quint64 serial = ++m_playbackItemSerial;
    QUrl url = endpoint(QStringLiteral("/Items/") + itemId);
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("userId"), m_userId);
    query.addQueryItem(QStringLiteral("fields"), QStringLiteral("Trickplay,Chapters"));
    url.setQuery(query);
    QNetworkReply *reply = m_network.get(requestFor(url, true));
    attach(reply, m_generation, [this, itemId, serial](QNetworkReply *finished) {
        if (serial != m_playbackItemSerial)
            return;
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401) {
            invalidateSession();
            return;
        }
        QJsonObject item;
        if (status == 200 && finished->error() == QNetworkReply::NoError
            && parseObject(finished, &item))
            Q_EMIT playbackItemReady(itemId, item);
    });
    return true;
}

bool JellyfinClient::fetchEndpointInfo()
{
    if (m_state != State::Authenticated)
        return false;
    const quint64 serial = ++m_endpointSerial;
    if (m_endpointReply)
        m_endpointReply->abort();
    QNetworkRequest request = requestFor(endpoint(QStringLiteral("/System/Endpoint")), true);
    request.setTransferTimeout(m_bandwidthStepTimeoutMs);
    QNetworkReply *reply = m_network.get(request);
    m_endpointReply = reply;
    attach(reply, m_generation, [this, serial](QNetworkReply *finished) {
        if (serial != m_endpointSerial)
            return;
        m_endpointReply.clear();
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401) {
            invalidateSession();
            return;
        }
        QJsonObject root;
        if (status != 200 || finished->error() != QNetworkReply::NoError
            || !parseObject(finished, &root)) {
            Q_EMIT endpointInfoFailed();
            return;
        }
        const QJsonValue local = root.value(QStringLiteral("IsLocal"));
        const QJsonValue inNetwork = root.value(QStringLiteral("IsInNetwork"));
        if (!local.isBool() || !inNetwork.isBool()) {
            Q_EMIT endpointInfoFailed();
            return;
        }
        Q_EMIT endpointInfoReady(local.toBool(), inNetwork.toBool());
    });
    return true;
}

bool JellyfinClient::measureDownload(int bytes)
{
    if (m_state != State::Authenticated || bytes < 1 || bytes > MaxBitrateTestBytes)
        return false;
    const quint64 serial = ++m_measureSerial;
    if (m_measureReply)
        m_measureReply->abort();
    QUrl url = endpoint(QStringLiteral("/Playback/BitrateTest"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("size"), QString::number(bytes));
    url.setQuery(query);
    QNetworkReply *reply = m_network.get(requestFor(url, true));
    m_measureReply = reply;
    // The body is counted and dropped as it arrives: it is never held whole, nor parsed
    reply->setReadBufferSize(64 * 1024);
    // The server answers from a pooled buffer, which can be longer than the size asked but never twice it
    const qint64 most = 2 * qint64(bytes) + 64 * 1024;
    const auto received = std::make_shared<qint64>(0);
    const auto clock = std::make_shared<QElapsedTimer>();
    const auto drain = [reply, received, most] {
        char chunk[16 * 1024];
        qint64 read = 0;
        while ((read = reply->read(chunk, sizeof chunk)) > 0)
            *received += read;
        if (*received > most)
            reply->abort();
    };
    // The time counts from the headers: what the server took to answer is not the connection's
    connect(reply, &QNetworkReply::metaDataChanged, reply, [clock] {
        if (!clock->isValid())
            clock->start();
    });
    connect(reply, &QIODevice::readyRead, reply, drain);
    const auto timedOut = std::make_shared<bool>(false);
    m_measureTimedOut = timedOut;
    QTimer::singleShot(m_bandwidthStepTimeoutMs, reply, [reply, timedOut] {
        *timedOut = true;
        reply->abort();
    });
    attach(
        reply, m_generation,
        [this, serial, bytes, received, clock, most, drain, timedOut](QNetworkReply *finished) {
            if (serial != m_measureSerial)
                return;
            m_measureReply.clear();
            const int status =
                finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (status == 401) {
                invalidateSession();
                return;
            }
            // A connection too slow to finish in time is measured by what arrived, once it ran long enough to tell
            if (*timedOut && status == 200 && clock->isValid() && *received > 0
                && *received < bytes) {
                if (clock->elapsed() >= MinCutMeasureMs)
                    Q_EMIT downloadMeasured(*received, clock->elapsed());
                else
                    Q_EMIT downloadMeasureFailed();
                return;
            }
            if (status == 200 && finished->error() == QNetworkReply::NoError)
                drain();
            if (status != 200 || finished->error() != QNetworkReply::NoError || !clock->isValid()
                || *received < bytes || *received > most) {
                Q_EMIT downloadMeasureFailed();
                return;
            }
            Q_EMIT downloadMeasured(*received, clock->elapsed());
        },
        most);
    return true;
}

bool JellyfinClient::cutBandwidthStep()
{
    if (!m_measureReply || !m_measureReply->isRunning() || !m_measureTimedOut)
        return false;
    *m_measureTimedOut = true;
    m_measureReply->abort();
    return true;
}

void JellyfinClient::cancelBandwidthTest()
{
    ++m_endpointSerial;
    ++m_measureSerial;
    if (m_endpointReply)
        m_endpointReply->abort();
    if (m_measureReply)
        m_measureReply->abort();
}

bool JellyfinClient::fetchTrickplayTile(const QString &itemId, const QString &mediaSourceId,
                                        int width, int tileIndex)
{
    if (m_state != State::Authenticated || !isValidJellyfinId(itemId)
        || !isValidJellyfinId(mediaSourceId) || width < 16 || width > 640 || tileIndex < 0
        || tileIndex > 100'000)
        return false;
    const quint64 serial = ++m_trickplayTileSerial;
    if (m_trickplayTileReply)
        m_trickplayTileReply->abort();
    QUrl url = endpoint(QStringLiteral("/Videos/") + itemId + QStringLiteral("/Trickplay/")
                        + QString::number(width) + QLatin1Char('/') + QString::number(tileIndex)
                        + QStringLiteral(".jpg"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("mediaSourceId"), mediaSourceId);
    url.setQuery(query);
    QNetworkRequest request = requestFor(url, true);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::ManualRedirectPolicy);
    QNetworkReply *reply = m_network.get(request);
    m_trickplayTileReply = reply;
    attach(
        reply, m_generation,
        [this, itemId, width, tileIndex, serial](QNetworkReply *finished) {
            if (serial != m_trickplayTileSerial)
                return;
            m_trickplayTileReply.clear();
            const int status =
                finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (status == 401) {
                invalidateSession();
                return;
            }
            if (status != 200 || finished->error() != QNetworkReply::NoError
                || finished->bytesAvailable() > MaxTrickplayTileBytes) {
                Q_EMIT trickplayTileFailed(itemId, width, tileIndex);
                return;
            }
            const QByteArray bytes = finished->read(MaxTrickplayTileBytes + 1);
            if (bytes.size() > 4 && bytes.size() <= MaxTrickplayTileBytes
                && bytes.startsWith(QByteArray::fromHex("ffd8")))
                Q_EMIT trickplayTileReady(itemId, width, tileIndex, bytes);
            else
                Q_EMIT trickplayTileFailed(itemId, width, tileIndex);
        },
        MaxTrickplayTileBytes);
    return true;
}

namespace {
QString reportRoute(PlaybackReport::Kind kind)
{
    switch (kind) {
    case PlaybackReport::Kind::Start:
        return QStringLiteral("/Sessions/Playing");
    case PlaybackReport::Kind::Progress:
        return QStringLiteral("/Sessions/Playing/Progress");
    case PlaybackReport::Kind::Stopped:
        break;
    }
    return QStringLiteral("/Sessions/Playing/Stopped");
}

// Only a Stopped is retried, once, after m_reportRetryDelay (2 s), on these statuses (0 is no HTTP answer at all). A Start is never retried: a second one counts as a second play
bool retryableStatus(int status)
{
    return status == 0 || status == 502 || status == 503 || status == 504;
}
} // namespace

bool JellyfinClient::reportPlayback(const PlaybackReport &report)
{
    const std::optional<QJsonObject> body = playbackReportBody(report);
    if (m_state != State::Authenticated || !body)
        return false;
    // The first queued report is in flight, or waiting for its retry: only the ones behind it may be coalesced
    const qsizetype waiting = (m_reportBusy || m_reportRetryTimer.isActive()) ? 1 : 0;
    if (report.kind == PlaybackReport::Kind::Stopped) {
        for (qsizetype i = m_reportQueue.size() - 1; i >= waiting; --i) {
            if (m_reportQueue.at(i).report.kind == PlaybackReport::Kind::Progress)
                m_reportQueue.removeAt(i);
        }
    } else if (report.kind == PlaybackReport::Kind::Progress && m_reportQueue.size() > waiting
               && m_reportQueue.constLast().report.kind == PlaybackReport::Kind::Progress) {
        m_reportQueue.removeLast();
    }
    m_reportQueue.append({report, QJsonDocument(*body).toJson(QJsonDocument::Compact), 0});
    sendNextPlaybackReport();
    return true;
}

bool JellyfinClient::hasPendingPlaybackReports() const
{
    return !m_reportQueue.isEmpty();
}

void JellyfinClient::setPlaybackReportRetryDelay(std::chrono::milliseconds delay)
{
    m_reportRetryDelay = delay;
}

void JellyfinClient::sendNextPlaybackReport()
{
    // One request at a time, and nothing while the first report waits for its retry
    if (m_state != State::Authenticated || m_reportQueue.isEmpty() || m_reportBusy
        || m_reportRetryTimer.isActive())
        return;
    m_reportBusy = true;
    const QueuedReport &next = m_reportQueue.constFirst();
    QNetworkRequest request = requestFor(endpoint(reportRoute(next.report.kind)), true);
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    QNetworkReply *reply = m_network.post(request, next.body);
    attach(reply, m_generation,
           [this](QNetworkReply *finished) { finishPlaybackReport(finished); });
}

void JellyfinClient::finishPlaybackReport(QNetworkReply *reply)
{
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status == 401) {
        invalidateSession(); // drops the queue
        return;
    }
    QueuedReport &current = m_reportQueue.first();
    const bool delivered =
        status >= 200 && status < 300 && reply->error() == QNetworkReply::NoError;
    if (!delivered && current.report.kind == PlaybackReport::Kind::Stopped && current.attempts == 0
        && retryableStatus(status)) {
        // The one retry of a Stopped: ordering holds, nothing else is sent meanwhile
        current.attempts = 1;
        m_reportBusy = false;
        m_reportRetryTimer.start(m_reportRetryDelay);
        return;
    }
    m_reportQueue.removeFirst();
    m_reportBusy = false;
    if (m_reportQueue.isEmpty())
        Q_EMIT playbackReportsSettled();
    else
        sendNextPlaybackReport();
}

bool JellyfinClient::reportCapabilities()
{
    if (m_state != State::Authenticated)
        return false;
    QNetworkRequest request =
        requestFor(endpoint(QStringLiteral("/Sessions/Capabilities/Full")), true);
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    QNetworkReply *reply =
        m_network.post(request, QJsonDocument(clientCapabilitiesBody(m_mediaControlAnnounced))
                                    .toJson(QJsonDocument::Compact));
    attach(reply, m_generation, [this](QNetworkReply *finished) {
        if (finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 401)
            invalidateSession();
    });
    return true;
}

void JellyfinClient::cancelPlaybackInfo()
{
    // Bumping the serial makes the handler of the aborted reply a no-op: no signal for a dropped request
    ++m_playbackSerial;
    if (m_playbackReply)
        m_playbackReply->abort();
    m_playbackReply.clear();
}

QByteArray JellyfinClient::streamAuthorization() const
{
    if (m_state != State::Authenticated)
        return {};
    return tokenAuthorization();
}

QUrl JellyfinClient::downloadUrl(const QString &itemId) const
{
    if (m_state != State::Authenticated || !isValidJellyfinId(itemId))
        return {};
    // Never `/Items/{id}/File`: that route skips the download policy, the CanDownload check and the activity log
    return endpoint(QStringLiteral("/Items/") + itemId + QStringLiteral("/Download"));
}

QUrl JellyfinClient::streamUrl(const QString &itemId, const QString &mediaSourceId) const
{
    if (m_state != State::Authenticated || !isValidJellyfinId(itemId))
        return {};
    QUrl url = endpoint(QStringLiteral("/Videos/") + itemId + QStringLiteral("/stream"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("static"), QStringLiteral("true"));
    if (isValidJellyfinId(mediaSourceId))
        query.addQueryItem(QStringLiteral("mediaSourceId"), mediaSourceId);
    url.setQuery(query);
    return url;
}

QUrl JellyfinClient::audioStreamUrl(const QString &itemId) const
{
    if (m_state != State::Authenticated || !isValidJellyfinId(itemId))
        return {};
    QUrl url = endpoint(QStringLiteral("/Audio/") + itemId + QStringLiteral("/stream"));
    url.setQuery(QStringLiteral("static=true"));
    return url;
}

bool JellyfinClient::refreshItem(const QString &itemId, RefreshMode mode, bool replaceImages,
                                 bool regenerateTrickplay)
{
    if (!isAuthenticated() || !isAdministrator() || !isValidJellyfinId(itemId))
        return false;
    const QString key = QString(itemId).remove(QLatin1Char('-')).toLower();
    if (!m_refreshItemId.isEmpty())
        return false;
    m_refreshItemId = key;

    QUrl url = endpoint(QStringLiteral("/Items/") + itemId + QStringLiteral("/Refresh"));
    const bool full = mode != RefreshMode::Scan;
    const auto flag = [](bool on) { return on ? QStringLiteral("true") : QStringLiteral("false"); };
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("metadataRefreshMode"),
                       full ? QStringLiteral("FullRefresh") : QStringLiteral("Default"));
    query.addQueryItem(QStringLiteral("imageRefreshMode"),
                       full ? QStringLiteral("FullRefresh") : QStringLiteral("Default"));
    query.addQueryItem(QStringLiteral("replaceAllMetadata"), flag(mode == RefreshMode::ReplaceAll));
    query.addQueryItem(QStringLiteral("replaceAllImages"), flag(full && replaceImages));
    query.addQueryItem(QStringLiteral("regenerateTrickplay"), flag(full && regenerateTrickplay));
    url.setQuery(query);
    const QNetworkRequest request = requestFor(url, true);
    QNetworkReply *reply = postEmpty(m_network, request);
    attach(reply, m_generation, [this, itemId](QNetworkReply *finished) {
        m_refreshItemId.clear();
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401) {
            invalidateSession();
            return;
        }
        Q_EMIT itemRefreshFinished(
            itemId, status == 204 && finished->error() == QNetworkReply::NoError, status);
    });
    return true;
}

bool JellyfinClient::createCollection(const QString &name, const QStringList &itemIds)
{
    if (!canManageCollections() || m_collectionWrites.contains(QStringLiteral("create")))
        return false;
    const QString clean = normalizedPlaylistName(name);
    if (clean.isEmpty() || !validPlaylistIds(itemIds, true))
        return false;
    m_collectionWrites.insert(QStringLiteral("create"));
    QJsonArray ids;
    for (const QString &id : itemIds)
        ids.append(id);
    const QJsonObject body{{QStringLiteral("Name"), clean}, {QStringLiteral("Ids"), ids}};
    const QNetworkRequest request = requestFor(endpoint(QStringLiteral("/Collections")), true);
    QNetworkReply *reply = postJson(m_network, request, body);
    attach(reply, m_generation, [this, clean](QNetworkReply *finished) {
        m_collectionWrites.remove(QStringLiteral("create"));
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401) {
            invalidateSession();
            return;
        }
        QJsonObject data;
        QString id;
        if (status == 200 && finished->error() == QNetworkReply::NoError
            && parseObject(finished, &data)) {
            const QString candidate = data.value(QStringLiteral("Id")).toString();
            if (isValidJellyfinId(candidate))
                id = candidate;
        }
        if (id.isEmpty())
            Q_EMIT collectionCreateFailed(status);
        else
            Q_EMIT collectionCreated(id, clean);
    });
    return true;
}

namespace {
// The write slot of a collection: adds and removes share it, so one write per collection is in flight
QString collectionWriteKey(const QString &collectionId)
{
    return QStringLiteral("collection:") + QString(collectionId).remove(QLatin1Char('-')).toLower();
}
} // namespace

bool JellyfinClient::addToCollection(const QString &collectionId, const QStringList &itemIds)
{
    if (!canManageCollections() || !isValidJellyfinId(collectionId)
        || !validPlaylistIds(itemIds, false))
        return false;
    const QString key = collectionWriteKey(collectionId);
    if (m_collectionWrites.contains(key))
        return false;
    m_collectionWrites.insert(key);
    QUrl url = endpoint(QStringLiteral("/Collections/") + collectionId + QStringLiteral("/Items"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("ids"), itemIds.join(QLatin1Char(',')));
    url.setQuery(query);
    const QNetworkRequest request = requestFor(url, true);
    QNetworkReply *reply = postEmpty(m_network, request);
    attach(reply, m_generation, [this, collectionId, itemIds, key](QNetworkReply *finished) {
        m_collectionWrites.remove(key);
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401) {
            invalidateSession();
            return;
        }
        if (status == 204 && finished->error() == QNetworkReply::NoError)
            Q_EMIT collectionItemsAdded(collectionId, itemIds);
        else
            Q_EMIT collectionItemsAddFailed(collectionId, itemIds, status);
    });
    return true;
}

bool JellyfinClient::removeFromCollection(const QString &collectionId, const QStringList &itemIds)
{
    if (!canManageCollections() || !isValidJellyfinId(collectionId)
        || !validPlaylistIds(itemIds, false))
        return false;
    const QString key = collectionWriteKey(collectionId);
    if (m_collectionWrites.contains(key))
        return false;
    m_collectionWrites.insert(key);
    QUrl url = endpoint(QStringLiteral("/Collections/") + collectionId + QStringLiteral("/Items"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("ids"), itemIds.join(QLatin1Char(',')));
    url.setQuery(query);
    const QNetworkRequest request = requestFor(url, true);
    QNetworkReply *reply = m_network.sendCustomRequest(request, QByteArrayLiteral("DELETE"));
    attach(reply, m_generation, [this, collectionId, itemIds, key](QNetworkReply *finished) {
        m_collectionWrites.remove(key);
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401) {
            invalidateSession();
            return;
        }
        if (status == 204 && finished->error() == QNetworkReply::NoError)
            Q_EMIT collectionItemsRemoved(collectionId, itemIds);
        else
            Q_EMIT collectionItemsRemoveFailed(collectionId, itemIds, status);
    });
    return true;
}

bool JellyfinClient::deleteItem(const QString &itemId)
{
    if (!isAuthenticated() || !isAdministrator() || !isValidJellyfinId(itemId)
        || !isValidJellyfinId(m_userId) || !m_deletePending.isEmpty())
        return false;
    const QString key = QString(itemId).remove(QLatin1Char('-')).toLower();
    m_deletePending = key;
    QUrl url = endpoint(QStringLiteral("/Items/") + itemId);
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("userId"), m_userId);
    query.addQueryItem(QStringLiteral("fields"), QStringLiteral("CanDelete"));
    url.setQuery(query);
    QNetworkReply *reply = m_network.get(requestFor(url, true));
    attach(reply, m_generation, [this, itemId, key](QNetworkReply *finished) {
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401) {
            m_deletePending.clear();
            invalidateSession();
            return;
        }
        QJsonObject item;
        const bool readable = status == 200 && finished->error() == QNetworkReply::NoError
                              && parseObject(finished, &item)
                              && QString(item.value(QStringLiteral("Id")).toString())
                                         .remove(QLatin1Char('-'))
                                         .toLower()
                                     == key;
        const QString type = item.value(QStringLiteral("Type")).toString();
        const bool media = type == QLatin1String("Movie") || type == QLatin1String("Episode")
                           || type == QLatin1String("Video");
        if (!readable || !media || !item.value(QStringLiteral("CanDelete")).toBool(false)) {
            m_deletePending.clear();
            Q_EMIT itemDeleteFailed(itemId, readable ? 403 : status);
            return;
        }
        const QNetworkRequest request =
            requestFor(endpoint(QStringLiteral("/Items/") + itemId), true);
        QNetworkReply *deleting = m_network.sendCustomRequest(request, QByteArrayLiteral("DELETE"));
        attach(deleting, m_generation, [this, itemId](QNetworkReply *done) {
            m_deletePending.clear();
            const int deleteStatus =
                done->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (deleteStatus == 401) {
                invalidateSession();
                return;
            }
            if (deleteStatus == 204 && done->error() == QNetworkReply::NoError)
                Q_EMIT itemDeleted(itemId);
            else
                Q_EMIT itemDeleteFailed(itemId, deleteStatus);
        });
    });
    return true;
}

bool JellyfinClient::updateItem(const QString &itemId, const QVariantMap &fields)
{
    if (!isAuthenticated() || !isAdministrator() || !isValidJellyfinId(itemId) || fields.isEmpty())
        return false;
    const QString key = QString(itemId).remove(QLatin1Char('-')).toLower();
    if (m_updatePending.contains(key))
        return false;
    QJsonObject body;
    for (auto it = fields.cbegin(); it != fields.cend(); ++it) {
        const QString name = it.key();
        if (name == QLatin1String("Name")) {
            const QString text = it.value().toString().trimmed();
            if (text.isEmpty() || text.size() > 512)
                return false;
            body.insert(name, text);
        } else if (name == QLatin1String("Overview")) {
            const QString text = it.value().toString();
            if (text.size() > 16384)
                return false;
            body.insert(name, text);
        } else if (name == QLatin1String("ProductionYear")) {
            bool ok = false;
            const int year = it.value().toInt(&ok);
            if (!ok || year < 0 || year > 9999)
                return false;
            body.insert(name, year);
        } else if (name == QLatin1String("OfficialRating")) {
            const QString text = it.value().toString().trimmed();
            if (text.size() > 64)
                return false;
            body.insert(name, text);
        } else if (name == QLatin1String("Genres")) {
            QJsonArray genres;
            const QVariantList list = it.value().toList();
            if (list.size() > 20)
                return false;
            for (const QVariant &entry : list) {
                const QString text = entry.toString().trimmed();
                if (text.isEmpty() || text.size() > 128)
                    return false;
                genres.append(text);
            }
            body.insert(name, genres);
        } else {
            return false;
        }
    }
    if (body.isEmpty())
        return false;
    m_updatePending.insert(key);
    // The server copies every field of the posted BaseItemDto onto the item, a missing one as empty (12.4 ItemUpdateController): the whole item is read back and posted with the edits merged in
    QUrl url = endpoint(QStringLiteral("/Items/") + itemId);
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("userId"), m_userId);
    url.setQuery(query);
    QNetworkReply *reading = m_network.get(requestFor(url, true));
    attach(reading, m_generation, [this, itemId, key, body](QNetworkReply *read) {
        const int readStatus = read->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (readStatus == 401) {
            m_updatePending.remove(key);
            invalidateSession();
            return;
        }
        QJsonObject item;
        const bool readable = readStatus == 200 && read->error() == QNetworkReply::NoError
                              && parseObject(read, &item)
                              && QString(item.value(QStringLiteral("Id")).toString())
                                         .remove(QLatin1Char('-'))
                                         .toLower()
                                     == key;
        if (!readable) {
            m_updatePending.remove(key);
            Q_EMIT itemUpdateFailed(itemId, readStatus);
            return;
        }
        // Left out, People keep the cast as it is; posted back, the server would write it anew
        item.remove(QStringLiteral("People"));
        for (auto it = body.constBegin(); it != body.constEnd(); ++it)
            item.insert(it.key(), it.value());
        const QNetworkRequest request =
            requestFor(endpoint(QStringLiteral("/Items/") + itemId), true);
        QNetworkReply *reply = postJson(m_network, request, item);
        attach(reply, m_generation, [this, itemId, key](QNetworkReply *finished) {
            m_updatePending.remove(key);
            const int status =
                finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (status == 401) {
                invalidateSession();
                return;
            }
            if (status == 204 && finished->error() == QNetworkReply::NoError)
                Q_EMIT itemUpdated(itemId);
            else
                Q_EMIT itemUpdateFailed(itemId, status);
        });
    });
    return true;
}

bool JellyfinClient::remoteSearch(const QString &itemId, const QString &type, const QString &name,
                                  int year, const QVariantMap &providerIds)
{
    const bool hasYear = type == QLatin1String("Movie") || type == QLatin1String("Series");
    if (!isAuthenticated() || !isAdministrator() || !isValidJellyfinId(itemId)
        || (!hasYear && type != QLatin1String("BoxSet") && type != QLatin1String("Person"))
        || (name.trimmed().isEmpty() && providerIds.isEmpty()) || name.size() > 512
        || (!providerIds.isEmpty() && !validProviderIds(providerIds)) || year < 0 || year > 9999)
        return false;
    const QString key = QString(itemId).remove(QLatin1Char('-')).toLower();
    if (m_remoteSearchPending.contains(key))
        return false;
    m_remoteSearchPending.insert(key);
    QJsonObject info;
    if (!name.trimmed().isEmpty())
        info.insert(QStringLiteral("Name"), name.trimmed());
    // A collection or a person has no year to search by
    if (hasYear && year > 0)
        info.insert(QStringLiteral("Year"), year);
    if (!providerIds.isEmpty()) {
        QJsonObject ids;
        for (auto it = providerIds.cbegin(); it != providerIds.cend(); ++it)
            ids.insert(it.key(), it.value().toString());
        info.insert(QStringLiteral("ProviderIds"), ids);
    }
    const QJsonObject body{{QStringLiteral("SearchInfo"), info},
                           {QStringLiteral("ItemId"), itemId},
                           {QStringLiteral("IncludeDisabledProviders"), false}};
    QNetworkRequest request =
        requestFor(endpoint(QStringLiteral("/Items/RemoteSearch/") + type), true);
    // The server asks the providers while the request waits: TMDB and the others can take longer than the default 15 s
    request.setTransferTimeout(30'000);
    QNetworkReply *reply = postJson(m_network, request, body);
    attach(reply, m_generation, [this, itemId, key](QNetworkReply *finished) {
        m_remoteSearchPending.remove(key);
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401) {
            invalidateSession();
            return;
        }
        // A capped read, only of a reply that ended cleanly (an aborted one has its device closed): a hostile or broken server cannot make the client buffer an unbounded body
        const bool ended = finished->error() == QNetworkReply::NoError;
        const QByteArray bytes = ended ? finished->read(MaxResponseBytes + 1) : QByteArray();
        // A server with no provider to ask can answer with no content: that is an empty search, not a failure
        if (ended && (status == 204 || (status == 200 && bytes.isEmpty()))) {
            Q_EMIT remoteSearchFinished(itemId, QVariantList{});
            return;
        }
        QJsonParseError error;
        const QJsonDocument document = QJsonDocument::fromJson(bytes, &error);
        if (status != 200 || !ended || bytes.size() > MaxResponseBytes
            || error.error != QJsonParseError::NoError || !document.isArray()) {
            qCWarning(apiLog) << "remote search failed with status" << status << finished->error();
            Q_EMIT remoteSearchFailed(itemId, status);
            return;
        }
        QVariantList results;
        for (const QJsonValue &entry : document.array()) {
            if (results.size() == 20)
                break;
            if (!entry.isObject())
                continue;
            const QJsonObject object = entry.toObject();
            const QString name = metadataEditorText(object.value(QStringLiteral("Name")), 512);
            if (name.isEmpty())
                continue;
            const QVariantMap ids =
                object.value(QStringLiteral("ProviderIds")).toObject().toVariantMap();
            if (!validProviderIds(ids))
                continue;
            int year = object.value(QStringLiteral("ProductionYear")).toInt();
            if (year < 1 || year > 9999)
                year = 0;
            // The provider's own artwork, only when it is an https URL on a known provider domain
            const QUrl imageUrl(object.value(QStringLiteral("ImageUrl")).toString());
            results.append(QVariantMap{
                {QStringLiteral("name"), name},
                {QStringLiteral("year"), year},
                {QStringLiteral("provider"),
                 metadataEditorText(object.value(QStringLiteral("SearchProviderName")), 128)},
                {QStringLiteral("providerIds"), ids},
                {QStringLiteral("imageUrl"), isProviderImageUrl(imageUrl) ? imageUrl : QUrl()}});
        }
        Q_EMIT remoteSearchFinished(itemId, results);
    });
    return true;
}

bool JellyfinClient::applyRemoteSearch(const QString &itemId, const QVariantMap &result)
{
    if (!isAuthenticated() || !isAdministrator() || !isValidJellyfinId(itemId) || result.isEmpty())
        return false;
    const QString key = QString(itemId).remove(QLatin1Char('-')).toLower();
    if (m_remoteSearchApplyPending.contains(key))
        return false;
    const QString name = result.value(QStringLiteral("name")).toString().trimmed();
    const QVariantMap ids = result.value(QStringLiteral("providerIds")).toMap();
    const int year = result.value(QStringLiteral("year")).toInt();
    if (name.isEmpty() || name.size() > 512 || !validProviderIds(ids) || year < 0 || year > 9999)
        return false;
    QJsonObject providerIds;
    for (auto it = ids.cbegin(); it != ids.cend(); ++it)
        providerIds.insert(it.key(), it.value().toString());
    QJsonObject body{{QStringLiteral("Name"), name},
                     {QStringLiteral("ProviderIds"), providerIds},
                     {QStringLiteral("SearchProviderName"),
                      result.value(QStringLiteral("provider")).toString().left(128)}};
    if (year > 0)
        body.insert(QStringLiteral("ProductionYear"), year);
    QUrl url = endpoint(QStringLiteral("/Items/RemoteSearch/Apply/") + itemId);
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("replaceAllImages"), QStringLiteral("false"));
    url.setQuery(query);
    m_remoteSearchApplyPending.insert(key);
    const QNetworkRequest request = requestFor(url, true);
    QNetworkReply *reply = postJson(m_network, request, body);
    attach(reply, m_generation, [this, itemId, key](QNetworkReply *finished) {
        m_remoteSearchApplyPending.remove(key);
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401) {
            invalidateSession();
            return;
        }
        if (status == 204 && finished->error() == QNetworkReply::NoError)
            Q_EMIT remoteSearchApplied(itemId);
        else {
            qCWarning(apiLog) << "remote search apply failed with status" << status
                              << finished->error();
            Q_EMIT remoteSearchApplyFailed(itemId, status);
        }
    });
    return true;
}

bool JellyfinClient::fetchMetadataEditor(const QString &itemId)
{
    if (!isAuthenticated() || !isAdministrator() || !isValidJellyfinId(itemId))
        return false;
    const QString key = normalizedItemId(itemId);
    if (m_metadataEditorPending.contains(key))
        return false;
    m_metadataEditorPending.insert(key);
    QNetworkReply *reply = m_network.get(requestFor(
        endpoint(QStringLiteral("/Items/") + itemId + QStringLiteral("/MetadataEditor")), true));
    attach(reply, m_generation, [this, itemId, key](QNetworkReply *finished) {
        m_metadataEditorPending.remove(key);
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401) {
            invalidateSession();
            return;
        }
        QJsonObject info;
        if (status != 200 || finished->error() != QNetworkReply::NoError
            || !parseObject(finished, &info)) {
            Q_EMIT metadataEditorFailed(itemId, status);
            return;
        }
        QStringList ratings;
        QVariantList providers;
        parseMetadataEditor(info, &ratings, &providers);
        Q_EMIT metadataEditorReady(itemId, ratings, providers);
    });
    return true;
}

bool JellyfinClient::splitVersions(const QString &itemId)
{
    if (!isAuthenticated() || !isAdministrator() || !isValidJellyfinId(itemId)
        || !m_versionWritePending.isEmpty())
        return false;
    m_versionWritePending = normalizedItemId(itemId);
    QNetworkReply *reply = m_network.deleteResource(requestFor(
        endpoint(QStringLiteral("/Videos/") + itemId + QStringLiteral("/AlternateSources")), true));
    attach(reply, m_generation, [this, itemId](QNetworkReply *finished) {
        m_versionWritePending.clear();
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401) {
            invalidateSession();
            return;
        }
        if (status == 204 && finished->error() == QNetworkReply::NoError)
            Q_EMIT versionsSplit(itemId);
        else
            Q_EMIT versionsSplitFailed(itemId, status);
    });
    return true;
}

bool JellyfinClient::mergeVersions(const QStringList &itemIds)
{
    if (!isAuthenticated() || !isAdministrator() || itemIds.size() < 2
        || itemIds.size() > MaxMergeVersions || !m_versionWritePending.isEmpty())
        return false;
    QSet<QString> keys;
    for (const QString &id : itemIds) {
        if (!isValidJellyfinId(id))
            return false;
        keys.insert(normalizedItemId(id));
    }
    if (keys.size() != itemIds.size())
        return false;
    QUrl url = endpoint(QStringLiteral("/Videos/MergeVersions"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("ids"), itemIds.join(QLatin1Char(',')));
    url.setQuery(query);
    m_versionWritePending = normalizedItemId(itemIds.constFirst());
    QNetworkReply *reply = postEmpty(m_network, requestFor(url, true));
    attach(reply, m_generation, [this, itemIds](QNetworkReply *finished) {
        m_versionWritePending.clear();
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401) {
            invalidateSession();
            return;
        }
        if (status == 204 && finished->error() == QNetworkReply::NoError)
            Q_EMIT versionsMerged(itemIds);
        else
            Q_EMIT versionsMergeFailed(itemIds, status);
    });
    return true;
}

bool JellyfinClient::uploadImage(const QString &itemId, const QString &imageType, int index,
                                 const QUrl &fileUrl)
{
    if (!isAuthenticated() || !isAdministrator() || !isValidJellyfinId(itemId)
        || !validImageTarget(imageType, index, true))
        return false;
    const QString key = QString(itemId).remove(QLatin1Char('-')).toLower() + QLatin1Char('|')
                        + imageType + QLatin1Char('|') + QString::number(index);
    if (m_imagePending.contains(key)
        || imageWriteInFlight(m_imagePending, normalizedItemId(itemId), imageType))
        return false;
    QByteArray data;
    QString mime;
    if (!readImageUpload(fileUrl, &data, &mime))
        return false;
    QUrl url =
        endpoint(QStringLiteral("/Items/") + itemId + QStringLiteral("/Images/") + imageType);
    if (index >= 0)
        url.setPath(url.path() + QLatin1Char('/') + QString::number(index));
    QNetworkRequest request = requestFor(url, true);
    request.setHeader(QNetworkRequest::ContentTypeHeader, mime);
    m_imagePending.insert(key);
    QNetworkReply *reply = m_network.post(request, data);
    attach(reply, m_generation, [this, itemId, imageType, index, key](QNetworkReply *finished) {
        m_imagePending.remove(key);
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401) {
            invalidateSession();
            return;
        }
        if (status == 204 && finished->error() == QNetworkReply::NoError)
            Q_EMIT itemImageUpdated(itemId, imageType, index);
        else
            Q_EMIT itemImageUpdateFailed(itemId, imageType, index, status);
    });
    return true;
}

bool JellyfinClient::uploadUserImage(const QUrl &fileUrl)
{
    if (m_state != State::Authenticated || m_userImagePending
        || !(isAdministrator() || canEditProfile()))
        return false;
    QByteArray data;
    QString mime;
    if (!readImageUpload(fileUrl, &data, &mime))
        return false;
    QNetworkRequest request = requestFor(userImageEndpoint(), true);
    request.setHeader(QNetworkRequest::ContentTypeHeader, mime);
    m_userImagePending = true;
    QNetworkReply *reply = m_network.post(request, data);
    attach(reply, m_generation,
           [this](QNetworkReply *finished) { finishUserImageWrite(finished); });
    return true;
}

bool JellyfinClient::deleteUserImage()
{
    if (m_state != State::Authenticated || m_userImagePending
        || !(isAdministrator() || canEditProfile()))
        return false;
    m_userImagePending = true;
    QNetworkReply *reply = m_network.sendCustomRequest(requestFor(userImageEndpoint(), true),
                                                       QByteArrayLiteral("DELETE"));
    attach(reply, m_generation,
           [this](QNetworkReply *finished) { finishUserImageWrite(finished); });
    return true;
}

QUrl JellyfinClient::userImageEndpoint() const
{
    QUrl url = endpoint(QStringLiteral("/UserImage"));
    QUrlQuery wire;
    wire.addQueryItem(QStringLiteral("userId"), m_userId);
    url.setQuery(wire);
    return url;
}

void JellyfinClient::finishUserImageWrite(QNetworkReply *finished)
{
    m_userImagePending = false;
    const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status == 401)
        invalidateSession();
    if (status != 204 || finished->error() != QNetworkReply::NoError) {
        Q_EMIT userImageChangeFailed(status);
        return;
    }
    // The new tag comes with the user: a re-check already on its way may have left before the write, so it runs once more after it
    if (!verifySession())
        m_reverifyRequested = true;
    Q_EMIT userImageChanged();
}

bool JellyfinClient::deleteImage(const QString &itemId, const QString &imageType, int index)
{
    if (!isAuthenticated() || !isAdministrator() || !isValidJellyfinId(itemId)
        || !validImageTarget(imageType, index))
        return false;
    const QString key = QString(itemId).remove(QLatin1Char('-')).toLower() + QLatin1Char('|')
                        + imageType + QLatin1Char('|') + QString::number(index);
    if (m_imagePending.contains(key)
        || imageWriteInFlight(m_imagePending, normalizedItemId(itemId), imageType))
        return false;
    QUrl url =
        endpoint(QStringLiteral("/Items/") + itemId + QStringLiteral("/Images/") + imageType);
    if (index >= 0)
        url.setPath(url.path() + QLatin1Char('/') + QString::number(index));
    m_imagePending.insert(key);
    const QNetworkRequest request = requestFor(url, true);
    QNetworkReply *reply = m_network.sendCustomRequest(request, QByteArrayLiteral("DELETE"));
    attach(reply, m_generation, [this, itemId, imageType, index, key](QNetworkReply *finished) {
        m_imagePending.remove(key);
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401) {
            invalidateSession();
            return;
        }
        if (status == 204 && finished->error() == QNetworkReply::NoError)
            Q_EMIT itemImageUpdated(itemId, imageType, index);
        else
            Q_EMIT itemImageUpdateFailed(itemId, imageType, index, status);
    });
    return true;
}

bool JellyfinClient::moveImage(const QString &itemId, const QString &imageType, int index,
                               int newIndex)
{
    if (!isAuthenticated() || !isAdministrator() || !isValidJellyfinId(itemId)
        || !imageTypeHasIndex(imageType) || !validImageTarget(imageType, index)
        || !validImageTarget(imageType, newIndex) || index == newIndex)
        return false;
    const QString prefix =
        normalizedItemId(itemId) + QLatin1Char('|') + imageType + QLatin1Char('|');
    if (imageWriteInFlight(m_imagePending, normalizedItemId(itemId), imageType))
        return false;
    QUrl url = endpoint(QStringLiteral("/Items/") + itemId + QStringLiteral("/Images/") + imageType
                        + QLatin1Char('/') + QString::number(index) + QStringLiteral("/Index"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("newIndex"), QString::number(newIndex));
    url.setQuery(query);
    const QString key = prefix + QString::number(index);
    m_imagePending.insert(key);
    QNetworkReply *reply = postEmpty(m_network, requestFor(url, true));
    attach(reply, m_generation,
           [this, itemId, imageType, index, newIndex, key](QNetworkReply *finished) {
               m_imagePending.remove(key);
               const int status =
                   finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
               if (status == 401) {
                   invalidateSession();
                   return;
               }
               if (status == 204 && finished->error() == QNetworkReply::NoError)
                   Q_EMIT itemImageUpdated(itemId, imageType, newIndex);
               else
                   Q_EMIT itemImageUpdateFailed(itemId, imageType, index, status);
           });
    return true;
}

bool JellyfinClient::fetchItemImages(const QString &itemId, int channel)
{
    if (m_state != State::Authenticated || !isAdministrator() || !isValidJellyfinId(itemId))
        return false;
    const QString key = listingKey(itemImagesFamily, channel);
    const quint64 serial = supersedeListing(key);
    const QUrl url = endpoint(QStringLiteral("/Items/") + itemId + QStringLiteral("/Images"));
    QNetworkReply *reply = m_network.get(requestFor(url, true));
    m_listingReplies.insert(key, reply);
    attach(reply, m_generation, [this, key, itemId, channel, serial](QNetworkReply *finished) {
        if (listingSuperseded(key, serial))
            return;
        QJsonArray entries;
        if (!listingArray(finished, itemImagesFamily, channel, &entries))
            return;
        QVariantList images;
        for (const QJsonValue &entry : entries) {
            if (images.size() >= MaxItemImages)
                break;
            QVariantMap image;
            if (entry.isObject() && itemImageEntry(entry.toObject(), &image))
                images.append(image);
        }
        Q_EMIT itemImagesReady(itemId, images, channel);
    });
    return true;
}

bool JellyfinClient::fetchRemoteImageProviders(const QString &itemId, int channel)
{
    if (m_state != State::Authenticated || !isValidJellyfinId(itemId))
        return false;
    const QString key = listingKey(remoteImageProvidersFamily, channel);
    const quint64 serial = supersedeListing(key);
    const QUrl url =
        endpoint(QStringLiteral("/Items/") + itemId + QStringLiteral("/RemoteImages/Providers"));
    QNetworkReply *reply = m_network.get(requestFor(url, true));
    m_listingReplies.insert(key, reply);
    attach(reply, m_generation, [this, key, itemId, channel, serial](QNetworkReply *finished) {
        if (listingSuperseded(key, serial))
            return;
        QJsonArray entries;
        if (!listingArray(finished, remoteImageProvidersFamily, channel, &entries))
            return;
        QVariantList providers;
        for (const QJsonValue &entry : entries) {
            if (providers.size() >= MaxRemoteImageProviders)
                break;
            const QJsonObject object = entry.toObject();
            const QString name = remoteImageProviderName(object.value(QStringLiteral("Name")));
            if (name.isEmpty())
                continue;
            QStringList supported;
            const QJsonArray types = object.value(QStringLiteral("SupportedImages")).toArray();
            for (const QJsonValue &type : types) {
                const QString token = type.toString();
                if (isValidImageTypeToken(token) && !supported.contains(token))
                    supported.append(token);
            }
            providers.append(QVariantMap{{QStringLiteral("name"), name},
                                         {QStringLiteral("supportedImages"), supported}});
        }
        Q_EMIT remoteImageProvidersReady(itemId, providers, channel);
    });
    return true;
}

bool JellyfinClient::fetchRemoteImages(const QString &itemId, const QString &type, int startIndex,
                                       int limit, const QString &providerName, bool allLanguages,
                                       int channel)
{
    if (m_state != State::Authenticated || !isValidJellyfinId(itemId)
        || !isValidImageTypeToken(type) || startIndex < 0 || limit <= 0
        || providerName.size() > MaxRemoteImageNameChars)
        return false;
    const QString key = listingKey(remoteImagesFamily, channel);
    const quint64 serial = supersedeListing(key);
    QUrl url = endpoint(QStringLiteral("/Items/") + itemId + QStringLiteral("/RemoteImages"));
    QString query = QStringLiteral("type=") + type;
    query += QStringLiteral("&startIndex=") + QString::number(startIndex);
    query += QStringLiteral("&limit=") + QString::number(qMin(limit, MaxRemoteImagesPerPage));
    query += QStringLiteral("&includeAllLanguages=");
    query += allLanguages ? QStringLiteral("true") : QStringLiteral("false");
    if (!providerName.isEmpty())
        query += QStringLiteral("&providerName=") + encodedQueryValue(providerName);
    url.setQuery(query, QUrl::StrictMode);
    QNetworkRequest request = requestFor(url, true);
    // The server asks the providers while the request waits: slower than the default 15 s
    request.setTransferTimeout(30'000);
    QNetworkReply *reply = m_network.get(request);
    m_listingReplies.insert(key, reply);
    attach(reply, m_generation,
           [this, key, itemId, type, startIndex, channel, serial](QNetworkReply *finished) {
               if (listingSuperseded(key, serial))
                   return;
               QJsonObject data;
               if (!listingObject(finished, remoteImagesFamily, channel, &data))
                   return;
               const int status =
                   finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
               const QJsonValue images = data.value(QStringLiteral("Images"));
               const QJsonValue count = data.value(QStringLiteral("TotalRecordCount"));
               if (!images.isArray() || !count.isDouble()) {
                   Q_EMIT listingFailed(remoteImagesFamily, status,
                                        QStringLiteral("Invalid listing response"), channel);
                   return;
               }
               const int total = count.toInt(-1);
               if (total < images.toArray().size()) {
                   Q_EMIT listingFailed(remoteImagesFamily, status,
                                        QStringLiteral("Invalid listing pagination"), channel);
                   return;
               }
               const QString item = normalizedItemId(itemId);
               QVariantList offered;
               for (const QJsonValue &image : images.toArray()) {
                   if (offered.size() >= MaxRemoteImagesPerPage)
                       break;
                   QString fullUrl;
                   QVariantMap entry;
                   if (!image.isObject() || !remoteImageEntry(image.toObject(), &fullUrl, &entry))
                       continue;
                   const quint32 offerId = ++m_lastRemoteImageOffer;
                   m_remoteImageOffers.insert(offerId, {item, type, fullUrl});
                   entry.insert(QStringLiteral("offerId"), offerId);
                   offered.append(entry);
               }
               while (m_remoteImageOffers.size() > MaxRemoteImageOffers)
                   m_remoteImageOffers.erase(m_remoteImageOffers.begin());
               QStringList providers;
               for (const QJsonValue &value : data.value(QStringLiteral("Providers")).toArray()) {
                   const QString name = remoteImageProviderName(value);
                   if (!name.isEmpty() && providers.size() < MaxRemoteImageProviders)
                       providers.append(name);
               }
               Q_EMIT remoteImagesReady(itemId, type, startIndex, offered, total, providers,
                                        channel);
           });
    return true;
}

bool JellyfinClient::downloadRemoteImage(const QString &itemId, const QString &type,
                                         quint32 offerId)
{
    if (!isAuthenticated() || !isAdministrator() || !isValidJellyfinId(itemId)
        || !isEditableImageType(type))
        return false;
    const QString item = normalizedItemId(itemId);
    const auto offer = m_remoteImageOffers.constFind(offerId);
    if (offer == m_remoteImageOffers.constEnd() || offer->itemId != item || offer->type != type)
        return false;
    const QString key = item + QLatin1Char('|') + type + QStringLiteral("|-1");
    if (m_imagePending.contains(key) || imageWriteInFlight(m_imagePending, item, type))
        return false;
    QUrl url =
        endpoint(QStringLiteral("/Items/") + itemId + QStringLiteral("/RemoteImages/Download"));
    // The offer's URL goes out percent-encoded in full: QUrlQuery would leave its '&' and '+' ambiguous
    const QString query = QStringLiteral("type=") + type + QStringLiteral("&imageUrl=");
    url.setQuery(query + encodedQueryValue(offer->url), QUrl::StrictMode);
    QNetworkRequest request = requestFor(url, true);
    // The server fetches the image from the provider while the request waits
    request.setTransferTimeout(30'000);
    m_imagePending.insert(key);
    QNetworkReply *reply = postEmpty(m_network, request);
    attach(reply, m_generation, [this, itemId, type, key](QNetworkReply *finished) {
        m_imagePending.remove(key);
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401) {
            invalidateSession();
            return;
        }
        if (status == 204 && finished->error() == QNetworkReply::NoError)
            Q_EMIT itemImageUpdated(itemId, type, -1);
        else
            Q_EMIT itemImageUpdateFailed(itemId, type, -1, status);
    });
    return true;
}

bool JellyfinClient::uploadSubtitle(const QString &itemId, const QUrl &fileUrl,
                                    const QString &language, bool forced)
{
    if (!isAuthenticated() || !isAdministrator() || !isValidJellyfinId(itemId)
        || !fileUrl.isLocalFile())
        return false;
    const QString key =
        QString(itemId).remove(QLatin1Char('-')).toLower() + QStringLiteral("|subtitle");
    if (m_subtitlePending.contains(key))
        return false;
    const QFileInfo info(fileUrl.toLocalFile());
    static const QStringList formats{QStringLiteral("srt"), QStringLiteral("ass"),
                                     QStringLiteral("ssa"), QStringLiteral("vtt")};
    const QString format = info.suffix().toLower();
    if (!info.isFile() || info.size() <= 0 || info.size() > 2LL * 1024 * 1024
        || !formats.contains(format))
        return false;
    QFile file(info.absoluteFilePath());
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QByteArray data = file.read(2LL * 1024 * 1024 + 1);
    if (data.size() > 2LL * 1024 * 1024)
        return false;
    QStringDecoder decoder(QStringDecoder::Utf8);
    decoder.decode(data);
    if (decoder.hasError())
        return false;
    QString code = language.trimmed().toLower();
    if (code.isEmpty())
        code = QStringLiteral("und");
    static const QRegularExpression languagePattern(QStringLiteral("\\A[A-Za-z]{2,3}\\z"));
    if (!languagePattern.match(code).hasMatch())
        return false;
    const QJsonObject body{{QStringLiteral("Language"), code},
                           {QStringLiteral("Format"), format},
                           {QStringLiteral("IsForced"), forced},
                           {QStringLiteral("Data"), QString::fromLatin1(data.toBase64())}};
    m_subtitlePending.insert(key);
    const QNetworkRequest request = requestFor(
        endpoint(QStringLiteral("/Videos/") + itemId + QStringLiteral("/Subtitles")), true);
    QNetworkReply *reply = postJson(m_network, request, body);
    attach(reply, m_generation, [this, itemId, key](QNetworkReply *finished) {
        m_subtitlePending.remove(key);
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401) {
            invalidateSession();
            return;
        }
        if (status == 204 && finished->error() == QNetworkReply::NoError)
            Q_EMIT itemSubtitleUpdated(itemId);
        else
            Q_EMIT itemSubtitleUpdateFailed(itemId, status);
    });
    return true;
}

bool JellyfinClient::deleteSubtitle(const QString &itemId, int index)
{
    if (!isAuthenticated() || !isAdministrator() || !isValidJellyfinId(itemId) || index < 0
        || index > 9999)
        return false;
    const QString key = QString(itemId).remove(QLatin1Char('-')).toLower()
                        + QStringLiteral("|subtitle|") + QString::number(index);
    if (m_subtitlePending.contains(key))
        return false;
    m_subtitlePending.insert(key);
    QUrl url = endpoint(QStringLiteral("/Videos/") + itemId + QStringLiteral("/Subtitles/")
                        + QString::number(index));
    const QNetworkRequest request = requestFor(url, true);
    QNetworkReply *reply = m_network.sendCustomRequest(request, QByteArrayLiteral("DELETE"));
    attach(reply, m_generation, [this, itemId, key](QNetworkReply *finished) {
        m_subtitlePending.remove(key);
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401) {
            invalidateSession();
            return;
        }
        if (status == 204 && finished->error() == QNetworkReply::NoError)
            Q_EMIT itemSubtitleUpdated(itemId);
        else
            Q_EMIT itemSubtitleUpdateFailed(itemId, status);
    });
    return true;
}

QUrl JellyfinClient::subtitleFileUrl(const QString &itemId, const QString &mediaSourceId, int index,
                                     const QString &extension) const
{
    // In step with subtitleExtension in DownloadsController.cpp and localSubtitles in PlayerController.cpp
    static const QStringList extensions{QStringLiteral("srt"), QStringLiteral("ass"),
                                        QStringLiteral("ssa"), QStringLiteral("vtt")};
    if (m_state != State::Authenticated || !isValidJellyfinId(itemId)
        || !isValidJellyfinId(mediaSourceId) || index < 0 || index > 9999
        || !extensions.contains(extension))
        return {};
    return endpoint(QStringLiteral("/Videos/") + itemId + QLatin1Char('/') + mediaSourceId
                    + QStringLiteral("/Subtitles/") + QString::number(index)
                    + QStringLiteral("/0/Stream.") + extension);
}

QNetworkRequest JellyfinClient::webSocketRequest() const
{
    if (m_state != State::Authenticated || m_base.isEmpty())
        return {};
    QUrl url = m_base;
    url.setPath(m_base.path() + QStringLiteral("/socket"));
    // The authenticated transport convention: https upgrades, and plain ws only where credentials may travel in the clear (loopback or the explicit opt-in). Authentication itself is impossible otherwise
    url.setScheme(url.scheme() == QLatin1String("https") ? QStringLiteral("wss")
                                                         : QStringLiteral("ws"));
    if (url.scheme() == QLatin1String("ws") && !transportAllowsAuthentication())
        return {};
    QNetworkRequest request(url);
    request.setRawHeader("Authorization", tokenAuthorization());
    return request;
}

bool JellyfinClient::verifySession()
{
    if (m_state != State::Authenticated || m_verifyInFlight)
        return false;
    m_verifyInFlight = true;
    QNetworkReply *reply = m_network.get(requestFor(endpoint(QStringLiteral("/Users/Me")), true));
    attach(reply, m_generation, [this](QNetworkReply *finished) {
        m_verifyInFlight = false;
        // A picture written while this check was on its way: its tag needs one more
        const auto again = qScopeGuard([this, rerun = std::exchange(m_reverifyRequested, false)] {
            if (rerun)
                verifySession();
        });
        const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401) {
            invalidateSession();
            return;
        }
        QJsonObject me;
        if (status != 200 || finished->error() != QNetworkReply::NoError
            || !parseObject(finished, &me))
            return;
        // The token belongs to another user than the one restored: the stored session is not this user's
        if (me.value(QStringLiteral("Id")).toString().compare(m_userId, Qt::CaseInsensitive) != 0) {
            invalidateSession();
            return;
        }
        const QString name = validUserName(me.value(QStringLiteral("Name")));
        if (!name.isEmpty())
            m_userName = name;
        m_userImageTag = validUserImageTag(me.value(QStringLiteral("PrimaryImageTag")));
        m_isAdministrator = userIsAdministrator(me);
        m_canDownload = userCanDownload(me);
        m_canManageSubtitles = userCanManageSubtitles(me);
        m_canTranscode = userCanTranscode(me);
        m_canManageCollections = userCanManageCollections(me);
        m_canEditProfile = userCanEditProfile(me);
        m_hasPassword = userHasPassword(me);
        m_syncPlayAccess = userSyncPlayAccess(me);
        Q_EMIT userProfileRefreshed(m_userId, m_userName, m_userImageTag);
    });
    return true;
}

bool JellyfinClient::acceptAccountReply(QNetworkReply *finished, bool allowNoContent,
                                        const QString &failure, int *status, QString *reason)
{
    *status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (*status == 401) {
        invalidateSession();
        *reason = QStringLiteral("Authentication expired");
        return false;
    }
    const bool statusOk = *status == 200 || (allowNoContent && *status == 204);
    if (!statusOk || finished->error() != QNetworkReply::NoError) {
        *reason = failure;
        return false;
    }
    return true;
}

bool JellyfinClient::fetchCurrentUserConfiguration()
{
    if (m_state != State::Authenticated)
        return false;
    const QString family = QStringLiteral("UserConfiguration");
    const quint64 serial = supersedeListing(family);
    QNetworkReply *reply = m_network.get(requestFor(endpoint(QStringLiteral("/Users/Me")), true));
    m_listingReplies.insert(family, reply);
    attach(reply, m_generation, [this, family, serial](QNetworkReply *finished) {
        if (listingSuperseded(family, serial))
            return;
        int status = 0;
        QString reason;
        if (!acceptAccountReply(finished, false, QStringLiteral("User request failed"), &status,
                                &reason)) {
            Q_EMIT currentUserConfigurationFailed(status, reason);
            return;
        }
        QJsonObject user;
        if (!parseObject(finished, &user)) {
            Q_EMIT currentUserConfigurationFailed(status, QStringLiteral("Invalid user response"));
            return;
        }
        Q_EMIT currentUserConfigurationReady(user);
    });
    return true;
}

bool JellyfinClient::updateCurrentUserConfiguration(const QJsonObject &configuration)
{
    if (m_state != State::Authenticated || configuration.isEmpty())
        return false;
    const QByteArray body = QJsonDocument(configuration).toJson(QJsonDocument::Compact);
    if (body.size() > MaxResponseBytes)
        return false;
    const QString family = QStringLiteral("UserConfigurationUpdate");
    const quint64 serial = supersedeListing(family);
    QNetworkRequest request = requestFor(endpoint(QStringLiteral("/Users/Configuration")), true);
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    QNetworkReply *reply = m_network.post(request, body);
    m_listingReplies.insert(family, reply);
    // The generation guard of attach() is what keeps a late 204 from reaching a later session
    attach(reply, m_generation, [this, family, serial](QNetworkReply *finished) {
        if (listingSuperseded(family, serial))
            return;
        int status = 0;
        QString reason;
        if (!acceptAccountReply(finished, true, QStringLiteral("Configuration update failed"),
                                &status, &reason)) {
            Q_EMIT userConfigurationUpdateFailed(status, reason);
            return;
        }
        Q_EMIT userConfigurationUpdated();
    });
    return true;
}

bool JellyfinClient::fetchCultures()
{
    if (m_state != State::Authenticated)
        return false;
    const QString family = QStringLiteral("Cultures");
    const quint64 serial = supersedeListing(family);
    QNetworkReply *reply =
        m_network.get(requestFor(endpoint(QStringLiteral("/Localization/Cultures")), true));
    m_listingReplies.insert(family, reply);
    attach(reply, m_generation, [this, family, serial](QNetworkReply *finished) {
        if (listingSuperseded(family, serial))
            return;
        int status = 0;
        QString reason;
        if (!acceptAccountReply(finished, false, QStringLiteral("Cultures request failed"), &status,
                                &reason)) {
            Q_EMIT culturesFailed(status, reason);
            return;
        }
        QJsonArray cultures;
        if (!parseArray(finished, &cultures) || cultures.size() > MaxCultures) {
            Q_EMIT culturesFailed(status, QStringLiteral("Invalid cultures response"));
            return;
        }
        Q_EMIT culturesReady(cultures);
    });
    return true;
}

bool JellyfinClient::fetchDisplayHomeSections()
{
    if (m_state != State::Authenticated)
        return false;
    const QString family = QStringLiteral("DisplayHomeSections");
    const quint64 serial = supersedeListing(family);
    QUrl url = endpoint(QStringLiteral("/DisplayPreferences/usersettings"));
    QUrlQuery wire;
    wire.addQueryItem(QStringLiteral("userId"), m_userId);
    // The namespace jellyfin-web writes its home sections to
    wire.addQueryItem(QStringLiteral("client"), QStringLiteral("emby"));
    url.setQuery(wire);
    QNetworkReply *reply = m_network.get(requestFor(url, true));
    m_listingReplies.insert(family, reply);
    attach(reply, m_generation, [this, family, serial](QNetworkReply *finished) {
        if (listingSuperseded(family, serial))
            return;
        int status = 0;
        QString reason;
        if (!acceptAccountReply(finished, false,
                                QStringLiteral("Display preferences request failed"), &status,
                                &reason)) {
            Q_EMIT displayHomeSectionsFailed(status, reason);
            return;
        }
        QJsonObject preferences;
        if (!parseObject(finished, &preferences)
            || !preferences.value(QStringLiteral("CustomPrefs")).isObject()
            || preferences.value(QStringLiteral("CustomPrefs")).toObject().size()
                   > MaxDisplayPreferenceEntries) {
            Q_EMIT displayHomeSectionsFailed(
                status, QStringLiteral("Invalid display preferences response"));
            return;
        }
        Q_EMIT displayHomeSectionsReady(
            preferences.value(QStringLiteral("CustomPrefs")).toObject());
    });
    return true;
}

QString JellyfinClient::listingKey(const QString &family, int channel)
{
    return channel == 0 ? family : family + QLatin1Char('#') + QString::number(channel);
}

void JellyfinClient::releaseListingChannel(int channel)
{
    if (channel == 0)
        return;
    for (const QString &family : {QStringLiteral("Items"),
                                  QStringLiteral("Resume"),
                                  QStringLiteral("Latest"),
                                  QStringLiteral("NextUp"),
                                  QStringLiteral("Similar"),
                                  QStringLiteral("SpecialFeatures"),
                                  QStringLiteral("ItemCollections"),
                                  QStringLiteral("AdditionalParts"),
                                  QStringLiteral("LocalTrailers"),
                                  QStringLiteral("Intros"),
                                  QStringLiteral("ThemeMedia"),
                                  QStringLiteral("Seasons"),
                                  QStringLiteral("Episodes"),
                                  QStringLiteral("Genres"),
                                  QStringLiteral("Filters"),
                                  QStringLiteral("FiltersLegacy"),
                                  QStringLiteral("MovieRecommendations"),
                                  QStringLiteral("Suggestions"),
                                  QStringLiteral("Upcoming"),
                                  QStringLiteral("Studios"),
                                  QStringLiteral("Persons"),
                                  QStringLiteral("Sessions"),
                                  QStringLiteral("PlaylistEntries"),
                                  QStringLiteral("Playlist"),
                                  QStringLiteral("PlaylistUsers"),
                                  QStringLiteral("PlaylistUser"),
                                  QStringLiteral("Users"),
                                  remoteImagesFamily,
                                  remoteImageProvidersFamily,
                                  itemImagesFamily}) {
        const QString key = listingKey(family, channel);
        if (!m_listingSerials.contains(key))
            continue;
        // Bump first, as supersedeListing does: the aborted reply's handler must see itself superseded
        supersedeListing(key);
        m_listingSerials.remove(key);
        m_listingReplies.remove(key);
    }
}

quint64 JellyfinClient::supersedeListing(const QString &family)
{
    // Bump first: abort() fires `finished` synchronously, and the handler of the aborted reply must already see itself superseded (same order as cancelPlaybackInfo)
    const quint64 serial = ++m_listingSerials[family];
    if (!m_listingReplies.value(family).isNull())
        m_listingReplies.take(family)->abort();
    return serial;
}

bool JellyfinClient::listingSuperseded(const QString &family, quint64 serial) const
{
    return m_listingSerials.value(family) != serial;
}

bool JellyfinClient::listingEnvelope(QNetworkReply *finished, const QString &family, int channel,
                                     QJsonArray *items, int *total)
{
    const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status == 401) {
        invalidateSession();
        Q_EMIT listingFailed(family, status, QStringLiteral("Authentication expired"), channel);
        return false;
    }
    if (status != 200 || finished->error() != QNetworkReply::NoError) {
        Q_EMIT listingFailed(family, status, QStringLiteral("Listing request failed"), channel);
        return false;
    }
    QJsonObject data;
    if (!parseObject(finished, &data) || !data.value(QStringLiteral("Items")).isArray()
        || !data.value(QStringLiteral("TotalRecordCount")).isDouble()) {
        Q_EMIT listingFailed(family, status, QStringLiteral("Invalid listing response"), channel);
        return false;
    }
    *total = data.value(QStringLiteral("TotalRecordCount")).toInt(-1);
    *items = data.value(QStringLiteral("Items")).toArray();
    if (*total < items->size()) {
        Q_EMIT listingFailed(family, status, QStringLiteral("Invalid listing pagination"), channel);
        return false;
    }
    return true;
}

bool JellyfinClient::listingArray(QNetworkReply *finished, const QString &family, int channel,
                                  QJsonArray *items)
{
    const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status == 401) {
        invalidateSession();
        Q_EMIT listingFailed(family, status, QStringLiteral("Authentication expired"), channel);
        return false;
    }
    if (status != 200 || finished->error() != QNetworkReply::NoError) {
        Q_EMIT listingFailed(family, status, QStringLiteral("Listing request failed"), channel);
        return false;
    }
    if (!parseArray(finished, items)) {
        Q_EMIT listingFailed(family, status, QStringLiteral("Invalid listing response"), channel);
        return false;
    }
    return true;
}

bool JellyfinClient::listingObject(QNetworkReply *finished, const QString &family, int channel,
                                   QJsonObject *object)
{
    const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status == 401) {
        invalidateSession();
        Q_EMIT listingFailed(family, status, QStringLiteral("Authentication expired"), channel);
        return false;
    }
    if (status != 200 || finished->error() != QNetworkReply::NoError) {
        Q_EMIT listingFailed(family, status, QStringLiteral("Listing request failed"), channel);
        return false;
    }
    if (!parseObject(finished, object)) {
        Q_EMIT listingFailed(family, status, QStringLiteral("Invalid listing response"), channel);
        return false;
    }
    return true;
}

void JellyfinClient::attach(QNetworkReply *reply, quint64 generation,
                            const std::function<void(QNetworkReply *)> &handler, qint64 maxBytes)
{
    capDownload(reply, maxBytes > 0 ? maxBytes : MaxResponseBytes);
    m_pending.insert(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, generation, handler] {
        m_pending.remove(reply);
        reply->deleteLater();
        if (generation == m_generation)
            handler(reply);
    });
}

void JellyfinClient::abortPending()
{
    ++m_generation;
    m_favoritePending.clear();
    m_playedPending.clear();
    m_ownWrites.clear();
    m_playlistPending.clear();
    m_refreshItemId.clear();
    m_collectionWrites.clear();
    m_deletePending.clear();
    m_updatePending.clear();
    m_remoteSearchPending.clear();
    m_remoteSearchApplyPending.clear();
    m_metadataEditorPending.clear();
    m_versionWritePending.clear();
    m_imagePending.clear();
    m_remoteImageOffers.clear();
    m_subtitlePending.clear();
    // Reports die with the pending requests, quietly: the generation bump keeps their handlers from running. The same goes for a session re-check whose flag would otherwise stay set forever
    m_reportQueue.clear();
    m_reportBusy = false;
    m_reportRetryTimer.stop();
    m_syncPlayQueue.clear();
    m_syncPlayBusy = false;
    m_verifyInFlight = false;
    m_quickConnectAuthorizePending = false;
    m_passwordResetPending = false;
    m_passwordChangePending = false;
    m_userImagePending = false;
    m_reverifyRequested = false;
    const auto pending = m_pending;
    m_pending.clear();
    for (QNetworkReply *reply : pending)
        reply->abort();
}

void JellyfinClient::clearToken()
{
    const bool hadToken = !m_token.isEmpty();
    m_token.fill('\0');
    m_token.clear();
    m_userId.clear();
    m_userName.clear();
    m_userImageTag.clear();
    m_isAdministrator = false;
    m_displayMissingEpisodes = false;
    m_canDownload = false;
    m_canManageSubtitles = false;
    m_canTranscode = false;
    m_canManageCollections = false;
    m_canEditProfile = false;
    m_hasPassword = true;
    m_syncPlayAccess.clear();
    if (hadToken)
        Q_EMIT credentialsCleared();
}

void JellyfinClient::setMediaControlAnnounced(bool announced)
{
    m_mediaControlAnnounced = announced;
}

void JellyfinClient::invalidateSession()
{
    if (m_state != State::Authenticated)
        return;
    const QString expiredUser = m_userId;
    abortPending();
    clearToken();
    m_state = State::Ready;
    Q_EMIT sessionExpired(expiredUser);
}

void JellyfinClient::failProbe(int status, const QString &reason, bool certificateRejected)
{
    abortPending();
    clearToken();
    clearQuickConnectSecret();
    m_state = State::Disconnected;
    m_serverId.clear();
    m_base = {};
    if (certificateRejected)
        Q_EMIT serverCertificateRejected();
    else
        Q_EMIT requestFailed(status, reason);
}

void JellyfinClient::disconnectFromServer()
{
    abortPending();
    clearToken();
    clearQuickConnectSecret();
    m_serverId.clear();
    m_base = {};
    m_state = State::Disconnected;
    m_allowInsecureHttp = false;
}

void JellyfinClient::forgetSession()
{
    abortPending();
    clearToken();
    m_state = State::Ready;
}

void JellyfinClient::logout()
{
    if (m_state == State::Authenticated && !m_token.isEmpty()) {
        QNetworkRequest request = requestFor(endpoint(QStringLiteral("/Sessions/Logout")), true);
        request.setTransferTimeout(LogoutTimeoutMs);
        // Not attached: abortPending() in forgetSession() would cancel it before it leaves
        QNetworkReply *reply = postEmpty(m_network, request);
        capDownload(reply, MaxResponseBytes);
        connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
    }
    forgetSession();
}

QUrl JellyfinClient::endpoint(const QString &path) const
{
    QUrl url = m_base;
    url.setPath(m_base.path() + path);
    return url;
}

QNetworkRequest JellyfinClient::requestFor(const QUrl &url, bool authenticated) const
{
    QNetworkRequest request(url);
    // Tokens are never propagated by Qt's automatic redirect handling
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::ManualRedirectPolicy);
    request.setTransferTimeout(15000);
    request.setRawHeader("Accept", "application/json");
    if (authenticated) {
        request.setRawHeader("Authorization", tokenAuthorization());
    }
    return request;
}

bool JellyfinClient::isAuthenticated() const
{
    return m_state == State::Authenticated;
}
bool JellyfinClient::isPlainHttpRemote() const
{
    return m_base.scheme() == QLatin1String("http") && !isLoopback(m_base);
}
QUrl JellyfinClient::serverUrl() const
{
    return m_base;
}
QString JellyfinClient::serverId() const
{
    return m_serverId;
}
QString JellyfinClient::userId() const
{
    return m_userId;
}
QString JellyfinClient::userName() const
{
    return m_userName;
}
QString JellyfinClient::userDisplayName() const
{
    return displayName(m_userName);
}
QString JellyfinClient::userImageTag() const
{
    return m_userImageTag;
}
bool JellyfinClient::isAdministrator() const
{
    return m_isAdministrator;
}

bool JellyfinClient::canTranscode() const
{
    return m_state == State::Authenticated && m_canTranscode;
}

bool JellyfinClient::canManageSubtitles() const
{
    return m_state == State::Authenticated && m_canManageSubtitles;
}

bool JellyfinClient::canManageCollections() const
{
    return m_state == State::Authenticated && m_canManageCollections;
}

bool JellyfinClient::canDownload() const
{
    return m_state == State::Authenticated && m_canDownload;
}

bool JellyfinClient::canEditProfile() const
{
    return m_state == State::Authenticated && m_canEditProfile;
}

bool JellyfinClient::hasPassword() const
{
    return m_hasPassword;
}

QString JellyfinClient::syncPlayAccess() const
{
    return m_state == State::Authenticated ? m_syncPlayAccess : QString();
}
QString JellyfinClient::deviceId() const
{
    return m_deviceId;
}
QString JellyfinClient::deviceName() const
{
    return m_deviceName;
}
QString JellyfinClient::accessToken() const
{
    return m_state == State::Authenticated ? QString::fromUtf8(m_token) : QString();
}

bool JellyfinClient::canSendCredentials() const
{
    return transportAllowsAuthentication();
}

bool JellyfinClient::restoreSession(const QString &userId, const QString &token)
{
    if (m_state != State::Ready || m_deviceId.isEmpty() || userId.isEmpty() || token.isEmpty()
        || !validHeaderField(token) || !transportAllowsAuthentication())
        return false;
    m_token = token.toUtf8();
    m_userId = userId;
    m_state = State::Authenticated;
    Q_EMIT loginSucceeded(m_userId);
    return true;
}

} // namespace Kinefin
