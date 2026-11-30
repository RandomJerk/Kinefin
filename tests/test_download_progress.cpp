// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The download queue in Plasma's notifications, against the real engine and a recording job tracker: one job per queue run, hidden from its registration on and always ending with no error, none for a run of rule downloads alone, one summary when the run ends (none for rule downloads that all finished), and the ends of a run (pause, removal, going offline, the setting going off, quit)
#include "FakeJellyfin.h"
#include "downloads/DownloadManager.h"
#include "integration/DownloadProgress.h"

#include <QHash>
#include <QPair>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include <KJob>
#include <KJobTrackerInterface>

#include <algorithm>
#include <memory>

using Kinefin::DownloadManager;
using Kinefin::DownloadProgress;
using Kinefin::DownloadRecord;
using Kinefin::DownloadSource;

namespace {
const QString kServer = QStringLiteral("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
const QString kUser = QStringLiteral("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");
const QString kRule = QStringLiteral("eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee");
const QByteArray kAuth = QByteArrayLiteral(
    "MediaBrowser Client=\"Kinefin\", Token=\"f2f4b7c1ee8a4d0bb2a5f9d1f9e0e2ab\"");
constexpr qulonglong kSize = 64 * 1024;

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
    result.size = qint64(kSize);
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

// What KUiServerV2JobTracker would send Plasma, with the hidden-finished flag as it is at registration: the tracker reads it only then, for the view request
class RecordingTracker final : public KJobTrackerInterface {
    Q_OBJECT

  public:
    struct Job {
        KJob *job = nullptr;
        bool hiddenAtRegistration = false;
        bool finished = false;
        int error = -1;
        bool hiddenAtFinish = false;
        QString title;
        // Every value of the item field, in order
        QStringList items;
        QHash<int, qulonglong> total;
        QHash<int, qulonglong> processed;
    };
    QList<Job> jobs;

    void registerJob(KJob *job) override
    {
        Job recorded;
        recorded.job = job;
        recorded.hiddenAtRegistration = job->isFinishedNotificationHidden();
        jobs.append(recorded);
        KJobTrackerInterface::registerJob(job);
    }

    // The base class disconnects the job before its own finished slot would run, so the end is taken here, as KUiServerV2JobTracker does
    void unregisterJob(KJob *job) override
    {
        KJobTrackerInterface::unregisterJob(job);
        finished(job);
    }

  protected Q_SLOTS:
    void finished(KJob *job) override
    {
        Job *recorded = find(job);
        if (!recorded || recorded->finished)
            return;
        recorded->finished = true;
        recorded->error = job->error();
        recorded->hiddenAtFinish = job->isFinishedNotificationHidden();
    }

    void description(KJob *job, const QString &title, const QPair<QString, QString> &field1,
                     const QPair<QString, QString> &field2) override
    {
        Q_UNUSED(field2)
        if (Job *recorded = find(job)) {
            recorded->title = title;
            if (!field1.second.isEmpty())
                recorded->items.append(field1.second);
        }
    }

    void totalAmount(KJob *job, KJob::Unit unit, qulonglong amount) override
    {
        if (Job *recorded = find(job))
            recorded->total.insert(unit, amount);
    }

    void processedAmount(KJob *job, KJob::Unit unit, qulonglong amount) override
    {
        if (Job *recorded = find(job))
            recorded->processed.insert(unit, amount);
    }

  private:
    // A finished job deletes itself and a later one may reuse its address: the newest record is the live one
    Job *find(const KJob *job)
    {
        for (qsizetype i = jobs.size() - 1; i >= 0; --i) {
            if (jobs[i].job == job)
                return &jobs[i];
        }
        return nullptr;
    }
};

// The real engine on a temporary index against the fake server, and the progress under watch; declared in the order that destroys the progress first
struct Queue {
    FakeJellyfin server;
    QTemporaryDir dir;
    DownloadManager manager;
    RecordingTracker tracker;
    std::unique_ptr<DownloadProgress> progress;
    std::unique_ptr<QSignalSpy> summaries;

    bool start()
    {
        if (!server.listen() || !dir.isValid())
            return false;
        manager.setStoragePath(dir.filePath(QStringLiteral("index.json")));
        manager.setSourceResolver([this](const DownloadRecord &record) {
            return std::optional<DownloadSource>(sourceFor(server, record));
        });
        progress = std::make_unique<DownloadProgress>(manager, tracker);
        summaries = std::make_unique<QSignalSpy>(progress.get(), &DownloadProgress::runFinished);
        return summaries->isValid();
    }

    QString summaryTitle() const { return summaries->constFirst().at(2).toString(); }
    QString summaryText() const { return summaries->constFirst().at(3).toString(); }
};

// Long enough for the run to have been looked at again after the last change
constexpr int kSettleMs = DownloadProgress::IntervalMs + 500;
} // namespace

class TestDownloadProgress : public QObject {
    Q_OBJECT

