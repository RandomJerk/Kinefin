// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "DownloadProgress.h"

#include "downloads/DownloadManager.h"

#include <QHash>
#include <QPair>
#include <QRegularExpression>
#include <QStringList>

#include <KJobTrackerInterface>
#include <KLocalizedString>

#include <algorithm>

namespace Kinefin {
namespace {
bool isFetching(const DownloadRecord &record)
{
    return record.state == QLatin1String("fetching");
}

// What joins a run: a record the queue is about to fetch or fetches now
bool joins(const DownloadRecord &record)
{
    if (!record.wanted)
        return false;
    return record.state == QLatin1String("queued") || record.state == QLatin1String("fetching");
}

// What keeps a member in its run: still to fetch, or finished either way. Paused, waiting and cancelled records leave it
bool stays(const DownloadRecord &record)
{
    if (!record.wanted)
        return false;
    if (record.state == QLatin1String("error"))
        return record.error != QLatin1String("cancelled");
    return joins(record) || record.state == QLatin1String("completed")
           || record.state == QLatin1String("exported");
}

bool isDone(const DownloadRecord &record)
{
    return record.state == QLatin1String("completed") || record.state == QLatin1String("exported");
}
} // namespace

DownloadRunJob::DownloadRunJob(QObject *parent) : KJob(parent)
{
    // KUiServerV2JobTracker reads this only when it asks Plasma for the view, as the `transient` hint, so it is set before the job is registered
    setFinishedNotificationHidden(true);
}

void DownloadRunJob::update(const DownloadRunProgress &progress)
{
    if (progress.item != m_item || progress.failed != m_failed) {
        m_item = progress.item;
        m_failed = progress.failed;
        QList<QPair<QString, QString>> fields;
        if (!progress.item.isEmpty())
            fields.append(qMakePair(
                i18nc("@label the movie or episode being downloaded now", "Now downloading"),
                progress.item));
        if (progress.failed > 0)
            fields.append(qMakePair(i18n("Failed"), QString::number(progress.failed)));
        Q_EMIT description(this, i18n("Downloading"), fields.value(0), fields.value(1));
    }
    // The bytes give the finer progress while any member has a known size
    setProgressUnit(progress.bytes > 0 ? Bytes : Items);
    setTotalAmount(Items, progress.items);
    setProcessedAmount(Items, progress.itemsDone);
    setTotalAmount(Bytes, progress.bytes);
    setProcessedAmount(Bytes, std::min(progress.bytesDone, progress.bytes));
    emitSpeed(static_cast<unsigned long>(std::max<qint64>(progress.bytesPerSecond, 0)));
}

void DownloadRunJob::finishRun()
{
    setError(NoError);
    emitResult();
}

void DownloadRunJob::cancelRun()
{
    kill(KJob::Quietly);
}

DownloadProgress::DownloadProgress(DownloadManager &manager, KJobTrackerInterface &tracker,
                                   QObject *parent)
    : QObject(parent), m_manager(manager), m_tracker(tracker)
{
    m_timer.setSingleShot(true);
    m_timer.setInterval(IntervalMs);
    QObject::connect(&m_timer, &QTimer::timeout, this, &DownloadProgress::evaluate);
    QObject::connect(&m_manager, &DownloadManager::recordChanged, this,
                     &DownloadProgress::onRecordChanged);
    QObject::connect(&m_manager, &DownloadManager::recordsChanged, this,
                     &DownloadProgress::schedule);
    QObject::connect(&m_manager, &DownloadManager::downloadCompleted, this,
                     &DownloadProgress::schedule);
    QObject::connect(&m_manager, &DownloadManager::downloadRemoved, this,
                     &DownloadProgress::schedule);
    // A transfer may already run
    schedule();
}

DownloadProgress::~DownloadProgress()
{
    endJob(true);
}

void DownloadProgress::setEnabled(bool enabled)
{
    if (m_enabled == enabled)
        return;
    m_enabled = enabled;
    if (enabled) {
        schedule();
        return;
    }
    m_timer.stop();
    endJob(true);
    m_open = false;
    m_members.clear();
}

bool DownloadProgress::enabled() const
{
    return m_enabled;
}

bool DownloadProgress::running() const
{
    return m_open;
}

bool DownloadProgress::endForQuit()
{
    if (m_quitting)
        return false;
    m_quitting = true;
    m_timer.stop();
    const bool hadJob = !m_job.isNull();
    endJob(true);
    m_open = false;
    m_members.clear();
    return hadJob;
}

QString DownloadProgress::plainText(const QString &text)
{
    static const QRegularExpression escapedLessThan(QStringLiteral("&(?=lt;)"),
                                                    QRegularExpression::CaseInsensitiveOption);
    QString plain = text;
    plain.replace(QLatin1Char('<'), QChar(0x2039));
    plain.replace(escapedLessThan, QStringLiteral("&\u200b"));
    return plain;
}

QString DownloadProgress::itemName(const DownloadRecord &record)
{
    if (record.seriesName.isEmpty())
        return plainText(record.name);
    return plainText(record.seriesName + QStringLiteral(" · ") + record.name);
}

void DownloadProgress::schedule()
{
    if (m_enabled && !m_quitting && !m_timer.isActive())
        m_timer.start();
}

void DownloadProgress::onRecordChanged(const DownloadRecord &record)
{
    if (!m_enabled || m_quitting)
        return;
    // A run opens as its first transfer starts, not on the timer: a short download would end before it. A transfer that is being stopped while offline still reports, and hasPendingWork keeps it from opening one
    if (!m_open) {
        if (isFetching(record) && m_manager.hasPendingWork())
            openRun();
    } else if (joins(record)) {
        m_members.insert(record.key());
    }
    schedule();
}

void DownloadProgress::evaluate()
{
    if (!m_enabled || m_quitting)
        return;
    const bool pending = m_manager.hasPendingWork();
    if (!m_open) {
        // A transfer that was already running when this began, or when the setting came back on
        const QList<DownloadRecord> records = m_manager.store()->records();
        if (pending && std::any_of(records.cbegin(), records.cend(), isFetching))
            openRun();
        return;
    }
    if (pending)
        refresh();
    else
        closeRun();
}

void DownloadProgress::openRun()
{
    m_open = true;
    m_members.clear();
    const QList<DownloadRecord> records = m_manager.store()->records();
    for (const DownloadRecord &record : records) {
        if (joins(record))
            m_members.insert(record.key());
    }
    refresh();
}

DownloadProgress::Snapshot DownloadProgress::collect()
{
    Snapshot snapshot;
    QHash<QString, DownloadRecord> members;
    const QList<DownloadRecord> records = m_manager.store()->records();
    for (const DownloadRecord &record : records) {
        const QString key = record.key();
        if (m_members.contains(key) && stays(record))
            members.insert(key, record);
    }
    // A removed record is no longer in the store
    for (auto member = m_members.begin(); member != m_members.end();) {
        if (members.contains(*member))
            ++member;
        else
            member = m_members.erase(member);
    }
    const DownloadRecord *current = nullptr;
    DownloadRunProgress &progress = snapshot.progress;
    for (const DownloadRecord &record : std::as_const(members)) {
        snapshot.requested = snapshot.requested || record.ruleId.isEmpty();
        const bool done = isDone(record);
        if (done)
            snapshot.completed.append(record);
        else if (record.state == QLatin1String("error") && !m_manager.retryPending(record.key()))
            snapshot.failed.append(record);
        // The oldest request the queue fetches now, as it starts them in that order
        if (isFetching(record)
            && (!current || record.addedAt < current->addedAt
                || (record.addedAt == current->addedAt && record.key() < current->key())))
            current = &record;
        if (record.size > 0) {
            progress.bytes += qulonglong(record.size);
            progress.bytesDone += qulonglong(
                done ? record.size : std::clamp<qint64>(record.bytesWritten, 0, record.size));
        }
    }
    progress.items = qulonglong(members.size());
    progress.itemsDone = qulonglong(snapshot.completed.size());
    progress.failed = int(snapshot.failed.size());
    progress.bytesPerSecond = m_manager.totalBytesPerSecond();
    if (current)
        progress.item = itemName(*current);
    // A summary lists the oldest request first
    const auto olderFirst = [](const DownloadRecord &left, const DownloadRecord &right) {
        return left.addedAt != right.addedAt ? left.addedAt < right.addedAt
                                             : left.key() < right.key();
    };
    std::sort(snapshot.completed.begin(), snapshot.completed.end(), olderFirst);
    std::sort(snapshot.failed.begin(), snapshot.failed.end(), olderFirst);
    return snapshot;
}

void DownloadProgress::refresh()
{
    const Snapshot snapshot = collect();
    // A run of rule downloads gets its job once a download the user asked for joins it
    if (!m_job && snapshot.requested) {
        m_job = new DownloadRunJob;
        m_tracker.registerJob(m_job);
    }
    if (m_job)
        m_job->update(snapshot.progress);
}

void DownloadProgress::closeRun()
{
    const Snapshot snapshot = collect();
    if (m_job)
        m_job->update(snapshot.progress);
    endJob(false);
    m_open = false;
    m_members.clear();
    const int completed = int(snapshot.completed.size());
    const int failed = int(snapshot.failed.size());
    // Rule downloads that all arrived are expected events, which the HIG keeps out of notifications: the Downloads tab lists them
    if ((completed == 0 && failed == 0) || (failed == 0 && !snapshot.requested))
        return;
    QString title;
    QStringList lines;
    if (failed == 0) {
        if (completed == 1) {
            title = i18n("Download finished");
            lines << itemName(snapshot.completed.constFirst());
        } else {
            title = i18np("%1 download finished", "%1 downloads finished", completed);
        }
    } else {
        const QString reason = snapshot.failed.constFirst().error;
        if (failed == 1) {
            title = i18nc("@title %1 is the name of a movie or an episode", "Could not download %1",
                          itemName(snapshot.failed.constFirst()));
            lines << DownloadManager::errorText(reason);
        } else {
            title = i18np("%1 download failed", "%1 downloads failed", failed);
            const auto sameReason = [&reason](const DownloadRecord &record) {
                return record.error == reason;
            };
            const bool oneReason =
                std::all_of(snapshot.failed.cbegin(), snapshot.failed.cend(), sameReason);
            lines << (oneReason ? DownloadManager::errorText(reason)
                                : i18n("The Downloads tab shows why each one failed"));
        }
        if (completed > 0)
            lines << i18np("%1 other download finished", "%1 other downloads finished", completed);
    }
    lines.removeAll(QString());
    Q_EMIT runFinished(completed, failed, title, lines.join(QLatin1Char('\n')));
}

void DownloadProgress::endJob(bool cancelled)
{
    if (!m_job)
        return;
    DownloadRunJob *job = m_job;
    m_job = nullptr;
    if (cancelled)
        job->cancelRun();
    else
        job->finishRun();
}
} // namespace Kinefin
