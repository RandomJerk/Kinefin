// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The color scheme setting: the application palette follows `main.colorScheme`, and KColorSchemeManager leaves no file of its own behind
#include "app/ColorSchemeSetting.h"
#include "settings/ClientSettings.h"

#include <QDBusConnection>
#include <QDBusContext>
#include <QDBusVariant>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QGuiApplication>
#include <QIcon>
#include <QPalette>
#include <QTemporaryDir>
#include <QtTest>
#include <KColorSchemeManager>

namespace {
QString g_configHome;

int windowLightness()
{
    return QGuiApplication::palette().color(QPalette::Window).lightness();
}

// The files under `root`, hidden ones too, that mention the manager's [UiSettings] group
QStringList filesWithUiSettings(const QString &root)
{
    QStringList found;
    QDirIterator it(root, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        QFile file(it.next());
        if (file.open(QIODevice::ReadOnly) && file.readAll().contains("UiSettings"))
            found << file.fileName();
    }
    return found;
}
const QString kPortalService = QStringLiteral("org.freedesktop.portal.Desktop");
const QString kPortalPath = QStringLiteral("/org/freedesktop/portal/desktop");
const QString kAppearance = QStringLiteral("org.freedesktop.appearance");
const QString kPreferenceKey = QStringLiteral("color-scheme");

// The portal's Settings interface, served by the test on its private session bus: the desktop's light or dark preference and the signal of its changes
class FakePortalSettings final : public QObject, protected QDBusContext {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.portal.Settings")

  public:
    uint preference = 0;
    // A portal older than version 2 of the interface has Read only
    bool readOne = true;

    bool serve()
    {
        auto bus = QDBusConnection::sessionBus();
        return bus.registerService(kPortalService)
               && bus.registerObject(kPortalPath, this,
                                     QDBusConnection::ExportAllSlots
                                         | QDBusConnection::ExportAllSignals);
    }
    ~FakePortalSettings() override
    {
        auto bus = QDBusConnection::sessionBus();
        bus.unregisterObject(kPortalPath);
        bus.unregisterService(kPortalService);
    }
    void announce(uint value)
    {
        preference = value;
        Q_EMIT SettingChanged(kAppearance, kPreferenceKey,
                              QDBusVariant(QVariant::fromValue(value)));
    }

  public Q_SLOTS:
    QDBusVariant ReadOne(const QString &group, const QString &key)
    {
        if (!readOne)
            sendErrorReply(QDBusError::UnknownMethod, QStringLiteral("no ReadOne"));
        return QDBusVariant(value(group, key));
    }
    // Read wraps the value in one more variant
    QDBusVariant Read(const QString &group, const QString &key)
    {
        return QDBusVariant(QVariant::fromValue(QDBusVariant(value(group, key))));
    }

  Q_SIGNALS:
    void SettingChanged(const QString &group, const QString &key, const QDBusVariant &value);

  private:
    QVariant value(const QString &group, const QString &key) const
    {
        return group == kAppearance && key == kPreferenceKey ? QVariant::fromValue(preference)
                                                             : QVariant();
    }
};

// The platform theme and the desktop for one test, as the AppImage's start-up hook and the session give them; the values from before come back when the test ends, also on a failure
struct Session {
    Session(const char *theme, const char *desktop)
        : m_theme(qgetenv("QT_QPA_PLATFORMTHEME")), m_desktop(qgetenv("XDG_CURRENT_DESKTOP")),
          m_hadTheme(qEnvironmentVariableIsSet("QT_QPA_PLATFORMTHEME")),
          m_hadDesktop(qEnvironmentVariableIsSet("XDG_CURRENT_DESKTOP"))
    {
        qputenv("QT_QPA_PLATFORMTHEME", theme);
        qputenv("XDG_CURRENT_DESKTOP", desktop);
    }
    ~Session()
    {
        m_hadTheme ? qputenv("QT_QPA_PLATFORMTHEME", m_theme) : qunsetenv("QT_QPA_PLATFORMTHEME");
        m_hadDesktop ? qputenv("XDG_CURRENT_DESKTOP", m_desktop) : qunsetenv("XDG_CURRENT_DESKTOP");
    }
    Session(const Session &) = delete;
    Session &operator=(const Session &) = delete;

  private:
    QByteArray m_theme;
    QByteArray m_desktop;
    bool m_hadTheme;
    bool m_hadDesktop;
};
} // namespace

class TestColorScheme : public QObject {
    Q_OBJECT

  private Q_SLOTS:
    void initTestCase() { QVERIFY(!g_configHome.isEmpty()); }

