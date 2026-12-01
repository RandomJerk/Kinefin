// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The rights and the sharing of one playlist against the fake server: who owns it, who may only view it, the names of the shares, the users still to share with, and the owner's changes, one at a time and each followed by a read
#include "FakeJellyfin.h"

#include "api/JellyfinClient.h"
#include "models/PlaylistSharingModel.h"

#include <QSignalSpy>
#include <QtTest/QtTest>

#include <algorithm>

using Kinefin::PlaylistSharingModel;

namespace {
// The users of the users_list fixture: the signed-in fixture user, a hidden one and one whose name holds markup
const QString kSelf = QStringLiteral("d5ed5d4e2e5447b58e9f2b6f7bd5c96a");
const QString kViewer = QStringLiteral("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa1");
const QString kEditor = QStringLiteral("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb2");
// A user the fixture does not list
const QString kStranger = QStringLiteral("eeeeeeeeeeeeeeeeeeeeeeeeeeeeeee5");

QStringList idsOf(const QVariantList &users)
{
    QStringList ids;
    for (const QVariant &user : users)
        ids.append(user.toMap().value(QStringLiteral("userId")).toString());
    return ids;
}

struct Fixture {
    Fixture() { ok = server.listen() && login(client, server); }
    // The sharing reads the fake saw, by route ending
    int sharingReads(const QByteArray &ending) const
    {
        return int(std::count_if(server.playlistRequests.cbegin(), server.playlistRequests.cend(),
                                 [&ending](const auto &request) {
                                     return request.method == "GET"
                                            && request.route.endsWith(ending);
                                 }));
    }

    FakeJellyfin server;
    Kinefin::JellyfinClient client;
    PlaylistSharingModel model{&client};
    bool ok = false;
};
} // namespace

