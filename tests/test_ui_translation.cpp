// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// UI test of the translation catalogs: the compiled Italian catalog reaches the QML labels through the KI18n singleton
#include "UiHarness.h"

#include <KLocalizedString>

#include <clocale>

class TestUiTranslation : public UiTestCase {
    Q_OBJECT

  private Q_SLOTS:
    // glibc ignores the language list under the C locale, so the build image needs the it_IT.UTF-8 locale (CMakeLists.txt sets LC_ALL for this test)
    void localeIsInstalled()
    {
        QVERIFY2(setlocale(LC_MESSAGES, "it_IT.UTF-8") != nullptr,
                 "the locale it_IT.UTF-8 is not installed in this image");
    }

    // Tells a catalog that is not found from a QML label that does not use it
    void catalogLoadsInCpp() { QCOMPARE(i18n("Servers"), QStringLiteral("Server")); }

    // The title of the servers page is "Servers" in the template and "Server" in it.po
    void serversPageTitleIsItalian()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("servers")));
        const QQuickItem *page = ui.item(QStringLiteral("serversPage"));
        QVERIFY(page);
        QCOMPARE(page->property("title").toString(), QStringLiteral("Server"));
    }
};

// The catalogs are those of the build tree; set once the application exists, as the language of the application does, and read by this area only
static void useItalianCatalogs()
{
    KLocalizedString::setApplicationDomain("kinefin");
    KLocalizedString::addDomainLocaleDir("kinefin", QStringLiteral(KINEFIN_LOCALE_DIR));
    KLocalizedString::setLanguages({QStringLiteral("it")});
}
// cppcheck-suppress unknownMacro ; Qt's startup-function macro, which the qt library of cppcheck does not define
Q_COREAPP_STARTUP_FUNCTION(useItalianCatalogs)

int main(int argc, char *argv[])
{
    return runUiTests<TestUiTranslation>(argc, argv);
}
#include "moc_UiHarness.cpp"
#include "test_ui_translation.moc"
