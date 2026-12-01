// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "api/DisplayName.h"

#include <KLocalizedString>

#include <QCryptographicHash>
#include <QHash>
#include <QList>
#include <QSet>

#include <algorithm>
#include <string>
#include <utility>

namespace Kinefin {
namespace {
constexpr char32_t kReplacement = 0xfffd;
constexpr qsizetype kDistinguisherChars = 4;
// A tail that still leaves two labels equal is lengthened, a few rounds at most
constexpr int kMaxCollisionRounds = 8;

bool isAllowedInvisible(char32_t c)
{
    return c == 0xad || (c >= 0x200c && c <= 0x200f);
}

bool isHangulFiller(char32_t c)
{
    return c == 0x115f || c == 0x1160 || c == 0x3164 || c == 0xffa0;
}

bool isControl(char32_t c)
{
    return c < 0x20 || (c >= 0x7f && c <= 0x9f) || c == 0x2028 || c == 0x2029;
}

// The Default_Ignorable_Code_Point set of Unicode: what draws nothing, so a name that holds some looks like the same name without them; displayName() lets through the soft hyphen, the joiners and direction marks, the combining grapheme joiner, the Khmer inherent vowels, the Mongolian and variation selectors and some unassigned points, and replaces the other ones
bool isInvisible(char32_t c)
{
    const auto in = [c](char32_t first, char32_t last) { return c >= first && c <= last; };
    return c == 0xad || c == 0x34f || c == 0x61c || in(0x115f, 0x1160) || in(0x17b4, 0x17b5)
           || in(0x180b, 0x180f) || in(0x200b, 0x200f) || in(0x202a, 0x202e) || in(0x2060, 0x206f)
           || c == 0x3164 || in(0xfe00, 0xfe0f) || c == 0xfeff || c == 0xffa0 || in(0xfff0, 0xfff8)
           || in(0x1bca0, 0x1bca3) || in(0x1d173, 0x1d17a) || in(0xe0000, 0xe0fff);
}

// What two shown names must have in common to look the same: no character that draws nothing, then NFKC and case folding
QString comparisonKey(const QString &shown)
{
    std::u32string visible;
    for (const char32_t c : shown.toStdU32String()) {
        if (!isInvisible(c))
            visible.push_back(c);
    }
    return QString::fromStdU32String(visible)
        .simplified()
        .normalized(QString::NormalizationForm_KC)
        .toCaseFolded();
}

QString label(const QString &shown, const QString &tail)
{
    if (tail.isEmpty())
        return shown;
    return i18nc("@item a user name followed by characters that tell the user from another one "
                 "with the same name: %1 is the name, %2 the characters",
                 "%1 (%2)", shown, tail);
}
} // namespace

bool isRefusedNameCharacter(char32_t c)
{
    if (isAllowedInvisible(c))
        return false;
    return isHangulFiller(c) || QChar::category(c) == QChar::Other_Format;
}

QString displayName(const QString &name)
{
    std::u32string points = name.toStdU32String();
    for (char32_t &c : points) {
        if (isRefusedNameCharacter(c))
            c = kReplacement;
        else if (isControl(c))
            c = U' ';
    }
    std::u32string shown = QString::fromStdU32String(points).simplified().toStdU32String();
    // What the name ends with shows nothing: the white space and the invisible characters go, so that no visible character left means an empty result
    while (!shown.empty() && (QChar::isSpace(shown.back()) || isAllowedInvisible(shown.back())))
        shown.pop_back();
    return QString::fromStdU32String(shown);
}

QStringList nameDistinguishers(const QStringList &names, const QStringList &keys)
{
    const qsizetype count = names.size();
    QStringList shown;
    QStringList looks;
    QStringList ids;
    for (qsizetype i = 0; i < count; ++i) {
        shown.append(displayName(names.at(i)));
        looks.append(comparisonKey(shown.at(i)));
        const QString key = i < keys.size() ? keys.at(i).toLower() : QString();
        // The tail is shown: a key that is not plain ASCII letters and digits (an id from a hostile server) gives way to its hash, and a missing one to the hash of the name
        const bool plain = !key.isEmpty() && std::all_of(key.cbegin(), key.cend(), [](QChar c) {
            return (c >= u'0' && c <= u'9') || (c >= u'a' && c <= u'z');
        });
        // The mark keeps a hashed id from ever equalling a plain one; the tail comes from the end, so it never shows
        ids.append(plain
                       ? key
                       : QLatin1Char('#')
                             + QString::fromLatin1(QCryptographicHash::hash(
                                                       (key.isEmpty() ? names.at(i) : key).toUtf8(),
                                                       QCryptographicHash::Sha256)
                                                       .toHex()));
    }
    const auto usersOf = [&ids](const QList<qsizetype> &group) {
        QSet<QString> users;
        for (const qsizetype i : group)
            users.insert(ids.at(i));
        return users;
    };
    // The length of each entry's tail, 0 for none
    QList<qsizetype> lengths(count, 0);
    QHash<QString, QList<qsizetype>> groups;
    for (qsizetype i = 0; i < count; ++i) {
        if (!shown.at(i).isEmpty())
            groups[looks.at(i)].append(i);
    }
    for (const QList<qsizetype> &group : std::as_const(groups)) {
        const qsizetype users = usersOf(group).size();
        if (users < 2)
            continue;
        qsizetype longest = 0;
        for (const qsizetype i : group)
            longest = std::max(longest, ids.at(i).size());
        qsizetype length = kDistinguisherChars;
        while (length < longest) {
            QSet<QString> ends;
            for (const qsizetype i : group)
                ends.insert(ids.at(i).right(length));
            if (ends.size() == users)
                break;
            ++length;
        }
        for (const qsizetype i : group)
            lengths[i] = length;
    }
    const auto tailOf = [&](qsizetype i) {
        return lengths.at(i) > 0 ? ids.at(i).right(lengths.at(i)) : QString();
    };
    // A tail can make a label equal to another one (a user really named "Anna (3f2a)"): those entries get a longer tail, or their first
    for (int round = 0; round < kMaxCollisionRounds; ++round) {
        QHash<QString, QList<qsizetype>> labels;
        for (qsizetype i = 0; i < count; ++i) {
            if (!shown.at(i).isEmpty())
                labels[label(shown.at(i), tailOf(i))].append(i);
        }
        bool lengthened = false;
        for (const QList<qsizetype> &group : std::as_const(labels)) {
            if (usersOf(group).size() < 2)
                continue;
            for (const qsizetype i : group) {
                if (lengths.at(i) > 0 && lengths.at(i) >= ids.at(i).size())
                    continue;
                lengths[i] = lengths.at(i) == 0 ? kDistinguisherChars : lengths.at(i) + 1;
                lengthened = true;
            }
        }
        if (!lengthened)
            break;
    }
    QStringList tails;
    for (qsizetype i = 0; i < count; ++i)
        tails.append(tailOf(i));
    return tails;
}

QStringList distinctDisplayNames(const QStringList &names, const QStringList &keys)
{
    const QStringList tails = nameDistinguishers(names, keys);
    QStringList labels;
    for (qsizetype i = 0; i < names.size(); ++i)
        labels.append(label(displayName(names.at(i)), tails.at(i)));
    return labels;
}

} // namespace Kinefin