  private Q_SLOTS:
    void initTestCase() { qRegisterMetaType<Kinefin::DownloadRecord>(); }

    void oneDownloadIsOneJobAndOneSummary()
    {
        Queue queue;
        QVERIFY(queue.start());
        QVERIFY(queue.manager.enqueue(queued(1)));
        QTRY_COMPARE_WITH_TIMEOUT(queue.summaries->count(), 1, 10000);
        QCOMPARE(queue.tracker.jobs.size(), 1);
        const RecordingTracker::Job &job = queue.tracker.jobs.constFirst();
        QVERIFY(job.hiddenAtRegistration);
        QVERIFY(job.finished);
        QCOMPARE(job.error, int(KJob::NoError));
        QVERIFY(job.hiddenAtFinish);
        QCOMPARE(job.title, QStringLiteral("Downloading"));
        QCOMPARE(job.items, QStringList{QStringLiteral("Item 1")});
        QCOMPARE(job.total.value(KJob::Items), qulonglong(1));
        QCOMPARE(job.processed.value(KJob::Items), qulonglong(1));
        QCOMPARE(job.total.value(KJob::Bytes), kSize);
        QCOMPARE(job.processed.value(KJob::Bytes), kSize);
        const QList<QVariant> summary = queue.summaries->constFirst();
        QCOMPARE(summary.at(0).toInt(), 1);
        QCOMPARE(summary.at(1).toInt(), 0);
        QCOMPARE(queue.summaryTitle(), QStringLiteral("Download finished"));
        QCOMPARE(queue.summaryText(), QStringLiteral("Item 1"));
        QVERIFY(!queue.progress->running());
    }

    // The records queued behind the parallel limit belong to the run that is open, whatever started first
    void aQueueIsOneRun()
    {
        Queue queue;
        QVERIFY(queue.start());
        queue.manager.setParallelDownloads(1);
        queue.server.holdDownload = true;
        QVERIFY(queue.manager.enqueue(queued(1)));
        QVERIFY(queue.manager.enqueue(queued(2)));
        QVERIFY(queue.manager.enqueue(queued(3)));
        QTRY_COMPARE_WITH_TIMEOUT(queue.server.downloadRequests, 1, 5000);
        QCOMPARE(queue.tracker.jobs.size(), 1);
        QTRY_COMPARE(queue.tracker.jobs.constFirst().total.value(KJob::Items), qulonglong(3));
        QCOMPARE(queue.tracker.jobs.constFirst().total.value(KJob::Bytes), 3 * kSize);

        queue.server.holdDownload = false;
        queue.server.releaseDownloads();
        QTRY_COMPARE_WITH_TIMEOUT(queue.summaries->count(), 1, 10000);
        QCOMPARE(queue.tracker.jobs.size(), 1);
        QCOMPARE(queue.tracker.jobs.constFirst().processed.value(KJob::Items), qulonglong(3));
        QCOMPARE(queue.summaries->constFirst().at(0).toInt(), 3);
        QCOMPARE(queue.summaryTitle(), QStringLiteral("3 downloads finished"));
        QVERIFY(queue.summaryText().isEmpty());
    }

