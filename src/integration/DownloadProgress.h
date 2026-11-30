// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QList>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QTimer>

#include <KJob>

#include "downloads/DownloadStore.h"

class KJobTrackerInterface;

namespace Kinefin {
class DownloadManager;

// What a run's job shows: the item fetching now, the failures so far, and the items and known bytes of the run with what is done of them
struct DownloadRunProgress {
    QString item;
    int failed = 0;
    qulonglong items = 0;
    qulonglong itemsDone = 0;
    qulonglong bytes = 0;
    qulonglong bytesDone = 0;
    qint64 bytesPerSecond = 0;
};

// One run of the download queue as Plasma shows it: progress only, with no capabilities (Pause and Cancel stay in the window), and no finished entry of its own, since Kinefin reports the end itself
class DownloadRunJob final : public KJob {
    Q_OBJECT

  public:
    explicit DownloadRunJob(QObject *parent = nullptr);

    // Nothing to start: the queue runs on its own and the job only mirrors it
    void start() override {}
    void update(const DownloadRunProgress &progress);
    // Always NoError: Plasma keeps a job that ends with an error as a failure entry of its own, next to Kinefin's notification
    void finishRun();
    // KilledJobError, which Plasma closes without a word: the setting went off or Kinefin quits
    void cancelRun();

  protected:
    bool doKill() override { return true; }

  private:
    QString m_item;
    int m_failed = -1;
};

// Plasma's view of the download queue of a profile. A run opens when a transfer starts and closes when the queue has nothing left to fetch now (DownloadManager::hasPendingWork), so a pause, the waiting records and going offline end it too. Its members are the wanted queued or fetching records when it opens and every record queued or fetched after; a paused, waiting or removed member leaves it. While a run holds a download the user asked for, a DownloadRunJob shows it in Plasma's notifications and on the task manager entry; a run of rule downloads alone has none, since the HIG keeps that progress for what the user started, and it reports its end only when a download failed. runFinished reports the end, which main.cpp turns into a notification. Nothing here talks to the bus: the tracker is given
class DownloadProgress final : public QObject {
    Q_OBJECT

  public:
    // How long progress gathers before the run is looked at again: a transfer reports every chunk
    static constexpr int IntervalMs = 1000;

    DownloadProgress(DownloadManager &manager, KJobTrackerInterface &tracker,
                     QObject *parent = nullptr);
    ~DownloadProgress() override;

    // Downloads > Show Downloads in Notifications; off ends the run without a word
    void setEnabled(bool enabled);
    bool enabled() const;
    bool running() const;
    // Ends the run without a summary and opens no other; true when a job was open, so the caller can push its end out on the bus before the process leaves
    bool endForQuit();

    // In step with plainNotificationText in Main.qml: the window's notification label and Plasma's notification body both read markup, and an item name is server text
    static QString plainText(const QString &text);
    // An episode with its series, as the second line of a card names it; plain text
    static QString itemName(const DownloadRecord &record);

  Q_SIGNALS:
    // A run ended with downloads that finished or failed, never for rule downloads that all finished: the title and the text are ready to show, server names neutralized
    void runFinished(int completed, int failed, const QString &title, const QString &text);

  private:
    struct Snapshot {
        QList<DownloadRecord> completed;
        QList<DownloadRecord> failed;
        DownloadRunProgress progress;
        bool requested = false;
    };

    void schedule();
    void onRecordChanged(const DownloadRecord &record);
    void evaluate();
    void openRun();
    // Drops the members that left and reads the rest
    Snapshot collect();
    void refresh();
    void closeRun();
    void endJob(bool cancelled);

    DownloadManager &m_manager;
    KJobTrackerInterface &m_tracker;
    QTimer m_timer;
    QSet<QString> m_members;
    QPointer<DownloadRunJob> m_job;
    bool m_open = false;
    bool m_enabled = true;
    bool m_quitting = false;
};
} // namespace Kinefin
