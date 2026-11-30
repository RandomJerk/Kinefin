// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The download queue: parallel starts, persistence, pause and resume, cancel/remove (a removal outranks a gate change and drops the whole item folder), record updates, offline, the speed average, automatic retries, the container allowlist and its fallback, the restart of a record left fetching, the pending work and the error texts
#include "FakeJellyfin.h"
#include "downloads/DownloadManager.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest/QtTest>

using Kinefin::DownloadManager;
using Kinefin::DownloadRecord;
using Kinefin::DownloadSource;
using Kinefin::DownloadStore;

namespace {
const QString kServer = QStringLiteral("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
const QString kUser = QStringLiteral("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");
const QString kRule = QStringLiteral("eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee");
const QByteArray kAuth = QByteArrayLiteral(
    "MediaBrowser Client=\"Kinefin\", Token=\"f2f4b7c1ee8a4d0bb2a5f9d1f9e0e2ab\"");

QString hex(int index)
{
    return QStringLiteral("%1").arg(index, 32, 16, QLatin1Char('0'));
}

DownloadRecord queued(int index, const QString &ruleId = {})
{
    DownloadRecord result;
    result.serverId = kServer;
    result.userId = kUser;
    result.itemId = hex(index);
    result.name = QStringLiteral("Item %1").arg(index);
    result.type = QStringLiteral("Movie");
    result.container = QStringLiteral("mkv");
    result.etag = QStringLiteral("\"etag-1\"");
    result.size = 64 * 1024;
    result.addedAt = index;
    result.updatedAt = index;
    result.ruleId = ruleId;
    return result;
}

DownloadSource sourceFor(const FakeJellyfin &server, const DownloadRecord &record)
{
    DownloadSource source;
    source.url = server.url(QStringLiteral("/Items/%1/Download").arg(record.itemId));
    source.authorization = kAuth;
    return source;
}

QByteArray contents(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

QString itemDirectory(const QTemporaryDir &dir, int index)
{
    return dir.filePath(kServer + QLatin1Char('/') + kUser + QLatin1Char('/') + hex(index));
}

bool writeFile(const QString &path, const QByteArray &data)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}
} // namespace

class TestDownloadManager : public QObject {
    Q_OBJECT

  private Q_SLOTS:
    void initTestCase() { qRegisterMetaType<Kinefin::DownloadRecord>(); }

    void downloadsAndPersists()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        DownloadManager manager;
        manager.setStoragePath(dir.filePath(QStringLiteral("index.json")));
        manager.setSourceResolver([&server](const DownloadRecord &record) {
            return std::optional<DownloadSource>(sourceFor(server, record));
        });
        QSignalSpy completed(&manager, &DownloadManager::downloadCompleted);
        QVERIFY(manager.enqueue(queued(1)));
        QVERIFY(manager.enqueue(queued(2)));
        QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 2, 10000);

        for (int index = 1; index <= 2; ++index) {
            const std::optional<DownloadRecord> found =
                manager.store()->find(kServer, kUser, hex(index));
            QVERIFY(found);
            QCOMPARE(found->state, QStringLiteral("completed"));
            QCOMPARE(found->bytesWritten, 64 * 1024);
            const QString path = manager.localPath(*found);
            QVERIFY(!path.isEmpty());
            QCOMPARE(contents(path), server.downloadBodyFor(hex(index).toLatin1()));
            QCOMPARE(manager.bytesPerSecond(*found), 0);
        }
        QCOMPARE(manager.totalBytesPerSecond(), 0);
        QVERIFY(QFile::exists(dir.filePath(QStringLiteral("index.json"))));