    // The manager is one per application, a child of it: once created, every test ends back on Auto
    void cleanup()
    {
        if (auto *manager = qApp->findChild<KColorSchemeManager *>())
            manager->activateSchemeId({});
    }

    // Runs first: Auto at the start does not even create the manager, so the palette stays the one the platform set up
    void autoAtTheStartCreatesNoManager()
    {
        QVERIFY(!qApp->findChild<KColorSchemeManager *>());
        const QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QPalette before = QGuiApplication::palette();
        Kinefin::ClientSettings settings(dir.filePath(QStringLiteral("kinefin.conf")));
        Kinefin::followColorScheme(settings);
        QVERIFY(!qApp->findChild<KColorSchemeManager *>());
        QCOMPARE(QGuiApplication::palette(), before);
    }

    // The container has no /usr/share/color-schemes: both schemes must come from the library itself
    void bothSchemesAreOffered()
    {
        auto *manager = KColorSchemeManager::instance();
        QCOMPARE(qApp->findChild<KColorSchemeManager *>(), manager);
        QVERIFY2(manager->indexForSchemeId(QStringLiteral("BreezeDark")).isValid(),
                 "BreezeDark is not offered by KColorSchemeManager");
        QVERIFY2(manager->indexForSchemeId(QStringLiteral("BreezeLight")).isValid(),
                 "BreezeLight is not offered by KColorSchemeManager");
        // The resets between the tests write nothing; pickingASchemeWritesNoConfigFile turns it back on to check the code under test
        manager->setAutosaveChanges(false);
    }

    void valuesMapToSchemeIds()
    {
        QCOMPARE(Kinefin::colorSchemeId(QStringLiteral("light")), QStringLiteral("BreezeLight"));
        QCOMPARE(Kinefin::colorSchemeId(QStringLiteral("dark")), QStringLiteral("BreezeDark"));
        QVERIFY(Kinefin::colorSchemeId(QStringLiteral("auto")).isEmpty());
        QVERIFY(Kinefin::colorSchemeId(QStringLiteral("neon")).isEmpty());
        QVERIFY(Kinefin::colorSchemeId({}).isEmpty());
    }

