// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QList>
#include <QString>
#include <QStringList>

namespace Kinefin {

// The items the player plays as one entry of its playlist: the intros before a feature, the feature and the other parts of a multi-part movie, or a sequence of items (the local trailers of an item). It never touches the saved queue or the series list
class PlaybackChain {
  public:
    enum class Kind { Intro, Feature, Part, Sequence };
    struct Entry {
        QString id;
        Kind kind = Kind::Feature;
        // Of the feature: the version and the stream indexes the play asked for (-1 and -2 leave them to the server), applied when it starts after its intros
        QString sourceId{};
        int audio = -1;
        int subtitle = -2;
    };
    // A server list longer than this is cut
    static constexpr int MaxItems = 16;

    // One feature, its parts not known yet
    void startFeature(const QString &id);
    // Items played one after another, the first one now; false, with the chain empty, when no id is valid
    bool startSequence(const QStringList &ids);
    void clear();
    [[nodiscard]] bool isEmpty() const { return m_entries.isEmpty(); }
    // Intros before a feature that has not played yet, in the order given: the first one plays now; false when none is added
    bool prependIntros(const QStringList &ids);
    // What the feature plays with once its intros are over
    void setFeatureStreams(const QString &sourceId, int audio, int subtitle);
    // The feature's other parts after it, in the order given, while it has none; false when none is added
    bool appendParts(const QStringList &ids);
    // A chain that opens on a later part of a movie (a saved queue resumed there): the feature and that part, which plays; it is partial until setParts() has the list. False, with the chain unchanged, when an id is not valid or both are the same item
    bool restorePart(const QString &featureId, const QString &partId);
    // The parts of a partial chain, in the order given, the restored one among them: the chain is whole afterwards. The place of the restored part follows the list, the feature stays where it was; false, with the entries unchanged, when the list lacks the restored part or the chain is not partial
    bool setParts(const QStringList &ids);
    // The feature and the part a saved queue was resumed on are all it knows: the other parts are not listed yet, so it reports no part count or number
    [[nodiscard]] bool partial() const { return m_partial; }
    // Whether advance() and back() have somewhere to go: back never leaves the feature for its intros
    [[nodiscard]] bool hasNext() const;
    [[nodiscard]] bool hasPrevious() const;
    // A step to the next or the previous entry; false, with nothing moved, when there is none
    bool advance();
    bool back();
    // The feature plays again, without its intros (Repeat One)
    void restartFeature();
    [[nodiscard]] const Entry *current() const;
    // The entry of the playlist the chain stands for: the feature, or the first item of a sequence
    [[nodiscard]] QString featureId() const;
    [[nodiscard]] bool onFeature() const;
    [[nodiscard]] bool onPart() const;
    [[nodiscard]] QStringList ids() const;
    // The place of the playing part among the feature and its parts, from 1, and how many there are; both 0 without parts, and the number 0 while an intro plays
    [[nodiscard]] int partNumber() const;
    [[nodiscard]] int partCount() const;
    // The same for the intro that plays: the number 0 when none plays
    [[nodiscard]] int introNumber() const;
    [[nodiscard]] int introCount() const;

  private:
    // The valid ids of `ids`, each once and none already in the chain, at most MaxItems
    QStringList usableIds(const QStringList &ids) const;
    QList<Entry> m_entries;
    int m_position = -1;
    int m_featureIndex = -1;
    bool m_partial = false;
};
} // namespace Kinefin
