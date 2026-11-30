// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "TrackLabel.h"

#include <QRegularExpression>
#include <KLocalizedString>

namespace Kinefin {
namespace {
constexpr qsizetype MaxLabel = 120;
constexpr qsizetype MaxCode = 24;

// A bare language code: two or three letters, then optionally a dash and a two-letter region (captured) or a four-letter script (`ENG`, `pt-BR`, `zh-Hans`); a codec after the dash (`ENG-AC3`) makes it a title
const QRegularExpression &codeShape()
{
    static const QRegularExpression shape(
        QStringLiteral("^[A-Za-z]{2,3}(?:-([A-Za-z]{2})|-[A-Za-z]{4})?$"));
    return shape;
}
} // namespace

QLocale::Language languageOfCode(const QString &code)
{
    const QString lower = code.toLower();
    const qsizetype dash = lower.indexOf(QLatin1Char('-'));
    return QLocale::codeToLanguage(QStringView(lower).left(dash < 0 ? lower.size() : dash));
}

QString trackLabel(const QString &code, const QString &title)
{
    const QString own = title.trimmed().left(MaxLabel);
    const QLocale::Language language = languageOfCode(code.trimmed());
    if (language == QLocale::AnyLanguage)
        return own.isEmpty() ? code.trimmed().left(MaxCode) : own;
    const QString english = QLocale::languageToString(language);
    // The iso-codes gettext catalog translates the ISO 639-3 reference names, which are Qt's English names for most languages; any other stays in English
    QString name = i18nd("iso_639-3", english.toUtf8().constData());
    name = name.left(1).toUpper() + name.mid(1);
    // Two tracks of one language that differ by region stay apart: "Portuguese (BR)"
    const QString region = codeShape().match(code.trimmed()).captured(1).toUpper();
    const QString named =
        region.isEmpty()
            ? name
            : i18nc("@item a language, then the region code of the track", "%1 (%2)", name, region);
    if (own.isEmpty() || (codeShape().match(own).hasMatch() && languageOfCode(own) == language))
        return named;
    // The title may name the language in English, as the server's DisplayTitle does, or in the language itself
    for (const QString &spelling : {name, english, QLocale(language).nativeLanguageName()}) {
        if (!spelling.isEmpty() && own.contains(spelling, Qt::CaseInsensitive))
            return own;
    }
    return i18nc("@item a track's language, then its title", "%1 · %2", named, own).left(MaxLabel);
}
} // namespace Kinefin