        DownloadStore reloaded;
        reloaded.setStoragePath(dir.filePath(QStringLiteral("index.json")));
        QCOMPARE(reloaded.records().size(), 2);
        QCOMPARE(reloaded.records().constFirst().state, QStringLiteral("completed"));
    }

    // The average needs two samples apart: a transfer that has sent nothing, and a paused one, have no speed
    void hasNoSpeedWithoutProgress()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.holdDownload = true;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        DownloadManager manager;
        manager.setStoragePath(dir.filePath(QStringLiteral("index.json")));
        manager.setSourceResolver([&server](const DownloadRecord &record) {
            return std::optional<DownloadSource>(sourceFor(server, record));
        });
        QVERIFY(manager.enqueue(queued(1)));
        QTRY_COMPARE_WITH_TIMEOUT(server.downloadRequests, 1, 5000);
        const std::optional<DownloadRecord> running = manager.store()->find(kServer, kUser, hex(1));
        QVERIFY(running);
        QCOMPARE(running->state, QStringLiteral("fetching"));
        QCOMPARE(manager.bytesPerSecond(*running), 0);
        QCOMPARE(manager.totalBytesPerSecond(), 0);

        QVERIFY(manager.pause(kServer, kUser, hex(1)));
        const std::optional<DownloadRecord> paused = manager.store()->find(kServer, kUser, hex(1));
        QVERIFY(paused);
        QCOMPARE(manager.bytesPerSecond(*paused), 0);
        QCOMPARE(manager.totalBytesPerSecond(), 0);
    }

    void honoursTheParallelLimit()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.holdDownload = true;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        DownloadManager manager;
        manager.setStoragePath(dir.filePath(QStringLiteral("index.json")));
        manager.setParallelDownloads(1);
        manager.setSourceResolver([&server](const DownloadRecord &record) {
            return std::optional<DownloadSource>(sourceFor(server, record));
        });
        QSignalSpy completed(&manager, &DownloadManager::downloadCompleted);
        QVERIFY(manager.enqueue(queued(1)));
        QVERIFY(manager.enqueue(queued(2)));
        QVERIFY(manager.enqueue(queued(3)));
        QTRY_COMPARE_WITH_TIMEOUT(server.downloadRequests, 1, 5000);
        QTest::qWait(300);
        QCOMPARE(server.downloadRequests, 1);

        server.releaseDownloads();
        QTRY_COMPARE_WITH_TIMEOUT(server.downloadRequests, 2, 5000);
        QTest::qWait(300);
        QCOMPARE(server.downloadRequests, 2);
        server.releaseDownloads();
        QTRY_COMPARE_WITH_TIMEOUT(server.downloadRequests, 3, 5000);
        server.releaseDownloads();
        QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 3, 10000);
    }

    void pausesAndResumes()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.holdDownload = true;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        DownloadManager manager;
        manager.setStoragePath(dir.filePath(QStringLiteral("index.json")));
        manager.setSourceResolver([&server](const DownloadRecord &record) {
            return std::optional<DownloadSource>(sourceFor(server, record));
        });
        QSignalSpy completed(&manager, &DownloadManager::downloadCompleted);
        QVERIFY(manager.enqueue(queued(1)));
        QTRY_COMPARE_WITH_TIMEOUT(server.downloadRequests, 1, 5000);
        QVERIFY(manager.pause(kServer, kUser, hex(1)));
        QTRY_VERIFY_WITH_TIMEOUT(!manager.store()->find(kServer, kUser, hex(1))->wanted, 5000);
        QCOMPARE(manager.store()->find(kServer, kUser, hex(1))->state, QStringLiteral("paused"));

        server.holdDownload = false;
        QVERIFY(manager.retry(kServer, kUser, hex(1)));
        QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 1, 10000);
        const std::optional<DownloadRecord> found = manager.store()->find(kServer, kUser, hex(1));
        QVERIFY(found);
        QCOMPARE(found->state, QStringLiteral("completed"));
        QCOMPARE(contents(manager.localPath(*found)), server.downloadBodyFor(hex(1).toLatin1()));
    }

    void removeDeletesTheFilesAndTheRecord()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.holdDownload = true;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        DownloadManager manager;
        manager.setStoragePath(dir.filePath(QStringLiteral("index.json")));
        manager.setSourceResolver([&server](const DownloadRecord &record) {
            return std::optional<DownloadSource>(sourceFor(server, record));
        });
        QVERIFY(manager.enqueue(queued(1)));
        QTRY_COMPARE_WITH_TIMEOUT(server.downloadRequests, 1, 5000);
        QVERIFY(manager.remove(kServer, kUser, hex(1)));
        QTRY_VERIFY_WITH_TIMEOUT(!manager.store()->find(kServer, kUser, hex(1)), 5000);
        const QString relative = kServer + QLatin1Char('/') + kUser + QLatin1Char('/');
        QVERIFY(!QFile::exists(dir.filePath(relative + hex(1) + QStringLiteral("/media.mkv"))));
        QVERIFY(!QFile::exists(dir.filePath(relative + hex(1) + QStringLiteral("/media.part"))));
    }

    void removeDropsTheWholeItemFolder()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QTemporaryDir outside;
        QVERIFY(outside.isValid());
        QVERIFY(writeFile(outside.filePath(QStringLiteral("keep.txt")), "keep"));
        DownloadManager manager;
        manager.setStoragePath(dir.filePath(QStringLiteral("index.json")));
        manager.setSourceResolver([&server](const DownloadRecord &record) {
            return std::optional<DownloadSource>(sourceFor(server, record));
        });
        QSignalSpy completed(&manager, &DownloadManager::downloadCompleted);
        QVERIFY(manager.enqueue(queued(1)));
        QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 1, 10000);

        const QString item = itemDirectory(dir, 1);
        QVERIFY(QDir().mkpath(item + QStringLiteral("/subs")));
        QVERIFY(writeFile(item + QStringLiteral("/poster.jpg"), "poster"));
        QVERIFY(writeFile(item + QStringLiteral("/info.json"), "{}"));
        QVERIFY(writeFile(item + QStringLiteral("/subs/0.srt"), "sub"));
        // A file left by an earlier container, and a link out of the folder that must not be followed
        QVERIFY(writeFile(item + QStringLiteral("/media.avi"), "old"));
        QVERIFY(QFile::link(outside.path(), item + QStringLiteral("/escape")));

        QVERIFY(manager.remove(kServer, kUser, hex(1)));
        QVERIFY(!manager.store()->find(kServer, kUser, hex(1)));
        QVERIFY(!QFileInfo::exists(item));
        QVERIFY(QFile::exists(outside.filePath(QStringLiteral("keep.txt"))));
        // The emptied owner folders go too
        QVERIFY(!QFileInfo::exists(dir.filePath(kServer)));
    }

    void removeKeepsTheFolderOfAnotherItem()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        DownloadManager manager;
        manager.setStoragePath(dir.filePath(QStringLiteral("index.json")));
        manager.setOnline(false);
        QVERIFY(manager.enqueue(queued(1)));
        QVERIFY(manager.enqueue(queued(2)));
        QVERIFY(QDir().mkpath(itemDirectory(dir, 1)));
        QVERIFY(QDir().mkpath(itemDirectory(dir, 2)));
        QVERIFY(writeFile(itemDirectory(dir, 1) + QStringLiteral("/poster.jpg"), "p"));
        QVERIFY(writeFile(itemDirectory(dir, 2) + QStringLiteral("/poster.jpg"), "p"));
        QVERIFY(manager.remove(kServer, kUser, hex(1)));
        QVERIFY(!QFileInfo::exists(itemDirectory(dir, 1)));
        QVERIFY(QFile::exists(itemDirectory(dir, 2) + QStringLiteral("/poster.jpg")));
    }

    // The gate closing after remove() asks to stop the same transfer; the weaker reason must not turn the removal into a requeue
    void aRemovalSurvivesAGateChange()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.holdDownload = true;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        DownloadManager manager;
        manager.setStoragePath(dir.filePath(QStringLiteral("index.json")));
        manager.setSourceResolver([&server](const DownloadRecord &record) {
            return std::optional<DownloadSource>(sourceFor(server, record));
        });
        QSignalSpy removed(&manager, &DownloadManager::downloadRemoved);
        QVERIFY(manager.enqueue(queued(1, kRule)));
        QTRY_COMPARE_WITH_TIMEOUT(server.downloadRequests, 1, 5000);
        QVERIFY(manager.remove(kServer, kUser, hex(1)));
        manager.setOnline(false);
        QTRY_COMPARE_WITH_TIMEOUT(removed.count(), 1, 5000);
        QVERIFY(!manager.store()->find(kServer, kUser, hex(1)));
        QVERIFY(!QFileInfo::exists(itemDirectory(dir, 1)));

        // Opening the gate again must not bring the record back
        manager.setOnline(true);
        QVERIFY(!manager.store()->find(kServer, kUser, hex(1)));
        QCOMPARE(server.downloadRequests, 1);
    }

    void aRemovalSurvivesAPause()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.holdDownload = true;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        DownloadManager manager;
        manager.setStoragePath(dir.filePath(QStringLiteral("index.json")));
        manager.setSourceResolver([&server](const DownloadRecord &record) {
            return std::optional<DownloadSource>(sourceFor(server, record));
        });
        QSignalSpy removed(&manager, &DownloadManager::downloadRemoved);
        QVERIFY(manager.enqueue(queued(1)));
        QTRY_COMPARE_WITH_TIMEOUT(server.downloadRequests, 1, 5000);
        QVERIFY(manager.remove(kServer, kUser, hex(1)));
        manager.pause(kServer, kUser, hex(1));
        QTRY_COMPARE_WITH_TIMEOUT(removed.count(), 1, 5000);
        QVERIFY(!manager.store()->find(kServer, kUser, hex(1)));
    }

    void completesAPendingRemovalWhenTheProfileChanges()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.holdDownload = true;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString first = dir.filePath(QStringLiteral("first/index.json"));
        const QString second = dir.filePath(QStringLiteral("second/index.json"));
        DownloadManager manager;
        manager.setStoragePath(first);
        manager.setSourceResolver([&server](const DownloadRecord &record) {
            return std::optional<DownloadSource>(sourceFor(server, record));
        });
        QVERIFY(manager.enqueue(queued(1)));
        QTRY_COMPARE_WITH_TIMEOUT(server.downloadRequests, 1, 5000);
        QVERIFY(manager.remove(kServer, kUser, hex(1)));
        manager.setStoragePath(second);

        DownloadStore old;
        old.setStoragePath(first);
        QVERIFY(old.records().isEmpty());
        QVERIFY(!QFileInfo::exists(dir.filePath(QStringLiteral("first/") + kServer)));
        QVERIFY(manager.store()->records().isEmpty());
    }

    void updateRecordKeepsTheTransferStateOfARunningDownload()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.holdDownload = true;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        DownloadManager manager;
        manager.setStoragePath(dir.filePath(QStringLiteral("index.json")));
        manager.setSourceResolver([&server](const DownloadRecord &record) {
            return std::optional<DownloadSource>(sourceFor(server, record));
        });
        QVERIFY(manager.enqueue(queued(1)));
        QTRY_COMPARE_WITH_TIMEOUT(server.downloadRequests, 1, 5000);
        const std::optional<DownloadRecord> running = manager.store()->find(kServer, kUser, hex(1));
        QVERIFY(running);
        QCOMPARE(running->state, QStringLiteral("fetching"));

        DownloadRecord edited = *running;
        edited.positionTicks = 123;
        edited.played = true;
        edited.state = QStringLiteral("exported");
        edited.size = 1;
        QSignalSpy changed(&manager, &DownloadManager::recordChanged);
        QVERIFY(manager.updateRecord(edited));
        QCOMPARE(changed.count(), 1);
        const std::optional<DownloadRecord> after = manager.store()->find(kServer, kUser, hex(1));
        QVERIFY(after);
        QCOMPARE(after->positionTicks, 123);
        QVERIFY(after->played);
        QCOMPARE(after->state, QStringLiteral("fetching"));
        QCOMPARE(after->size, 64 * 1024);
        QCOMPARE(changed.constFirst().at(0).value<DownloadRecord>().positionTicks, 123);

        QVERIFY(!manager.updateRecord(queued(9)));
    }

    void updateRecordStoresACompletedRecord()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("index.json"));
        DownloadManager manager;
        manager.setStoragePath(path);
        manager.setSourceResolver([&server](const DownloadRecord &record) {
            return std::optional<DownloadSource>(sourceFor(server, record));
        });
        QSignalSpy completed(&manager, &DownloadManager::downloadCompleted);
        QVERIFY(manager.enqueue(queued(1)));
        QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 1, 10000);

        DownloadRecord edited = *manager.store()->find(kServer, kUser, hex(1));
        edited.state = QStringLiteral("exported");
        edited.positionTicks = 5;
        QSignalSpy changed(&manager, &DownloadManager::recordChanged);
        QVERIFY(manager.updateRecord(edited));
        QCOMPARE(changed.count(), 1);
        QCOMPARE(changed.constFirst().at(0).value<DownloadRecord>().state,
                 QStringLiteral("exported"));

        DownloadStore reloaded;
        reloaded.setStoragePath(path);
        const std::optional<DownloadRecord> found = reloaded.find(kServer, kUser, hex(1));
        QVERIFY(found);
        QCOMPARE(found->state, QStringLiteral("exported"));
        QCOMPARE(found->positionTicks, 5);
    }

    void offlineHoldsTheQueue()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        DownloadManager manager;
        manager.setStoragePath(dir.filePath(QStringLiteral("index.json")));
        manager.setSourceResolver([&server](const DownloadRecord &record) {
            return std::optional<DownloadSource>(sourceFor(server, record));
        });
        QSignalSpy completed(&manager, &DownloadManager::downloadCompleted);
        manager.setOnline(false);
        QVERIFY(manager.enqueue(queued(1)));
        QTest::qWait(300);
        QCOMPARE(server.downloadRequests, 0);
        manager.setOnline(true);
        QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 1, 10000);
    }

    void requeuesARecordLeftFetching()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("index.json"));
        {
            DownloadStore store;
            store.setStoragePath(path);
            DownloadRecord stale = queued(1);
            stale.state = QStringLiteral("fetching");
            QVERIFY(store.upsert(stale));
        }
        DownloadManager manager;
        QSignalSpy completed(&manager, &DownloadManager::downloadCompleted);
        manager.setStoragePath(path);
        const std::optional<DownloadRecord> started = manager.store()->find(kServer, kUser, hex(1));
        QVERIFY(started);
        QVERIFY(started->state != QLatin1String("fetching"));
        manager.setSourceResolver([&server](const DownloadRecord &record) {
            return std::optional<DownloadSource>(sourceFor(server, record));
        });
        QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 1, 10000);
        QCOMPARE(manager.store()->find(kServer, kUser, hex(1))->state, QStringLiteral("completed"));
    }

    void pausesAnErroredRecord()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.downloadStatus = 500;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        DownloadManager manager;
        manager.setStoragePath(dir.filePath(QStringLiteral("index.json")));
        manager.setSourceResolver([&server](const DownloadRecord &record) {
            return std::optional<DownloadSource>(sourceFor(server, record));
        });
        QVERIFY(manager.enqueue(queued(1)));
        QTRY_COMPARE_WITH_TIMEOUT(manager.store()->find(kServer, kUser, hex(1))->state,
                                  QStringLiteral("error"), 5000);
        QVERIFY(manager.pause(kServer, kUser, hex(1)));
        const std::optional<DownloadRecord> paused = manager.store()->find(kServer, kUser, hex(1));
        QVERIFY(paused);
        QCOMPARE(paused->state, QStringLiteral("paused"));
        QVERIFY(paused->error.isEmpty());

        server.downloadStatus = 0;
        QVERIFY(manager.retry(kServer, kUser, hex(1)));
        QTRY_COMPARE_WITH_TIMEOUT(manager.store()->find(kServer, kUser, hex(1))->state,
                                  QStringLiteral("completed"), 10000);
    }

    void retriesAutomaticDownloads()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.downloadStatus = 503;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        DownloadManager manager;
        manager.setRetryDelays({300});
        manager.setStoragePath(dir.filePath(QStringLiteral("index.json")));
        manager.setSourceResolver([&server](const DownloadRecord &record) {
            return std::optional<DownloadSource>(sourceFor(server, record));
        });
        QSignalSpy completed(&manager, &DownloadManager::downloadCompleted);
        QVERIFY(manager.enqueue(queued(1, kRule)));
        QTRY_COMPARE_WITH_TIMEOUT(manager.store()->find(kServer, kUser, hex(1))->state,
                                  QStringLiteral("error"), 5000);
        QCOMPARE(server.downloadRequests, 1);

        server.downloadStatus = 0;
        QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 1, 10000);
        QVERIFY(server.downloadRequests >= 2);
        QCOMPARE(manager.store()->find(kServer, kUser, hex(1))->state, QStringLiteral("completed"));
    }

    void offlineWhileRunningResumes()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.holdDownload = true;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        DownloadManager manager;
        manager.setStoragePath(dir.filePath(QStringLiteral("index.json")));
        manager.setSourceResolver([&server](const DownloadRecord &record) {
            return std::optional<DownloadSource>(sourceFor(server, record));
        });
        QSignalSpy completed(&manager, &DownloadManager::downloadCompleted);
        QVERIFY(manager.enqueue(queued(1)));
        QTRY_COMPARE_WITH_TIMEOUT(server.downloadRequests, 1, 5000);
        // The gate opens again before the cancelled transfer reports its failure
        manager.setOnline(false);
        manager.setOnline(true);
        server.holdDownload = false;
        server.releaseDownloads();
        QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 1, 10000);
        QCOMPARE(manager.store()->find(kServer, kUser, hex(1))->state, QStringLiteral("completed"));
    }

    void keepsTheRecordEnqueuedAfterARemove()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.holdDownload = true;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        DownloadManager manager;
        manager.setStoragePath(dir.filePath(QStringLiteral("index.json")));
        manager.setSourceResolver([&server](const DownloadRecord &record) {
            return std::optional<DownloadSource>(sourceFor(server, record));
        });
        QSignalSpy completed(&manager, &DownloadManager::downloadCompleted);
        QVERIFY(manager.enqueue(queued(1)));
        QTRY_COMPARE_WITH_TIMEOUT(server.downloadRequests, 1, 5000);
        QVERIFY(manager.remove(kServer, kUser, hex(1)));
        QVERIFY(manager.enqueue(queued(1)));
        server.holdDownload = false;
        server.releaseDownloads();
        QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 1, 10000);
        const std::optional<DownloadRecord> found = manager.store()->find(kServer, kUser, hex(1));
        QVERIFY(found);
        QCOMPARE(found->state, QStringLiteral("completed"));
    }

    void normalisesTheContainer()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        DownloadManager manager;
        manager.setStoragePath(dir.filePath(QStringLiteral("index.json")));
        manager.setSourceResolver([&server](const DownloadRecord &record) {
            return std::optional<DownloadSource>(sourceFor(server, record));
        });
        QSignalSpy completed(&manager, &DownloadManager::downloadCompleted);
        DownloadRecord listed = queued(1);
        listed.container = QStringLiteral("MKV,webm");
        QVERIFY(manager.enqueue(listed));
        QCOMPARE(manager.store()->find(kServer, kUser, hex(1))->container, QStringLiteral("mkv"));

        DownloadRecord none = queued(2);
        none.container.clear();
        QVERIFY(manager.enqueue(none));
        QCOMPARE(manager.store()->find(kServer, kUser, hex(2))->container, QStringLiteral("bin"));

        QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 2, 10000);
        const QString relative = kServer + QLatin1Char('/') + kUser + QLatin1Char('/');
        QVERIFY(QFile::exists(dir.filePath(relative + hex(1) + QStringLiteral("/media.mkv"))));
        QVERIFY(QFile::exists(dir.filePath(relative + hex(2) + QStringLiteral("/media.bin"))));
    }

    void storesOnlyAllowedContainers()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        DownloadManager manager;
        manager.setStoragePath(dir.filePath(QStringLiteral("index.json")));
        manager.setSourceResolver([&server](const DownloadRecord &record) {
            return std::optional<DownloadSource>(sourceFor(server, record));
        });
        QSignalSpy completed(&manager, &DownloadManager::downloadCompleted);
        // ffprobe's format family of an MP4 file: the first entry is the extension
        DownloadRecord mp4 = queued(1);
        mp4.container = QStringLiteral("mov,mp4,m4a,3gp,3g2,mj2");
        QVERIFY(manager.enqueue(mp4));
        QCOMPARE(manager.store()->find(kServer, kUser, hex(1))->container, QStringLiteral("mov"));

        // A listed entry after a refused first one does not count
        DownloadRecord desktop = queued(2);
        desktop.container = QStringLiteral("Desktop,mkv");
        QVERIFY(manager.enqueue(desktop));
        QCOMPARE(manager.store()->find(kServer, kUser, hex(2))->container, QStringLiteral("bin"));

        DownloadRecord script = queued(3);
        script.type = QStringLiteral("Episode");
        script.container = QStringLiteral("sh");
        QVERIFY(manager.enqueue(script));
        QCOMPARE(manager.store()->find(kServer, kUser, hex(3))->container, QStringLiteral("bin"));

        QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 3, 10000);
        const QString relative = kServer + QLatin1Char('/') + kUser + QLatin1Char('/');
        QVERIFY(QFile::exists(dir.filePath(relative + hex(1) + QStringLiteral("/media.mov"))));
        QVERIFY(QFile::exists(dir.filePath(relative + hex(2) + QStringLiteral("/media.bin"))));
        QVERIFY(QFile::exists(dir.filePath(relative + hex(3) + QStringLiteral("/media.bin"))));
        QVERIFY(!QFile::exists(dir.filePath(relative + hex(2) + QStringLiteral("/media.desktop"))));
        QCOMPARE(manager.localPath(kServer, kUser, hex(3)),
                 dir.filePath(relative + hex(3) + QStringLiteral("/media.bin")));
    }

    void keepsTheFileOfAnEarlierUnlistedContainer()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString index = dir.filePath(QStringLiteral("index.json"));
        // A record an earlier version stored with any letters and digits the server sent
        DownloadRecord earlier = queued(1);
        earlier.container = QStringLiteral("desktop");
        earlier.state = QStringLiteral("completed");
        earlier.size = 3;
        earlier.bytesWritten = 3;
        {
            DownloadStore store;
            store.setStoragePath(index);
            QVERIFY(store.upsert(earlier, true));
        }
        const QString item = itemDirectory(dir, 1);
        QVERIFY(QDir().mkpath(item));
        QVERIFY(writeFile(item + QStringLiteral("/media.desktop"), "old"));

        DownloadManager manager;
        manager.setStoragePath(index);
        const std::optional<DownloadRecord> found = manager.store()->find(kServer, kUser, hex(1));
        QVERIFY(found);
        QCOMPARE(found->container, QStringLiteral("desktop"));
        QCOMPARE(manager.localPath(*found), item + QStringLiteral("/media.desktop"));
    }

    void holdsWithoutAResolver()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        DownloadManager manager;
        manager.setStoragePath(dir.filePath(QStringLiteral("index.json")));
        QVERIFY(manager.enqueue(queued(1)));
        QCOMPARE(manager.store()->find(kServer, kUser, hex(1))->state, QStringLiteral("waiting"));
    }

    // Pending work is what the queue would fetch now: a running transfer or a wanted queued record while online. A waiting record, the queue held offline and paused records are none
    void reportsThePendingWork()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.holdDownload = true;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        DownloadManager manager;
        manager.setStoragePath(dir.filePath(QStringLiteral("index.json")));
        QVERIFY(!manager.hasPendingWork());
        QVERIFY(manager.enqueue(queued(1)));
        QCOMPARE(manager.store()->find(kServer, kUser, hex(1))->state, QStringLiteral("waiting"));
        QVERIFY(!manager.hasPendingWork());

        manager.setOnline(false);
        manager.setParallelDownloads(1);
        manager.setSourceResolver([&server](const DownloadRecord &record) {
            return std::optional<DownloadSource>(sourceFor(server, record));
        });
        QVERIFY(manager.enqueue(queued(2)));
        QCOMPARE(manager.store()->find(kServer, kUser, hex(2))->state, QStringLiteral("queued"));
        QVERIFY(!manager.hasPendingWork());

        manager.setOnline(true);
        QTRY_COMPARE_WITH_TIMEOUT(server.downloadRequests, 1, 5000);
        QVERIFY(manager.hasPendingWork());
        QVERIFY(manager.pause(kServer, kUser, hex(1)));
        // The second one, queued behind the limit, would start once the first stops
        QCOMPARE(manager.store()->find(kServer, kUser, hex(2))->state, QStringLiteral("queued"));
        QVERIFY(manager.hasPendingWork());
        QVERIFY(manager.pause(kServer, kUser, hex(2)));
        QTRY_VERIFY_WITH_TIMEOUT(!manager.hasPendingWork(), 5000);
        QCOMPARE(server.downloadRequests, 1);
    }

    // A failed rule download that waits for its automatic retry is pending work, until the record no longer failed; a manual download never waits for one
    void reportsAPendingRetry()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.downloadStatus = 503;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        DownloadManager manager;
        manager.setStoragePath(dir.filePath(QStringLiteral("index.json")));
        manager.setRetryDelays({60'000});
        manager.setSourceResolver([&server](const DownloadRecord &record) {
            return std::optional<DownloadSource>(sourceFor(server, record));
        });
        QVERIFY(manager.enqueue(queued(1, kRule)));
        QVERIFY(manager.enqueue(queued(2)));
        const auto failed = [&manager](int index) {
            return manager.store()->find(kServer, kUser, hex(index))->state
                   == QLatin1String("error");
        };
        QTRY_VERIFY_WITH_TIMEOUT(failed(1) && failed(2), 5000);
        QVERIFY(manager.retryPending(queued(1, kRule).key()));
        QVERIFY(!manager.retryPending(queued(2).key()));
        QVERIFY(manager.hasPendingWork());

        // Paused, it waits for nothing any more, though the timer of its retry still runs
        QVERIFY(manager.pause(kServer, kUser, hex(1)));
        QVERIFY(!manager.hasPendingWork());
    }

    // Every reason a record can be stored with has a text for the user (the Downloads cards and the desktop notification read it); an unknown token has none
    void everyErrorTokenHasAText()
    {
        const QStringList tokens = DownloadStore::errorTokens();
        QVERIFY(tokens.contains(QStringLiteral("nospace")));
        for (const QString &token : tokens)
            QVERIFY2(!DownloadManager::errorText(token).isEmpty(), qPrintable(token));
        QVERIFY(DownloadManager::errorText(QStringLiteral("unknown")).isEmpty());
        QVERIFY(DownloadManager::errorText(QString()).isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestDownloadManager)
#include "test_download_manager.moc"
