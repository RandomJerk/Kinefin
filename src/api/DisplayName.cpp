// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "api/DisplayName.h"

#include <string>

namespace Kinefin {
namespace {
constexpr char32_t kReplacement = 0xfffd;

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
    const QString shown = QString::fromStdU32String(points).simplified();
    for (const char32_t c : shown.toStdU32String()) {
        if (!QChar::isSpace(c) && !isAllowedInvisible(c))
            return shown;
    }
    return {};
}

} // namespace Kinefin