    void theStoredValueIsAppliedAtOnce()
    {
        const QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("kinefin.conf"));
        {
            Kinefin::ClientSettings seed(path);
            QVERIFY(seed.setValue(QStringLiteral("main"), QStringLiteral("colorScheme"),
                                  QStringLiteral("dark")));
        }
        Kinefin::ClientSettings settings(path);
        Kinefin::followColorScheme(settings);
        QCOMPARE(KColorSchemeManager::instance()->activeSchemeId(), QStringLiteral("BreezeDark"));
        QVERIFY2(windowLightness() < 128, "the application palette is not dark");
    }

    void aChangeAtRuntimeIsFollowed()
    {
        const QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Kinefin::ClientSettings settings(dir.filePath(QStringLiteral("kinefin.conf")));
        Kinefin::followColorScheme(settings);
        auto *manager = KColorSchemeManager::instance();
        QVERIFY(manager->activeSchemeId().isEmpty());

        QVERIFY(settings.setValue(QStringLiteral("main"), QStringLiteral("colorScheme"),
                                  QStringLiteral("dark")));
        QCOMPARE(manager->activeSchemeId(), QStringLiteral("BreezeDark"));
        QVERIFY2(windowLightness() < 128, "dark did not give a dark palette");

        QVERIFY(settings.setValue(QStringLiteral("main"), QStringLiteral("colorScheme"),
                                  QStringLiteral("light")));
        QCOMPARE(manager->activeSchemeId(), QStringLiteral("BreezeLight"));
        QVERIFY2(windowLightness() > 128, "light did not give a light palette");

        QVERIFY(settings.setValue(QStringLiteral("main"), QStringLiteral("colorScheme"),
                                  QStringLiteral("auto")));
        QVERIFY(manager->activeSchemeId().isEmpty());
    }

    void otherSettingsDoNotTouchTheScheme()
    {
        const QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Kinefin::ClientSettings settings(dir.filePath(QStringLiteral("kinefin.conf")));
        Kinefin::followColorScheme(settings);
        QVERIFY(settings.setValue(QStringLiteral("main"), QStringLiteral("colorScheme"),
                                  QStringLiteral("dark")));
        QVERIFY(settings.setValue(QStringLiteral("main"), QStringLiteral("uiScale"), 125));
        QCOMPARE(KColorSchemeManager::instance()->activeSchemeId(), QStringLiteral("BreezeDark"));
        QVERIFY(settings.setValue(QStringLiteral("main"), QStringLiteral("colorScheme"),
                                  QStringLiteral("auto")));
    }

    // The choice stays in kinefin.conf: the code turns the manager's autosave off before it activates a scheme, at the start and on a change
    void pickingASchemeWritesNoConfigFile()
    {
        auto *manager = KColorSchemeManager::instance();
        manager->setAutosaveChanges(true);
        const QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("kinefin.conf"));
        {
            Kinefin::ClientSettings seed(path);
            QVERIFY(seed.setValue(QStringLiteral("main"), QStringLiteral("colorScheme"),
                                  QStringLiteral("dark")));
        }
        Kinefin::ClientSettings settings(path);
        Kinefin::followColorScheme(settings);
        QCOMPARE(manager->activeSchemeId(), QStringLiteral("BreezeDark"));
        QVERIFY(settings.setValue(QStringLiteral("main"), QStringLiteral("colorScheme"),
                                  QStringLiteral("light")));
        QVERIFY(settings.setValue(QStringLiteral("main"), QStringLiteral("colorScheme"),
                                  QStringLiteral("auto")));
        QVERIFY2(filesWithUiSettings(g_configHome).isEmpty(),
                 qPrintable(filesWithUiSettings(g_configHome).join(QLatin1Char(' '))));
        // The check can see such a file: with its autosave on, the manager writes one there
        manager->setAutosaveChanges(true);
        manager->activateSchemeId(QStringLiteral("BreezeDark"));
        manager->setAutosaveChanges(false);
        QVERIFY(!filesWithUiSettings(g_configHome).isEmpty());
    }

    // Outside Plasma the KDE platform theme has no scheme of its own (the AppImage on GNOME): Auto follows the desktop's preference from the portal, at the start and on each change, and an explicit choice wins over it
    void autoOutsidePlasmaFollowsTheDesktopPreference()
    {
        FakePortalSettings portal;
        QVERIFY(portal.serve());
        const Session session("kde", "ubuntu:GNOME");
        portal.preference = 1;
        const QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Kinefin::ClientSettings settings(dir.filePath(QStringLiteral("kinefin.conf")));
        Kinefin::followColorScheme(settings);
        auto *manager = KColorSchemeManager::instance();
        QCOMPARE(manager->activeSchemeId(), QStringLiteral("BreezeDark"));
        QVERIFY2(windowLightness() < 128,
                 "a desktop that prefers dark did not give a dark palette");
        portal.announce(2);
        QTRY_COMPARE(manager->activeSchemeId(), QStringLiteral("BreezeLight"));
        QVERIFY(settings.setValue(QStringLiteral("main"), QStringLiteral("colorScheme"),
                                  QStringLiteral("dark")));
        portal.announce(0);
        QTest::qWait(200);
        QCOMPARE(manager->activeSchemeId(), QStringLiteral("BreezeDark"));
        // Back on Auto: no preference is shown light, as the desktops do
        QVERIFY(settings.setValue(QStringLiteral("main"), QStringLiteral("colorScheme"),
                                  QStringLiteral("auto")));
        QCOMPARE(manager->activeSchemeId(), QStringLiteral("BreezeLight"));
        portal.announce(1);
        QTRY_COMPARE(manager->activeSchemeId(), QStringLiteral("BreezeDark"));
    }

    // The Flatpak on GNOME runs with no platform theme named, which gives Kirigami no colours either: Auto follows the desktop there too, as with the portal's theme
    void autoFollowsTheDesktopWithThemesThatGiveNoColours()
    {
        FakePortalSettings portal;
        QVERIFY(portal.serve());
        for (const char *theme : {"", "xdgdesktopportal"}) {
            const Session session(theme, "ubuntu:GNOME");
            portal.preference = 2;
            const QTemporaryDir dir;
            QVERIFY(dir.isValid());
            Kinefin::ClientSettings settings(dir.filePath(QStringLiteral("kinefin.conf")));
            Kinefin::followColorScheme(settings);
            auto *manager = KColorSchemeManager::instance();
            QVERIFY2(manager->activeSchemeId() == QStringLiteral("BreezeLight"), theme);
            portal.announce(1);
            QTRY_VERIFY2(manager->activeSchemeId() == QStringLiteral("BreezeDark"), theme);
            manager->activateSchemeId({});
        }
    }

    // Outside the KDE platform theme no icon engine follows the palette, and the desktop's icon theme can draw dark icons on Dark: a Breeze scheme takes the Breeze icons of its lightness. The KDE platform theme keeps the icon theme it has
    void aBreezeSchemeTakesBreezeIconsOutsideTheKdePlatformTheme()
    {
        const QString before = QIcon::themeName();
        {
            const Session session("kde", "ubuntu:GNOME");
            const QTemporaryDir dir;
            QVERIFY(dir.isValid());
            Kinefin::ClientSettings settings(dir.filePath(QStringLiteral("kinefin.conf")));
            QVERIFY(settings.setValue(QStringLiteral("main"), QStringLiteral("colorScheme"),
                                      QStringLiteral("dark")));
            Kinefin::followColorScheme(settings);
            QCOMPARE(QIcon::themeName(), before);
        }
        const Session session("", "ubuntu:GNOME");
        const QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Kinefin::ClientSettings settings(dir.filePath(QStringLiteral("kinefin.conf")));
        QVERIFY(settings.setValue(QStringLiteral("main"), QStringLiteral("colorScheme"),
                                  QStringLiteral("dark")));
        Kinefin::followColorScheme(settings);
        QCOMPARE(QIcon::themeName(), QStringLiteral("breeze-dark"));
        QVERIFY(settings.setValue(QStringLiteral("main"), QStringLiteral("colorScheme"),
                                  QStringLiteral("light")));
        QCOMPARE(QIcon::themeName(), QStringLiteral("breeze"));
        QIcon::setThemeName(before);
    }

    // A portal older than version 2 of the interface answers Read only: the start has the desktop's scheme there too
    void anOlderPortalIsReadWithRead()
    {
        FakePortalSettings portal;
        QVERIFY(portal.serve());
        portal.readOne = false;
        portal.preference = 1;
        const Session session("kde", "GNOME");
        const QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Kinefin::ClientSettings settings(dir.filePath(QStringLiteral("kinefin.conf")));
        Kinefin::followColorScheme(settings);
        QCOMPARE(KColorSchemeManager::instance()->activeSchemeId(), QStringLiteral("BreezeDark"));
    }

    // Without a portal the start does not wait, and Auto keeps the platform's palette
    void withoutAPortalTheStartDoesNotWait()
    {
        const Session session("kde", "GNOME");
        const QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Kinefin::ClientSettings settings(dir.filePath(QStringLiteral("kinefin.conf")));
        QElapsedTimer clock;
        clock.start();
        Kinefin::followColorScheme(settings);
        QVERIFY2(clock.elapsed() < 400, qPrintable(QString::number(clock.elapsed())));
        QVERIFY(KColorSchemeManager::instance()->activeSchemeId().isEmpty());
    }

    // A scheme picked in kdeglobals, as on another desktop with Plasma's integration, is the platform's own: Auto keeps it
    void aSchemeInKdeglobalsIsKept()
    {
        FakePortalSettings portal;
        QVERIFY(portal.serve());
        portal.preference = 1;
        const Session session("kde", "Hyprland");
        QFile globals(g_configHome + QStringLiteral("/kdeglobals"));
        QVERIFY(globals.open(QIODevice::WriteOnly));
        globals.write("[General]\nColorScheme=BreezeClassic\n");
        globals.close();
        const QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Kinefin::ClientSettings settings(dir.filePath(QStringLiteral("kinefin.conf")));
        Kinefin::followColorScheme(settings);
        QVERIFY(globals.remove());
        QVERIFY(KColorSchemeManager::instance()->activeSchemeId().isEmpty());
    }

    // On Plasma the KDE platform theme has the user's scheme, and another platform theme sets up its own palette: Auto keeps theirs and asks no portal
    void autoKeepsThePlatformSchemeOnPlasmaAndWithOtherThemes()
    {
        FakePortalSettings portal;
        QVERIFY(portal.serve());
        portal.preference = 1;
        for (const auto &[theme, desktop] :
             {std::pair{"kde", "KDE"}, std::pair{"qt6ct", "GNOME"}, std::pair{"gtk3", "GNOME"}}) {
            const Session session(theme, desktop);
            const QTemporaryDir dir;
            QVERIFY(dir.isValid());
            Kinefin::ClientSettings settings(dir.filePath(QStringLiteral("kinefin.conf")));
            Kinefin::followColorScheme(settings);
            auto *manager = KColorSchemeManager::instance();
            QVERIFY2(manager->activeSchemeId().isEmpty(), theme);
            portal.announce(1);
            QTest::qWait(200);
            QVERIFY2(manager->activeSchemeId().isEmpty(), theme);
        }
    }
};

int main(int argc, char **argv)
{
    // Set before the application exists: the manager reads and would write the config of the application under this directory
    const QTemporaryDir configHome;
    if (!configHome.isValid())
        return 1;
    g_configHome = configHome.path();
    qputenv("XDG_CONFIG_HOME", g_configHome.toUtf8());
    QGuiApplication app(argc, argv);
    TestColorScheme test;
    return QTest::qExec(&test, argc, argv);
}
#include "test_color_scheme.moc"
