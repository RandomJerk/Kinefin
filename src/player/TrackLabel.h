// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QLocale>
#include <QString>

namespace Kinefin {
// The language of an ISO 639 code of two or three letters in any case, with an optional region (`it`, `ita`, `ger`, `pt-BR`); AnyLanguage when Qt knows none
QLocale::Language languageOfCode(const QString &code);

// What a list of audio or subtitle tracks shows for one track: the name of its language in the interface language, then its own title ("Italian · AC3"), with the code's region after the name ("Portuguese (BR)"); the title alone when it already names the language, the language alone when the title is its bare code (`ENG`, not `ENG-AC3`); for an unknown or `und` code the title, else the code; empty without either. At most 120 characters
QString trackLabel(const QString &code, const QString &title);
} // namespace Kinefin
