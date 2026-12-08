// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ColorSchemeSetting.h"

#include "settings/ClientSettings.h"

#include <QDBusConnection>
#include <QDBusError>
#include <QDBusMessage>
#include <QDBusVariant>
#include <QIcon>
#include <QObject>
#include <KColorSchemeManager>
#include <KConfig>
#include <KConfigGroup>

#include <optional>

namespace Kinefin {
namespace {
const QLatin1String kMain("main");
const QLatin1String kColorScheme("colorScheme");
const QString kPortalService = QStringLiteral("org.freedesktop.portal.Desktop");
const QString kPortalPath = QStringLiteral("/org/freedesktop/portal/desktop");
const QString kPortalSettings = QStringLiteral("org.freedesktop.portal.Settings");
const QString kAppearance = QStringLiteral("org.freedesktop.appearance");
const QString kPreferenceKey = QStringLiteral("color-scheme");
// The start waits this long at most for the portal, so that the first window already has the desktop's scheme
constexpr int kPortalTimeoutMs = 500;

// Kirigami takes its colours from kdeglobals; outside Plasma there is mostly none and it shows Breeze Light, so Auto there follows the desktop's light or dark preference instead. That holds for the KDE platform theme, which the AppImage sets, and for the themes that give Kirigami no colours, as the Flatpak has on GNOME (none named, the portal's or GNOME's). A scheme picked in kdeglobals, as on another desktop with Plasma's integration, and a theme with a palette of its own, such as qt6ct or GTK's, keep their palette
QString platformThemeName()
{
    return qEnvironmentVariable("QT_QPA_PLATFORMTHEME").section(QLatin1Char(':'), 0, 0);
}

bool onPlasma()
{
    return qEnvironmentVariable("XDG_CURRENT_DESKTOP")
        .split(QLatin1Char(':'))
        .contains(QLatin1String("KDE"), Qt::CaseInsensitive);
}

bool followsDesktopPreference()
{
    static const QStringList themes{QString(), QStringLiteral("kde"),
                                    QStringLiteral("xdgdesktopportal"), QStringLiteral("gnome")};
    if (!themes.contains(platformThemeName()) || onPlasma())
        return false;
    const KConfig globals(QStringLiteral("kdeglobals"), KConfig::NoGlobals);
    return !globals.group(QStringLiteral("General")).hasKey("ColorScheme")
           && !globals.hasGroup(QStringLiteral("Colors:Window"));
}

// The portal's `color-scheme`: 1 prefers dark, 2 prefers light, 0 states no preference, which the desktops show light
QString schemeForPreference(uint preference)
{
    return preference == 1 ? QStringLiteral("BreezeDark") : QStringLiteral("BreezeLight");
}

std::optional<uint> preferenceOf(const QVariant &value)
{
    bool ok = false;
    const uint preference = value.toUInt(&ok);
    return ok ? std::optional<uint>(preference) : std::nullopt;
}

// The desktop's light or dark preference, as the portal reports it and announces each change; empty without a portal
class DesktopPreference final : public QObject {
    Q_OBJECT

  public:
    explicit DesktopPreference(QObject *parent) : QObject(parent)
    {
        QDBusConnection::sessionBus().connect(
            kPortalService, kPortalPath, kPortalSettings, QStringLiteral("SettingChanged"), this,
            SLOT(onSettingChanged(QString, QString, QDBusVariant)));
    }

    // Asks the portal again; only Auto needs the answer, so a session on Light or Dark never waits for it
    void refresh()
    {
        bool unknownMethod = false;
        m_preference = read(QStringLiteral("ReadOne"), &unknownMethod);
        // ReadOne came with version 2 of the interface (xdg-desktop-portal 1.17); Read, which wraps the value in one more variant, is there on older portals. A portal that did not answer in time is not asked twice
        if (unknownMethod)
            m_preference = read(QStringLiteral("Read"), nullptr);
    }

    std::optional<uint> preference() const { return m_preference; }

  Q_SIGNALS:
    void changed();

  private Q_SLOTS:
    void onSettingChanged(const QString &group, const QString &key, const QDBusVariant &value)
    {
        if (group != kAppearance || key != kPreferenceKey)
            return;
        const std::optional<uint> preference = preferenceOf(value.variant());
        if (!preference || preference == m_preference)
            return;
        m_preference = preference;
        Q_EMIT changed();
    }

