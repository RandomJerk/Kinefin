// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// UI tests of the settings pages and the user preferences
#include "UiHarness.h"

class TestUiSettings : public UiTestCase {
    Q_OBJECT

  private Q_SLOTS:
    // Color Scheme recolours the open window at once, through the palette that Kirigami follows, and Auto gives the platform's colors back
    void theColorSchemeSettingRecoloursTheWindowAtOnce()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        Kinefin::followColorScheme(ui.settings);
        // The palette is the process's: a failure half way must not leave the next tests of the area dark
        const auto restore = qScopeGuard([&ui] {
            ui.settings.setValue(QStringLiteral("main"), QStringLiteral("colorScheme"),
                                 QStringLiteral("auto"));
        });
        const QColor before = ui.window->color();
        QVERIFY(before.lightness() > 128);
        QVERIFY(ui.settings.setValue(QStringLiteral("main"), QStringLiteral("colorScheme"),
                                     QStringLiteral("dark")));
        QTRY_VERIFY(ui.window->color().lightness() < 128);
        QVERIFY(ui.settings.setValue(QStringLiteral("main"), QStringLiteral("colorScheme"),
                                     QStringLiteral("light")));
        QTRY_VERIFY(ui.window->color().lightness() > 128);
        QVERIFY(ui.settings.setValue(QStringLiteral("main"), QStringLiteral("colorScheme"),
                                     QStringLiteral("auto")));
        QTRY_COMPARE(ui.window->color(), before);
    }

    void theGeneralSettingsWarnWhileCertificateErrorsAreIgnored()
    {
        Ui ui(m_home->path());
        QVERIFY(
            ui.settings.setValue(QStringLiteral("main"), QStringLiteral("ignoreSSLErrors"), false));
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("settings")));
        auto *page = ui.item(QStringLiteral("settingsPage"));
        QVERIFY(page);
        QCOMPARE(page->property("activeSection").toString(), QStringLiteral("main"));
        QTRY_VERIFY(ui.showsText(QStringLiteral("Ignore Certificate Errors")));
        QQuickItem *warning = ui.item(QStringLiteral("certificateErrorsWarning"));
        QVERIFY(warning);
        QVERIFY(!warning->isVisible());

        QVERIFY(
            ui.settings.setValue(QStringLiteral("main"), QStringLiteral("ignoreSSLErrors"), true));
        QTRY_VERIFY(warning->isVisible());
        QCOMPARE(warning->property("text").toString(),
                 QStringLiteral("Certificate errors are ignored: anyone on the network could read "
                                "the password and the session"));

        QVERIFY(
            ui.settings.setValue(QStringLiteral("main"), QStringLiteral("ignoreSSLErrors"), false));
        QTRY_VERIFY(!warning->isVisible());
    }

    // Forced by --ignore-certificate-errors: the box says so even with the switch off, which cannot undo it
    void theGeneralSettingsSayWhenTheCommandLineIgnoresCertificateErrors()
    {
        Ui ui(m_home->path());
        QVERIFY(
            ui.settings.setValue(QStringLiteral("main"), QStringLiteral("ignoreSSLErrors"), false));
        ui.settings.setCertificateErrorsIgnoredByCommandLine(true);
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("settings")));
        QQuickItem *warning = ui.item(QStringLiteral("certificateErrorsWarning"));
        QVERIFY(warning);
        QTRY_VERIFY(warning->isVisible());
        QVERIFY(warning->property("text").toString().contains(
            QStringLiteral("for this run (--ignore-certificate-errors)")));
        // The switch says it too: on, and out of reach for the run
        QQuickItem *toggle = nullptr;
        for (QQuickItem *candidate : allItems(ui.item(QStringLiteral("settingsPage")))) {
            if (QString::fromLatin1(candidate->metaObject()->className())
                    .contains(QLatin1String("FormSwitchDelegate"))
                && candidate->property("text").toString()
                       == QStringLiteral("Ignore Certificate Errors"))
                toggle = candidate;
        }
        QVERIFY(toggle);
        QVERIFY(toggle->property("checked").toBool());
        QVERIFY(!toggle->isEnabled());
        QVERIFY(
            !ui.settings.value(QStringLiteral("main"), QStringLiteral("ignoreSSLErrors")).toBool());
    }

    // The interface scale is a choice row that says it applies at the next start and follows the stored value
    void theGeneralSettingsOfferTheInterfaceScaleForTheNextStart()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.settings.setValue(QStringLiteral("main"), QStringLiteral("uiScale"), 100));
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("settings")));
        QTRY_VERIFY(ui.showsText(QStringLiteral("Interface Scale")));
        QQuickItem *choice = nullptr;
        for (QQuickItem *candidate : allItems(ui.item(QStringLiteral("settingsPage")))) {
            if (QString::fromLatin1(candidate->metaObject()->className())
                    .contains(QLatin1String("FormComboBoxDelegate"))
                && candidate->property("text").toString() == QStringLiteral("Interface Scale"))
                choice = candidate;
        }
        QVERIFY(choice);
        QCOMPARE(choice->property("description").toString(),
                 QStringLiteral("Takes effect the next time Kinefin starts"));
        QCOMPARE(choice->property("currentIndex").toInt(), 0);
        QVERIFY(ui.settings.setValue(QStringLiteral("main"), QStringLiteral("uiScale"), 150));
        QTRY_COMPARE(choice->property("currentIndex").toInt(), 3);
        QVERIFY(ui.settings.setValue(QStringLiteral("main"), QStringLiteral("uiScale"), 100));
    }

    void theRedesignedSettingsAreResponsive()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("settings")));
        QVERIFY(ui.opensWindowOfWidth(1000));
        auto *page = ui.item(QStringLiteral("settingsPage"));
        QVERIFY(page);
        QTRY_VERIFY(!page->property("narrow").toBool());
        QTRY_VERIFY(ui.item(QStringLiteral("settingsContentView"))->isVisible());
        // The list names itself, as System Settings does
        QQuickItem *listHeader = ui.item(QStringLiteral("settingsListHeader"));
        QVERIFY(listHeader && listHeader->isVisible());
        QCOMPARE(listHeader->property("text").toString(), QStringLiteral("Settings"));
        auto *audio = ui.item(QStringLiteral("settingsCategory_audio"));
        QVERIFY(audio);
        ui.clickCenter(audio);
        QTRY_COMPARE(page->property("activeSection").toString(), QStringLiteral("audio"));
        QCOMPARE(ui.stackDepth(), 2);
        // The groups of the category are cards of their own, each under its heading
        QTRY_VERIFY(ui.item(QStringLiteral("settingsGroupCard_1")) != nullptr);
        QVERIFY(ui.showsText(QStringLiteral("Output")));
        QVERIFY(ui.showsText(QStringLiteral("Passthrough")));
        // Narrow: the entry that was open stays open in place of the list, and Back brings the list back
        QVERIFY(ui.opensWindowOfWidth(440));
        QTRY_VERIFY(page->property("narrow").toBool());
        QTRY_VERIFY(ui.item(QStringLiteral("settingsContentView"))->isVisible());
        QTRY_VERIFY(!ui.item(QStringLiteral("settingsCategory_main"))->isVisible());
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(ui.item(QStringLiteral("settingsCategory_main"))->isVisible());
        QVERIFY(!ui.item(QStringLiteral("settingsContentView"))->isVisible());
        QCOMPARE(ui.stackDepth(), 2);
        // An entry of the list opens in place, and the stack stays as deep
        ui.clickCenter(ui.item(QStringLiteral("settingsCategory_video")));
        QTRY_COMPARE(page->property("activeSection").toString(), QStringLiteral("video"));
        QTRY_VERIFY(ui.item(QStringLiteral("settingsContentView"))->isVisible());
        QCOMPARE(ui.stackDepth(), 2);
    }

    void theSettingsFormIsCenteredAtEveryWidth_data()
    {
        QTest::addColumn<int>("width");
        for (const int width : {440, 560, 800, 1000, 1600, 2560})
            QTest::addRow("%d", width) << width;
    }

    void theSettingsFormIsCenteredAtEveryWidth()
    {
        QFETCH(int, width);
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("settings")));
        QVERIFY(ui.opensWindowOfWidth(width));
        QStringList problems;
        QTRY_VERIFY2((problems = settingsFormProblems(ui, width)).isEmpty(),
                     qPrintable(problems.join(QLatin1Char('\n'))));
        QTRY_VERIFY2((problems = ui.layoutProblems()).isEmpty(),
                     qPrintable(problems.join(QLatin1Char('\n'))));
    }

    // The mpv Configuration entry says whether the profile's mpv.conf is there, how much of it applies and what is wrong with the rest
    void theMpvConfigurationEntryReportsTheProfilesMpvConf()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QFile::remove(ui.settings.mpvConfPath());
        QVERIFY(
            QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("settingsAction")), "trigger"));
        QTRY_VERIFY(ui.item(QStringLiteral("settingsPage")) != nullptr);
        QQuickItem *settings = ui.item(QStringLiteral("settingsPage"));
        // Only the mpv Configuration entry has the card
        QVERIFY(!ui.item(QStringLiteral("settingsMpvConfCard"))
                || !ui.item(QStringLiteral("settingsMpvConfCard"))->isVisible());
        QVERIFY(QMetaObject::invokeMethod(settings, "selectSection",
                                          Q_ARG(QVariant, QStringLiteral("other"))));
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = ui.item(QStringLiteral("settingsMpvConfCard"))) != nullptr);
        QTRY_VERIFY(card->isVisible());
        QTRY_VERIFY(ui.showsText(QStringLiteral("There is no mpv.conf in the profile folder")));
        QVERIFY(!ui.item(QStringLiteral("settingsMpvConfProblems"))->isVisible());

        QFile file(ui.settings.mpvConfPath());
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("deband=yes\nscripts=/tmp/x.lua\nBad Name=1\n");
        file.close();
        QQuickItem *check = ui.item(QStringLiteral("settingsMpvConfCheck"));
        QVERIFY(check);
        ui.clickCenter(check);
        QTRY_VERIFY(ui.showsText(QStringLiteral("1 line of mpv.conf is valid")));
        QQuickItem *problems = ui.item(QStringLiteral("settingsMpvConfProblems"));
        QVERIFY(problems);
        QTRY_VERIFY(problems->isVisible());
        QTRY_VERIFY(problems->property("text").toString().contains(
            QStringLiteral("Line 2: the option scripts is not allowed")));
        QVERIFY(problems->property("text").toString().contains(
            QStringLiteral("Line 3: this is not an option line")));
        QFile::remove(ui.settings.mpvConfPath());
    }

    // Offscreen there is no compositor to describe an HDR output: the row stays, disabled, and says why
    void hdrSettingDisabledWithReason()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QQuickItem *settings = openSettings(ui);
        QVERIFY(settings);
        QVERIFY(QMetaObject::invokeMethod(settings, "selectSection",
                                          Q_ARG(QVariant, QStringLiteral("video"))));
        const auto findRow = [&] {
            for (QQuickItem *candidate : allItems(settings)) {
                if (candidate->inherits("QQuickLoader")
                    && candidate->property("key").toString() == QLatin1String("hdr_output"))
                    return candidate;
            }
            return static_cast<QQuickItem *>(nullptr);
        };
        QQuickItem *row = nullptr;
        QTRY_VERIFY((row = findRow()) != nullptr);
        QVERIFY(row->isVisible());
        QTRY_VERIFY(row->property("item").value<QQuickItem *>() != nullptr);
        const auto *delegate = row->property("item").value<QQuickItem *>();
        QVERIFY(!delegate->isEnabled());
        // Either reason holds here (the build has no HDR output, or the desktop does not offer it): the row shows the shell's own text for it
        Kinefin::HdrOutput *hdr = hdrOutputOf(ui);
        QVERIFY(hdr);
        QVERIFY(!hdr->available());
        QVERIFY(!hdr->unavailableReason().isEmpty());
        QCOMPARE(delegate->property("description").toString(), hdr->unavailableReason());
    }

    // The speed spin box counts hundredths and writes from valueChanged: a stored value it rounds stays as it is until the user steps it
    void theSpeedSpinBoxWritesOnlyAStepOfTheUser()
    {
        const QString section = QStringLiteral("video");
        const QString key = QStringLiteral("default_playback_speed");
        Ui ui(m_home->path());
        QVERIFY(ui.settings.setValue(section, key, 1.003));
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("settings")));
        QQuickItem *page = ui.item(QStringLiteral("settingsPage"));
        QVERIFY(page);
        QVERIFY(QMetaObject::invokeMethod(page, "selectSection", Q_ARG(QVariant, section)));
        const auto findRow = [&] {
            for (QQuickItem *candidate : allItems(page)) {
                if (candidate->inherits("QQuickLoader")
                    && candidate->property("key").toString() == key)
                    return candidate;
            }
            return static_cast<QQuickItem *>(nullptr);
        };
        QQuickItem *row = nullptr;
        QTRY_VERIFY((row = findRow()) != nullptr);
        QQuickItem *spinBox = nullptr;
        QTRY_VERIFY((spinBox = row->property("item").value<QQuickItem *>()) != nullptr);
        QTRY_COMPARE(spinBox->property("value").toInt(), 100);
        QCOMPARE(ui.settings.value(section, key), QVariant(1.003));

        QVERIFY(QMetaObject::invokeMethod(spinBox, "increase"));
        QTRY_COMPARE(spinBox->property("value").toInt(), 105);
        QCOMPARE(ui.settings.value(section, key), QVariant(1.05));
    }

    void aClickedSettingsEntryTakesTheFocusFrameAlong()
    {
        Ui ui(m_home->path());
        RemotePreferences remote(ui);
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(ui.signIn());
        QVERIFY(openSettings(ui) != nullptr);
        // The page gives the active entry the keys when it opens
        QQuickItem *main = ui.item(QStringLiteral("settingsCategory_main"));
        QTRY_VERIFY(main && main->hasActiveFocus());
        QTRY_VERIFY(ui.item(QStringLiteral("settingsCategory_user")) != nullptr);
        QQuickItem *user = ui.item(QStringLiteral("settingsCategory_user"));
        QQuickItem *audio = ui.item(QStringLiteral("settingsCategory_audio"));
        QVERIFY(user && audio);
        // A click moves the keys along without a focus frame: no other entry keeps one and looks chosen
        ui.clickCenter(user);
        QTRY_VERIFY(user->hasActiveFocus());
        QVERIFY(!main->property("visualFocus").toBool());
        QVERIFY(!user->property("visualFocus").toBool());
        // The form comes a moment after the click, the spinner in its place meanwhile
        QTRY_VERIFY(ui.item(QStringLiteral("userPreferencesForm")) != nullptr);
        QTRY_VERIFY(!ui.item(QStringLiteral("userPreferencesBuilding"))->isVisible());
        ui.clickCenter(audio);
        QTRY_VERIFY(audio->hasActiveFocus());
        QVERIFY(!user->property("checked").toBool());
        QVERIFY(!user->property("visualFocus").toBool());
        QVERIFY(audio->property("checked").toBool());
    }

    void theNewBadgeSettingExplainsItself()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(ui.signIn());
        QQuickItem *page = openSettings(ui);
        QVERIFY(page);
        QVERIFY(QMetaObject::invokeMethod(page, "selectSection",
                                          Q_ARG(QVariant, QStringLiteral("library"))));
        QTRY_VERIFY(ui.showsText(QStringLiteral("Show New Badge on Recently Added Items")));
        QTRY_VERIFY(ui.showsText(QStringLiteral("marked New until they are played"), false));
    }

    // Cinema Mode is a switch of the Video category, on by default, that says what it needs
    void theCinemaModeSettingExplainsItself()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(ui.signIn());
        QQuickItem *page = openSettings(ui);
        QVERIFY(page);
        QVERIFY(QMetaObject::invokeMethod(page, "selectSection",
                                          Q_ARG(QVariant, QStringLiteral("video"))));
        QTRY_VERIFY(ui.showsText(QStringLiteral("Cinema Mode")));
        QTRY_VERIFY(ui.showsText(QStringLiteral("The server needs an intros plugin"), false));
        QQuickItem *toggle = nullptr;
        for (QQuickItem *candidate : allItems(page)) {
            if (QString::fromLatin1(candidate->metaObject()->className())
                    .contains(QLatin1String("FormSwitchDelegate"))
                && candidate->property("text").toString() == QStringLiteral("Cinema Mode"))
                toggle = candidate;
        }
        QVERIFY(toggle);
        QVERIFY(toggle->property("checked").toBool());
    }

    // Theme Songs and Theme Videos are switches of the Library category, off by default, in a Details Pages card of their own
    void theThemeSettingsAreOffAndSayWhatTheyPlay()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(ui.signIn());
        QQuickItem *page = openSettings(ui);
        QVERIFY(page);
        QVERIFY(QMetaObject::invokeMethod(page, "selectSection",
                                          Q_ARG(QVariant, QStringLiteral("library"))));
        QTRY_VERIFY(ui.showsText(QStringLiteral("Details Pages")));
        QTRY_VERIFY(
            ui.showsText(QStringLiteral("theme songs while its details page is open"), false));
        QVERIFY(ui.showsText(QStringLiteral("theme video in place of its backdrop"), false));
        for (const QString &label :
             {QStringLiteral("Theme Songs"), QStringLiteral("Theme Videos")}) {
            QQuickItem *toggle = nullptr;
            for (QQuickItem *candidate : allItems(page)) {
                if (QString::fromLatin1(candidate->metaObject()->className())
                        .contains(QLatin1String("FormSwitchDelegate"))
                    && candidate->property("text").toString() == label)
                    toggle = candidate;
            }
            QVERIFY2(toggle, qPrintable(label));
            QVERIFY(!toggle->property("checked").toBool());
        }
    }

    // The slow-connection switch says it also measures the connection before a stream from outside the server's network
    void theSlowConnectionSettingSaysItMeasures()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(ui.signIn());
        QQuickItem *page = openSettings(ui);
        QVERIFY(page);
        QVERIFY(QMetaObject::invokeMethod(page, "selectSection",
                                          Q_ARG(QVariant, QStringLiteral("video"))));
        QTRY_VERIFY(ui.showsText(QStringLiteral("Lower Quality on Slow Connections")));
        QTRY_VERIFY(ui.showsText(QStringLiteral("Measures the connection before playing"), false));
    }

    void theUserFormComesOnceAfterQuickSectionChanges()
    {
        Ui ui(m_home->path());
        RemotePreferences remote(ui);
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(ui.signIn());
        QQuickItem *page = openSettings(ui);
        QVERIFY(page);
        // In and out and in again faster than the form starts: one form, for the entry chosen last
        for (const QString &section :
             {QStringLiteral("user"), QStringLiteral("audio"), QStringLiteral("user")})
            QVERIFY(QMetaObject::invokeMethod(page, "selectSection", Q_ARG(QVariant, section)));
        QTRY_VERIFY(ui.item(QStringLiteral("userPreferencesForm")) != nullptr);
        QCOMPARE(page->property("activeSection").toString(), QStringLiteral("user"));
        QCOMPARE(ui.itemsStartingWith(QStringLiteral("userPreferencesForm")).size(), 1);
        // Out again before it starts: no form comes
        QVERIFY(QMetaObject::invokeMethod(page, "selectSection",
                                          Q_ARG(QVariant, QStringLiteral("video"))));
        QVERIFY(QMetaObject::invokeMethod(page, "selectSection",
                                          Q_ARG(QVariant, QStringLiteral("user"))));
        QVERIFY(QMetaObject::invokeMethod(page, "selectSection",
                                          Q_ARG(QVariant, QStringLiteral("video"))));
        QTest::qWait(300);
        QVERIFY(ui.item(QStringLiteral("userPreferencesForm")) == nullptr);
        QVERIFY(!ui.item(QStringLiteral("userPreferencesBuilding"))->isVisible());
    }

    void aSecondVisitToUserShowsItsValuesAtOnce()
    {
        Ui ui(m_home->path());
        RemotePreferences remote(ui);
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(ui.signIn());
        QVERIFY(openPreferences(ui) != nullptr);
        QQuickItem *page = ui.item(QStringLiteral("settingsPage"));
        QVERIFY(QMetaObject::invokeMethod(page, "selectSection",
                                          Q_ARG(QVariant, QStringLiteral("audio"))));
        QTRY_VERIFY(ui.item(QStringLiteral("userPreferencesForm")) == nullptr);
        // Another device changes a value meanwhile
        auto *prefs = ui.controller.userConfiguration();
        const bool played = prefs->playDefaultAudioTrack();
        remote.configuration[QStringLiteral("PlayDefaultAudioTrack")] = !played;
        // Back on User: the values loaded before show while the server is read again, no Loading on the way
        PropertyRecorder states(prefs, "state");
        QVERIFY(QMetaObject::invokeMethod(page, "selectSection",
                                          Q_ARG(QVariant, QStringLiteral("user"))));
        QQuickItem *check = nullptr;
        QTRY_VERIFY((check = ui.item(QStringLiteral("prefPlayDefaultAudioTrack"))) != nullptr);
        QVERIFY(prefs->loaded());
        // The user is already in the form when the answer comes: the new value lands and the keys stay where they are
        check->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(check->hasActiveFocus());
        QTRY_COMPARE(prefs->playDefaultAudioTrack(), !played);
        QTest::qWait(100);
        QVERIFY(check->hasActiveFocus());
        QVERIFY(!states.values.contains(qreal(Kinefin::UserConfigurationModel::Loading)));
    }

    void aNarrowUserEntryGivesItsFormTheKeys()
    {
        Ui ui(m_home->path());
        RemotePreferences remote(ui);
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(440));
        QVERIFY(ui.signIn());
        QQuickItem *page = openSettings(ui);
        QVERIFY(page);
        QTRY_VERIFY(page->property("narrow").toBool());
        QTRY_VERIFY(ui.item(QStringLiteral("settingsCategory_user")) != nullptr);
        // The entry opens in place of the list while its form is still to come: the form takes the keys once it is there
        ui.clickCenter(ui.item(QStringLiteral("settingsCategory_user")));
        const QQuickItem *form = nullptr;
        QTRY_VERIFY((form = ui.item(QStringLiteral("userPreferencesForm"))) != nullptr);
        QTRY_VERIFY([&] {
            for (QQuickItem *item = ui.window->activeFocusItem(); item; item = item->parentItem()) {
                if (item == form)
                    return true;
            }
            return false;
        }());
    }

    void settingsShowsTheUserEntryOnlyWithASession()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("settings")));
        QQuickItem *page = ui.item(QStringLiteral("settingsPage"));
        QVERIFY(page);
        // A wide window leaves Settings through the tabs: no Back button in the header
        QVERIFY(!ui.item(QStringLiteral("headerBackButton"))->isVisible());
        // Signed out: the entries of this device only, and no link to the server preferences
        QVERIFY(ui.item(QStringLiteral("settingsCategory_main"))->isVisible());
        QVERIFY(ui.item(QStringLiteral("settingsCategory_user")) == nullptr);
        QVERIFY(QMetaObject::invokeMethod(page, "selectSection",
                                          Q_ARG(QVariant, QStringLiteral("audio"))));
        QTRY_COMPARE(page->property("activeSection").toString(), QStringLiteral("audio"));
        QVERIFY(!ui.item(QStringLiteral("settingsTwinCard"))->isVisible());
        // Signed in: the entry comes after the entries of this device, in the same list
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("settingsPage")) == nullptr);
        QVERIFY(
            QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("settingsAction")), "trigger"));
        QTRY_VERIFY(ui.item(QStringLiteral("settingsCategory_user")) != nullptr);
        QQuickItem *user = ui.item(QStringLiteral("settingsCategory_user"));
        QVERIFY(user->isVisible());
        QCOMPARE(user->property("text").toString(), QStringLiteral("User"));
        QCOMPARE(user->parentItem(),
                 ui.item(QStringLiteral("settingsCategory_other"))->parentItem());
        QVERIFY(ui.item(QStringLiteral("settingsCategory_other"))->mapToScene(QPointF(0, 0)).y()
                < user->mapToScene(QPointF(0, 0)).y());
        QCOMPARE(ui.item(QStringLiteral("settingsCategory_other"))->property("text").toString(),
                 QStringLiteral("mpv Configuration"));
        // The form is not alive until the entry is chosen
        QVERIFY(ui.item(QStringLiteral("userPreferencesForm")) == nullptr);
        ui.clickCenter(user);
        QTRY_VERIFY(ui.item(QStringLiteral("userPreferencesForm")) != nullptr);
        QCOMPARE(ui.item(QStringLiteral("settingsContentHeading"))->property("text").toString(),
                 QStringLiteral("User"));
        QCOMPARE(ui.stackDepth(), 2);
    }

    // The Quick Connect entry comes after User while signed in to a server that has Quick Connect on, and goes, with the page back on General, when the server turns it off
    void theQuickConnectEntryFollowsTheServer()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("settings")));
        QVERIFY(ui.item(QStringLiteral("settingsCategory_quickconnect")) == nullptr);
        QVERIFY(ui.signIn());
        // Opening Settings asks the server
        const int asked = ui.server.quickEnabledRequests;
        QQuickItem *page = openSettings(ui);
        QVERIFY(page);
        QTRY_VERIFY(ui.server.quickEnabledRequests > asked);
        QTRY_VERIFY(ui.item(QStringLiteral("settingsCategory_quickconnect")) != nullptr);
        QQuickItem *entry = ui.item(QStringLiteral("settingsCategory_quickconnect"));
        QCOMPARE(entry->property("text").toString(), QStringLiteral("Quick Connect"));
        QVERIFY(ui.item(QStringLiteral("settingsCategory_user"))->mapToScene(QPointF(0, 0)).y()
                < entry->mapToScene(QPointF(0, 0)).y());
        QVERIFY(ui.item(QStringLiteral("quickConnectCodeField")) == nullptr);
        ui.clickCenter(entry);
        QTRY_VERIFY(ui.item(QStringLiteral("quickConnectCodeField")) != nullptr);
        QCOMPARE(page->property("activeSection").toString(), QStringLiteral("quickconnect"));
        QCOMPARE(ui.item(QStringLiteral("settingsContentHeading"))->property("text").toString(),
                 QStringLiteral("Quick Connect"));
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        // Off on the server: the next check takes the entry away
        ui.server.disableQuickConnect = true;
        ui.controller.checkQuickConnect();
        QTRY_VERIFY(ui.item(QStringLiteral("settingsCategory_quickconnect")) == nullptr);
        QTRY_COMPARE(page->property("activeSection").toString(), QStringLiteral("main"));
        QTRY_VERIFY(ui.item(QStringLiteral("quickConnectCodeField")) == nullptr);
        // On again: back with the next answer
        ui.server.disableQuickConnect = false;
        ui.controller.checkQuickConnect();
        QTRY_VERIFY(ui.item(QStringLiteral("settingsCategory_quickconnect")) != nullptr);
    }

    // A code typed in the Quick Connect entry signs that device in as the user the text names (plain text), the field clears after a success, and an unknown code, a used one or Quick Connect off say so without ending the session
    void quickConnectAuthorizesACodeAndReportsAnUnknownOne()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        ui.serveUsers(kHostileName);
        ui.controller.connectTo(address(ui.server));
        QVERIFY(ui.reach(ConnectionController::NeedsLogin, QStringLiteral("loginPage")));
        QVERIFY(ui.signInAs(kHostileName));
        QQuickItem *page = openSettings(ui);
        QVERIFY(page);
        QTRY_VERIFY(ui.item(QStringLiteral("settingsCategory_quickconnect")) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(page, "selectSection",
                                          Q_ARG(QVariant, QStringLiteral("quickconnect"))));
        QQuickItem *field = nullptr;
        QTRY_VERIFY((field = ui.item(QStringLiteral("quickConnectCodeField"))) != nullptr);
        QQuickItem *button = ui.item(QStringLiteral("quickConnectAuthorizeButton"));
        QQuickItem *result = ui.item(QStringLiteral("quickConnectResult"));
        QVERIFY(button && result);
        QVERIFY(settingsPageSettled(ui, page));
        QVERIFY(!button->isEnabled());
        QVERIFY(!result->isVisible());
        QTRY_VERIFY(ui.item(QStringLiteral("quickConnectExplanation"))
                        ->property("text")
                        .toString()
                        .contains(kHostileName));
        int found = 0;
        QStringList notPlain = ui.notPlainText(kHostileName, &found);
        QVERIFY(found >= 1);
        QVERIFY2(notPlain.isEmpty(), qPrintable(notPlain.join(QLatin1Char('\n'))));
        const int labelsBeforeResult = found;

        // Five digits are not a code; the spaces between the groups do not count
        field->setProperty("text", QStringLiteral("123 45"));
        QTRY_VERIFY(!button->isEnabled());
        field->setProperty("text", QStringLiteral("123 456"));
        QTRY_VERIFY(button->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(button, "click"));
        QTRY_VERIFY(result->isVisible());
        QCOMPARE(result->property("text").toString(),
                 QStringLiteral("The device is signed in as ") + kHostileName);
        QVERIFY(ui.server.quickConnectAuthorizeRoutes.constLast().endsWith("?code=123456"));
        QTRY_VERIFY(field->property("text").toString().isEmpty());
        notPlain = ui.notPlainText(kHostileName, &found);
        // The result box adds its own label with the name
        QVERIFY(found > labelsBeforeResult);
        QVERIFY2(notPlain.isEmpty(), qPrintable(notPlain.join(QLatin1Char('\n'))));

        const auto refused = [&](int status, const QString &text) {
            ui.server.quickConnectAuthorizeStatus = status;
            field->setProperty("text", QStringLiteral("654321"));
            if (!qWaitForScaled([&] { return button->isEnabled(); }, 5000)
                || !QMetaObject::invokeMethod(button, "click"))
                return false;
            return qWaitForScaled([&] { return result->property("text").toString() == text; }, 5000)
                   && field->property("text").toString() == QLatin1String("654321");
        };
        QVERIFY(refused(404, QStringLiteral("This code is unknown or has expired")));
        QVERIFY(refused(
            500,
            QStringLiteral("The code could not be authorized: it may have been used already")));
        QVERIFY(refused(403, QStringLiteral("The server does not allow this")));
        // Off on the server it answers 401, which leaves the session alone once /Users/Me answers
        ui.server.quickConnectAuthorizeStatus = 200;
        ui.server.disableQuickConnect = true;
        field->setProperty("text", QStringLiteral("111111"));
        QTRY_VERIFY(button->isEnabled());
        const int sessionChecks = ui.server.usersMeRequests;
        QVERIFY(QMetaObject::invokeMethod(button, "click"));
        QTRY_COMPARE(result->property("text").toString(),
                     QStringLiteral("Quick Connect is off on this server"));
        QTRY_VERIFY(ui.server.usersMeRequests > sessionChecks);
        QTest::qWait(300);
        QCOMPARE(ui.controller.state(), ConnectionController::Authenticated);
    }

    // The Profile entry shows, between User and Quick Connect, for an administrator or a user the server lets change the profile (EnableUserPreferenceAccess), and goes, with the page back on General, when the server withdraws it
    void theProfileEntryFollowsThePermission()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        ui.server.administrator = false;
        ui.server.canEditProfile = false;
        QVERIFY(ui.signIn());
        QQuickItem *page = openSettings(ui);
        QVERIFY(page);
        QTRY_VERIFY(ui.item(QStringLiteral("settingsCategory_quickconnect")) != nullptr);
        QVERIFY(ui.item(QStringLiteral("settingsCategory_profile")) == nullptr);
        QVERIFY(!ui.controller.currentUserCanEditProfile());
        // Granted: the next re-check of the session brings the entry
        ui.server.canEditProfile = true;
        QVERIFY(ui.controller.playbackClient().verifySession());
        QTRY_VERIFY(ui.item(QStringLiteral("settingsCategory_profile")) != nullptr);
        QQuickItem *profile = ui.item(QStringLiteral("settingsCategory_profile"));
        QCOMPARE(profile->property("text").toString(), QStringLiteral("Profile"));
        const auto top = [](const QQuickItem *item) { return item->mapToScene(QPointF(0, 0)).y(); };
        QVERIFY(top(ui.item(QStringLiteral("settingsCategory_user"))) < top(profile));
        QVERIFY(top(profile) < top(ui.item(QStringLiteral("settingsCategory_quickconnect"))));
        ui.clickCenter(profile);
        QTRY_VERIFY(ui.item(QStringLiteral("profileNewPassword")) != nullptr);
        QCOMPARE(page->property("activeSection").toString(), QStringLiteral("profile"));
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        // Withdrawn while it shows
        ui.server.canEditProfile = false;
        QVERIFY(ui.controller.playbackClient().verifySession());
        QTRY_VERIFY(ui.item(QStringLiteral("settingsCategory_profile")) == nullptr);
        QTRY_COMPARE(page->property("activeSection").toString(), QStringLiteral("main"));
        QTRY_VERIFY(ui.item(QStringLiteral("profileNewPassword")) == nullptr);
        // An administrator has it without the flag
        ui.server.administrator = true;
        QVERIFY(ui.controller.playbackClient().verifySession());
        QTRY_VERIFY(ui.item(QStringLiteral("settingsCategory_profile")) != nullptr);
    }

    // The new password must be typed twice alike, an administrator's may not be empty, and a wrong current password says that wrong attempts can disable the account; the fields keep no password after an answer
    void changePasswordChecksTheConfirmationAndReportsAWrongPassword()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openSettings(ui);
        QVERIFY(page);
        QTRY_VERIFY(ui.item(QStringLiteral("settingsCategory_profile")) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(page, "selectSection",
                                          Q_ARG(QVariant, QStringLiteral("profile"))));
        QQuickItem *current = nullptr;
        QTRY_VERIFY((current = ui.item(QStringLiteral("profileCurrentPassword"))) != nullptr);
        QQuickItem *fresh = ui.item(QStringLiteral("profileNewPassword"));
        QQuickItem *confirm = ui.item(QStringLiteral("profileConfirmPassword"));
        QQuickItem *button = ui.item(QStringLiteral("profileChangePassword"));
        QQuickItem *warning = ui.item(QStringLiteral("profilePasswordWarning"));
        QQuickItem *result = ui.item(QStringLiteral("profilePasswordResult"));
        QVERIFY(fresh && confirm && button && warning && result);
        QVERIFY(settingsPageSettled(ui, page));
        QVERIFY(current->isVisible());
        QVERIFY(!button->isEnabled());
        QVERIFY(!warning->isVisible());
        // The fixture user is an administrator: no empty password
        current->setProperty("text", QStringLiteral("old"));
        QTRY_VERIFY(warning->isVisible());
        QCOMPARE(warning->property("text").toString(),
                 QStringLiteral("An administrator account needs a password"));
        QVERIFY(!button->isEnabled());
        fresh->setProperty("text", QStringLiteral("one"));
        confirm->setProperty("text", QStringLiteral("two"));
        QTRY_COMPARE(warning->property("text").toString(),
                     QStringLiteral("The new passwords do not match"));
        QVERIFY(warning->isVisible());
        QVERIFY(!button->isEnabled());
        confirm->setProperty("text", QStringLiteral("one"));
        QTRY_VERIFY(!warning->isVisible());
        QTRY_VERIFY(button->isEnabled());
        ui.server.passwordChangeStatus = 403;
        QVERIFY(QMetaObject::invokeMethod(button, "click"));
        QTRY_VERIFY(result->isVisible());
        QCOMPARE(result->property("text").toString(),
                 QStringLiteral("The current password is wrong. Too many wrong attempts can "
                                "disable the account"));
        QCOMPARE(ui.server.passwordChanges.size(), 1);
        const QJsonObject body =
            QJsonDocument::fromJson(ui.server.passwordChanges.constFirst().second).object();
        QCOMPARE(body.value(QStringLiteral("CurrentPw")).toString(), QStringLiteral("old"));
        QCOMPARE(body.value(QStringLiteral("NewPw")).toString(), QStringLiteral("one"));
        for (const QQuickItem *field : {current, fresh, confirm})
            QVERIFY(field->property("text").toString().isEmpty());
        QCOMPARE(ui.controller.state(), ConnectionController::Authenticated);
        QVERIFY(!warning->isVisible());
    }

    // A user who is no administrator may leave the new password empty, which removes the password: the entry says so before the change is sent
    void anEmptyNewPasswordWarnsThatItRemovesThePassword()
    {
        Ui ui(m_home->path());
        ui.server.administrator = false;
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openSettings(ui);
        QVERIFY(page);
        QTRY_VERIFY(ui.item(QStringLiteral("settingsCategory_profile")) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(page, "selectSection",
                                          Q_ARG(QVariant, QStringLiteral("profile"))));
        QQuickItem *current = nullptr;
        QTRY_VERIFY((current = ui.item(QStringLiteral("profileCurrentPassword"))) != nullptr);
        QQuickItem *fresh = ui.item(QStringLiteral("profileNewPassword"));
        QQuickItem *button = ui.item(QStringLiteral("profileChangePassword"));
        QQuickItem *warning = ui.item(QStringLiteral("profilePasswordWarning"));
        QVERIFY(fresh && button && warning);
        // Kirigami keeps a page that slides in disabled until it is in place
        QTRY_VERIFY(ui.columnSettled() && page->isEnabled());
        QVERIFY(!warning->isVisible());
        current->setProperty("text", QStringLiteral("old"));
        QTRY_VERIFY(warning->isVisible());
        QCOMPARE(warning->property("text").toString(),
                 QStringLiteral("Leaving the new password empty removes the password"));
        QVERIFY(button->isEnabled());
        fresh->setProperty("text", QStringLiteral("one"));
        QTRY_VERIFY(!warning->isVisible());
        QVERIFY(!button->isEnabled());
        fresh->setProperty("text", QString());
        QTRY_VERIFY(warning->isVisible());
        QVERIFY(button->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(button, "click"));
        QTRY_COMPARE(ui.server.passwordChanges.size(), 1);
        const QJsonObject body =
            QJsonDocument::fromJson(ui.server.passwordChanges.constFirst().second).object();
        QCOMPARE(body.value(QStringLiteral("CurrentPw")).toString(), QStringLiteral("old"));
        QCOMPARE(body.value(QStringLiteral("NewPw")).toString(), QString());
        QTRY_VERIFY(!warning->isVisible());
    }

    // A change that went through says that the other devices sign in again and clears the fields; without a password on the server there is no Current Password to type until the change gives the user one, and the entry keeps nothing typed once it is left
    void changingThePasswordClearsTheFields()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        ui.server.hasPassword = false;
        QVERIFY(ui.signIn());
        QQuickItem *page = openSettings(ui);
        QVERIFY(page);
        QTRY_VERIFY(ui.item(QStringLiteral("settingsCategory_profile")) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(page, "selectSection",
                                          Q_ARG(QVariant, QStringLiteral("profile"))));
        QQuickItem *fresh = nullptr;
        QTRY_VERIFY((fresh = ui.item(QStringLiteral("profileNewPassword"))) != nullptr);
        QQuickItem *confirm = ui.item(QStringLiteral("profileConfirmPassword"));
        QQuickItem *button = ui.item(QStringLiteral("profileChangePassword"));
        QQuickItem *result = ui.item(QStringLiteral("profilePasswordResult"));
        QQuickItem *current = ui.item(QStringLiteral("profileCurrentPassword"));
        QVERIFY(current);
        QVERIFY(!current->isVisible());
        fresh->setProperty("text", QStringLiteral("first one"));
        confirm->setProperty("text", QStringLiteral("first one"));
        QTRY_VERIFY(button->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(button, "click"));
        QTRY_VERIFY(result->isVisible());
        QCOMPARE(result->property("text").toString(),
                 QStringLiteral(
                     "Password changed. Other devices signed in as demo have to sign in again"));
        QCOMPARE(QJsonDocument::fromJson(ui.server.passwordChanges.constLast().second)
                     .object()
                     .value(QStringLiteral("CurrentPw"))
                     .toString(),
                 QString());
        QVERIFY(fresh->property("text").toString().isEmpty());
        QVERIFY(confirm->property("text").toString().isEmpty());
        QVERIFY(!button->isEnabled());
        // The user has a password now, so the next change asks for it
        QTRY_VERIFY(current->isVisible());
        // Typed and left: nothing of it waits on return
        fresh->setProperty("text", QStringLiteral("second"));
        QVERIFY(QMetaObject::invokeMethod(page, "selectSection",
                                          Q_ARG(QVariant, QStringLiteral("audio"))));
        QTRY_VERIFY(ui.item(QStringLiteral("profileNewPassword")) == nullptr);
        QVERIFY(QMetaObject::invokeMethod(page, "selectSection",
                                          Q_ARG(QVariant, QStringLiteral("profile"))));
        QTRY_VERIFY((fresh = ui.item(QStringLiteral("profileNewPassword"))) != nullptr);
        QVERIFY(fresh->property("text").toString().isEmpty());
        QVERIFY(!ui.item(QStringLiteral("profilePasswordResult"))->isVisible());
    }

    // A picture set in Settings, Profile reaches the preview there, the avatar of the rail and the tile of the user picker through the session check that follows the upload; a file that is no image, and an upload the server refuses, say so
    void aNewPictureReachesTheRailAndThePicker()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.signInAsUser(QStringLiteral("Bob")));
        // The record of the user is written once the keyring has taken the token
        QTRY_COMPARE(ui.savedUsers().size(), 1);
        QQuickItem *page = openSettings(ui);
        QVERIFY(page);
        QTRY_VERIFY(ui.item(QStringLiteral("settingsCategory_profile")) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(page, "selectSection",
                                          Q_ARG(QVariant, QStringLiteral("profile"))));
        QQuickItem *preview = nullptr;
        QTRY_VERIFY((preview = ui.item(QStringLiteral("profileAvatar"))) != nullptr);
        QQuickItem *profile = ui.item(QStringLiteral("profileSettings"));
        QQuickItem *error = ui.item(QStringLiteral("profilePictureError"));
        QVERIFY(profile && error);
        QCOMPARE(preview->property("name").toString(), QStringLiteral("Bob"));
        QVERIFY(preview->property("source").toUrl().isEmpty());
        QVERIFY(!ui.item(QStringLiteral("profileRemovePicture"))->isVisible());
        const QQuickItem *rail = ui.item(QStringLiteral("sidebarUserButtonAvatar"));
        QVERIFY(rail);
        QVERIFY(rail->property("source").toUrl().isEmpty());
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto write = [&](const QString &name, const QByteArray &bytes) {
            QFile file(dir.filePath(name));
            return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size()
                       ? QUrl::fromLocalFile(file.fileName())
                       : QUrl();
        };
        // The file dialog cannot be driven offscreen: the page's own upload, with the file it would pick
        const auto upload = [&](const QUrl &file) {
            return QMetaObject::invokeMethod(profile, "uploadPicture",
                                             Q_ARG(QVariant, QVariant::fromValue(file)));
        };
        QVERIFY(upload(write(QStringLiteral("notes.png"), QByteArray("not an image"))));
        QTRY_VERIFY(error->isVisible());
        QCOMPARE(error->property("text").toString(),
                 QStringLiteral("Choose a JPEG, PNG or WebP image of at most 20 MiB"));
        QVERIFY(ui.server.userImageWrites.isEmpty());
        const QUrl picture = write(QStringLiteral("me.png"), kTinyPng);
        ui.server.userImageWriteStatus = 500;
        QVERIFY(upload(picture));
        QTRY_COMPARE(error->property("text").toString(),
                     QStringLiteral("The server did not accept the picture"));
        QVERIFY(preview->property("source").toUrl().isEmpty());
        ui.server.userImageWriteStatus = 204;
        QVERIFY(upload(picture));
        QTRY_VERIFY(!error->isVisible());
        QTRY_VERIFY(!preview->property("source").toUrl().isEmpty());
        QCOMPARE(ui.server.userImageUploadBodies.constLast(), kTinyPng);
        QVERIFY(preview->property("source").toUrl().query().contains(QStringLiteral("tag=avatar")));
        QTRY_VERIFY(!rail->property("source").toUrl().isEmpty());
        QTRY_VERIFY(ui.item(QStringLiteral("profileRemovePicture"))->isVisible());
        // The picker of the server shows it too
        ui.controller.switchUser();
        QVERIFY(ui.reach(ConnectionController::ChoosingUser, QStringLiteral("userPickerPage")));
        QQuickItem *tile = nullptr;
        QTRY_VERIFY((tile = ui.userTile(kBobId)) != nullptr);
        QQuickItem *tileAvatar = Ui::itemIn(tile, QStringLiteral("userAvatar"));
        QVERIFY(tileAvatar);
        QTRY_VERIFY(!tileAvatar->property("source").toUrl().isEmpty());
    }

    // Remove Picture… asks first: closing the question keeps the picture, Remove takes it off the server and the preview shows the initials again
    void removePictureAsksFirst()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.signInAsUser(QStringLiteral("Alice")));
        QTRY_COMPARE(ui.savedUsers().size(), 1);
        QQuickItem *page = openSettings(ui);
        QVERIFY(page);
        QTRY_VERIFY(ui.item(QStringLiteral("settingsCategory_profile")) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(page, "selectSection",
                                          Q_ARG(QVariant, QStringLiteral("profile"))));
        QQuickItem *remove = nullptr;
        QTRY_VERIFY((remove = ui.item(QStringLiteral("profileRemovePicture"))) != nullptr
                    && remove->isVisible());
        // Kirigami keeps a page that slides in disabled until it is in place
        QTRY_VERIFY(ui.columnSettled() && page->isEnabled());
        QQuickItem *preview = ui.item(QStringLiteral("profileAvatar"));
        QTRY_VERIFY(!preview->property("source").toUrl().isEmpty());
        QVERIFY(QMetaObject::invokeMethod(remove, "click"));
        QObject *dialog = ui.popup(QStringLiteral("removePictureDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QTest::qWait(100);
        QVERIFY(ui.server.userImageWrites.isEmpty());
        QVERIFY(QMetaObject::invokeMethod(remove, "click"));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(
            QMetaObject::invokeMethod(ui.popup(QStringLiteral("confirmRemovePicture")), "trigger"));
        QTRY_COMPARE(ui.server.userImageWrites.size(), 1);
        QVERIFY(ui.server.userImageWrites.constFirst().startsWith("DELETE "));
        QTRY_VERIFY(preview->property("source").toUrl().isEmpty());
        QTRY_VERIFY(!remove->isVisible());
        QVERIFY(!ui.item(QStringLiteral("profilePictureError"))->isVisible());
    }

    void theMainMenuOffersNoUserPreferences()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(ui.shellAction(QStringLiteral("userPreferencesAction")) == nullptr);
        QObject *menu = ui.openMainMenuByClick();
        QVERIFY(menu);
        QStringList names;
        for (const QQuickItem *entry : ui.menuItems(QStringLiteral("mainMenu")))
            names << entry->objectName();
        // No entry is about preferences: those live in Settings
        QVERIFY(names.contains(QLatin1String("menuSettingsItem")));
        for (const QString &name : std::as_const(names))
            QVERIFY2(!name.contains(QLatin1String("Preferences"), Qt::CaseInsensitive),
                     qPrintable(name));
        QVERIFY(QMetaObject::invokeMethod(menu, "close"));
        QTRY_VERIFY(!menu->property("visible").toBool());
    }

    void userPreferencesOpenFromSettingsAndShowTheStoredValues()
    {
        Ui ui(m_home->path());
        RemotePreferences remote(ui);
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openPreferences(ui) != nullptr);
        // Settings marks the menu button, no tab is marked, and the form is a page of its own no more
        QCOMPARE(ui.window->property("currentSection").toString(), QStringLiteral("settings"));
        QVERIFY(ui.item(QStringLiteral("sidebarMenuButton"))->property("marked").toBool());
        QCOMPARE(ui.stackDepth(), 2);
        // The stored values: the language names come from the catalog
        QQuickItem *audio = ui.item(QStringLiteral("prefAudioLanguage"));
        QQuickItem *subtitles = ui.item(QStringLiteral("prefSubtitleLanguage"));
        QVERIFY(audio && subtitles);
        QTRY_COMPARE(comboBoxIn(audio)->property("displayText").toString(),
                     QStringLiteral("Italian"));
        QTRY_COMPARE(comboBoxIn(subtitles)->property("displayText").toString(),
                     QStringLiteral("English"));
        QCOMPARE(comboBoxIn(ui.item(QStringLiteral("prefSubtitleMode")))
                     ->property("displayText")
                     .toString(),
                 QStringLiteral("Smart"));
        QVERIFY(ui.item(QStringLiteral("prefPlayDefaultAudioTrack"))->property("checked").toBool());
        QVERIFY(!ui.item(QStringLiteral("prefRememberSubtitleSelections"))
                     ->property("checked")
                     .toBool());
        // The libraries in the stored order, the id of the one the user cannot see kept out of sight
        QTRY_VERIFY(ui.item(QStringLiteral("prefOrderRow_2")) != nullptr);
        QCOMPARE(ui.item(QStringLiteral("prefOrderRow_0"))->property("text").toString(),
                 QStringLiteral("Movies"));
        QCOMPARE(ui.item(QStringLiteral("prefOrderRow_1"))->property("text").toString(),
                 QStringLiteral("Series"));
        QCOMPARE(ui.item(QStringLiteral("prefOrderRow_2"))->property("text").toString(),
                 QStringLiteral("Music"));
        QVERIFY(ui.item(QStringLiteral("prefOrderRow_3")) == nullptr);
        QTRY_VERIFY(ui.showsText(
            QStringLiteral("The preferences of 1 library that is not available are kept")));
        // The Home sections of Jellyfin are only listed
        QTRY_VERIFY(ui.item(QStringLiteral("prefHomeSection_1")) != nullptr);
        QCOMPARE(ui.item(QStringLiteral("prefHomeSection_0"))->property("text").toString(),
                 QStringLiteral("Libraries"));
        QCOMPARE(ui.item(QStringLiteral("prefHomeSection_1"))->property("text").toString(),
                 QStringLiteral("Continue Watching"));
        // Nothing to save yet
        QVERIFY(!ui.item(QStringLiteral("prefsSaveButton"))->isEnabled());
        QVERIFY(!ui.item(QStringLiteral("prefsDiscardButton"))->isEnabled());
        // Discard wears the icon KDE gives it (KStandardGuiItem::discard), not Undo
        QCOMPARE(
            QQmlProperty(ui.item(QStringLiteral("prefsDiscardButton")), QStringLiteral("icon.name"))
                .read()
                .toString(),
            QStringLiteral("edit-delete"));
        QVERIFY(remote.posts.isEmpty());
    }

    void savingPostsTheWholeConfigurationAndKeepsWhatThePageDoesNotEdit()
    {
        Ui ui(m_home->path());
        RemotePreferences remote(ui);
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openPreferences(ui);
        QVERIFY(page != nullptr);
        auto *prefs = ui.controller.userConfiguration();
        QTRY_VERIFY(ui.item(QStringLiteral("prefMyMediaExclude_") + kMovies) != nullptr);
        // Real clicks: click() on a form delegate does not toggle it the way a press and release do
        QVERIFY(ui.revealAndClickUntil(page,
                                       ui.item(QStringLiteral("prefRememberSubtitleSelections")),
                                       [&] { return prefs->rememberSubtitleSelections(); }));
        QVERIFY(ui.revealAndClickUntil(
            page, ui.item(QStringLiteral("prefMyMediaExclude_") + kMovies),
            [&] { return prefs->myMediaExcludes() == QStringList{kMovies}; }));
        QVERIFY(prefs->dirty());
        QVERIFY(ui.item(QStringLiteral("prefsSaveButton"))->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(ui.item(QStringLiteral("prefsSaveButton")), "click"));
        QTRY_COMPARE(remote.posts.size(), 1);
        QTRY_VERIFY(!prefs->dirty());
        QTRY_VERIFY(!ui.item(QStringLiteral("prefsSaveButton"))->isEnabled());
        // The whole object goes: the two edits, and everything else as the server had it
        const QJsonObject posted = remote.posts.constFirst();
        const QJsonObject before = preferencesConfiguration();
        QCOMPARE(posted.keys(), before.keys());
        QVERIFY(posted.value(QStringLiteral("RememberSubtitleSelections")).toBool());
        QCOMPARE(posted.value(QStringLiteral("MyMediaExcludes")).toArray(), QJsonArray{kMovies});
        QCOMPARE(posted.value(QStringLiteral("GroupedFolders")),
                 before.value(QStringLiteral("GroupedFolders")));
        QCOMPARE(posted.value(QStringLiteral("FutureField")),
                 before.value(QStringLiteral("FutureField")));
        QCOMPARE(posted.value(QStringLiteral("LatestItemsExcludes")),
                 before.value(QStringLiteral("LatestItemsExcludes")));
        QCOMPARE(posted.value(QStringLiteral("OrderedViews")),
                 before.value(QStringLiteral("OrderedViews")));
        QCOMPARE(posted.value(QStringLiteral("AudioLanguagePreference")).toString(),
                 QStringLiteral("ita"));
    }

    void aConflictShowsTheBannerAndPostsNothing()
    {
        Ui ui(m_home->path());
        RemotePreferences remote(ui);
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openPreferences(ui) != nullptr);
        auto *prefs = ui.controller.userConfiguration();
        prefs->setSubtitleMode(QStringLiteral("Always"));
        QTRY_VERIFY(ui.item(QStringLiteral("prefsSaveButton"))->isEnabled());
        // Another device changes the same field first
        remote.configuration.insert(QStringLiteral("SubtitleMode"), QStringLiteral("None"));
        QVERIFY(QMetaObject::invokeMethod(ui.item(QStringLiteral("prefsSaveButton")), "click"));
        QTRY_COMPARE(prefs->state(), Kinefin::UserConfigurationModel::Conflict);
        QTRY_VERIFY(ui.showsText(QStringLiteral("Some preferences were changed on another "
                                                "system, so nothing was saved: keep editing to "
                                                "review your changes, or discard them")));
        QVERIFY(remote.posts.isEmpty());
        QVERIFY(!ui.item(QStringLiteral("prefRememberAudioSelections"))->isEnabled());
        // Keep Editing gives the draft back; a change on the server since then is a new conflict, and Discard drops the draft
        QVERIFY(ui.clickButton(QStringLiteral("Keep Editing")));
        QTRY_COMPARE(prefs->state(), Kinefin::UserConfigurationModel::Ready);
        QVERIFY(prefs->dirty());
        QVERIFY(ui.item(QStringLiteral("prefRememberAudioSelections"))->isEnabled());
        remote.configuration.insert(QStringLiteral("SubtitleMode"), QStringLiteral("OnlyForced"));
        QVERIFY(QMetaObject::invokeMethod(ui.item(QStringLiteral("prefsSaveButton")), "click"));
        QTRY_COMPARE(prefs->state(), Kinefin::UserConfigurationModel::Conflict);
        QVERIFY(ui.clickButton(QStringLiteral("Discard")));
        QTRY_COMPARE(prefs->state(), Kinefin::UserConfigurationModel::Ready);
        QVERIFY(!prefs->dirty());
        // Discard shows what the server holds now
        QTRY_COMPARE(prefs->subtitleMode(), QStringLiteral("OnlyForced"));
        QVERIFY(remote.posts.isEmpty());
    }

    void leavingWithUnsavedChangesAsksFirst()
    {
        Ui ui(m_home->path());
        RemotePreferences remote(ui);
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openPreferences(ui) != nullptr);
        auto *prefs = ui.controller.userConfiguration();
        QObject *dialog = ui.popup(QStringLiteral("unsavedChangesDialog"));
        QVERIFY(dialog);
        // Without a draft Escape just leaves Settings
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(ui.item(QStringLiteral("userPreferencesForm")) == nullptr);
        QTRY_VERIFY(ui.item(QStringLiteral("settingsPage")) == nullptr);
        QVERIFY(openPreferences(ui) != nullptr);
        dialog = ui.popup(QStringLiteral("unsavedChangesDialog"));
        QVERIFY(dialog);
        prefs->setSubtitleMode(QStringLiteral("Always"));
        QTRY_VERIFY(prefs->dirty());
        // With one it asks before Settings is popped, and Cancel stays
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QCOMPARE(ui.stackDepth(), 2);
        QVERIFY(ui.item(QStringLiteral("userPreferencesForm")) != nullptr);
        QVERIFY(
            clickInDialog(ui, QStringLiteral("unsavedChangesDialog"), QStringLiteral("Cancel")));
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QCOMPARE(ui.stackDepth(), 2);
        QVERIFY(prefs->dirty());
        QCOMPARE(prefs->subtitleMode(), QStringLiteral("Always"));
        // Another entry asks the same, and Discard opens it
        QQuickItem *settingsPage = ui.item(QStringLiteral("settingsPage"));
        ui.clickCenter(ui.item(QStringLiteral("settingsCategory_audio")));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QCOMPARE(settingsPage->property("activeSection").toString(), QStringLiteral("user"));
        QVERIFY(ui.item(QStringLiteral("userPreferencesForm")) != nullptr);
        QVERIFY(
            clickInDialog(ui, QStringLiteral("unsavedChangesDialog"), QStringLiteral("Discard")));
        QTRY_COMPARE(settingsPage->property("activeSection").toString(), QStringLiteral("audio"));
        QTRY_VERIFY(ui.item(QStringLiteral("userPreferencesForm")) == nullptr);
        QVERIFY(!prefs->dirty());
        QVERIFY(remote.posts.isEmpty());
        // A tab asks too, and Save writes the draft and then leaves
        QVERIFY(openPreferences(ui) != nullptr);
        dialog = ui.popup(QStringLiteral("unsavedChangesDialog"));
        QVERIFY(dialog);
        prefs->setRememberSubtitleSelections(true);
        QTRY_VERIFY(prefs->dirty());
        QTest::keyClick(ui.window, Qt::Key_1, Qt::ControlModifier);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(clickInDialog(ui, QStringLiteral("unsavedChangesDialog"), QStringLiteral("Save")));
        QTRY_COMPARE(remote.posts.size(), 1);
        QTRY_VERIFY(ui.item(QStringLiteral("userPreferencesForm")) == nullptr);
        QTRY_VERIFY(ui.item(QStringLiteral("settingsPage")) == nullptr);
        QTRY_VERIFY(ui.item(QStringLiteral("homePage")) != nullptr);
        QCOMPARE(ui.stackDepth(), 1);
        QVERIFY(!prefs->dirty());
    }

    // The account actions live on the users page: the avatar that opens it asks about unsaved preferences first, as every section does
    void theUsersPageAsksBeforeDroppingUnsavedPreferences()
    {
        Ui ui(m_home->path());
        RemotePreferences remote(ui);
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openPreferences(ui) != nullptr);
        auto *prefs = ui.controller.userConfiguration();
        QObject *dialog = ui.popup(QStringLiteral("unsavedChangesDialog"));
        QQuickItem *user = ui.item(QStringLiteral("sidebarUserButton"));
        QVERIFY(dialog && user);
        prefs->setSubtitleMode(QStringLiteral("Always"));
        QTRY_VERIFY(prefs->dirty());
        // The unsaved changes are asked about first: the draft is untouched, and Cancel keeps it
        ui.clickCenter(user);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(ui.item(QStringLiteral("userPickerPage")) == nullptr);
        QVERIFY(prefs->dirty());
        QVERIFY(
            clickInDialog(ui, QStringLiteral("unsavedChangesDialog"), QStringLiteral("Cancel")));
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QVERIFY(prefs->dirty());
        QCOMPARE(prefs->subtitleMode(), QStringLiteral("Always"));
        QVERIFY(ui.item(QStringLiteral("userPreferencesForm")) != nullptr);
        // Discard settles the draft, then the users page opens in place of the Settings page and the session goes on
        ui.clickCenter(user);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(
            clickInDialog(ui, QStringLiteral("unsavedChangesDialog"), QStringLiteral("Discard")));
        QVERIFY(!prefs->dirty());
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("userPickerPage"));
        QTRY_COMPARE(ui.stackDepth(), 1);
        QTRY_VERIFY(ui.item(QStringLiteral("settingsPage")) == nullptr);
        QCOMPARE(ui.controller.state(), ConnectionController::Authenticated);
        QVERIFY(remote.posts.isEmpty());
    }

    void theMouseBackButtonAndClosingAskBeforeLosingUnsavedPreferences()
    {
        Ui ui(m_home->path());
        RemotePreferences remote(ui);
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openPreferences(ui) != nullptr);
        auto *prefs = ui.controller.userConfiguration();
        QObject *dialog = ui.popup(QStringLiteral("unsavedChangesDialog"));
        QVERIFY(dialog);
        prefs->setSubtitleMode(QStringLiteral("Always"));
        QTRY_VERIFY(prefs->dirty());
        const QPoint middle(ui.window->width() / 2, ui.window->height() / 2);
        QTest::mouseClick(ui.window, Qt::BackButton, Qt::NoModifier, middle);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QCOMPARE(ui.stackDepth(), 2);
        // The page is brought back to the front under the dialog
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("settingsPage"));
        QVERIFY(
            clickInDialog(ui, QStringLiteral("unsavedChangesDialog"), QStringLiteral("Cancel")));
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QVERIFY(prefs->dirty());
        // Closing the window asks too, and Cancel keeps it open
        ui.window->close();
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(ui.window->isVisible());
        QVERIFY(
            clickInDialog(ui, QStringLiteral("unsavedChangesDialog"), QStringLiteral("Cancel")));
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QVERIFY(ui.window->isVisible());
        QVERIFY(prefs->dirty());
    }

    void theSearchPopupIsGlobalOnTheSettingsPage()
    {
        Ui ui(m_home->path());
        RemotePreferences remote(ui);
        ui.controller.movies()->setSearchDebounceInterval(30);
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QTRY_VERIFY(ui.tabButtons().value(1)->property("checked").toBool());
        QVERIFY(openPreferences(ui) != nullptr);
        // The Movies tab stays at the root of the stack but is not marked
        QCOMPARE(ui.rootTab(), QStringLiteral("movies"));
        QCOMPARE(ui.window->property("currentSection").toString(), QStringLiteral("settings"));
        // The type tabs come with the libraries: all six must be there before one is read by its place
        QTRY_COMPARE(ui.tabButtons().size(), 6);
        for (int index = 0; index < 6; ++index)
            QTRY_VERIFY(!ui.tabButtons().value(index)->property("checked").toBool());
        // Ctrl+F opens the popup over Settings, and it searches the server, not the tab
        QVERIFY(ui.openSearchPopup() != nullptr);
        QCOMPARE(ui.window->property("currentSection").toString(), QStringLiteral("search"));
        ui.type(QStringLiteral("ab"));
        QTRY_COMPARE(ui.controller.search()->term(), QStringLiteral("ab"));
        QCOMPARE(ui.controller.movies()->searchTerm(), QString());
        QCOMPARE(ui.stackDepth(), 2);
        QVERIFY(ui.item(QStringLiteral("userPreferencesForm")) != nullptr);
        QVERIFY(ui.closeSearchPopup());
        QTRY_COMPARE(ui.window->property("currentSection").toString(), QStringLiteral("settings"));
    }

    void aFailedLoadOffersRetryAndAMissingCatalogKeepsTheStoredLanguage()
    {
        Ui ui(m_home->path());
        RemotePreferences remote(ui);
        // The catalog and the configuration are down from the start: the read the sign-in starts for Home fails, so the page has no values to show and loads
        ui.server.culturesStatus = 500;
        ui.server.usersMeStatus = 500;
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        auto *prefs = ui.controller.userConfiguration();
        QTRY_COMPARE(prefs->state(), Kinefin::UserConfigurationModel::Failed);
        QVERIFY(!prefs->loaded());
        QVERIFY(
            QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("settingsAction")), "trigger"));
        QTRY_VERIFY(ui.item(QStringLiteral("settingsPage")) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(ui.item(QStringLiteral("settingsPage")), "selectSection",
                                          Q_ARG(QVariant, QStringLiteral("user"))));
        QTRY_COMPARE(prefs->state(), Kinefin::UserConfigurationModel::Failed);
        QTRY_VERIFY(ui.showsText(QStringLiteral(
            "Could not load the preferences: check the connection to the server and try again")));
        QVERIFY(!ui.item(QStringLiteral("prefAudioLanguage"))->isVisible());
        QVERIFY(!ui.item(QStringLiteral("prefsSaveButton"))->isVisible());
        ui.server.usersMeStatus = 0;
        QVERIFY(ui.clickButton(QStringLiteral("Retry")));
        QTRY_COMPARE(prefs->state(), Kinefin::UserConfigurationModel::Ready);
        // The catalog is still missing: the stored code stays selected, and the list says so
        QTRY_COMPARE(comboBoxIn(ui.item(QStringLiteral("prefAudioLanguage")))
                         ->property("displayText")
                         .toString(),
                     QStringLiteral("ita (not in the catalog)"));
        QTRY_VERIFY(ui.showsText(QStringLiteral("The language list is not available: only "
                                                "Automatic and the current choice can be "
                                                "selected")));
        QVERIFY(!prefs->dirty());
    }

    void userPreferencesKeepServerTextPlain()
    {
        Ui ui(m_home->path());
        RemotePreferences remote(ui);
        const QString library =
            QStringLiteral("<b>Films</b><img src=\"http://evil.invalid/x.png\">");
        const QString language =
            QStringLiteral("<i>Italiano</i><img src=\"http://evil.invalid/y.png\">");
        ui.serveViews({{kMovies, library, QStringLiteral("movies")},
                       {kSeries, QStringLiteral("Series"), QStringLiteral("tvshows")}});
        ui.server.culturesRawBody =
            QJsonDocument(
                QJsonArray{QJsonObject{{QStringLiteral("DisplayName"), language},
                                       {QStringLiteral("ThreeLetterISOLanguageName"),
                                        QStringLiteral("ita")}},
                           QJsonObject{{QStringLiteral("DisplayName"), QStringLiteral("English")},
                                       {QStringLiteral("ThreeLetterISOLanguageName"),
                                        QStringLiteral("eng")}}})
                .toJson(QJsonDocument::Compact);
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openPreferences(ui) != nullptr);
        QQuickItem *box = comboBoxIn(ui.item(QStringLiteral("prefAudioLanguage")));
        QVERIFY(box);
        QVERIFY(isChoiceBox(box));
        QTRY_COMPARE(box->property("displayText").toString(), language);
        // The name of the library shows in the order list and in the two lists of check boxes
        int found = 0;
        QTRY_VERIFY((ui.notPlainText(library, &found), found >= 3));
        const QStringList problems = ui.notPlainText(library);
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join(QLatin1Char('\n'))));
        // The popup of the box builds its entries
        auto *popup = box->property("popup").value<QObject *>();
        QVERIFY(popup);
        QVERIFY(QMetaObject::invokeMethod(popup, "open"));
        QTRY_VERIFY(popup->property("opened").toBool());
        QTRY_VERIFY(ui.itemsWithText(language).size() >= 2);
        for (QQuickItem *label : ui.itemsWithText(language)) {
            if (label->inherits("QQuickAbstractButton"))
                continue;
            QVERIFY2(showsPlainText(label), qPrintable(Ui::describe(label)));
        }
        QVERIFY(QMetaObject::invokeMethod(popup, "close"));
        QTest::qWait(300);
        QVERIFY(gWarnings.filter(QStringLiteral("evil.invalid")).isEmpty());
    }

    void aSessionSwitchDropsTheDraft()
    {
        Ui ui(m_home->path());
        RemotePreferences remote(ui);
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openPreferences(ui) != nullptr);
        auto *prefs = ui.controller.userConfiguration();
        prefs->setSubtitleMode(QStringLiteral("Always"));
        QTRY_VERIFY(prefs->dirty());
        // The session ends without asking: nothing of the draft can reach the next one
        ui.controller.switchUser();
        QTRY_VERIFY(ui.item(QStringLiteral("userPreferencesForm")) == nullptr);
        QTRY_COMPARE(prefs->state(), Kinefin::UserConfigurationModel::Idle);
        QVERIFY(!prefs->dirty());
        QVERIFY(!prefs->loaded());
        QVERIFY(prefs->libraries().isEmpty());
        QVERIFY(remote.posts.isEmpty());
    }

    void theKeyboardReordersTheLibraries()
    {
        Ui ui(m_home->path());
        RemotePreferences remote(ui);
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openPreferences(ui) != nullptr);
        auto *prefs = ui.controller.userConfiguration();
        QTRY_VERIFY(ui.item(QStringLiteral("prefOrderRow_2")) != nullptr);
        QQuickItem *row = ui.item(QStringLiteral("prefOrderRow_1"));
        row->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(row->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Up, Qt::ControlModifier);
        QTRY_COMPARE(prefs->orderedViews(), QStringList({kSeries, kMovies, kMusicLibrary}));
        // The rows are rebuilt: the keyboard follows the one that moved
        QTRY_VERIFY(ui.item(QStringLiteral("prefOrderRow_0")) != nullptr
                    && ui.item(QStringLiteral("prefOrderRow_0"))->hasActiveFocus());
        QCOMPARE(ui.item(QStringLiteral("prefOrderRow_0"))->property("text").toString(),
                 QStringLiteral("Series"));
        QVERIFY(QMetaObject::invokeMethod(ui.item(QStringLiteral("prefsSaveButton")), "click"));
        QTRY_COMPARE(remote.posts.size(), 1);
        // The id the user cannot see keeps its slot
        QCOMPARE(remote.posts.constFirst().value(QStringLiteral("OrderedViews")).toArray(),
                 QJsonArray({kHiddenId, kSeries, kMovies, kMusicLibrary}));
    }

    void leavingTheUserEntryAsksAboutTheDraft_data()
    {
        QTest::addColumn<QString>("exit");
        QTest::addColumn<QString>("outcome");
        for (const QString &exit :
             {QStringLiteral("another entry"), QStringLiteral("escape"), QStringLiteral("bar back"),
              QStringLiteral("mouse back"), QStringLiteral("tab shortcut"),
              QStringLiteral("narrow back")}) {
            for (const QString &outcome :
                 {QStringLiteral("cancel"), QStringLiteral("discard"), QStringLiteral("save")})
                QTest::addRow("%s, %s", qPrintable(exit), qPrintable(outcome)) << exit << outcome;
        }
        // Closing ends the process of the test window: only the answer that keeps it open is run
        QTest::addRow("close window, cancel")
            << QStringLiteral("close window") << QStringLiteral("cancel");
    }

    void leavingTheUserEntryAsksAboutTheDraft()
    {
        QFETCH(QString, exit);
        QFETCH(QString, outcome);
        Ui ui(m_home->path());
        RemotePreferences remote(ui);
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        // The Back button of the page's bar is there only while a narrow window shows an entry instead of the list
        if (exit == QLatin1String("narrow back") || exit == QLatin1String("bar back"))
            QVERIFY(ui.opensWindowOfWidth(440));
        const QQuickItem *page = openPreferences(ui);
        QVERIFY(page != nullptr);
        QQuickItem *settingsPage = ui.item(QStringLiteral("settingsPage"));
        auto *prefs = ui.controller.userConfiguration();
        QObject *dialog = ui.popup(QStringLiteral("unsavedChangesDialog"));
        QVERIFY(dialog);
        prefs->setSubtitleMode(QStringLiteral("Always"));
        QTRY_VERIFY(prefs->dirty());
        // The ways out, each as the user would take it
        if (exit == QLatin1String("another entry")) {
            ui.clickCenter(ui.item(QStringLiteral("settingsCategory_audio")));
        } else if (exit == QLatin1String("escape") || exit == QLatin1String("narrow back")) {
            QTest::keyClick(ui.window, Qt::Key_Escape);
        } else if (exit == QLatin1String("bar back")) {
            ui.clickCenter(Ui::itemIn(settingsPage, QStringLiteral("pageBackButton")));
        } else if (exit == QLatin1String("mouse back")) {
            QTest::mouseClick(ui.window, Qt::BackButton, Qt::NoModifier,
                              QPoint(ui.window->width() / 2, ui.window->height() / 2));
        } else if (exit == QLatin1String("tab shortcut")) {
            QTest::keyClick(ui.window, Qt::Key_1, Qt::ControlModifier);
        } else {
            ui.window->close();
        }
        QTRY_VERIFY(dialog->property("opened").toBool());
        // Nothing has moved under the question
        QVERIFY(ui.window->isVisible());
        QCOMPARE(ui.stackDepth(), 2);
        QCOMPARE(settingsPage->property("activeSection").toString(), QStringLiteral("user"));
        QVERIFY(ui.item(QStringLiteral("userPreferencesForm")) != nullptr);
        QVERIFY(prefs->dirty());
        QVERIFY(remote.posts.isEmpty());
        if (outcome == QLatin1String("cancel")) {
            QVERIFY(clickInDialog(ui, QStringLiteral("unsavedChangesDialog"),
                                  QStringLiteral("Cancel")));
            QTRY_VERIFY(!dialog->property("visible").toBool());
            QVERIFY(prefs->dirty());
            QCOMPARE(prefs->subtitleMode(), QStringLiteral("Always"));
            QCOMPARE(ui.stackDepth(), 2);
            QCOMPARE(settingsPage->property("activeSection").toString(), QStringLiteral("user"));
            QVERIFY(ui.window->isVisible());
            QVERIFY(remote.posts.isEmpty());
            return;
        }
        QVERIFY(clickInDialog(ui, QStringLiteral("unsavedChangesDialog"),
                              outcome == QLatin1String("save") ? QStringLiteral("Save")
                                                               : QStringLiteral("Discard")));
        if (outcome == QLatin1String("save"))
            QTRY_COMPARE(remote.posts.size(), 1);
        // The way out goes on, after the draft was saved once or dropped without a request
        const auto left = [&]() -> bool {
            const bool gone = ui.item(QStringLiteral("settingsPage")) == nullptr;
            if (exit == QLatin1String("another entry"))
                return settingsPage->property("activeSection").toString() == QLatin1String("audio")
                       && ui.item(QStringLiteral("userPreferencesForm")) == nullptr;
            if (exit == QLatin1String("narrow back") || exit == QLatin1String("bar back"))
                return !gone && !settingsPage->property("entryOpen").toBool();
            if (exit == QLatin1String("tab shortcut"))
                return gone && ui.item(QStringLiteral("homePage")) != nullptr;
            return gone;
        };
        QVERIFY(qWaitForScaled(left, 10000));
        QVERIFY(!prefs->dirty());
        QCOMPARE(remote.posts.size(), outcome == QLatin1String("save") ? 1 : 0);
    }

    void theUserFormSurvivesAWidthChange()
    {
        Ui ui(m_home->path());
        RemotePreferences remote(ui);
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        const QQuickItem *form = openPreferences(ui);
        QVERIFY(form != nullptr);
        auto *prefs = ui.controller.userConfiguration();
        QObject *dialog = ui.popup(QStringLiteral("unsavedChangesDialog"));
        QVERIFY(dialog);
        prefs->setSubtitleMode(QStringLiteral("Always"));
        QTRY_VERIFY(prefs->dirty());
        // A form created again would read the server and drop the draft
        for (const int width : {440, 1000, 560, 1600}) {
            QVERIFY(ui.opensWindowOfWidth(width));
            QTRY_VERIFY(ui.item(QStringLiteral("settingsContentView"))->isVisible());
            QCOMPARE(ui.item(QStringLiteral("userPreferencesForm")), form);
            QCOMPARE(ui.itemsStartingWith(QStringLiteral("userPreferencesForm")).size(), 1);
            QVERIFY(prefs->dirty());
            QCOMPARE(prefs->subtitleMode(), QStringLiteral("Always"));
            QVERIFY(remote.posts.isEmpty());
        }
        QVERIFY(!dialog->property("visible").toBool());
    }

    void narrowSettingsOpenEntriesInPlace()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(440));
        QVERIFY(ui.signIn());
        QQuickItem *page = openSettings(ui);
        QVERIFY(page != nullptr);
        QTRY_VERIFY(page->property("narrow").toBool());
        // The list shows alone, the account entry in it
        QTRY_VERIFY(ui.item(QStringLiteral("settingsCategory_user")) != nullptr);
        QVERIFY(ui.item(QStringLiteral("settingsCategory_user"))->isVisible());
        QVERIFY(!ui.item(QStringLiteral("settingsContentView"))->isVisible());
        QCOMPARE(ui.stackDepth(), 2);
        QVERIFY(!ui.item(QStringLiteral("headerBackButton"))->isVisible());
        QVERIFY(!Ui::itemIn(page, QStringLiteral("pageBackButton"))->isVisible());
        // An entry opens in place of the list and the stack stays as deep; the Back button of the page's bar (the window has no bar of its own) leads back to the list
        ui.clickCenter(ui.item(QStringLiteral("settingsCategory_audio")));
        QTRY_VERIFY(ui.item(QStringLiteral("settingsContentView"))->isVisible());
        QVERIFY(!ui.item(QStringLiteral("headerBackButton"))->isVisible());
        QTRY_VERIFY(Ui::itemIn(page, QStringLiteral("pageBackButton"))->isVisible());
        QVERIFY(!ui.item(QStringLiteral("settingsCategory_audio"))->isVisible());
        QCOMPARE(ui.item(QStringLiteral("settingsContentHeading"))->property("text").toString(),
                 QStringLiteral("Audio"));
        QCOMPARE(ui.stackDepth(), 2);
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        // The first Escape closes the entry, the second leaves Settings
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(ui.item(QStringLiteral("settingsCategory_audio"))->isVisible());
        QVERIFY(!ui.item(QStringLiteral("settingsContentView"))->isVisible());
        QCOMPARE(ui.stackDepth(), 2);
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(ui.item(QStringLiteral("settingsPage")) == nullptr);
        QCOMPARE(ui.stackDepth(), 1);
        // The Back button of the bar and the mouse back button do the same
        page = openSettings(ui);
        QVERIFY(page != nullptr);
        ui.clickCenter(ui.item(QStringLiteral("settingsCategory_video")));
        QTRY_VERIFY(ui.item(QStringLiteral("settingsContentView"))->isVisible());
        ui.clickCenter(Ui::itemIn(page, QStringLiteral("pageBackButton")));
        QTRY_VERIFY(!ui.item(QStringLiteral("settingsContentView"))->isVisible());
        ui.clickCenter(ui.item(QStringLiteral("settingsCategory_subtitles")));
        QTRY_VERIFY(ui.item(QStringLiteral("settingsContentView"))->isVisible());
        QTest::mouseClick(ui.window, Qt::BackButton, Qt::NoModifier,
                          QPoint(ui.window->width() / 2, ui.window->height() / 2));
        QTRY_VERIFY(!ui.item(QStringLiteral("settingsContentView"))->isVisible());
        QCOMPARE(ui.stackDepth(), 2);
    }

    void reopeningSettingsKeepsTheDraft()
    {
        Ui ui(m_home->path());
        RemotePreferences remote(ui);
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openPreferences(ui) != nullptr);
        const QQuickItem *page = ui.item(QStringLiteral("settingsPage"));
        const QQuickItem *form = ui.item(QStringLiteral("userPreferencesForm"));
        auto *prefs = ui.controller.userConfiguration();
        QObject *dialog = ui.popup(QStringLiteral("unsavedChangesDialog"));
        QVERIFY(dialog);
        prefs->setSubtitleMode(QStringLiteral("Always"));
        QTRY_VERIFY(prefs->dirty());
        // The menu entry of the page that is open brings it back as it is: nothing is asked and nothing is read again
        QVERIFY(
            QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("settingsAction")), "trigger"));
        QVERIFY(!dialog->property("visible").toBool());
        QCOMPARE(ui.item(QStringLiteral("settingsPage")), page);
        QCOMPARE(ui.item(QStringLiteral("userPreferencesForm")), form);
        QCOMPARE(ui.stackDepth(), 2);
        QVERIFY(prefs->dirty());
        QCOMPARE(prefs->subtitleMode(), QStringLiteral("Always"));
        QVERIFY(remote.posts.isEmpty());
    }

    void theSearchPopupOverSettingsKeepsTheDraft()
    {
        Ui ui(m_home->path());
        RemotePreferences remote(ui);
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openPreferences(ui) != nullptr);
        const QQuickItem *form = ui.item(QStringLiteral("userPreferencesForm"));
        auto *prefs = ui.controller.userConfiguration();
        QObject *dialog = ui.popup(QStringLiteral("unsavedChangesDialog"));
        QVERIFY(dialog);
        prefs->setSubtitleMode(QStringLiteral("Always"));
        QTRY_VERIFY(prefs->dirty());
        QVERIFY(ui.openSearchPopup() != nullptr);
        ui.type(QStringLiteral("ab"));
        // The results come over Settings: the page below keeps its form and its draft, and nothing asks
        QCOMPARE(ui.controller.search()->term(), QStringLiteral("ab"));
        QCOMPARE(ui.stackDepth(), 2);
        QCOMPARE(ui.item(QStringLiteral("userPreferencesForm")), form);
        QVERIFY(prefs->dirty());
        QVERIFY(!dialog->property("visible").toBool());
        QTRY_VERIFY(ui.item(QStringLiteral("searchField"))->hasActiveFocus());
        QVERIFY(ui.closeSearchPopup());
        QCOMPARE(ui.item(QStringLiteral("userPreferencesForm")), form);
        QVERIFY(prefs->dirty());
        QVERIFY(remote.posts.isEmpty());
    }

    void settingsTabOrderIsListThenFormThenSaveBar()
    {
        Ui ui(m_home->path());
        RemotePreferences remote(ui);
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openPreferences(ui) != nullptr);
        // A draft turns the buttons of the bar on, so they are tab stops
        ui.controller.userConfiguration()->setSubtitleMode(QStringLiteral("Always"));
        QTRY_VERIFY(ui.item(QStringLiteral("prefsSaveButton"))->isEnabled());
        QQuickItem *first = ui.item(QStringLiteral("settingsCategory_main"));
        first->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(first->hasActiveFocus());
        // 0 the list, 1 the form, 2 the Save bar, -1 the rest of the window
        const auto areaOf = [](const QQuickItem *item) {
            for (const QQuickItem *parent = item; parent; parent = parent->parentItem()) {
                const QString name = parent->objectName();
                if (name == QLatin1String("settingsEntryList"))
                    return 0;
                if (name == QLatin1String("userPreferencesForm"))
                    return 1;
                if (name == QLatin1String("settingsSaveBar"))
                    return 2;
            }
            return -1;
        };
        QStringList trail;
        int area = 0;
        bool sawForm = false;
        bool sawBar = false;
        for (int step = 0; step < 100; ++step) {
            QTest::keyClick(ui.window, Qt::Key_Tab);
            const QQuickItem *focused = ui.window->activeFocusItem();
            QVERIFY(focused);
            const int now = areaOf(focused);
            trail << QStringLiteral("%1: %2").arg(now).arg(Ui::describe(focused));
            // A stop outside the three areas (a scroll view) is neutral; once the bar is behind, the Tab goes on to the shell
            if (now < 0) {
                if (sawBar)
                    break;
                continue;
            }
            QVERIFY2(now >= area, qPrintable(trail.join(QLatin1Char('\n'))));
            sawForm = sawForm || now == 1;
            sawBar = sawBar || now == 2;
            area = now;
        }
        QVERIFY2(sawForm && sawBar, qPrintable(trail.join(QLatin1Char('\n'))));
    }

    void twinEntriesLinkToEachOther_data()
    {
        QTest::addColumn<QString>("section");
        for (const QString &section :
             {QStringLiteral("audio"), QStringLiteral("subtitles"), QStringLiteral("library")})
            QTest::newRow(qPrintable(section)) << section;
    }

    void twinEntriesLinkToEachOther()
    {
        QFETCH(QString, section);
        Ui ui(m_home->path());
        RemotePreferences remote(ui);
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openSettings(ui);
        QVERIFY(page != nullptr);
        // No twin on an entry that has none
        QVERIFY(!ui.item(QStringLiteral("settingsTwinCard"))->isVisible());
        ui.clickCenter(ui.item(QStringLiteral("settingsCategory_") + section));
        QTRY_COMPARE(page->property("activeSection").toString(), section);
        QQuickItem *link = ui.item(QStringLiteral("settingsLinkToUser_") + section);
        QVERIFY(link);
        QTRY_VERIFY(ui.item(QStringLiteral("settingsTwinCard"))->isVisible());
        // To the User entry, and back to the entry the link came from
        QVERIFY(ui.revealAndClickUntil(page, link, [&] {
            return page->property("activeSection").toString() == QLatin1String("user");
        }));
        QTRY_VERIFY(ui.item(QStringLiteral("userLinkToDevice_") + section) != nullptr);
        QQuickItem *back = ui.item(QStringLiteral("userLinkToDevice_") + section);
        QTRY_VERIFY(ui.controller.userConfiguration()->state()
                        == Kinefin::UserConfigurationModel::Ready
                    && ui.controller.userConfiguration()->loaded());
        QVERIFY(ui.revealAndClickUntil(
            page, back, [&] { return page->property("activeSection").toString() == section; }));
        QTRY_VERIFY(ui.item(QStringLiteral("userPreferencesForm")) == nullptr);
        QVERIFY(remote.posts.isEmpty());
    }

    void preferencesTabStaysInThePage()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("preferences")));
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        ui.controller.userConfiguration()->setSubtitleMode(QStringLiteral("Always"));
        QTRY_VERIFY(ui.item(QStringLiteral("prefsSaveButton"))->isEnabled());
        const QList<QQuickItem *> visited = ui.tabCycle();
        QVERIFY(visited.size() >= 2);
        QStringList seen;
        bool save = false;
        bool rows = false;
        for (QQuickItem *item : visited) {
            seen << Ui::describe(item);
            QVERIFY2(item->isVisible(), qPrintable(Ui::describe(item)));
            QVERIFY2(!ui.inAnotherPage(item), qPrintable(Ui::describe(item)));
            QVERIFY2(ui.insideWindow(item), qPrintable(Ui::describe(item)));
            save = save || item->objectName() == QStringLiteral("prefsSaveButton");
            rows = rows || item->objectName().startsWith(QStringLiteral("prefOrderRow_"));
        }
        QVERIFY2(save && rows, qPrintable(seen.join(QLatin1Char('\n'))));
    }

    void settingsContentKeepsItsPlaceWhenTheScrollBarShows_data()
    {
        QTest::addColumn<bool>("rightToLeft");
        QTest::newRow("left to right") << false;
        QTest::newRow("right to left") << true;
    }

    void settingsContentKeepsItsPlaceWhenTheScrollBarShows()
    {
        QFETCH(bool, rightToLeft);
        const Qt::LayoutDirection direction = QGuiApplication::layoutDirection();
        QGuiApplication::setLayoutDirection(rightToLeft ? Qt::RightToLeft : Qt::LeftToRight);
        const auto restoreDirection =
            qScopeGuard([direction] { QGuiApplication::setLayoutDirection(direction); });
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        ui.window->resize(1000, 800);
        QTRY_COMPARE(ui.window->height(), 800);
        QQuickItem *page = openSettings(ui);
        QVERIFY(page);
        QQuickItem *view = ui.item(QStringLiteral("settingsContentView"));
        QVERIFY(view);
        auto *flickable = view->property("contentItem").value<QQuickItem *>();
        QVERIFY(flickable);
        const auto scrolls = [flickable] {
            return flickable->property("contentHeight").toReal() > flickable->height() + 1;
        };
        const auto cardEdges = [&ui] {
            QQuickItem *card = ui.item(QStringLiteral("settingsGroupCard_0"));
            return card ? card->mapRectToScene(QRectF(0, 0, card->width(), card->height()))
                        : QRectF();
        };
        const auto select = [page](const QString &section) {
            return QMetaObject::invokeMethod(page, "selectSection", Q_ARG(QVariant, section));
        };
        QVERIFY(select(QStringLiteral("main")));
        QTRY_VERIFY(cardEdges().width() > 0);
        QTest::qWait(300);
        QVERIFY(!scrolls());
        const QRectF without = cardEdges();
        QVERIFY(select(QStringLiteral("video")));
        QTRY_VERIFY(scrolls());
        // The bar shows a frame after the content grows; the card keeps its edges all the same
        QTest::qWait(300);
        QTRY_COMPARE(qRound(cardEdges().left()), qRound(without.left()));
        QCOMPARE(qRound(cardEdges().right()), qRound(without.right()));
    }
};

int main(int argc, char *argv[])
{
    return runUiTests<TestUiSettings>(argc, argv);
}
#include "moc_UiHarness.cpp"
#include "test_ui_settings.moc"