class TestPlaylistSharingModel : public QObject {
    Q_OBJECT
  private Q_SLOTS:
    void theOwnerReadsTheSharesAndTheUsersStillToShareWith()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QString playlist = f.server.seedPlaylist(QStringLiteral("Mine"), {});
        f.server.playlistById(playlist)->shares = {{kViewer, false}, {kStranger, true}};
        f.model.load(playlist);
        QCOMPARE(f.model.status(), PlaylistSharingModel::Loading);
        QVERIFY(!f.model.owner() && !f.model.readOnly());
        QTRY_COMPARE(f.model.status(), PlaylistSharingModel::Ready);
        QVERIFY(f.model.owner());
        QVERIFY(!f.model.readOnly());
        QVERIFY(!f.model.openAccess());
        QCOMPARE(idsOf(f.model.shares()), (QStringList{kViewer, kStranger}));
        // The names come with the users of the server; one it does not list stays nameless
        QVERIFY(f.model.shares()
                    .constFirst()
                    .toMap()
                    .value(QStringLiteral("name"))
                    .toString()
                    .isEmpty());
        QVERIFY(f.model.candidates().isEmpty());
        f.model.loadUsers();
        QTRY_COMPARE(f.model.usersStatus(), PlaylistSharingModel::Ready);
        QCOMPARE(f.model.shares().at(0).toMap().value(QStringLiteral("name")).toString(),
                 QStringLiteral("Viewer One"));
        QVERIFY(f.model.shares().at(1).toMap().value(QStringLiteral("name")).toString().isEmpty());
        QVERIFY(f.model.shares().at(1).toMap().value(QStringLiteral("canEdit")).toBool());
        // Neither the owner nor a user already shared with is offered
        QCOMPARE(idsOf(f.model.candidates()), QStringList{kEditor});
        QCOMPARE(f.model.candidates().constFirst().toMap().value(QStringLiteral("name")).toString(),
                 QStringLiteral("<b>Editor</b> Two"));
        QCOMPARE(f.sharingReads("/Users/" + kSelf.toUtf8()), 0);
    }

    void aUserItIsSharedWithMayEditOrOnlyView()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QString playlist = f.server.seedPlaylist(QStringLiteral("Theirs"), {});
        f.server.playlistById(playlist)->ownerId = kEditor;
        f.server.playlistById(playlist)->shares = {{kSelf, true}};
        f.model.load(playlist);
        QTRY_COMPARE(f.model.status(), PlaylistSharingModel::Ready);
        QVERIFY(!f.model.owner());
        QVERIFY(!f.model.readOnly());
        QCOMPARE(f.sharingReads("/Users"), 1);
        QCOMPARE(f.sharingReads("/Users/" + kSelf.toUtf8()), 1);
        QVERIFY(f.model.shares().isEmpty());
        QVERIFY(f.client.isAuthenticated());

        // Shared for viewing only, then not shared at all but open to every user: read-only both times
        f.server.playlistById(playlist)->shares = {{kSelf, false}};
        f.model.load(playlist);
        QTRY_COMPARE(f.model.status(), PlaylistSharingModel::Ready);
        QVERIFY(f.model.readOnly());
        f.server.playlistById(playlist)->shares.clear();
        f.server.playlistById(playlist)->openAccess = true;
        f.model.load(playlist);
        QTRY_COMPARE(f.model.status(), PlaylistSharingModel::Ready);
        QVERIFY(f.model.readOnly());
        QVERIFY(f.model.openAccess());
        QVERIFY(!f.model.owner());
        // A viewer changes nothing, and nothing is sent
        const qsizetype requests = f.server.playlistRequests.size();
        QVERIFY(!f.model.share(kViewer, false));
        QVERIFY(!f.model.setPublic(false));
        QVERIFY(!f.model.unshare(kViewer));
        QCOMPARE(f.server.playlistRequests.size(), requests);
    }

    // A probe that fails for another reason than a refusal leaves the rights unknown: the page then behaves as for an owner
    void aFailedProbeLeavesTheRightsUnknown()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QString playlist = f.server.seedPlaylist(QStringLiteral("Mine"), {});
        f.server.playlistUsersStatus = 500;
        f.model.load(playlist);
        QTRY_COMPARE(f.model.status(), PlaylistSharingModel::Failed);
        QVERIFY(!f.model.owner());
        QVERIFY(!f.model.readOnly());
        // Read again once the server answers: the rights come in
        f.server.playlistUsersStatus = 0;
        f.model.load(playlist);
        QTRY_COMPARE(f.model.status(), PlaylistSharingModel::Ready);
        QVERIFY(f.model.owner());
        // A failed read of the playlist itself fails the load too
        f.server.playlistEntriesStatus = 500;
        f.model.load(playlist);
        QTRY_COMPARE(f.model.status(), PlaylistSharingModel::Failed);
        QVERIFY(f.model.owner());
        // The users of the server failing is a status of its own
        f.server.usersListStatus = 500;
        f.model.loadUsers();
        QTRY_COMPARE(f.model.usersStatus(), PlaylistSharingModel::Failed);
    }

    void theOwnersChangesGoOneAtATimeAndAreReadBack()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QString playlist = f.server.seedPlaylist(QStringLiteral("Mine"), {});
        f.model.load(playlist);
        QTRY_COMPARE(f.model.status(), PlaylistSharingModel::Ready);
        QVERIFY(f.model.owner());

        QVERIFY(f.model.share(kEditor, true));
        QVERIFY(f.model.writing());
        QVERIFY(!f.model.share(kViewer, false));
        QVERIFY(!f.model.setPublic(true));
        QTRY_VERIFY(!f.model.writing());
        QTRY_COMPARE(f.model.status(), PlaylistSharingModel::Ready);
        QCOMPARE(idsOf(f.model.shares()), QStringList{kEditor});
        QVERIFY(f.model.shares().constFirst().toMap().value(QStringLiteral("canEdit")).toBool());

        // The same call changes what a user may do
        QVERIFY(f.model.share(kEditor, false));
        QTRY_VERIFY(!f.model.writing());
        QTRY_VERIFY(!f.server.playlistById(playlist)->shares.constFirst().canEdit);
        QTRY_VERIFY(
            !f.model.shares().constFirst().toMap().value(QStringLiteral("canEdit")).toBool());

        QVERIFY(f.model.setPublic(true));
        QTRY_VERIFY(f.model.openAccess());
        QVERIFY(f.server.playlistById(playlist)->openAccess);

        QVERIFY(f.model.unshare(kEditor));
        QTRY_VERIFY(!f.model.writing());
        QTRY_VERIFY(f.model.shares().isEmpty());
        QCOMPARE(f.model.writeError(), PlaylistSharingModel::NoWriteError);

        // The owner never shares with themselves
        QVERIFY(!f.model.share(kSelf, true));
    }

    void aRefusedChangeSaysWhyAndReadsTheSharingAgain()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QString playlist = f.server.seedPlaylist(QStringLiteral("Mine"), {});
        f.model.load(playlist);
        QTRY_COMPARE(f.model.status(), PlaylistSharingModel::Ready);
        const int reads = f.sharingReads("/Users");
        f.server.playlistWriteStatus = 403;
        QVERIFY(f.model.share(kEditor, true));
        QTRY_COMPARE(f.model.writeError(), PlaylistSharingModel::WriteForbidden);
        QTRY_COMPARE(f.sharingReads("/Users"), reads + 1);
        f.server.playlistWriteStatus = 500;
        QVERIFY(f.model.setPublic(true));
        QTRY_COMPARE(f.model.writeError(), PlaylistSharingModel::WriteFailed);
        // The next change clears it
        f.server.playlistWriteStatus = 0;
        QTRY_VERIFY(!f.model.writing());
        QVERIFY(f.model.setPublic(true));
        QCOMPARE(f.model.writeError(), PlaylistSharingModel::NoWriteError);
        QTRY_VERIFY(f.model.openAccess());
    }

    // Another playlist forgets the first; close() and the end of the session drop what is on its way
    void anotherPlaylistCloseAndTheSessionEndForgetIt()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QString first = f.server.seedPlaylist(QStringLiteral("First"), {});
        const QString second = f.server.seedPlaylist(QStringLiteral("Second"), {});
        f.server.playlistById(second)->ownerId = kEditor;
        f.server.playlistById(second)->openAccess = true;
        f.model.load(first);
        QTRY_VERIFY(f.model.owner());
        f.model.load(second);
        QCOMPARE(f.model.playlistId(), second);
        QVERIFY(!f.model.owner());
        QTRY_COMPARE(f.model.status(), PlaylistSharingModel::Ready);
        QVERIFY(f.model.readOnly());

        f.server.holdPlaylistEntries = true;
        f.model.load(first);
        QTRY_COMPARE(f.server.heldPlaylistEntriesCount(), 1);
        f.model.close();
        QVERIFY(f.model.playlistId().isEmpty());
        QCOMPARE(f.model.status(), PlaylistSharingModel::Idle);
        f.server.holdPlaylistEntries = false;
        f.server.releasePlaylistEntries();
        QTest::qWait(200);
        QCOMPARE(f.model.status(), PlaylistSharingModel::Idle);
        QVERIFY(!f.model.owner());

        f.model.load(first);
        QTRY_VERIFY(f.model.owner());
        f.model.loadUsers();
        QTRY_COMPARE(f.model.usersStatus(), PlaylistSharingModel::Ready);
        f.client.forgetSession();
        QVERIFY(f.model.playlistId().isEmpty());
        QVERIFY(!f.model.owner());
        QCOMPARE(f.model.usersStatus(), PlaylistSharingModel::Idle);
        QVERIFY(f.model.candidates().isEmpty());
    }

    // The users still to share with come by name, whatever order the server lists them in
    void theCandidatesAreSortedByName()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QString playlist = f.server.seedPlaylist(QStringLiteral("Mine"), {});
        f.model.load(playlist);
        QTRY_COMPARE(f.model.status(), PlaylistSharingModel::Ready);
        f.model.loadUsers();
        QTRY_COMPARE(f.model.usersStatus(), PlaylistSharingModel::Ready);
        // The fixture lists "Viewer One" before "<b>Editor</b> Two"
        QCOMPARE(idsOf(f.model.candidates()), (QStringList{kEditor, kViewer}));
    }

    // The end of the session while a change is on its way drops it: the model is not left writing, and the answer that comes late changes nothing
    void theEndOfTheSessionDropsAChangeOnItsWay()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QString playlist = f.server.seedPlaylist(QStringLiteral("Mine"), {});
        f.model.load(playlist);
        QTRY_COMPARE(f.model.status(), PlaylistSharingModel::Ready);
        f.server.holdPlaylistWrites = true;
        QVERIFY(f.model.share(kEditor, true));
        QVERIFY(f.model.writing());
        QTRY_COMPARE(f.server.heldPlaylistCount(), 1);
        f.client.forgetSession();
        QVERIFY(!f.model.writing());
        QCOMPARE(f.model.writeError(), PlaylistSharingModel::NoWriteError);
        QVERIFY(f.model.playlistId().isEmpty());
        f.server.holdPlaylistWrites = false;
        f.server.releasePlaylistWrites();
        QTest::qWait(200);
        QVERIFY(!f.model.writing());
        QCOMPARE(f.model.status(), PlaylistSharingModel::Idle);
        QVERIFY(f.model.playlistId().isEmpty());
    }

    // A 401 to the sharing reads, which a page open sends with no user action, keeps the session while /Users/Me accepts the token: the user only views the playlist
    void anUnauthorizedProbeKeepsTheSessionAndOnlyViews()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QString playlist = f.server.seedPlaylist(QStringLiteral("Theirs"), {});
        f.server.playlistById(playlist)->ownerId = kEditor;
        f.server.playlistById(playlist)->openAccess = true;
        f.server.playlistUsersStatus = 401;
        QSignalSpy expired(&f.client, &Kinefin::JellyfinClient::sessionExpired);
        // The check of the session that the 401 starts ends with the token found good
        QSignalSpy refreshed(&f.client, &Kinefin::JellyfinClient::userProfileRefreshed);
        f.model.load(playlist);
        QTRY_COMPARE(f.model.status(), PlaylistSharingModel::Ready);
        QVERIFY(f.model.readOnly());
        QVERIFY(!f.model.owner());
        QCOMPARE(f.sharingReads("/Users/" + kSelf.toUtf8()), 1);
        // Both reads are refused, and each 401 starts a check unless one is on its way: one check or two, by the timing
        QTRY_VERIFY(!refreshed.isEmpty());
        // The verdict comes once every check the server has seen is answered
        QTRY_COMPARE(int(refreshed.size()), f.server.usersMeRequests);
        QVERIFY(f.client.isAuthenticated());
        QCOMPARE(expired.size(), 0);
    }

    // The answer to the own-share read of a playlist left behind is not taken as the answer for the next one
    void theOwnShareAnswerOfAnEarlierPlaylistIsIgnored()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QString theirs = f.server.seedPlaylist(QStringLiteral("Theirs"), {});
        f.server.playlistById(theirs)->ownerId = kEditor;
        f.server.playlistById(theirs)->openAccess = true;
        const QString mine = f.server.seedPlaylist(QStringLiteral("Mine"), {});
        QSignalSpy failures(&f.client, &Kinefin::JellyfinClient::listingFailed);
        f.server.holdPlaylistShareReads = true;
        f.model.load(theirs);
        QTRY_COMPARE(f.server.heldPlaylistShareReadCount(), 1);
        // The 403 to the list sends the read of the own share, which stays held
        f.server.releaseFirstPlaylistShareRead();
        QTRY_COMPARE(f.server.heldPlaylistShareReadCount(), 1);
        QTRY_COMPARE(f.sharingReads("/Users/" + kSelf.toUtf8()), 1);
        f.model.load(mine);
        QTRY_COMPARE(f.server.heldPlaylistShareReadCount(), 2);
        // The 404 for the first playlist arrives while the second is read: the model has seen it when the client says it failed
        const qsizetype failed = failures.size();
        f.server.releaseFirstPlaylistShareRead();
        QTRY_COMPARE(failures.size(), failed + 1);
        QCOMPARE(failures.constLast().at(0).toString(), QStringLiteral("PlaylistUser"));
        QCOMPARE(f.model.status(), PlaylistSharingModel::Loading);
        QVERIFY(!f.model.readOnly());
        f.server.releaseFirstPlaylistShareRead();
        QTRY_COMPARE(f.model.status(), PlaylistSharingModel::Ready);
        QVERIFY(f.model.owner());
        QVERIFY(!f.model.readOnly());
    }
};

QTEST_GUILESS_MAIN(TestPlaylistSharingModel)
#include "test_playlist_sharing_model.moc"
