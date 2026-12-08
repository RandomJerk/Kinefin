// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The Remote Sessions dialog's bound, read-only session snapshot and authenticated command path, and the Jellyfin apps the Cast dialog starts an item on
#include "FakeJellyfin.h"

#include "api/MediaSourceSelection.h"
#include "models/RemoteSessionsModel.h"
#include "models/SessionTargetsModel.h"

#include <QAbstractItemModelTester>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest/QtTest>

using Kinefin::RemoteSessionsModel;
using Kinefin::SessionTargetsModel;

namespace {
const QString kSessionId = QStringLiteral("11111111222233334444555566667777");
const QString kIdleSessionId = QStringLiteral("88888888999900001111222233334444");
const QString kMovieId = QStringLiteral("f0e1d2c3b4a5968778695a4b3c2d1e0f");

const QString kSignedInUserId = QStringLiteral("d5ed5d4e2e5447b58e9f2b6f7bd5c96a");
const QString kViewerId = QStringLiteral("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa1");
const QString kEditorId = QStringLiteral("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb2");

struct Fixture {
    explicit Fixture(bool administrator = true)
    {
        server.administrator = administrator;
        ok = server.listen() && login(client, server);
    }

    QVariant row(int index, int role) const { return model.data(model.index(index, 0), role); }
    QVariant target(int index, int role) const
    {
        return targets.data(targets.index(index, 0), role);
    }

    FakeJellyfin server;
    Kinefin::JellyfinClient client;
    RemoteSessionsModel model{&client};
    SessionTargetsModel targets{&client};
    bool ok = false;
};

// A session of the /Sessions answer that may be told to play a video unless the test says otherwise
QJsonObject sessionEntry(const QString &id, const QString &deviceId, const QString &userId,
                         bool remoteControl = true,
                         const QJsonArray &media = QJsonArray{QStringLiteral("Video")})
{
    return QJsonObject{
        {QStringLiteral("Id"), id},
        {QStringLiteral("DeviceId"), deviceId},
        {QStringLiteral("DeviceName"), QString(QStringLiteral("Device ") + deviceId)},
        {QStringLiteral("Client"), QStringLiteral("Jellyfin Android TV")},
        {QStringLiteral("UserId"), userId},
        {QStringLiteral("UserName"), QString(QStringLiteral("user ") + deviceId)},
        {QStringLiteral("SupportsRemoteControl"), remoteControl},
        {QStringLiteral("PlayableMediaTypes"), media}};
}

// A session of another device that plays `now`
QJsonObject playingEntry(const QString &id, const QString &deviceId, const QJsonObject &now)
{
    QJsonObject entry = sessionEntry(id, deviceId, kSignedInUserId);
    entry.insert(QStringLiteral("NowPlayingItem"), now);
    entry.insert(QStringLiteral("PlayState"), QJsonObject{{QStringLiteral("IsPaused"), false}});
    return entry;
}

// A session's AdditionalUsers entry
QJsonObject watcher(const QString &id, const QString &name)
{
    return QJsonObject{{QStringLiteral("UserId"), id}, {QStringLiteral("UserName"), name}};
}

// The `id`s of a list of {id, name, checked}, with a "*" after a checked one
QStringList choiceIds(const QVariantList &choices)
{
    QStringList ids;
    for (const QVariant &choice : choices) {
        const QVariantMap entry = choice.toMap();
        ids << entry.value(QStringLiteral("id")).toString()
                   + (entry.value(QStringLiteral("checked")).toBool() ? QStringLiteral("*")
                                                                      : QString());
    }
    return ids;
}

// The `name`s of a list of {id, name, checked}
QStringList choiceNames(const QVariantList &choices)
{
    QStringList names;
    for (const QVariant &choice : choices)
        names << choice.toMap().value(QStringLiteral("name")).toString();
    return names;
}

// A session entry shown under another user name
QJsonObject withUserName(QJsonObject entry, const QString &name)
{
    entry.insert(QStringLiteral("UserName"), name);
    return entry;
}

// A {id, name} of a list of users as the model keeps it
QVariantMap shownUser(const QString &id, const QString &name)
{
    return QVariantMap{{QStringLiteral("id"), id}, {QStringLiteral("name"), name}};
}
} // namespace

class TestRemoteSessionsModel : public QObject {
    Q_OBJECT

