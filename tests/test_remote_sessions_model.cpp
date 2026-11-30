// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The Remote Sessions dialog's bound, read-only session snapshot and authenticated command path, and the Jellyfin apps the Cast dialog starts an item on
#include "FakeJellyfin.h"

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

struct Fixture {
    Fixture() { ok = server.listen() && login(client, server); }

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
        QVERIFY(!f.client.sendSessionPlaystate(kSessionId, QStringLiteral("NextTrack")));
        QVERIFY(!f.client.sendSessionPlaystate(QStringLiteral("../bad"), QStringLiteral("Pause")));
        QCOMPARE(f.server.remoteCommandRoutes.size(), 0);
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
};

QTEST_GUILESS_MAIN(TestRemoteSessionsModel)
#include "test_remote_sessions_model.moc"
