// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "player/PlaybackChain.h"

#include "api/MediaSourceSelection.h"
#include "models/ItemSummary.h"

#include <algorithm>

namespace Kinefin {

void PlaybackChain::startFeature(const QString &id)
{
    m_entries = {Entry{id, Kind::Feature}};
    m_position = 0;
    m_featureIndex = 0;
    m_partial = false;
}

bool PlaybackChain::startSequence(const QStringList &ids)
{
    clear();
    const QStringList usable = usableIds(ids);
    if (usable.isEmpty())
        return false;
    for (const QString &id : usable)
        m_entries.append(Entry{id, Kind::Sequence});
    m_position = 0;
    m_featureIndex = 0;
    return true;
}

void PlaybackChain::clear()
{
    m_entries.clear();
    m_position = -1;
    m_featureIndex = -1;
    m_partial = false;
}

bool PlaybackChain::prependIntros(const QStringList &ids)
{
    if (m_featureIndex != 0 || m_position != 0 || m_entries.size() != 1
        || m_entries.constFirst().kind != Kind::Feature)
        return false;
    const QStringList usable = usableIds(ids);
    for (qsizetype i = usable.size() - 1; i >= 0; --i)
        m_entries.prepend(Entry{usable.at(i), Kind::Intro});
    m_featureIndex = int(usable.size());
    return !usable.isEmpty();
}

void PlaybackChain::setFeatureStreams(const QString &sourceId, int audio, int subtitle)
{
    if (m_featureIndex < 0)
        return;
    Entry &feature = m_entries[m_featureIndex];
    feature.sourceId = sourceId;
    feature.audio = audio;
    feature.subtitle = subtitle;
}

bool PlaybackChain::appendParts(const QStringList &ids)
{
    if (m_featureIndex < 0 || m_entries.at(m_featureIndex).kind != Kind::Feature
        || m_featureIndex != m_entries.size() - 1)
        return false;
    const QStringList usable = usableIds(ids);
    for (const QString &id : usable)
        m_entries.append(Entry{id, Kind::Part});
    return !usable.isEmpty();
}

bool PlaybackChain::restorePart(const QString &featureId, const QString &partId)
{
    if (!isValidJellyfinId(featureId) || !isValidJellyfinId(partId)
        || sameItemId(featureId, partId))
        return false;
    m_entries = {Entry{featureId, Kind::Feature}, Entry{partId, Kind::Part}};
    m_position = 1;
    m_featureIndex = 0;
    m_partial = true;
    return true;
}

bool PlaybackChain::setParts(const QStringList &ids)
{
    if (!m_partial)
        return false;
    // The list is the last word: the chain is whole from here on, also when it lacks the restored part (the entries stay then)
    m_partial = false;
    const Entry restored = m_entries.at(1);
    QList<Entry> entries{m_entries.constFirst()};
    int position = -1;
    for (const QString &id : ids) {
        if (entries.size() > MaxItems)
            break;
        const auto same = [&id](const Entry &entry) { return sameItemId(id, entry.id); };
        if (!isValidJellyfinId(id) || std::any_of(entries.cbegin(), entries.cend(), same))
            continue;
        if (sameItemId(id, restored.id))
            position = int(entries.size());
        entries.append(Entry{id, Kind::Part});
    }
    if (position < 0)
        return false;
    // The restored part keeps playing at its place in the list; the feature, when it was stepped back to, keeps playing at its own
    if (m_position == 1)
        m_position = position;
    m_entries = entries;
    return true;
}

bool PlaybackChain::hasNext() const
{
    return m_position >= 0 && m_position + 1 < m_entries.size();
}

bool PlaybackChain::hasPrevious() const
{
    return m_position > (m_position >= m_featureIndex ? m_featureIndex : 0);
}

bool PlaybackChain::advance()
{
    if (!hasNext())
        return false;
    ++m_position;
    return true;
}

bool PlaybackChain::back()
{
    if (!hasPrevious())
        return false;
    --m_position;
    return true;
}

void PlaybackChain::restartFeature()
{
    if (m_featureIndex >= 0)
        m_position = m_featureIndex;
}

const PlaybackChain::Entry *PlaybackChain::current() const
{
    return m_position >= 0 && m_position < m_entries.size() ? &m_entries.at(m_position) : nullptr;
}

QString PlaybackChain::featureId() const
{
    return m_featureIndex >= 0 ? m_entries.at(m_featureIndex).id : QString();
}

bool PlaybackChain::onFeature() const
{
    const Entry *entry = current();
    return entry && entry->kind == Kind::Feature;
}

bool PlaybackChain::onPart() const
{
    const Entry *entry = current();
    return entry && entry->kind == Kind::Part;
}

QStringList PlaybackChain::ids() const
{
    QStringList ids;
    for (const Entry &entry : m_entries)
        ids.append(entry.id);
    return ids;
}

int PlaybackChain::partNumber() const
{
    const Entry *entry = current();
    if (partCount() == 0 || !entry || entry->kind == Kind::Sequence || entry->kind == Kind::Intro)
        return 0;
    return m_position - m_featureIndex + 1;
}

int PlaybackChain::introNumber() const
{
    const Entry *entry = current();
    return entry && entry->kind == Kind::Intro ? m_position + 1 : 0;
}

int PlaybackChain::introCount() const
{
    return int(std::count_if(m_entries.cbegin(), m_entries.cend(),
                             [](const Entry &entry) { return entry.kind == Kind::Intro; }));
}

int PlaybackChain::partCount() const
{
    if (m_partial)
        return 0;
    const auto parts = std::count_if(m_entries.cbegin(), m_entries.cend(),
                                     [](const Entry &entry) { return entry.kind == Kind::Part; });
    return parts > 0 ? int(parts) + 1 : 0;
}

QStringList PlaybackChain::usableIds(const QStringList &ids) const
{
    QStringList usable;
    for (const QString &id : ids) {
        if (usable.size() >= MaxItems)
            break;
        const auto same = [&id](const QString &other) { return sameItemId(id, other); };
        if (!isValidJellyfinId(id) || std::any_of(usable.cbegin(), usable.cend(), same)
            || std::any_of(m_entries.cbegin(), m_entries.cend(),
                           [&same](const Entry &entry) { return same(entry.id); }))
            continue;
        usable.append(id);
    }
    return usable;
}

} // namespace Kinefin