    // A failure is the summary's, never the job's: a job that ends with an error stays in Plasma as a failure entry of its own
    void aFailureReachesTheSummaryNotTheJob()
    {
        Queue queue;
        QVERIFY(queue.start());
        // The server refuses a request without a session token; an empty header would be refused by the transfer before sending, as an io error
        queue.manager.setSourceResolver([&queue](const DownloadRecord &record) {
            DownloadSource source = sourceFor(queue.server, record);
            if (record.itemId == hex(2))
                source.authorization = QByteArrayLiteral("MediaBrowser Client=\"Kinefin\"");
            return std::optional<DownloadSource>(source);
        });
        QVERIFY(queue.manager.enqueue(queued(1)));
        QVERIFY(queue.manager.enqueue(queued(2)));
        QTRY_COMPARE_WITH_TIMEOUT(queue.summaries->count(), 1, 10000);
        QCOMPARE(queue.tracker.jobs.size(), 1);
        QCOMPARE(queue.tracker.jobs.constFirst().error, int(KJob::NoError));
        const QList<QVariant> summary = queue.summaries->constFirst();
        QCOMPARE(summary.at(0).toInt(), 1);
        QCOMPARE(summary.at(1).toInt(), 1);
        QCOMPARE(queue.summaryTitle(), QStringLiteral("Could not download Item 2"));
        QCOMPARE(queue.summaryText(), DownloadManager::errorText(QStringLiteral("http"))
                                          + QStringLiteral("\n1 other download finished"));
    }

    // A rule download that fails is reported once its automatic retries are spent, in one summary; a run of rule downloads alone has no job, since the HIG keeps that progress for what the user started
    void aRuleDownloadIsReportedAfterItsRetries()
    {
        Queue queue;
        QVERIFY(queue.start());
        queue.server.downloadStatus = 503;
        queue.manager.setRetryDelays({50, 50});
        QVERIFY(queue.manager.enqueue(queued(1, kRule)));
        QTRY_COMPARE_WITH_TIMEOUT(queue.summaries->count(), 1, 10000);
        QCOMPARE(queue.server.downloadRequests, 3);
        // A summary sent before the last attempt would have been followed by a second one for the run of the next attempt
        QTest::qWait(kSettleMs);
        QCOMPARE(queue.summaries->count(), 1);
        QCOMPARE(queue.server.downloadRequests, 3);
        QCOMPARE(queue.summaries->constFirst().at(1).toInt(), 1);
        QCOMPARE(queue.summaryTitle(), QStringLiteral("Could not download Item 1"));
        QCOMPARE(queue.summaryText(), DownloadManager::errorText(QStringLiteral("http")));
        QVERIFY(queue.tracker.jobs.isEmpty());
    }

    // Rule downloads that all arrive are expected events, which the HIG keeps out of notifications: no job and no summary, the Downloads tab lists them
    void aRuleRunThatSucceedsSendsNoSummary()
    {
        Queue queue;
        QVERIFY(queue.start());
        QVERIFY(queue.manager.enqueue(queued(1, kRule)));
        QVERIFY(queue.manager.enqueue(queued(2, kRule)));
        const auto allDone = [&queue] {
            const QList<DownloadRecord> records = queue.manager.store()->records();
            return records.size() == 2
                   && std::all_of(records.cbegin(), records.cend(),
                                  [](const DownloadRecord &record) {
                                      return record.state == QLatin1String("completed");
                                  });
        };
        QTRY_VERIFY_WITH_TIMEOUT(allDone(), 10000);
        QCOMPARE(queue.server.downloadRequests, 2);
        QTRY_VERIFY_WITH_TIMEOUT(!queue.progress->running(), 5000);
        QTest::qWait(kSettleMs);
        QCOMPARE(queue.summaries->count(), 0);
        QVERIFY(queue.tracker.jobs.isEmpty());
    }

    // A run of rule downloads gets its job once a download the user asked for joins it
    void aRequestedDownloadGivesARuleRunItsJob()
    {
        Queue queue;
        QVERIFY(queue.start());
        queue.server.holdDownload = true;
        QVERIFY(queue.manager.enqueue(queued(1, kRule)));
        QTRY_COMPARE_WITH_TIMEOUT(queue.server.downloadRequests, 1, 5000);
        QVERIFY(queue.progress->running());
        QVERIFY(queue.tracker.jobs.isEmpty());

        QVERIFY(queue.manager.enqueue(queued(2)));
        QTRY_COMPARE(queue.tracker.jobs.size(), 1);
        QVERIFY(queue.tracker.jobs.constFirst().hiddenAtRegistration);
        QCOMPARE(queue.tracker.jobs.constFirst().total.value(KJob::Items), qulonglong(2));

        queue.server.holdDownload = false;
        queue.server.releaseDownloads();
        QTRY_COMPARE_WITH_TIMEOUT(queue.summaries->count(), 1, 10000);
        QCOMPARE(queue.summaryTitle(), QStringLiteral("2 downloads finished"));
        QCOMPARE(queue.tracker.jobs.size(), 1);
        QCOMPARE(queue.tracker.jobs.constFirst().error, int(KJob::NoError));
    }

