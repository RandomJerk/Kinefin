// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>

namespace Kinefin {

// A character that a name from the server may not hold, because it reorders or hides text: the embedding, override and isolate controls, the tag characters, every other format character except the five that scripts and emoji sequences need (soft hyphen, ZWNJ, ZWJ, LRM, RLM), and the four Hangul fillers, which draw nothing
bool isRefusedNameCharacter(char32_t c);

// A name from the server as it is shown on one line: control characters and line separators become spaces, each refused character becomes U+FFFD (so it stays visible at either end and is never trimmed away) and the white space is simplified; empty when no visible character is left, that is when the name holds only white space and the invisible characters scripts need
QString displayName(const QString &name);

} // namespace Kinefin
