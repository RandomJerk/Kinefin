// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QElapsedTimer>
#include <QString>
#include <QtGlobal>

#include <array>
#include <functional>
#include <optional>

namespace Kinefin {

// The cap a measured rate (bit/s) gives: 70 % of it, within the fallback ladder's floor and UnlimitedBitrate; no rate gives UnlimitedBitrate
qint64 measuredCap(std::optional<qint64> rate);

// The connection measurement before a stream, as jellyfin-web detects the bit rate: inside the server's network no cap, outside it downloads of growing size, each one only when the one before ran faster than its threshold, and the cap of the last rate; the cap is kept for an hour per server and user, and for five minutes after a failed measurement. It owns the steps and the cache; the controller makes the requests
class BandwidthTest {
  public:
    struct Step {
        int bytes;
        // A rate under this (bit/s) ends the measurement
        qint64 threshold;
    };
    static constexpr std::array<Step, 3> Steps{
        {{500'000, 500'000}, {1'000'000, 20'000'000}, {3'000'000, 50'000'000}}};
    static constexpr qint64 KeepMs = 60 * 60 * 1000;
    static constexpr qint64 FailedKeepMs = 5 * 60 * 1000;

    BandwidthTest();
    // Tests move a fake monotonic clock in milliseconds
    void setClock(std::function<qint64()> nowMs);
    // Tests: every download counts as this rate (bit/s) instead of its own; empty measures again
    void setRateOverride(std::optional<qint64> bitsPerSecond) { m_override = bitsPerSecond; }

    // The cap kept for `key` (server and user) when it was set within KeepMs, or within FailedKeepMs when the measurement failed
    [[nodiscard]] std::optional<qint64> cached(const QString &key) const;
    // Starts measuring for `key`: the server's answer on its network comes first
    void start(const QString &key);
    [[nodiscard]] bool running() const { return !m_measuring.isEmpty(); }
    // The server's answer (a failed one counts as outside): returns the size of the first download, or 0 when the measurement is over and its cap kept
    int networkKnown(bool inNetwork);
    // The download asked for ended: `bytes` arrived in `elapsedMs`, fewer than asked when it ran out of time, which ends the measurement. Returns the size of the next one, or 0 when the measurement is over and its cap kept
    int measured(qint64 bytes, qint64 elapsedMs);
    // A download failed, was cut off before it ran long enough to measure, or the wait ran out with nothing of the download measured: the measurement ends with the last rate, unlimited without one, and counts as failed: its result is kept for FailedKeepMs, so the next play after that measures again
    void failed();
    // Keeps `cap` for `key` as if measured now, for `keepMs`
    void store(const QString &key, qint64 cap, qint64 keepMs = KeepMs);
    // Forgets the kept cap and the measurement under way: the network changed or the account left
    void clear();

  private:
    qint64 now() const;
    void finish(qint64 keepMs);

    std::function<qint64()> m_clock;
    QElapsedTimer m_elapsed;
    std::optional<qint64> m_override;
    QString m_measuring;
    int m_step = -1;
    std::optional<qint64> m_rate;
    QString m_key;
    qint64 m_cap = 0;
    qint64 m_storedAt = 0;
    qint64 m_keepMs = KeepMs;
};

} // namespace Kinefin