    void removingTheOnlyDownloadEndsTheRunWithoutASummary()
    {
        Queue queue;
        QVERIFY(queue.start());
        queue.server.holdDownload = true;
        QVERIFY(queue.manager.enqueue(queued(1)));
        QTRY_COMPARE_WITH_TIMEOUT(queue.server.downloadRequests, 1, 5000);
        QCOMPARE(queue.tracker.jobs.size(), 1);
        QVERIFY(queue.manager.remove(kServer, kUser, hex(1)));
        QTRY_VERIFY_WITH_TIMEOUT(queue.tracker.jobs.constFirst().finished, 5000);
        QCOMPARE(queue.tracker.jobs.constFirst().error, int(KJob::NoError));
        QVERIFY(!queue.progress->running());
        QCOMPARE(queue.summaries->count(), 0);
    }

    // A pause ends the run: what finished before it is reported, and the paused member left its totals
    void aPauseEndsTheRun()
    {
        Queue queue;
        QVERIFY(queue.start());
        queue.manager.setParallelDownloads(1);
        queue.server.holdDownload = true;
        QVERIFY(queue.manager.enqueue(queued(1)));
        QVERIFY(queue.manager.enqueue(queued(2)));
        QTRY_COMPARE_WITH_TIMEOUT(queue.server.downloadRequests, 1, 5000);
        queue.server.releaseDownloads();
        QTRY_COMPARE_WITH_TIMEOUT(queue.server.downloadRequests, 2, 10000);
        QVERIFY(queue.manager.pause(kServer, kUser, hex(2)));
        QTRY_COMPARE_WITH_TIMEOUT(queue.summaries->count(), 1, 5000);
        QCOMPARE(queue.summaryTitle(), QStringLiteral("Download finished"));
        QCOMPARE(queue.summaryText(), QStringLiteral("Item 1"));
        QCOMPARE(queue.tracker.jobs.size(), 1);
        const RecordingTracker::Job &job = queue.tracker.jobs.constFirst();
        QVERIFY(job.finished);
        QCOMPARE(job.error, int(KJob::NoError));
        QCOMPARE(job.total.value(KJob::Items), qulonglong(1));
        QCOMPARE(job.processed.value(KJob::Items), qulonglong(1));
    }

    // Going offline ends the run, and the next transfer opens a new one with a job of its own
    void goingOfflineEndsTheRun()
    {
        Queue queue;
        QVERIFY(queue.start());
        queue.server.holdDownload = true;
        QVERIFY(queue.manager.enqueue(queued(1)));
        QTRY_COMPARE_WITH_TIMEOUT(queue.server.downloadRequests, 1, 5000);
        QCOMPARE(queue.tracker.jobs.size(), 1);
        queue.manager.setOnline(false);
        QTRY_VERIFY_WITH_TIMEOUT(queue.tracker.jobs.constFirst().finished, 5000);
        QCOMPARE(queue.tracker.jobs.constFirst().error, int(KJob::NoError));
        QVERIFY(!queue.progress->running());
        QCOMPARE(queue.summaries->count(), 0);
        // The transfer that was being stopped opens nothing
        QTest::qWait(kSettleMs);
        QCOMPARE(queue.tracker.jobs.size(), 1);

        queue.server.holdDownload = false;
        queue.manager.setOnline(true);
        QTRY_COMPARE_WITH_TIMEOUT(queue.summaries->count(), 1, 10000);
        QCOMPARE(queue.tracker.jobs.size(), 2);
        QVERIFY(queue.tracker.jobs.at(1).hiddenAtRegistration);
        QCOMPARE(queue.tracker.jobs.at(1).error, int(KJob::NoError));
        QCOMPARE(queue.summaryText(), QStringLiteral("Item 1"));
    }

