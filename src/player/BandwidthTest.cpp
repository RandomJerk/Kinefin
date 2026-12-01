// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "player/BandwidthTest.h"

#include "player/BitrateFallback.h"

#include <algorithm>
#include <utility>

namespace Kinefin {

qint64 measuredCap(std::optional<qint64> rate)
{
    if (!rate || *rate <= 0)
        return UnlimitedBitrate;
    return std::clamp<qint64>(*rate / 10 * 7, FallbackLadder.back(), UnlimitedBitrate);
}

BandwidthTest::BandwidthTest()
{
    m_elapsed.start();
}

qint64 BandwidthTest::now() const
{
    return m_clock ? m_clock() : m_elapsed.elapsed();
}

void BandwidthTest::setClock(std::function<qint64()> nowMs)
{
    m_clock = std::move(nowMs);
}

std::optional<qint64> BandwidthTest::cached(const QString &key) const
{
    if (key.isEmpty() || key != m_key || now() - m_storedAt >= m_keepMs)
        return std::nullopt;
    return m_cap;
}

void BandwidthTest::start(const QString &key)
{
    m_measuring = key;
    m_step = -1;
    m_rate.reset();
}

int BandwidthTest::networkKnown(bool inNetwork)
{
    if (!running() || m_step >= 0)
        return 0;
    // jellyfin-web asks 140 Mbit/s there; no cap lets a remux above that still play directly
    if (inNetwork) {
        finish(KeepMs);
        return 0;
    }
    m_step = 0;
    return Steps.front().bytes;
}

int BandwidthTest::measured(qint64 bytes, qint64 elapsedMs)
{
    if (!running() || m_step < 0)
        return 0;
    if (bytes <= 0) {
        failed();
        return 0;
    }
    const qint64 rate =
        m_override ? *m_override : bytes * 8 * 1000 / std::max<qint64>(elapsedMs, 1);
    m_rate = rate;
    const Step &step = Steps[std::size_t(m_step)];
    if (bytes < step.bytes || rate < step.threshold || ++m_step >= int(Steps.size())) {
        finish(KeepMs);
        return 0;
    }
    return Steps[std::size_t(m_step)].bytes;
}

void BandwidthTest::failed()
{
    if (running())
        finish(FailedKeepMs);
}

void BandwidthTest::store(const QString &key, qint64 cap, qint64 keepMs)
{
    m_key = key;
    m_cap = std::clamp<qint64>(cap, FallbackLadder.back(), UnlimitedBitrate);
    m_storedAt = now();
    m_keepMs = keepMs;
}

void BandwidthTest::clear()
{
    m_key.clear();
    m_measuring.clear();
    m_step = -1;
    m_rate.reset();
}

void BandwidthTest::finish(qint64 keepMs)
{
    store(m_measuring, measuredCap(m_rate), keepMs);
    m_measuring.clear();
    m_step = -1;
    m_rate.reset();
}

} // namespace Kinefin