  private Q_SLOTS:
    void fetchesControllableSessionsAndExposesSafeRoles()
    {
        Fixture f;
        QVERIFY(f.ok);
        QAbstractItemModelTester tester(&f.model,
                                        QAbstractItemModelTester::FailureReportingMode::QtTest);
        QVERIFY(f.model.open());
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Ready);
        QCOMPARE(f.model.count(), 2);
        QCOMPARE(f.row(0, RemoteSessionsModel::SessionIdRole).toString(), kSessionId);
        QCOMPARE(f.row(0, RemoteSessionsModel::DeviceNameRole).toString(),
                 QStringLiteral("Kinefin test"));
        QCOMPARE(f.row(0, RemoteSessionsModel::NowPlayingRole).toString(),
                 QStringLiteral("Arcturus (2012)"));
        QVERIFY(f.row(0, RemoteSessionsModel::CanControlRole).toBool());
        QVERIFY(f.row(0, RemoteSessionsModel::PlayingRole).toBool());
        QVERIFY(!f.row(0, RemoteSessionsModel::PausedRole).toBool());
        QCOMPARE(f.row(1, RemoteSessionsModel::SessionIdRole).toString(), kIdleSessionId);
        QVERIFY(!f.row(1, RemoteSessionsModel::CanControlRole).toBool());
        QVERIFY(!f.row(1, RemoteSessionsModel::PlayingRole).toBool());
        QVERIFY(f.server.lastListingRoute.value(QStringLiteral("Sessions"))
                    .contains("controllableByUserId="));
        QCOMPARE(f.model.rowCount(f.model.index(0, 0)), 0);
    }

    void exposesWhatASessionPlaysAndItsCover()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QString movieId = QStringLiteral("a0a0a0a0a0a0a0a0a0a0a0a0a0a0a0a1");
        const QString otherId = QStringLiteral("a0a0a0a0a0a0a0a0a0a0a0a0a0a0a0a2");
        const QString episodeId = QStringLiteral("e1e1e1e1e1e1e1e1e1e1e1e1e1e1e1e1");
        const QString seriesId = QStringLiteral("5e5e5e5e5e5e5e5e5e5e5e5e5e5e5e5e");
        const auto item = [](const QString &id, const QString &type, const QString &primary) {
            QJsonObject now{{QStringLiteral("Id"), id},
                            {QStringLiteral("Name"), QString(QStringLiteral("Title ") + type)},
                            {QStringLiteral("Type"), type}};
            if (!primary.isEmpty())
                now.insert(QStringLiteral("ImageTags"),
                           QJsonObject{{QStringLiteral("Primary"), primary}});
            return now;
        };
        const auto episode = [&](const QString &seriesTag, const QString &series) {
            QJsonObject now = item(episodeId, QStringLiteral("Episode"), QStringLiteral("epitag"));
            now.insert(QStringLiteral("SeriesName"), QStringLiteral("<b>The Show</b>\n"));
            now.insert(QStringLiteral("SeriesId"), series);
            now.insert(QStringLiteral("ParentIndexNumber"), 2);
            now.insert(QStringLiteral("IndexNumber"), 5);
            if (!seriesTag.isEmpty())
                now.insert(QStringLiteral("SeriesPrimaryImageTag"), seriesTag);
            return now;
        };
        QJsonObject movie = item(movieId, QStringLiteral("Movie"), QStringLiteral("movietag"));
        movie.insert(QStringLiteral("ProductionYear"), 2012);
        QJsonArray sessions;
        const auto add = [&sessions](const QString &suffix, const QJsonObject &now) {
            sessions.append(playingEntry(QStringLiteral("c0c0c0c0c0c0c0c0c0c0c0c0c0c0c0") + suffix,
                                         QStringLiteral("device-") + suffix, now));
        };
        // A movie, an episode with a series poster, one with only its own image, an item with no usable image, and an episode whose series id is invalid
        add(QStringLiteral("01"), movie);
        add(QStringLiteral("02"), episode(QStringLiteral("seriestag"), seriesId));
        add(QStringLiteral("03"), episode(QString(), seriesId));
        add(QStringLiteral("04"),
            item(otherId, QStringLiteral("Video"), QStringLiteral("bad tag/..")));
        add(QStringLiteral("05"), episode(QStringLiteral("seriestag"), QStringLiteral("bad/id")));
        sessions.append(sessionEntry(QStringLiteral("c0c0c0c0c0c0c0c0c0c0c0c0c0c0c006"),
                                     QStringLiteral("device-06"), kSignedInUserId));
        add(QStringLiteral("07"),
            item(otherId, QStringLiteral("Audio"), QStringLiteral("audiotag")));
        f.server.listingRawBody.insert(QStringLiteral("Sessions"),
                                       QJsonDocument(sessions).toJson());
        QVERIFY(f.model.open());
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Ready);
        QCOMPARE(f.model.count(), 7);
        const auto cover = [&f](const QString &id, const QString &tag) {
            return f.client.imageUrl(id, QStringLiteral("Primary"), RemoteSessionsModel::ImageWidth,
                                     tag);
        };
        QVERIFY(cover(movieId, QStringLiteral("movietag")).isValid());

        QCOMPARE(f.row(0, RemoteSessionsModel::ItemIdRole).toString(), movieId);
        QCOMPARE(f.row(0, RemoteSessionsModel::ItemTypeRole).toString(), QStringLiteral("Movie"));
        QCOMPARE(f.row(0, RemoteSessionsModel::YearRole).toInt(), 2012);
        QCOMPARE(f.row(0, RemoteSessionsModel::SeasonNumberRole).toInt(), -1);
        QCOMPARE(f.row(0, RemoteSessionsModel::EpisodeNumberRole).toInt(), -1);
        QVERIFY(f.row(0, RemoteSessionsModel::SeriesNameRole).toString().isEmpty());
        QCOMPARE(f.row(0, RemoteSessionsModel::ImageUrlRole).toUrl(),
                 cover(movieId, QStringLiteral("movietag")));
        QVERIFY(f.row(0, RemoteSessionsModel::OpenableRole).toBool());

        // The series poster wins over the episode's own image; the series name stays plain text
        QCOMPARE(f.row(1, RemoteSessionsModel::ItemIdRole).toString(), episodeId);
        QCOMPARE(f.row(1, RemoteSessionsModel::ItemTypeRole).toString(), QStringLiteral("Episode"));
        QCOMPARE(f.row(1, RemoteSessionsModel::SeriesNameRole).toString(),
                 QStringLiteral("<b>The Show</b>"));
        QCOMPARE(f.row(1, RemoteSessionsModel::SeasonNumberRole).toInt(), 2);
        QCOMPARE(f.row(1, RemoteSessionsModel::EpisodeNumberRole).toInt(), 5);
        QCOMPARE(f.row(1, RemoteSessionsModel::ImageUrlRole).toUrl(),
                 cover(seriesId, QStringLiteral("seriestag")));
        QVERIFY(f.row(1, RemoteSessionsModel::OpenableRole).toBool());

        // No series poster: the episode's own Primary image
        QCOMPARE(f.row(2, RemoteSessionsModel::ImageUrlRole).toUrl(),
                 cover(episodeId, QStringLiteral("epitag")));

        // A tag the URL builder refuses leaves no cover
        QCOMPARE(f.row(3, RemoteSessionsModel::ItemIdRole).toString(), otherId);
        QVERIFY(f.row(3, RemoteSessionsModel::ImageUrlRole).toUrl().isEmpty());

        // An invalid series id is no poster source: the episode's own image stands in
        QCOMPARE(f.row(4, RemoteSessionsModel::ImageUrlRole).toUrl(),
                 cover(episodeId, QStringLiteral("epitag")));

        // A session that plays nothing has no item
        QVERIFY(f.row(5, RemoteSessionsModel::ItemIdRole).toString().isEmpty());
        QVERIFY(f.row(5, RemoteSessionsModel::ItemTypeRole).toString().isEmpty());
        QVERIFY(f.row(5, RemoteSessionsModel::ImageUrlRole).toUrl().isEmpty());
        QVERIFY(!f.row(5, RemoteSessionsModel::OpenableRole).toBool());

        // A video other than a movie or an episode opens too; a song has its cover but no page until music comes
        QVERIFY(f.row(3, RemoteSessionsModel::OpenableRole).toBool());
        QCOMPARE(f.row(6, RemoteSessionsModel::ImageUrlRole).toUrl(),
                 cover(otherId, QStringLiteral("audiotag")));
        QVERIFY(!f.row(6, RemoteSessionsModel::OpenableRole).toBool());

        // A new image of the same item reports its role alone
        QJsonObject changed = sessions.at(0).toObject();
        QJsonObject now = changed.value(QStringLiteral("NowPlayingItem")).toObject();
        now.insert(QStringLiteral("ImageTags"),
                   QJsonObject{{QStringLiteral("Primary"), QStringLiteral("othertag")}});
        changed.insert(QStringLiteral("NowPlayingItem"), now);
        sessions.replace(0, changed);
        f.server.listingRawBody.insert(QStringLiteral("Sessions"),
                                       QJsonDocument(sessions).toJson());
        QSignalSpy spy(&f.model, &RemoteSessionsModel::dataChanged);
        f.model.reload();
        QTRY_COMPARE(spy.count(), 1);
        QCOMPARE(spy.constFirst().at(2).value<QList<int>>(),
                 (QList<int>{RemoteSessionsModel::ImageUrlRole}));
        QCOMPARE(f.row(0, RemoteSessionsModel::ImageUrlRole).toUrl(),
                 cover(movieId, QStringLiteral("othertag")));
    }

    // How a session plays: the method from its PlayState, the titles of its video stream and audio track, and for a transcode the target codecs, the bitrate and the reasons, each checked; anything else is left out
    void exposesHowASessionPlays()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QJsonArray streams{
            QJsonObject{{QStringLiteral("Type"), QStringLiteral("Video")},
                        {QStringLiteral("Index"), 0},
                        {QStringLiteral("DisplayTitle"), QStringLiteral("<b>4K</b> HEVC\n")}},
            QJsonObject{{QStringLiteral("Type"), QStringLiteral("Audio")},
                        {QStringLiteral("Index"), 1},
                        {QStringLiteral("DisplayTitle"), QStringLiteral("English - AAC")}},
            QJsonObject{{QStringLiteral("Type"), QStringLiteral("Audio")},
                        {QStringLiteral("Index"), 2},
                        {QStringLiteral("DisplayTitle"), QStringLiteral("Italiano - AC3")}}};
        const auto entry = [&](const QString &suffix, const QString &method,
                               const QJsonValue &transcoding) {
            const QJsonObject now{
                {QStringLiteral("Id"),
                 QString(QStringLiteral("a0a0a0a0a0a0a0a0a0a0a0a0a0a0a0") + suffix)},
                {QStringLiteral("Name"), QStringLiteral("Title")},
                {QStringLiteral("Type"), QStringLiteral("Movie")},
                {QStringLiteral("MediaStreams"), streams}};
            QJsonObject session =
                playingEntry(QString(QStringLiteral("c0c0c0c0c0c0c0c0c0c0c0c0c0c0c0") + suffix),
                             QString(QStringLiteral("device-") + suffix), now);
            session.insert(QStringLiteral("PlayState"),
                           QJsonObject{{QStringLiteral("PlayMethod"), method},
                                       {QStringLiteral("AudioStreamIndex"), 2}});
            session.insert(QStringLiteral("TranscodingInfo"), transcoding);
            return session;
        };
        const QJsonObject transcoding{
            {QStringLiteral("VideoCodec"), QStringLiteral("h264")},
            {QStringLiteral("AudioCodec"), QStringLiteral("aac/x")},
            {QStringLiteral("Bitrate"), 8000000},
            {QStringLiteral("TranscodeReasons"),
             QJsonArray{QStringLiteral("ContainerNotSupported"), QStringLiteral("not a <name>"),
                        QStringLiteral("AudioCodecNotSupported"),
                        QStringLiteral("ContainerNotSupported")}}};
        QJsonObject over = transcoding;
        over.insert(QStringLiteral("Bitrate"), QJsonValue(qint64(20'000'000'000)));
        QJsonArray many;
        for (int i = 0; i < 100; ++i)
            many.append(
                QString(QStringLiteral("Reason") + QChar(u'A' + i % 26) + QChar(u'A' + i / 26)));
        over.insert(QStringLiteral("TranscodeReasons"), many);
        const QJsonArray sessions{
            entry(QStringLiteral("01"), QStringLiteral("DirectPlay"), QJsonValue::Null),
            entry(QStringLiteral("02"), QStringLiteral("Transcode"), transcoding),
            entry(QStringLiteral("03"), QStringLiteral("Transcode"), over),
            entry(QStringLiteral("04"), QStringLiteral("Beaming"), transcoding)};
        f.server.listingRawBody.insert(QStringLiteral("Sessions"),
                                       QJsonDocument(sessions).toJson());
        QVERIFY(f.model.open());
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Ready);
        QCOMPARE(f.model.count(), 4);

        const QVariantMap direct = f.row(0, RemoteSessionsModel::PlaybackInfoRole).toMap();
        QCOMPARE(direct.value(QStringLiteral("method")).toString(), QStringLiteral("DirectPlay"));
        QCOMPARE(direct.value(QStringLiteral("video")).toString(),
                 QStringLiteral("<b>4K</b> HEVC"));
        QCOMPARE(direct.value(QStringLiteral("audio")).toString(),
                 QStringLiteral("Italiano - AC3"));
        QVERIFY(!direct.contains(QStringLiteral("videoCodec")));
        QVERIFY(!direct.contains(QStringLiteral("reasons")));

        const QVariantMap transcode = f.row(1, RemoteSessionsModel::PlaybackInfoRole).toMap();
        QCOMPARE(transcode.value(QStringLiteral("method")).toString(), QStringLiteral("Transcode"));
        QCOMPARE(transcode.value(QStringLiteral("videoCodec")).toString(), QStringLiteral("h264"));
        QVERIFY(!transcode.contains(QStringLiteral("audioCodec")));
        QCOMPARE(transcode.value(QStringLiteral("bitrate")).toLongLong(), 8000000);
        QCOMPARE(transcode.value(QStringLiteral("reasons")).toStringList(),
                 (QStringList{QStringLiteral("ContainerNotSupported"),
                              QStringLiteral("AudioCodecNotSupported")}));

        // A bitrate past the bound is left out, and a long list of reasons is cut at the bound
        const QVariantMap overBound = f.row(2, RemoteSessionsModel::PlaybackInfoRole).toMap();
        QCOMPARE(overBound.value(QStringLiteral("reasons")).toStringList().size(),
                 Kinefin::PlaybackMediaInfo::MaxTranscodeReasons);
        QVERIFY(!overBound.contains(QStringLiteral("bitrate")));

        // A method the server does not have says nothing, and no transcode follows from it
        const QVariantMap unknown = f.row(3, RemoteSessionsModel::PlaybackInfoRole).toMap();
        QVERIFY(!unknown.contains(QStringLiteral("method")));
        QVERIFY(!unknown.contains(QStringLiteral("reasons")));
    }

    void stripsUnsafeNamesAndCapsTheList()
    {
        Fixture f;
        QVERIFY(f.ok);
        QJsonArray sessions;
        sessions.append(QJsonObject{{QStringLiteral("Id"), QStringLiteral("bad/id")}});
        sessions.append(
            QJsonObject{{QStringLiteral("Id"), kSessionId},
                        {QStringLiteral("DeviceName"), QStringLiteral("<b>bad</b>\n device")},
                        {QStringLiteral("Client"), QStringLiteral("client\u202e reversed")}});
        sessions.append(QJsonObject{{QStringLiteral("Id"), kSessionId.toUpper()}});
        for (int i = 0; i < RemoteSessionsModel::MaxSessions + 2; ++i) {
            sessions.append(QJsonObject{{QStringLiteral("Id"), QStringLiteral("device-%1").arg(i)},
                                        {QStringLiteral("DeviceName"), QStringLiteral("device")}});
        }
        f.server.listingRawBody.insert(QStringLiteral("Sessions"),
                                       QJsonDocument(sessions).toJson(QJsonDocument::Compact));
        QVERIFY(f.model.open());
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Ready);
        QCOMPARE(f.model.count(), RemoteSessionsModel::MaxSessions);
        QVERIFY(f.model.truncated());
        QCOMPARE(f.row(0, RemoteSessionsModel::DeviceNameRole).toString(),
                 QStringLiteral("<b>bad</b> device"));
        QCOMPARE(f.row(0, RemoteSessionsModel::ClientNameRole).toString(),
                 QStringLiteral("client reversed"));
        QVERIFY(!f.model.control(kSessionId, QStringLiteral("Pause")));
    }

    void permitsOnlyCommandsForPlayingControllableRows()
    {
        Fixture f;
        QVERIFY(f.ok);
        QVERIFY(f.model.open());
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Ready);
        QVERIFY(!f.model.control(kIdleSessionId, QStringLiteral("Pause")));
        QVERIFY(!f.model.control(QStringLiteral("wrong-id"), QStringLiteral("Pause")));
        QVERIFY(!f.model.control(kSessionId, QStringLiteral("Seek")));
        QVERIFY(!f.model.control(kSessionId, QStringLiteral("Unpause")));
        QVERIFY(!f.model.control(kSessionId, QStringLiteral("PlayPause")));
        QVERIFY(!f.client.sendSessionPlaystate(kSessionId, QStringLiteral("PlayPause")));
        QVERIFY(!f.client.sendSessionPlaystate(QStringLiteral("../bad"), QStringLiteral("Pause")));
        QCOMPARE(f.server.remoteCommandRoutes.size(), 0);
    }

    void readsWhatASessionPlaysAndTheCommandsItLists()
    {
        Fixture f;
        QVERIFY(f.ok);
        QVERIFY(f.model.open());
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Ready);
        // Only the commands the dialog can send, in the session's order: MoveUp, DisplayContent and TakeScreenshot are left out
        QCOMPARE(f.row(0, RemoteSessionsModel::CommandsRole).toStringList(),
                 (QStringList{QStringLiteral("VolumeUp"), QStringLiteral("VolumeDown"),
                              QStringLiteral("Mute"), QStringLiteral("Unmute"),
                              QStringLiteral("SetAudioStreamIndex"),
                              QStringLiteral("SetSubtitleStreamIndex"),
                              QStringLiteral("DisplayMessage")}));
        QCOMPARE(f.row(0, RemoteSessionsModel::PositionTicksRole).toLongLong(), 3'200'000'000LL);
        QCOMPARE(f.row(0, RemoteSessionsModel::RuntimeTicksRole).toLongLong(), 10'800'000'000LL);
        QVERIFY(f.row(0, RemoteSessionsModel::CanSeekRole).toBool());
        QVERIFY(!f.row(0, RemoteSessionsModel::MutedRole).toBool());
        QCOMPARE(f.row(0, RemoteSessionsModel::AudioIndexRole).toInt(), 1);
        QCOMPARE(f.row(0, RemoteSessionsModel::SubtitleIndexRole).toInt(), -1);
        const QVariantList audio = f.row(0, RemoteSessionsModel::AudioTracksRole).toList();
        QCOMPARE(audio.size(), 2);
        QCOMPARE(audio.at(1).toMap().value(QStringLiteral("index")).toInt(), 2);
        // Markup stays text: the view shows it as plain text
        QCOMPARE(audio.at(1).toMap().value(QStringLiteral("label")).toString(),
                 QStringLiteral("<b>Commentary</b> - AC3 - 5.1"));
        const QVariantList subtitles = f.row(0, RemoteSessionsModel::SubtitleTracksRole).toList();
        QCOMPARE(subtitles.size(), 2);
        QCOMPARE(subtitles.at(0).toMap().value(QStringLiteral("index")).toInt(), 3);
        // An idle session has no position, no tracks and no commands
        QVERIFY(f.row(1, RemoteSessionsModel::CommandsRole).toStringList().isEmpty());
        QCOMPARE(f.row(1, RemoteSessionsModel::RuntimeTicksRole).toLongLong(), 0);
        QVERIFY(!f.row(1, RemoteSessionsModel::CanSeekRole).toBool());
        QVERIFY(f.row(1, RemoteSessionsModel::AudioTracksRole).toList().isEmpty());
    }

    void boundsTheTracksAndThePositionOfAnAnswer()
    {
        Fixture f;
        QVERIFY(f.ok);
        QJsonArray streams;
        streams.append(QJsonObject{{QStringLiteral("Type"), QStringLiteral("Audio")},
                                   {QStringLiteral("Index"), 1025}});
        streams.append(QJsonObject{{QStringLiteral("Type"), QStringLiteral("Audio")},
                                   {QStringLiteral("Index"), 1.5}});
        streams.append(QJsonObject{{QStringLiteral("Type"), QStringLiteral("Subtitle")},
                                   {QStringLiteral("Index"), QStringLiteral("3")}});
        streams.append(QJsonObject{
            {QStringLiteral("Type"), QStringLiteral("Audio")},
            {QStringLiteral("Index"), 4},
            {QStringLiteral("DisplayTitle"),
             QString(QStringLiteral("line\nbreak ") + QString(200, QLatin1Char('x')))}});
        for (int i = 0; i < RemoteSessionsModel::MaxTracks + 5; ++i)
            streams.append(QJsonObject{{QStringLiteral("Type"), QStringLiteral("Subtitle")},
                                       {QStringLiteral("Index"), 10 + i}});
        const QJsonObject session{{QStringLiteral("Id"), kSessionId},
                                  {QStringLiteral("SupportsMediaControl"), true},
                                  {QStringLiteral("NowPlayingItem"),
                                   QJsonObject{{QStringLiteral("Name"), QStringLiteral("Title")},
                                               {QStringLiteral("Id"), kMovieId},
                                               {QStringLiteral("RunTimeTicks"), 6'000'000'000LL},
                                               {QStringLiteral("MediaStreams"), streams}}},
                                  {QStringLiteral("PlayState"),
                                   QJsonObject{{QStringLiteral("PositionTicks"), 9'000'000'000LL},
                                               {QStringLiteral("CanSeek"), true},
                                               {QStringLiteral("AudioStreamIndex"), 7},
                                               {QStringLiteral("SubtitleStreamIndex"), 12}}}};
        f.server.listingRawBody.insert(QStringLiteral("Sessions"),
                                       QJsonDocument(QJsonArray{session}).toJson());
        QVERIFY(f.model.open());
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Ready);
        // A position past the end stops at the runtime
        QCOMPARE(f.row(0, RemoteSessionsModel::PositionTicksRole).toLongLong(), 6'000'000'000LL);
        // Only the integral indexes within bounds, one line of at most MaxTrackLabelChars
        const QVariantList audio = f.row(0, RemoteSessionsModel::AudioTracksRole).toList();
        QCOMPARE(audio.size(), 1);
        const QString label = audio.at(0).toMap().value(QStringLiteral("label")).toString();
        QCOMPARE(label.size(), RemoteSessionsModel::MaxTrackLabelChars);
        QVERIFY(label.startsWith(QStringLiteral("line break x")));
        QCOMPARE(f.row(0, RemoteSessionsModel::SubtitleTracksRole).toList().size(),
                 RemoteSessionsModel::MaxTracks);
        // A track the session does not list is no current track
        QCOMPARE(f.row(0, RemoteSessionsModel::AudioIndexRole).toInt(), -1);
        QCOMPARE(f.row(0, RemoteSessionsModel::SubtitleIndexRole).toInt(), 12);
    }

    void sendsOnlyTheCommandsAndTracksTheSessionLists()
    {
        Fixture f;
        QVERIFY(f.ok);
        QVERIFY(f.model.open());
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Ready);
        // Not listed by the session, not a command of the dialog, or an idle session
        QVERIFY(!f.model.command(kSessionId, QStringLiteral("ToggleFullscreen")));
        QVERIFY(!f.model.command(kSessionId, QStringLiteral("DisplayContent")));
        QVERIFY(!f.model.command(kSessionId, QStringLiteral("DisplayMessage")));
        QVERIFY(!f.model.command(kIdleSessionId, QStringLiteral("VolumeUp")));
        QVERIFY(!f.model.command(QStringLiteral("wrong-id"), QStringLiteral("VolumeUp")));
        // A track the session does not have, an audio index for the subtitles, no subtitles for the audio
        QVERIFY(!f.model.command(kSessionId, QStringLiteral("SetAudioStreamIndex"), 7));
        QVERIFY(!f.model.command(kSessionId, QStringLiteral("SetSubtitleStreamIndex"), 1));
        QVERIFY(!f.model.command(kSessionId, QStringLiteral("SetAudioStreamIndex"), -1));
        QCOMPARE(f.server.sessionCommandRoutes.size(), 0);

        QVERIFY(f.model.command(kSessionId, QStringLiteral("SetAudioStreamIndex"), 2));
        QVERIFY(f.model.commandPending());
        QVERIFY(!f.model.command(kSessionId, QStringLiteral("VolumeUp")));
        QTRY_VERIFY(!f.model.commandPending());
        QCOMPARE(f.server.sessionCommandRoutes.size(), 1);
        QCOMPARE(f.server.sessionCommandRoutes.constFirst(),
                 QByteArrayLiteral("/jellyfin/Sessions/11111111222233334444555566667777/Command"));
        QCOMPARE(QJsonDocument::fromJson(f.server.sessionCommandBodies.constFirst()).object(),
                 (QJsonObject{{QStringLiteral("Name"), QStringLiteral("SetAudioStreamIndex")},
                              {QStringLiteral("Arguments"),
                               QJsonObject{{QStringLiteral("Index"), QStringLiteral("2")}}}}));
        // A success reads the sessions again
        QTRY_COMPARE(f.server.listingRoutes.value(QStringLiteral("Sessions")).size(), 2);
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Ready);

        // Subtitles off, then a failure that stays visible
        QVERIFY(f.model.command(kSessionId, QStringLiteral("SetSubtitleStreamIndex"), -1));
        QTRY_VERIFY(!f.model.commandPending());
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Ready);
        f.server.sessionCommandStatus = 403;
        QVERIFY(f.model.command(kSessionId, QStringLiteral("Mute")));
        QTRY_VERIFY(!f.model.commandPending());
        QVERIFY(f.model.commandFailed());
        QCOMPARE(f.server.sessionCommandRoutes.size(), 3);
    }

    void seeksAndSkipsOnlyAPlayingSessionThatTakesThem()
    {
        Fixture f;
        QVERIFY(f.ok);
        QVERIFY(f.model.open());
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Ready);
        const qint64 runtime = 10'800'000'000LL;
        QVERIFY(!f.model.seek(kSessionId, -1));
        QVERIFY(!f.model.seek(kSessionId, runtime + 1));
        QVERIFY(!f.model.seek(kIdleSessionId, 0));
        QCOMPARE(f.server.remoteCommandRoutes.size(), 0);

        QVERIFY(f.model.seek(kSessionId, runtime));
        QTRY_VERIFY(!f.model.commandPending());
        QCOMPARE(f.server.remoteCommandRoutes.constFirst(),
                 QByteArrayLiteral("/jellyfin/Sessions/11111111222233334444555566667777"
                                   "/Playing/Seek?seekPositionTicks=10800000000"));
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Ready);
        QVERIFY(f.model.control(kSessionId, QStringLiteral("NextTrack")));
        QTRY_VERIFY(!f.model.commandPending());
        QVERIFY(f.server.remoteCommandRoutes.at(1).endsWith("/Playing/NextTrack"));
        QVERIFY(!f.model.commandFailed());

        // A session that cannot seek gets no Seek
        QJsonArray sessions =
            QJsonDocument::fromJson(fixture(QStringLiteral("sessions_list"))).array();
        QJsonObject first = sessions.at(0).toObject();
        QJsonObject playState = first.value(QStringLiteral("PlayState")).toObject();
        playState.insert(QStringLiteral("CanSeek"), false);
        first.insert(QStringLiteral("PlayState"), playState);
        sessions.replace(0, first);
        f.server.listingRawBody.insert(QStringLiteral("Sessions"),
                                       QJsonDocument(sessions).toJson());
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Ready);
        f.model.reload();
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Ready);
        QVERIFY(!f.row(0, RemoteSessionsModel::CanSeekRole).toBool());
        QVERIFY(!f.model.seek(kSessionId, 0));
        QCOMPARE(f.server.remoteCommandRoutes.size(), 2);
    }

    void sendsAuthenticatedCommandsAndRefreshesAfterSuccess()
    {
        Fixture f;
        QVERIFY(f.ok);
        QVERIFY(f.model.open());
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Ready);
        QVERIFY(f.model.control(kSessionId, QStringLiteral("Pause")));
        QVERIFY(f.model.commandPending());
        QVERIFY(!f.model.control(kSessionId, QStringLiteral("Stop")));
        QTRY_VERIFY(!f.model.commandPending());
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Ready);
        QCOMPARE(f.server.remoteCommandRoutes.size(), 1);
        QCOMPARE(
            f.server.remoteCommandRoutes.first(),
            QByteArrayLiteral("/jellyfin/Sessions/11111111222233334444555566667777/Playing/Pause"));
        QVERIFY(f.server.remoteCommandAuthorizations.first().contains("MediaBrowser"));
        QVERIFY(!f.model.commandFailed());
        QCOMPARE(f.server.listingRoutes.value(QStringLiteral("Sessions")).size(), 2);
    }

    void failedOrRedirectedCommandsStayVisibleToTheUser()
    {
        Fixture f;
        QVERIFY(f.ok);
        QVERIFY(f.model.open());
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Ready);
        f.server.remoteCommandStatus = 403;
        QVERIFY(f.model.control(kSessionId, QStringLiteral("Stop")));
        QTRY_VERIFY(!f.model.commandPending());
        QVERIFY(f.model.commandFailed());
        QCOMPARE(f.server.listingRoutes.value(QStringLiteral("Sessions")).size(), 1);
        f.server.redirectRemoteCommands = true;
        QVERIFY(f.model.control(kSessionId, QStringLiteral("Stop")));
        QTRY_VERIFY(!f.model.commandPending());
        QVERIFY(f.model.commandFailed());
        QCOMPARE(f.server.remoteCommandRoutes.size(), 2);
    }

    void closingDuringACommandPreventsDuplicateRequestsOnReopen()
    {
        Fixture f;
        QVERIFY(f.ok);
        QVERIFY(f.model.open());
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Ready);
        f.server.holdRemoteCommands = true;
        QVERIFY(f.model.control(kSessionId, QStringLiteral("Pause")));
        QTRY_COMPARE(f.server.remoteCommandRoutes.size(), 1);
        f.model.close();
        QVERIFY(f.model.commandPending());
        QVERIFY(f.model.open());
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Ready);
        QVERIFY(!f.model.control(kSessionId, QStringLiteral("Pause")));
        QCOMPARE(f.server.remoteCommandRoutes.size(), 1);
        f.server.holdRemoteCommands = false;
        f.server.releaseHeld();
        QTRY_VERIFY(!f.model.commandPending());
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Ready);
        QVERIFY(!f.model.commandFailed());
    }

    void aFailedRefreshDropsStaleControls()
    {
        Fixture f;
        QVERIFY(f.ok);
        QVERIFY(f.model.open());
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Ready);
        f.server.listingRawBody.insert(QStringLiteral("Sessions"), QByteArrayLiteral("{}"));
        f.model.reload();
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Failed);
        QCOMPARE(f.model.count(), 0);
        QVERIFY(!f.model.control(kSessionId, QStringLiteral("Stop")));
        f.server.listingRawBody.remove(QStringLiteral("Sessions"));
        f.model.reload();
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Ready);
        QCOMPARE(f.model.count(), 2);
    }

    void closingThePageIgnoresLateRepliesAndClearsControls()
    {
        Fixture f;
        QVERIFY(f.ok);
        f.server.holdListings = true;
        QVERIFY(f.model.open());
        QTRY_COMPARE(f.server.listingRoutes.value(QStringLiteral("Sessions")).size(), 1);
        f.model.close();
        f.server.releaseHeld();
        QTest::qWait(80);
        QCOMPARE(f.model.status(), RemoteSessionsModel::Idle);
        QCOMPARE(f.model.count(), 0);
        QVERIFY(!f.model.control(kSessionId, QStringLiteral("Stop")));
        f.server.holdListings = false;
        QVERIFY(f.model.open());
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Ready);
        QCOMPARE(f.model.count(), 2);
    }

    void aReloadKeepsRowsInPlace()
    {
        Fixture f;
        QVERIFY(f.ok);
        QAbstractItemModelTester tester(&f.model,
                                        QAbstractItemModelTester::FailureReportingMode::QtTest);
        QVERIFY(f.model.open());
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Ready);
        QSignalSpy resets(&f.model, &QAbstractItemModel::modelReset);
        QSignalSpy changes(&f.model, &QAbstractItemModel::dataChanged);
        QSignalSpy inserts(&f.model, &QAbstractItemModel::rowsInserted);
        QSignalSpy removals(&f.model, &QAbstractItemModel::rowsRemoved);

        f.model.reload();
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Ready);
        QCOMPARE(resets.size(), 0);
        QCOMPARE(changes.size(), 0);
        QCOMPARE(f.model.count(), 2);

        // The first session pauses, a new one appears, the idle one goes: the answer lists the new one first
        const QString newId = QStringLiteral("aaaaaaaabbbbccccddddeeeeffff0000");
        const auto playing = [](const QString &id, bool paused) {
            return QJsonObject{
                {QStringLiteral("Id"), id},
                {QStringLiteral("DeviceName"), QStringLiteral("device")},
                {QStringLiteral("SupportsMediaControl"), true},
                {QStringLiteral("NowPlayingItem"),
                 QJsonObject{
                     {QStringLiteral("Name"), QStringLiteral("Title")},
                     {QStringLiteral("Id"), QStringLiteral("f0e1d2c3b4a5968778695a4b3c2d1e0f")}}},
                {QStringLiteral("PlayState"), QJsonObject{{QStringLiteral("IsPaused"), paused}}}};
        };
        f.server.listingRawBody.insert(
            QStringLiteral("Sessions"),
            QJsonDocument(QJsonArray{playing(newId, false), playing(kSessionId, true)})
                .toJson(QJsonDocument::Compact));
        f.model.reload();
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Ready);
        QCOMPARE(resets.size(), 0);
        QVERIFY(changes.size() >= 1);
        QCOMPARE(inserts.size(), 1);
        QCOMPARE(removals.size(), 1);
        QCOMPARE(f.model.count(), 2);
        // The kept row keeps its place, the new one follows it
        QCOMPARE(f.row(0, RemoteSessionsModel::SessionIdRole).toString(), kSessionId);
        QVERIFY(f.row(0, RemoteSessionsModel::PausedRole).toBool());
        QCOMPARE(f.row(0, RemoteSessionsModel::NowPlayingRole).toString(), QStringLiteral("Title"));
        QCOMPARE(f.row(1, RemoteSessionsModel::SessionIdRole).toString(), newId);
    }

    void thisClientIsNoRemoteSession()
    {
        Fixture f;
        QVERIFY(f.ok);
        const auto session = [](const QString &id, const QString &deviceId) {
            return QJsonObject{{QStringLiteral("Id"), id},
                               {QStringLiteral("DeviceId"), deviceId},
                               {QStringLiteral("DeviceName"), QStringLiteral("A device")},
                               {QStringLiteral("Client"), QStringLiteral("Kinefin")}};
        };
        // Our own device id, in another spelling, is left out
        f.server.listingRawBody.insert(
            QStringLiteral("Sessions"),
            QJsonDocument(QJsonArray{session(QStringLiteral("a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1"),
                                             f.client.deviceId().toUpper()),
                                     session(QStringLiteral("b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2"),
                                             QStringLiteral("another-device"))})
                .toJson(QJsonDocument::Compact));
        QVERIFY(f.model.open());
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Ready);
        QCOMPARE(f.model.count(), 1);
        QCOMPARE(f.row(0, RemoteSessionsModel::SessionIdRole).toString(),
                 QStringLiteral("b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2"));
        QCOMPARE(f.row(0, RemoteSessionsModel::DeviceKindRole).toString(),
                 QStringLiteral("computer"));
    }

    void theKindOfDeviceComesFromItsClientAndName_data()
    {
        QTest::addColumn<QString>("client");
        QTest::addColumn<QString>("device");
        QTest::addColumn<QString>("kind");
        QTest::newRow("web") << QStringLiteral("Jellyfin Web") << QStringLiteral("Firefox")
                             << QStringLiteral("browser");
        QTest::newRow("android phone") << QStringLiteral("Jellyfin Android")
                                       << QStringLiteral("Pixel 8") << QStringLiteral("phone");
        QTest::newRow("android tv") << QStringLiteral("Jellyfin Android TV")
                                    << QStringLiteral("SHIELD") << QStringLiteral("tv");
        QTest::newRow("webos") << QStringLiteral("Jellyfin for WebOS") << QStringLiteral("LG")
                               << QStringLiteral("tv");
        QTest::newRow("kodi") << QStringLiteral("Kodi") << QStringLiteral("Living room")
                              << QStringLiteral("tv");
        QTest::newRow("ipad") << QStringLiteral("Swiftfin iOS") << QStringLiteral("iPad")
                              << QStringLiteral("tablet");
        QTest::newRow("iphone") << QStringLiteral("Swiftfin iOS") << QStringLiteral("iPhone")
                                << QStringLiteral("phone");
        QTest::newRow("desktop") << QStringLiteral("Jellyfin Media Player")
                                 << QStringLiteral("workstation") << QStringLiteral("computer");
        QTest::newRow("kinefin") << QStringLiteral("Kinefin") << QStringLiteral("laptop")
                                 << QStringLiteral("computer");
        QTest::newRow("unknown") << QStringLiteral("Some Client") << QStringLiteral("Box")
                                 << QStringLiteral("other");
    }
    void theKindOfDeviceComesFromItsClientAndName()
    {
        QFETCH(QString, client);
        QFETCH(QString, device);
        QFETCH(QString, kind);
        QCOMPARE(RemoteSessionsModel::deviceKind(client, device), kind);
    }

    void aMessageGoesToThePreparedSessionEvenAfterClose()
    {
        Fixture f;
        QVERIFY(f.ok);
        QVERIFY(f.model.open());
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Ready);
        QSignalSpy sent(&f.model, &RemoteSessionsModel::messageSent);
        QSignalSpy failed(&f.model, &RemoteSessionsModel::messageFailed);
        // Nothing goes before a session is chosen, and only one that lists DisplayMessage is
        QVERIFY(!f.model.sendMessage(QStringLiteral("Hi")));
        QVERIFY(!f.model.prepareMessage(kIdleSessionId));
        QVERIFY(!f.model.prepareMessage(QStringLiteral("wrong-id")));
        QVERIFY(f.model.prepareMessage(kSessionId));
        QCOMPARE(f.model.messageTargetName(), QStringLiteral("Kinefin test"));

        // Remote Sessions gives way to the message dialog: the target stays, one message goes at a time
        f.model.close();
        QVERIFY(f.model.sendMessage(QStringLiteral("Hi")));
        QVERIFY(!f.model.sendMessage(QStringLiteral("Again")));
        QTRY_COMPARE(sent.size(), 1);
        QCOMPARE(sent.constFirst().at(0).toString(), QStringLiteral("Kinefin test"));
        QCOMPARE(f.server.sessionMessageRoutes.size(), 1);
        QVERIFY(f.server.sessionMessageRoutes.constFirst().endsWith(
            "/Sessions/11111111222233334444555566667777/Message"));
        // The answer ends the target; choosing one needs the dialog open
        QVERIFY(f.model.messageTargetName().isEmpty());
        QVERIFY(!f.model.sendMessage(QStringLiteral("Again")));
        QVERIFY(!f.model.prepareMessage(kSessionId));

        // A refusal of the server is a failure that names the device
        QVERIFY(f.model.open());
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Ready);
        f.server.sessionMessageStatus = 403;
        QVERIFY(f.model.prepareMessage(kSessionId));
        QVERIFY(f.model.sendMessage(QStringLiteral("Hi")));
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed.constFirst().at(0).toString(), QStringLiteral("Kinefin test"));
        QCOMPARE(sent.size(), 1);

        // The end of the session forgets the target
        QVERIFY(f.model.prepareMessage(kSessionId));
        f.client.forgetSession();
        QVERIFY(f.model.messageTargetName().isEmpty());
        QVERIFY(!f.model.sendMessage(QStringLiteral("Hi")));
        QCOMPARE(f.server.sessionMessageRoutes.size(), 2);
    }

    void thisDevicesSessionIsKeptOnlyForWhoWatchesAlong()
    {
        Fixture f;
        QVERIFY(f.ok);
        QJsonObject own = sessionEntry(QStringLiteral("c1c1c1c1c1c1c1c1c1c1c1c1c1c1c1c1"),
                                       f.client.deviceId(), kSignedInUserId);
        own.insert(QStringLiteral("AdditionalUsers"),
                   QJsonArray{watcher(kViewerId, QStringLiteral("Viewer\nOne")),
                              watcher(QStringLiteral("../bad"), QStringLiteral("Bad")),
                              watcher(kEditorId, QString())});
        QJsonObject other = sessionEntry(kSessionId, QStringLiteral("tv"), kViewerId);
        other.insert(QStringLiteral("AdditionalUsers"),
                     QJsonArray{watcher(kEditorId, QStringLiteral("<b>Editor</b> Two"))});
        f.server.listingRawBody.insert(QStringLiteral("Sessions"),
                                       QJsonDocument(QJsonArray{own, other}).toJson());
        QSignalSpy ownChanges(&f.model, &RemoteSessionsModel::ownSessionChanged);
        QVERIFY(f.model.open());
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Ready);
        // The own session is no row, but who watches along on it is kept: a valid id with a name, on one line
        QCOMPARE(f.model.count(), 1);
        QCOMPARE(f.model.ownSessionId(), QStringLiteral("c1c1c1c1c1c1c1c1c1c1c1c1c1c1c1c1"));
        QCOMPARE(
            f.model.ownAdditionalUsers(),
            (QVariantList{QVariantMap{{QStringLiteral("id"), kViewerId},
                                      {QStringLiteral("name"), QStringLiteral("Viewer One")}}}));
        QCOMPARE(ownChanges.size(), 1);
        // A row's list keeps its markup as text: the view shows it as plain text
        const QVariantList rowUsers = f.row(0, RemoteSessionsModel::AdditionalUsersRole).toList();
        QCOMPARE(rowUsers.size(), 1);
        QCOMPARE(rowUsers.at(0).toMap().value(QStringLiteral("name")).toString(),
                 QStringLiteral("<b>Editor</b> Two"));
        QVERIFY(f.row(0, RemoteSessionsModel::WatchableRole).toBool());
        // A failed refresh forgets it, like the rows
        f.server.listingRawBody.insert(QStringLiteral("Sessions"), QByteArrayLiteral("{}"));
        f.model.reload();
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Failed);
        QVERIFY(f.model.ownSessionId().isEmpty());
        QVERIFY(f.model.ownAdditionalUsers().isEmpty());
    }

    void anAdministratorChoosesAmongTheUsersOfTheServer()
    {
        Fixture f;
        QVERIFY(f.ok);
        QJsonObject own = sessionEntry(QStringLiteral("c1c1c1c1c1c1c1c1c1c1c1c1c1c1c1c1"),
                                       f.client.deviceId(), kSignedInUserId);
        own.insert(QStringLiteral("AdditionalUsers"),
                   QJsonArray{watcher(kEditorId, QStringLiteral("Editor Two"))});
        QJsonArray sessions =
            QJsonDocument::fromJson(fixture(QStringLiteral("sessions_list"))).array();
        sessions.append(own);
        f.server.listingRawBody.insert(QStringLiteral("Sessions"),
                                       QJsonDocument(sessions).toJson());
        QVERIFY(f.model.open());
        QTRY_COMPARE(f.model.serverUsers().size(), 3);
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Ready);
        QCOMPARE(f.server.usersListRoutes.size(), 1);
        QVERIFY(f.server.usersListRoutes.constFirst().contains("isDisabled=false"));
        // Every user but the session's own, checked when they watch along
        QCOMPARE(choiceIds(f.model.watchChoices(kSessionId)), (QStringList{kViewerId, kEditorId}));
        QCOMPARE(choiceIds(f.model.watchChoices(f.model.ownSessionId())),
                 (QStringList{kViewerId, kEditorId + QStringLiteral("*")}));
        QVERIFY(f.model.watchChoices(QStringLiteral("wrong-id")).isEmpty());

        // Only an offered user, added when unchecked and taken off when checked
        QVERIFY(!f.model.setSessionUser(kSessionId, kSignedInUserId, true));
        QVERIFY(!f.model.setSessionUser(kSessionId, kViewerId, false));
        QVERIFY(!f.model.setSessionUser(f.model.ownSessionId(), kEditorId, true));
        QVERIFY(f.model.setSessionUser(kSessionId, kViewerId, true));
        QVERIFY(f.model.commandPending());
        QVERIFY(!f.model.setSessionUser(f.model.ownSessionId(), kEditorId, false));
        QTRY_VERIFY(!f.model.commandPending());
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Ready);
        QVERIFY(f.model.setSessionUser(f.model.ownSessionId(), kEditorId, false));
        QTRY_VERIFY(!f.model.commandPending());
        QCOMPARE(
            f.server.sessionUserRequests,
            (QList<QByteArray>{
                QByteArrayLiteral("POST /jellyfin/Sessions/11111111222233334444555566667777/User/"
                                  "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa1"),
                QByteArrayLiteral("DELETE /jellyfin/Sessions/c1c1c1c1c1c1c1c1c1c1c1c1c1c1c1c1/"
                                  "User/bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb2")}));
        QVERIFY(!f.model.commandFailed());
        QCOMPARE(f.model.failedUserChangeStatus(), -1);

        // A refusal says what the server answered, until the next command
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Ready);
        f.server.sessionUserStatus = 403;
        QVERIFY(f.model.setSessionUser(kSessionId, kEditorId, true));
        QTRY_VERIFY(!f.model.commandPending());
        QVERIFY(f.model.commandFailed());
        QCOMPARE(f.model.failedUserChangeStatus(), 403);
        QVERIFY(f.model.control(kSessionId, QStringLiteral("Stop")));
        QCOMPARE(f.model.failedUserChangeStatus(), -1);

        // Closing forgets the users, and a list that fails to load says so
        QTRY_VERIFY(!f.model.commandPending());
        f.model.close();
        QVERIFY(f.model.serverUsers().isEmpty());
        f.server.usersListStatus = 500;
        QVERIFY(f.model.open());
        QTRY_VERIFY(f.model.usersFailed());
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Ready);
        QVERIFY(f.model.watchChoices(kSessionId).isEmpty());
    }

    void anyoneElseCanOnlyAddThemselvesToAnotherUsersSession()
    {
        Fixture f(false);
        QVERIFY(f.ok);
        QVERIFY(!f.client.isAdministrator());
        const QString theirs = QStringLiteral("a2a2a2a2a2a2a2a2a2a2a2a2a2a2a2a2");
        f.server.listingRawBody.insert(
            QStringLiteral("Sessions"),
            QJsonDocument(
                QJsonArray{sessionEntry(theirs, QStringLiteral("tv"), kViewerId),
                           sessionEntry(kSessionId, QStringLiteral("phone"), kSignedInUserId),
                           sessionEntry(kIdleSessionId, QStringLiteral("kiosk"), QString())})
                .toJson());
        QVERIFY(f.model.open());
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Ready);
        // No users are read for someone who is not an administrator
        QTest::qWait(50);
        QVERIFY(f.server.usersListRoutes.isEmpty());
        QVERIFY(f.model.serverUsers().isEmpty());
        // Themselves on another user's session; nothing on their own or on one without a user
        QVERIFY(f.row(0, RemoteSessionsModel::WatchableRole).toBool());
        QVERIFY(!f.row(1, RemoteSessionsModel::WatchableRole).toBool());
        QVERIFY(!f.row(2, RemoteSessionsModel::WatchableRole).toBool());
        const QVariantList choices = f.model.watchChoices(theirs);
        QCOMPARE(choiceIds(choices), QStringList{kSignedInUserId});
        QCOMPARE(choices.at(0).toMap().value(QStringLiteral("name")).toString(),
                 f.client.userName());
        QVERIFY(f.model.watchChoices(kSessionId).isEmpty());
        QVERIFY(f.model.watchChoices(kIdleSessionId).isEmpty());
        QVERIFY(!f.model.setSessionUser(theirs, kEditorId, true));
        QVERIFY(f.model.setSessionUser(theirs, kSignedInUserId, true));
        QTRY_COMPARE(f.server.sessionUserRequests.size(), 1);
        QVERIFY(f.server.sessionUserRequests.constFirst().startsWith("POST "));
        QVERIFY(f.server.sessionUserRequests.constFirst().endsWith(
            QByteArray("/User/" + kSignedInUserId.toLatin1())));
    }

    void expiredAuthenticationClearsTheSessionList()
    {
        Fixture f;
        QVERIFY(f.ok);
        QVERIFY(f.model.open());
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Ready);
        f.server.denyListings = true;
        f.model.reload();
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Idle);
        QCOMPARE(f.model.count(), 0);
        QVERIFY(!f.model.commandPending());
    }

    void theCastTargetsAreTheOtherSessionsThatTakeAVideo()
    {
        Fixture f;
        QVERIFY(f.ok);
        QAbstractItemModelTester tester(&f.targets,
                                        QAbstractItemModelTester::FailureReportingMode::QtTest);
        const QString me = f.client.userId();
        const QString someoneElse = QStringLiteral("0123456789abcdef0123456789abcdef");
        const QString tv = QStringLiteral("b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2");
        const QString den = QStringLiteral("e5e5e5e5e5e5e5e5e5e5e5e5e5e5e5e5");
        QJsonArray sessions;
        // This very client, in another spelling of its device id
        sessions.append(sessionEntry(QStringLiteral("a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1"),
                                     f.client.deviceId().toUpper(), me));
        sessions.append(sessionEntry(tv, QStringLiteral("tv"), me));
        // No remote control, audio only, a bad id: none of them can start a movie
        sessions.append(sessionEntry(QStringLiteral("c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3"),
                                     QStringLiteral("web"), me, false));
        sessions.append(sessionEntry(QStringLiteral("d4d4d4d4d4d4d4d4d4d4d4d4d4d4d4d4"),
                                     QStringLiteral("speaker"), me, true,
                                     QJsonArray{QStringLiteral("Audio")}));
        sessions.append(sessionEntry(QStringLiteral("bad/id"), QStringLiteral("odd"), me));
        sessions.append(sessionEntry(den, QStringLiteral("den"), someoneElse));
        f.server.listingRawBody.insert(QStringLiteral("Sessions"),
                                       QJsonDocument(sessions).toJson(QJsonDocument::Compact));
        f.targets.reload();
        QCOMPARE(f.targets.status(), SessionTargetsModel::Loading);
        QTRY_COMPARE(f.targets.status(), SessionTargetsModel::Ready);
        QCOMPARE(f.targets.count(), 2);
        QCOMPARE(f.target(0, SessionTargetsModel::SessionIdRole).toString(), tv);
        QCOMPARE(f.target(0, SessionTargetsModel::DeviceNameRole).toString(),
                 QStringLiteral("Device tv"));
        QCOMPARE(f.target(0, SessionTargetsModel::ClientNameRole).toString(),
                 QStringLiteral("Jellyfin Android TV"));
        QCOMPARE(f.target(0, SessionTargetsModel::DeviceKindRole).toString(), QStringLiteral("tv"));
        QVERIFY(!f.target(0, SessionTargetsModel::OtherUserRole).toBool());
        // A user the server lets control other users' sessions sees their apps too, and the row says whose it is
        QCOMPARE(f.target(1, SessionTargetsModel::SessionIdRole).toString(), den);
        QVERIFY(f.target(1, SessionTargetsModel::OtherUserRole).toBool());
        QCOMPARE(f.target(1, SessionTargetsModel::UserNameRole).toString(),
                 QStringLiteral("user den"));
        QVERIFY(f.server.lastListingRoute.value(QStringLiteral("Sessions"))
                    .contains("controllableByUserId="));
        // The Remote Sessions model, closed, took nothing of this answer
        QCOMPARE(f.model.count(), 0);
        QCOMPARE(f.model.status(), RemoteSessionsModel::Idle);
    }

    void aCastTargetGetsTheItemWithItsVersionAndTracks()
    {
        Fixture f;
        QVERIFY(f.ok);
        QSignalSpy succeeded(&f.targets, &SessionTargetsModel::playSucceeded);
        QSignalSpy failed(&f.targets, &SessionTargetsModel::playFailed);
        // Before an answer no session is a target
        QVERIFY(!f.targets.play(kSessionId, kMovieId, 0, {}, -1, -2));
        f.targets.reload();
        QTRY_COMPARE(f.targets.status(), SessionTargetsModel::Ready);
        // The fixture's first session takes commands and plays video; the browser takes no commands
        QCOMPARE(f.targets.count(), 1);
        QVERIFY(!f.targets.play(kIdleSessionId, kMovieId, 0, {}, -1, -2));
        QVERIFY(!f.targets.play(kSessionId, QStringLiteral("bad id"), 0, {}, -1, -2));
        QCOMPARE(f.server.sessionPlayRoutes.size(), 0);

        const QString source = QStringLiteral("a1b2c3d4e5f60718293a4b5c6d7e8f90");
        QVERIFY(f.targets.play(kSessionId, kMovieId, 2'340'000'000, source, 2, 3));
        QTRY_COMPARE(succeeded.size(), 1);
        QCOMPARE(succeeded.constFirst().at(0).toString(), kSessionId);
        QCOMPARE(succeeded.constFirst().at(1).toString(), QStringLiteral("Kinefin test"));
        QCOMPARE(f.server.sessionPlayRoutes.size(), 1);
        const QUrlQuery wire =
            FakeJellyfin::capturedListingQuery(f.server.sessionPlayRoutes.constFirst());
        QCOMPARE(wire.queryItemValue(QStringLiteral("itemIds")), kMovieId);
        QCOMPARE(wire.queryItemValue(QStringLiteral("startPositionTicks")),
                 QStringLiteral("2340000000"));
        QCOMPARE(wire.queryItemValue(QStringLiteral("mediaSourceId")), source);
        QCOMPARE(wire.queryItemValue(QStringLiteral("audioStreamIndex")), QStringLiteral("2"));
        QCOMPARE(wire.queryItemValue(QStringLiteral("subtitleStreamIndex")), QStringLiteral("3"));

        // The row may be gone when the server refuses: the name still comes back with the failure
        f.server.sessionPlayStatus = 400;
        QVERIFY(f.targets.play(kSessionId, kMovieId, 0, {}, -1, -2));
        f.targets.clear();
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed.constFirst().at(1).toString(), QStringLiteral("Kinefin test"));
        QCOMPARE(succeeded.size(), 1);
    }

    void aClosedCastDialogIgnoresTheLateAnswerAndALostSessionEmptiesIt()
    {
        Fixture f;
        QVERIFY(f.ok);
        f.server.holdListings = true;
        f.targets.reload();
        QTRY_COMPARE(f.server.listingRoutes.value(QStringLiteral("Sessions")).size(), 1);
        f.targets.clear();
        f.server.holdListings = false;
        f.server.releaseHeld();
        QTest::qWait(80);
        QCOMPARE(f.targets.status(), SessionTargetsModel::Idle);
        QCOMPARE(f.targets.count(), 0);

        f.targets.reload();
        QTRY_COMPARE(f.targets.status(), SessionTargetsModel::Ready);
        QCOMPARE(f.targets.count(), 1);
        // A listing that fails leaves no stale target
        f.server.listingRawBody.insert(QStringLiteral("Sessions"), QByteArrayLiteral("{}"));
        f.targets.reload();
        QTRY_COMPARE(f.targets.status(), SessionTargetsModel::Failed);
        QCOMPARE(f.targets.count(), 0);
        QVERIFY(!f.targets.play(kSessionId, kMovieId, 0, {}, -1, -2));
        // A 401 ends the session: the list empties and stays idle
        f.server.listingRawBody.remove(QStringLiteral("Sessions"));
        f.targets.reload();
        QTRY_COMPARE(f.targets.count(), 1);
        f.server.denyListings = true;
        f.targets.reload();
        QTRY_COMPARE(f.targets.status(), SessionTargetsModel::Idle);
        QCOMPARE(f.targets.count(), 0);
    }

    // Users who show alike once case is set aside each get the last four characters of their user id (lower case), the same user on two devices gets the same label, a name that is alone stays as it is, and every name follows the rule of the user names: a control character is a space, a character that hides text is U+FFFD
    void sessionUsersThatLookAlikeGetTheEndOfTheirId()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QString other = QStringLiteral("c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3");
        const QString third = QStringLiteral("d4d4d4d4d4d4d4d4d4d4d4d4d4d4d4d4");
        const auto entry = [](int n, const QString &userId, const QString &name) {
            return withUserName(sessionEntry(QStringLiteral("%1").arg(n, 32, 16, QLatin1Char('0')),
                                             QStringLiteral("device-%1").arg(n), userId),
                                name);
        };
        const QJsonObject anna = entry(1, kViewerId, QStringLiteral("Anna"));
        const QJsonObject annaAgain = entry(3, kViewerId, QStringLiteral("Anna"));
        f.server.listingRawBody.insert(
            QStringLiteral("Sessions"),
            QJsonDocument(QJsonArray{anna, entry(2, kEditorId, QStringLiteral("ANNA")), annaAgain,
                                     entry(4, kSignedInUserId, QStringLiteral("Bob")),
                                     entry(5, other, QStringLiteral("Bo\nb")),
                                     entry(6, third, QStringLiteral("Cleo\u2060"))})
                .toJson(QJsonDocument::Compact));
        QVERIFY(f.model.open());
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Ready);
        const QStringList expected{QStringLiteral("Anna (aaa1)"), QStringLiteral("ANNA (bbb2)"),
                                   QStringLiteral("Anna (aaa1)"), QStringLiteral("Bob"),
                                   QStringLiteral("Bo b"),        QStringLiteral("Cleo\ufffd")};
        QCOMPARE(f.model.count(), int(expected.size()));
        for (int row = 0; row < expected.size(); ++row)
            QCOMPARE(f.row(row, RemoteSessionsModel::UserNameRole).toString(), expected.at(row));

        // The sessions of the other users go: the two of one user that are left show no end of an id
        f.server.listingRawBody.insert(
            QStringLiteral("Sessions"),
            QJsonDocument(QJsonArray{anna, annaAgain}).toJson(QJsonDocument::Compact));
        f.model.reload();
        QTRY_COMPARE(f.model.count(), 2);
        QTRY_COMPARE(f.row(0, RemoteSessionsModel::UserNameRole).toString(),
                     QStringLiteral("Anna"));
        QCOMPARE(f.row(1, RemoteSessionsModel::UserNameRole).toString(), QStringLiteral("Anna"));
    }

    // The users who watch along are told apart within the list of one session, and only there: a lone "Anna" in the list of another session stays as it is
    void usersWatchingAlongThatLookAlikeGetTheEndOfTheirId()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QString other = QStringLiteral("c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3");
        QJsonObject own = sessionEntry(QStringLiteral("c1c1c1c1c1c1c1c1c1c1c1c1c1c1c1c1"),
                                       f.client.deviceId(), kSignedInUserId);
        own.insert(QStringLiteral("AdditionalUsers"),
                   QJsonArray{watcher(kViewerId, QStringLiteral("Anna")),
                              watcher(kEditorId, QStringLiteral("ANNA")),
                              watcher(other, QStringLiteral("Bob"))});
        QJsonObject theirs = sessionEntry(kSessionId, QStringLiteral("tv"), other);
        theirs.insert(QStringLiteral("AdditionalUsers"),
                      QJsonArray{watcher(kViewerId, QStringLiteral("Anna")),
                                 watcher(kEditorId, QStringLiteral("Bo\nb"))});
        f.server.listingRawBody.insert(QStringLiteral("Sessions"),
                                       QJsonDocument(QJsonArray{own, theirs}).toJson());
        QVERIFY(f.model.open());
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Ready);
        QCOMPARE(f.model.count(), 1);
        QCOMPARE(f.model.ownAdditionalUsers(),
                 (QVariantList{shownUser(kViewerId, QStringLiteral("Anna (aaa1)")),
                               shownUser(kEditorId, QStringLiteral("ANNA (bbb2)")),
                               shownUser(other, QStringLiteral("Bob"))}));
        QCOMPARE(f.row(0, RemoteSessionsModel::AdditionalUsersRole).toList(),
                 (QVariantList{shownUser(kViewerId, QStringLiteral("Anna")),
                               shownUser(kEditorId, QStringLiteral("Bo b"))}));
    }

    // The names of the users an administrator may add are told apart among the users offered for that session: the session's own user is no choice, so a look-alike of that user takes no end of an id; the ids, their order and the checked ones are those of the users
    void theUsersOfTheServerThatLookAlikeAreToldApartInTheChoices()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QString other = QStringLiteral("c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3");
        const QString ownId = QStringLiteral("c1c1c1c1c1c1c1c1c1c1c1c1c1c1c1c1");
        const QString viewerSession = QStringLiteral("a2a2a2a2a2a2a2a2a2a2a2a2a2a2a2a2");
        QJsonObject own = sessionEntry(ownId, f.client.deviceId(), kSignedInUserId);
        own.insert(QStringLiteral("AdditionalUsers"),
                   QJsonArray{watcher(kEditorId, QStringLiteral("ANNA"))});
        f.server.listingRawBody.insert(
            QStringLiteral("Sessions"),
            QJsonDocument(
                QJsonArray{sessionEntry(kSessionId, QStringLiteral("tv"), kSignedInUserId),
                           sessionEntry(viewerSession, QStringLiteral("kiosk"), kViewerId), own})
                .toJson());
        const auto user = [](const QString &id, const QString &name) {
            return QJsonObject{{QStringLiteral("Id"), id}, {QStringLiteral("Name"), name}};
        };
        f.server.usersListRawBody =
            QJsonDocument(QJsonArray{user(kViewerId, QStringLiteral("Anna")),
                                     user(kEditorId, QStringLiteral("ANNA")),
                                     user(other, QStringLiteral("Bob")),
                                     user(kSignedInUserId, QStringLiteral("Carol"))})
                .toJson(QJsonDocument::Compact);
        QVERIFY(f.model.open());
        QTRY_COMPARE(f.model.serverUsers().size(), 4);
        QTRY_COMPARE(f.model.status(), RemoteSessionsModel::Ready);
        // The list of the server itself keeps the names as they are
        QCOMPARE(f.model.serverUsers().at(0).toMap().value(QStringLiteral("name")).toString(),
                 QStringLiteral("Anna"));

        const QStringList shown{QStringLiteral("Anna (aaa1)"), QStringLiteral("ANNA (bbb2)"),
                                QStringLiteral("Bob")};
        const QVariantList choices = f.model.watchChoices(kSessionId);
        QCOMPARE(choiceIds(choices), (QStringList{kViewerId, kEditorId, other}));
        QCOMPARE(choiceNames(choices), shown);
        const QVariantList ownChoices = f.model.watchChoices(ownId);
        QCOMPARE(choiceIds(ownChoices),
                 (QStringList{kViewerId, kEditorId + QStringLiteral("*"), other}));
        QCOMPARE(choiceNames(ownChoices), shown);
        // The user of the kiosk is no choice for it: the other "Anna" is alone then
        const QVariantList kiosk = f.model.watchChoices(viewerSession);
        QCOMPARE(choiceIds(kiosk), (QStringList{kEditorId, other, kSignedInUserId}));
        QCOMPARE(choiceNames(kiosk), (QStringList{QStringLiteral("ANNA"), QStringLiteral("Bob"),
                                                  QStringLiteral("Carol")}));
    }

    // The same rule for the apps the Cast dialog lists: users who show alike get the end of their user id, the same user on two devices the same label, and a name that is alone or empty stays as it is
    void castTargetUsersThatLookAlikeGetTheEndOfTheirId()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QString me = f.client.userId();
        QCOMPARE(me, kSignedInUserId);
        const QString someoneElse = QStringLiteral("0123456789abcdef0123456789abcdef");
        const QString third = QStringLiteral("d4d4d4d4d4d4d4d4d4d4d4d4d4d4d4d4");
        const auto target = [](int n, const QString &userId, const QString &name) {
            return withUserName(sessionEntry(QStringLiteral("%1").arg(n, 32, 16, QLatin1Char('0')),
                                             QStringLiteral("device-%1").arg(n), userId),
                                name);
        };
        f.server.listingRawBody.insert(
            QStringLiteral("Sessions"),
            QJsonDocument(QJsonArray{target(1, me, QStringLiteral("Anna")),
                                     target(2, someoneElse, QStringLiteral("ANNA")),
                                     target(3, me, QStringLiteral("Anna")),
                                     target(4, third, QStringLiteral("Bob")),
                                     target(5, QString(), QString())})
                .toJson(QJsonDocument::Compact));
        f.targets.reload();
        QTRY_COMPARE(f.targets.status(), SessionTargetsModel::Ready);
        const QStringList expected{QStringLiteral("Anna (c96a)"), QStringLiteral("ANNA (cdef)"),
                                   QStringLiteral("Anna (c96a)"), QStringLiteral("Bob"), QString()};
        QCOMPARE(f.targets.count(), int(expected.size()));
        for (int row = 0; row < expected.size(); ++row)
            QCOMPARE(f.target(row, SessionTargetsModel::UserNameRole).toString(), expected.at(row));
        // The Remote Sessions model, closed, took nothing of this answer
        QCOMPARE(f.model.count(), 0);
    }
};

QTEST_GUILESS_MAIN(TestRemoteSessionsModel)
#include "test_remote_sessions_model.moc"