    // Turned off, the job ends as killed, which Plasma closes without a word, and nothing follows the queue until it is on again
    void turningTheSettingOffEndsTheJobQuietly()
    {
        Queue queue;
        QVERIFY(queue.start());
        queue.server.holdDownload = true;
        QVERIFY(queue.manager.enqueue(queued(1)));
        QTRY_COMPARE_WITH_TIMEOUT(queue.server.downloadRequests, 1, 5000);
        QCOMPARE(queue.tracker.jobs.size(), 1);
        queue.progress->setEnabled(false);
        QVERIFY(queue.tracker.jobs.constFirst().finished);
        QCOMPARE(queue.tracker.jobs.constFirst().error, int(KJob::KilledJobError));
        QVERIFY(!queue.progress->running());

        QVERIFY(queue.manager.enqueue(queued(2)));
        QTRY_COMPARE_WITH_TIMEOUT(queue.server.downloadRequests, 2, 5000);
        queue.server.holdDownload = false;
        queue.server.releaseDownloads();
        QTRY_VERIFY_WITH_TIMEOUT(!queue.manager.hasPendingWork(), 10000);
        QTest::qWait(kSettleMs);
        QCOMPARE(queue.tracker.jobs.size(), 1);
        QCOMPARE(queue.summaries->count(), 0);
    }

    // Quitting ends the job as killed and hidden, with no summary, and no run opens after it
    void quittingEndsTheJobWithoutASummary()
    {
        Queue queue;
        QVERIFY(queue.start());
        QVERIFY(!queue.progress->running());
        queue.server.holdDownload = true;
        QVERIFY(queue.manager.enqueue(queued(1)));
        QTRY_COMPARE_WITH_TIMEOUT(queue.server.downloadRequests, 1, 5000);
        QCOMPARE(queue.tracker.jobs.size(), 1);
        QVERIFY(queue.progress->endForQuit());
        const RecordingTracker::Job &job = queue.tracker.jobs.constFirst();
        QVERIFY(job.finished);
        QCOMPARE(job.error, int(KJob::KilledJobError));
        QVERIFY(job.hiddenAtFinish);
        QVERIFY(!queue.progress->endForQuit());

        QVERIFY(queue.manager.enqueue(queued(2)));
        QTRY_COMPARE_WITH_TIMEOUT(queue.server.downloadRequests, 2, 5000);
        QTest::qWait(kSettleMs);
        QCOMPARE(queue.tracker.jobs.size(), 1);
        QCOMPARE(queue.summaries->count(), 0);
    }

    // Item names are server text, and Plasma's notification body and the window's notification label read markup: both get them neutralized
    void serverNamesReachPlasmaAsPlainText()
    {
        Queue queue;
        QVERIFY(queue.start());
        queue.server.holdDownload = true;
        DownloadRecord hostile = queued(1);
        hostile.type = QStringLiteral("Episode");
        hostile.seriesName = QStringLiteral("Series");
        hostile.name = QStringLiteral("<b>Bold</b> &LT;i&gt;");
        QVERIFY(queue.manager.enqueue(hostile));
        const QString shown = QStringLiteral("Series · \u2039b>Bold\u2039/b> &\u200bLT;i&gt;");
        QTRY_COMPARE_WITH_TIMEOUT(queue.server.downloadRequests, 1, 5000);
        QCOMPARE(queue.tracker.jobs.size(), 1);
        QCOMPARE(queue.tracker.jobs.constFirst().items, QStringList{shown});

        queue.server.holdDownload = false;
        queue.server.releaseDownloads();
        QTRY_COMPARE_WITH_TIMEOUT(queue.summaries->count(), 1, 10000);
        QCOMPARE(queue.summaryText(), shown);
        QCOMPARE(DownloadProgress::plainText(QStringLiteral("a &lt; b")),
                 QStringLiteral("a &\u200blt; b"));
    }
};

QTEST_GUILESS_MAIN(TestDownloadProgress)
#include "test_download_progress.moc"