  private:
    static std::optional<uint> read(const QString &method, bool *unknownMethod)
    {
        QDBusMessage call =
            QDBusMessage::createMethodCall(kPortalService, kPortalPath, kPortalSettings, method);
        call << kAppearance << kPreferenceKey;
        const QDBusMessage reply =
            QDBusConnection::sessionBus().call(call, QDBus::Block, kPortalTimeoutMs);
        if (unknownMethod)
            *unknownMethod =
                reply.errorName() == QDBusError::errorString(QDBusError::UnknownMethod);
        if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty())
            return std::nullopt;
        QVariant value = reply.arguments().constFirst().value<QDBusVariant>().variant();
        if (value.canConvert<QDBusVariant>())
            value = value.value<QDBusVariant>().variant();
        return preferenceOf(value);
    }

    std::optional<uint> m_preference;
};

// The KDE platform theme, named or picked by Qt on Plasma, has the icon engine that draws Breeze's monochrome icons in the palette's colours
bool kdePlatformTheme()
{
    const QString theme = platformThemeName();
    return theme.isEmpty() ? onPlasma() : theme == QLatin1String("kde");
}

// Without that engine nothing follows the palette: the desktop's icon theme (Yaru on Ubuntu, in the Flatpak) draws its action icons dark whatever the scheme. A Breeze scheme picked here takes the Breeze icons of its lightness, as KIconTheme::initTheme forces Breeze outside Plasma, and the platform's palette takes the platform's icon theme back
void applyIconTheme(const QString &schemeId)
{
    if (kdePlatformTheme())
        return;
    static const QString platformIcons = QIcon::themeName();
    if (schemeId == QLatin1String("BreezeDark"))
        QIcon::setThemeName(QStringLiteral("breeze-dark"));
    else if (schemeId == QLatin1String("BreezeLight"))
        QIcon::setThemeName(QStringLiteral("breeze"));
    else
        QIcon::setThemeName(platformIcons);
}

void applyColorScheme(const ClientSettings &settings, bool atStart,
                      const DesktopPreference *desktop)
{
    QString id = colorSchemeId(settings.value(kMain, kColorScheme).toString());
    if (id.isEmpty() && desktop && desktop->preference())
        id = schemeForPreference(*desktop->preference());
    // Auto at the start leaves the palette as the platform set it up: the manager is only created once a scheme was picked
    if (atStart && id.isEmpty())
        return;
    auto *manager = KColorSchemeManager::instance();
    // The choice lives in the profile's kinefin.conf only: left on, the manager writes [UiSettings] ColorScheme into the application's default config file
    manager->setAutosaveChanges(false);
    applyIconTheme(id);
    manager->activateSchemeId(id);
}
} // namespace

QString colorSchemeId(const QString &value)
{
    if (value == QLatin1String("light"))
        return QStringLiteral("BreezeLight");
    if (value == QLatin1String("dark"))
        return QStringLiteral("BreezeDark");
    return {};
}

void followColorScheme(ClientSettings &settings)
{
    const auto isAuto = [&settings] {
        return colorSchemeId(settings.value(kMain, kColorScheme).toString()).isEmpty();
    };
    DesktopPreference *desktop =
        followsDesktopPreference() ? new DesktopPreference(&settings) : nullptr;
    if (desktop && isAuto())
        desktop->refresh();
    applyColorScheme(settings, true, desktop);
    QObject::connect(&settings, &ClientSettings::valueChanged, &settings,
                     [&settings, desktop, isAuto](const QString &section, const QString &key) {
                         if (section != kMain || key != kColorScheme)
                             return;
                         if (desktop && isAuto())
                             desktop->refresh();
                         applyColorScheme(settings, false, desktop);
                     });
    if (desktop)
        QObject::connect(desktop, &DesktopPreference::changed, &settings,
                         [&settings, desktop, isAuto] {
                             if (isAuto())
                                 applyColorScheme(settings, false, desktop);
                         });
}
} // namespace Kinefin

#include "ColorSchemeSetting.moc"
