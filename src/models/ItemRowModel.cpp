// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ItemRowModel.h"

#include <QJsonValue>

#include <algorithm>

namespace Kinefin {

ItemRowModel::ItemRowModel(JellyfinClient *client, bool landscape, QObject *parent,
                           bool seasonCounts)
    : QAbstractListModel(parent), m_client(client), m_landscape(landscape),
      m_seasonCounts(seasonCounts)
{
    if (!m_client)
        return;
    connect(m_client, &JellyfinClient::itemFavoriteUpdated, this,
            [this](const QString &id, bool favorite) {
                for (size_t i = 0; i < m_items.size(); ++i) {
                    ItemSummary &item = m_items[i];
                    if (item.favorite == favorite || !sameItemId(item.id, id))
                        continue;
                    item.favorite = favorite;
                    const QModelIndex row = index(int(i));
                    Q_EMIT dataChanged(row, row, {FavoriteRole});
                }
            });
    connect(m_client, &JellyfinClient::itemPlayedUpdated, this,
            [this](const QString &id, bool played) {
                for (size_t i = 0; i < m_items.size(); ++i) {
                    if (!sameItemId(m_items[i].id, id))
                        continue;
                    applyPlayed(m_items[i], played);
                    const QModelIndex row = index(int(i));
                    Q_EMIT dataChanged(row, row);
                }
            });
    connect(m_client, &JellyfinClient::itemUnplayedCountUpdated, this,
            [this](const QString &id, int count) {
                for (size_t i = 0; i < m_items.size(); ++i) {
                    if (!sameItemId(m_items[i].id, id) || m_items[i].unplayedCount == count)
                        continue;
                    m_items[i].unplayedCount = count;
                    const QModelIndex row = index(int(i));
                    Q_EMIT dataChanged(row, row);
                }
            });
    connect(m_client, &JellyfinClient::itemProgressUpdated, this,
            [this](const QString &id, qint64 position, double percentage) {
                for (size_t i = 0; i < m_items.size(); ++i) {
                    if (!sameItemId(m_items[i].id, id))
                        continue;
                    applyProgress(m_items[i], position, percentage);
                    const QModelIndex row = index(int(i));
                    Q_EMIT dataChanged(row, row);
                }
            });
}

void ItemRowModel::setItems(const QJsonArray &items)
{
    std::vector<ItemSummary> parsed;
    for (const QJsonValue &value : items) {
        if (int(parsed.size()) == MaxItems)
            break;
        ItemSummary summary = parseItemSummary(value.toObject());
        if (summary.valid)
            parsed.push_back(std::move(summary));
    }
    // The same items in the same order are updated in place: the cards stay, with their images and the row's scroll position
    const bool sameItems =
        std::equal(parsed.begin(), parsed.end(), m_items.begin(), m_items.end(),
                   [](const ItemSummary &a, const ItemSummary &b) { return a.id == b.id; });
    if (sameItems) {
        m_items = std::move(parsed);
        if (!m_items.empty())
            Q_EMIT dataChanged(index(0), index(count() - 1));
        return;
    }
    const bool countChangedNow = parsed.size() != m_items.size();
    beginResetModel();
    m_items = std::move(parsed);
    endResetModel();
    if (countChangedNow)
        Q_EMIT countChanged();
}

int ItemRowModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : count();
}

QHash<int, QByteArray> ItemRowModel::roleNames() const
{
    QHash<int, QByteArray> names{{ItemIdRole, "itemId"},
                                 {NameRole, "name"},
                                 {EpisodeTitleRole, "episodeTitle"},
                                 {SeasonNumberRole, "seasonNumber"},
                                 {EpisodeNumberRole, "episodeNumber"},
                                 {YearRole, "year"},
                                 {TypeRole, "type"},
                                 {ImageUrlRole, "imageUrl"},
                                 {PlayedRole, "played"},
                                 {UnplayedCountRole, "unplayedCount"},
                                 {PlayedPercentageRole, "playedPercentage"},
                                 {FavoriteRole, "favorite"},
                                 {ExtraTypeRole, "extraType"}};
    names.insert(cardRoleNames());
    return names;
}

QUrl ItemRowModel::imageUrlFor(const ItemSummary &item) const
{
    return cardImageUrl(m_client, item, m_landscape, m_landscape ? LandscapeWidth : PosterWidth);
}

QVariant ItemRowModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.parent().isValid() || index.row() < 0 || index.row() >= count())
        return {};
    const ItemSummary &item = m_items[size_t(index.row())];
    const bool episode = item.type == QLatin1String("Episode");
    switch (role) {
    case Qt::DisplayRole:
    case NameRole:
        // An episode is listed under its series
        return episode && !item.seriesName.isEmpty() ? item.seriesName : item.name;
    case EpisodeTitleRole:
        return episode ? item.name : QString();
    case SeasonNumberRole:
        return item.seasonNumber;
    case EpisodeNumberRole:
        return item.episodeNumber;
    case ItemIdRole:
        return item.id;
    case YearRole:
        return item.year;
    case TypeRole:
        return item.type;
    case ImageUrlRole:
        return imageUrlFor(item);
    case PlayedRole:
        return item.played;
    case UnplayedCountRole:
        return item.unplayedCount;
    case PlayedPercentageRole:
        return item.playedPercentage;
    case FavoriteRole:
        return item.favorite;
    case ExtraTypeRole:
        return item.extraType;
    case SeasonCountRole:
    case EpisodeCountRole:
    case SeriesProgressRole:
        if (!m_seasonCounts)
            // cppcheck-suppress duplicateExpressionTernary ; the progress is a real and the counts an int, as the card roles give them
            return role == SeriesProgressRole ? QVariant(qreal(-1)) : QVariant(-1);
        return cardRoleData(item, role);
    default:
        return cardRoleData(item, role);
    }
}
} // namespace Kinefin
