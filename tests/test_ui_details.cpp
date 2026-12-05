// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// UI tests of the details pages (item, series, season, episode, collection and person) and of their edit dialogs
#include "UiHarness.h"

#include <QDesktopServices>
#include <QScopeGuard>

namespace {
// The second source of the `movie_item_versions` fixture; the first one's id is the item's
const QString kTheatricalSourceId = QStringLiteral("a1b2c3d4e5f60718293a4b5c6d7e8f90");

// The details page of the fixture movie with two versions (`serve` false leaves the server's item as the test set it), with `player` as the window's player
QQuickItem *openVersionsPage(Ui &ui, QObject &player, bool serve = true)
{
    if (serve)
        ui.serveMovie(QStringLiteral("movie_item_versions"));
    if (!ui.load())
        return nullptr;
    QObject *root = ui.engine.rootObjects().constFirst();
    if (!root->setProperty("player", QVariant::fromValue<QObject *>(&player)) || !ui.signIn())
        return nullptr;
    return openDetails(ui, kMovieId);
}

// The user's pick of the version entry `index` (0 is Default)
bool pickVersion(QQuickItem *page, int index)
{
    QQuickItem *box = Ui::itemIn(page, QStringLiteral("versionSelector"));
    return box && QMetaObject::invokeMethod(box, "activated", Q_ARG(int, index));
}

// The rows of a ChoiceBox
QStringList choiceTexts(QQuickItem *box)
{
    QStringList texts;
    for (int i = 0; i < box->property("count").toInt(); ++i) {
        QString text;
        QMetaObject::invokeMethod(box, "textAt", Q_RETURN_ARG(QString, text), Q_ARG(int, i));
        texts << text;
    }
    return texts;
}

// The captions of the badges under the hero's title, in order
QStringList badgeCaptions(QQuickItem *page)
{
    QStringList captions;
    for (QQuickItem *item : allItems(Ui::itemIn(page, QStringLiteral("detailsBadges")))) {
        const QVariant caption = item->property("caption");
        if (caption.metaType().id() == QMetaType::QString)
            captions << caption.toString();
    }
    return captions;
}
} // namespace

// Takes the links the page opens in place of the browser (QDesktopServices's handler for a scheme)
class LinkCatcher : public QObject {
    Q_OBJECT
  public Q_SLOTS:
    void open(const QUrl &url) { urls.append(url); }

  public:
    QList<QUrl> urls;
};

class TestUiDetails : public UiTestCase {
    Q_OBJECT

  private Q_SLOTS:
    void theEpisodeLabelHelperBuildsEverySeasonAndEpisodeLabel()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QQmlComponent component(&ui.engine);
        component.setData("import QtQml\nimport org.kde.kinefin\nQtObject {\n"
                          "    property string joined: [\n"
                          "        EpisodeLabel.label(2, 6),\n"
                          "        EpisodeLabel.label(-1, 6),\n"
                          "        EpisodeLabel.label(2, 6, 7),\n"
                          "        EpisodeLabel.label(-1, 6, 7),\n"
                          "        EpisodeLabel.label(2, 6, 6),\n"
                          "        EpisodeLabel.label(2, 6, -1),\n"
                          "        EpisodeLabel.spoken(2, 6),\n"
                          "        EpisodeLabel.spoken(-1, 6)\n"
                          "    ].join('|')\n"
                          "}",
                          QUrl());
        std::unique_ptr<QObject> created(component.create());
        QVERIFY2(created, qPrintable(component.errorString()));
        // The catalog is not loaded for the test language: the messages read as their msgids
        QCOMPARE(created->property("joined").toString(),
                 QStringLiteral("S2:E6|E6|S2:E6–E7|E6–E7|S2:E6|S2:E6"
                                "|Season 2, Episode 6|Episode 6"));
    }

    void aLibraryTileOpensItsDetails()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        QVERIFY(ui.openLibraryTile(kMovies));
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = Ui::itemIn(ui.item(QStringLiteral("libraryPage")),
                                       QStringLiteral("mediaCard_") + kMovieId))
                    != nullptr);
        QTRY_VERIFY(card->isVisible() && card->isEnabled());
        ui.clickCenter(card);
        QTRY_VERIFY(ui.item(QStringLiteral("itemDetailsPage")) != nullptr);
        // The item and every section its fixture has
        QTRY_VERIFY(ui.showsText(QStringLiteral("Arcturus (2012)")));
        for (const QString &heading : {QStringLiteral("Cast and Crew"), QStringLiteral("Chapters"),
                                       QStringLiteral("More Like This")})
            QTRY_VERIFY2(ui.showsText(heading), qPrintable(heading));
        // The cards of a row come a few frames after its heading
        QTRY_VERIFY(ui.showsText(QStringLiteral("Mira Vale"), false));
        QTRY_VERIFY(ui.showsText(QStringLiteral("The Ship"), false));
        // Playback is not wired yet: the Resume action is there and disabled; the fixture movie has a resume point
        const QObject *play = ui.item(QStringLiteral("itemDetailsPage"))
                                  ->findChild<QObject *>(QStringLiteral("playAction"));
        QVERIFY(play);
        QCOMPARE(play->property("text").toString(), QStringLiteral("Resume"));
        QVERIFY(!play->property("enabled").toBool());
        // Media Info is an action of the page that opens a dialog with the rows of the source
        QQuickItem *page = ui.item(QStringLiteral("itemDetailsPage"));
        const QObject *info = page->findChild<QObject *>(QStringLiteral("mediaInfoAction"));
        QVERIFY(info);
        QCOMPARE(info->property("text").toString(), QStringLiteral("Show Media Info"));
        QTRY_VERIFY(info->property("visible").toBool());
        QVERIFY(!ui.popup(QStringLiteral("mediaInfoDialog")));
        QObject *dialog = openMediaInfo(ui, page);
        QVERIFY(dialog);
        QCOMPARE(dialog->property("title").toString(), QStringLiteral("Show Media Info"));
        const QStringList texts = dialogTexts(dialog);
        for (const QString &expected :
             {QStringLiteral("Arcturus 1080p"), QStringLiteral("Container"), QStringLiteral("mkv"),
              QStringLiteral("Video"), QStringLiteral("Audio"), QStringLiteral("Subtitles")})
            QVERIFY2(texts.contains(expected), qPrintable(expected));
        // A stream line is the server's own description, a video's with its resolution, and nothing it already says twice
        QVERIFY2(texts.contains(QStringLiteral("1080p HEVC \u00b7 1920\u00d71080")),
                 qPrintable(texts.join(QLatin1Char('|'))));
        QVERIFY(texts.contains(QStringLiteral("English EAC3 5.1")));
        QVERIFY(texts.contains(QStringLiteral("Italian SRT")));
    }

    void copyPutsTheMediaInfoInTheClipboard()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openDetails(ui, kMovieId);
        QVERIFY(page);
        QGuiApplication::clipboard()->clear();
        QObject *dialog = openMediaInfo(ui, page);
        QVERIFY(dialog);
        QObject *copy = dialog->findChild<QObject *>(QStringLiteral("mediaInfoCopyAction"));
        QVERIFY(copy);
        QVERIFY(QMetaObject::invokeMethod(copy, "trigger"));
        QTRY_VERIFY(
            QGuiApplication::clipboard()->text().contains(QStringLiteral("Container: mkv")));
        const QString copied = QGuiApplication::clipboard()->text();
        QVERIFY(copied.startsWith(QStringLiteral("Arcturus 1080p\n")));
        QVERIFY(copied.contains(QStringLiteral("Video: 1080p HEVC \u00b7 1920\u00d71080")));
        QVERIFY(copied.contains(QStringLiteral("Audio: English EAC3 5.1")));
    }

    void creditsShowOneRowPerKind()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        ui.serveShow();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        const auto check = [](QQuickItem *page, const QString &name, const QString &label,
                              const QString &value) {
            QQuickItem *labelItem = Ui::itemIn(page, name + QStringLiteral("Label"));
            QQuickItem *valueItem = Ui::itemIn(page, name);
            QVERIFY(labelItem && valueItem);
            QTRY_VERIFY(valueItem->isVisible() && labelItem->isVisible());
            QCOMPARE(labelItem->property("text").toString(), label);
            QCOMPARE(valueItem->property("text").toString(), value);
        };
        QQuickItem *movie = openDetails(ui, kMovieId);
        QVERIFY(movie);
        QVERIFY(Ui::itemIn(movie, QStringLiteral("detailsCredits")));
        check(movie, QStringLiteral("creditsGenres"), QStringLiteral("Genres"),
              QStringLiteral("Science Fiction, Mystery"));
        check(movie, QStringLiteral("creditsStudios"), QStringLiteral("Studio"),
              QStringLiteral("Vega Pictures"));
        check(movie, QStringLiteral("creditsDirectors"), QStringLiteral("Director"),
              QStringLiteral("Ines Okafor"));
        check(movie, QStringLiteral("creditsWriters"), QStringLiteral("Writer"),
              QStringLiteral("Pavel Lund"));
        // A series names its studio a network, and its fixture has no crew: those rows are gone
        QQuickItem *series = openDetails(ui, kSeriesId);
        QVERIFY(series);
        check(series, QStringLiteral("creditsGenres"), QStringLiteral("Genres"),
              QStringLiteral("Drama, Science Fiction"));
        check(series, QStringLiteral("creditsStudios"), QStringLiteral("Network"),
              QStringLiteral("Abyss Network"));
        QVERIFY(!Ui::itemIn(series, QStringLiteral("creditsDirectors"))->isVisible());
        QVERIFY(!Ui::itemIn(series, QStringLiteral("creditsWriters"))->isVisible());
    }

    void returnOnAHomeRowOpensDetailsAndBackReturns()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *list = nullptr;
        QTRY_VERIFY((list = ui.item(QStringLiteral("homeRowList_0"))) != nullptr);
        QTRY_COMPARE(list->property("count").toInt(), 1);
        // The list is in the scene while it is still being built: its card comes last
        QTRY_VERIFY(list->property("currentItem").value<QObject *>() != nullptr);
        list->forceActiveFocus();
        QTest::keyClick(ui.window, Qt::Key_Return);
        QTRY_VERIFY(ui.item(QStringLiteral("itemDetailsPage")) != nullptr);
        QTRY_VERIFY(ui.showsText(QStringLiteral("Arcturus (2012)")));
        // Back returns to Home
        auto *stack = ui.window->property("pageStack").value<QObject *>();
        QVERIFY(stack);
        QVERIFY(QMetaObject::invokeMethod(stack, "pop", Q_ARG(QVariant, QVariant())));
        QTRY_VERIFY(ui.item(QStringLiteral("itemDetailsPage")) == nullptr);
        QVERIFY(ui.item(QStringLiteral("homePage")) != nullptr);
    }

    void detailsRenderServerTextAsPlainText()
    {
        Ui ui(m_home->path());
        const QString hostile =
            QStringLiteral("<b>bold</b><img src=\"http://evil.invalid/x.png\">");
        const auto with = [&hostile](const QString &suffix) { return QString(hostile + suffix); };
        const QJsonObject item{
            {QStringLiteral("Id"), kMovieId},
            {QStringLiteral("Type"), QStringLiteral("Movie")},
            {QStringLiteral("Name"), with(QStringLiteral(" name"))},
            {QStringLiteral("SeriesName"), with(QStringLiteral(" series"))},
            {QStringLiteral("SeriesId"), QStringLiteral("aa11bb22cc33dd44ee55ff6677889900")},
            {QStringLiteral("Overview"), with(QStringLiteral(" overview"))},
            {QStringLiteral("Taglines"), QJsonArray{with(QStringLiteral(" tagline"))}},
            {QStringLiteral("Genres"), QJsonArray{with(QStringLiteral(" genre"))}},
            {QStringLiteral("Studios"),
             QJsonArray{QJsonObject{{QStringLiteral("Name"), with(QStringLiteral(" studio"))}}}},
            {QStringLiteral("OfficialRating"), with(QStringLiteral(" rating"))},
            {QStringLiteral("People"),
             QJsonArray{QJsonObject{{QStringLiteral("Name"), with(QStringLiteral(" person"))},
                                    {QStringLiteral("Role"), with(QStringLiteral(" role"))},
                                    {QStringLiteral("Type"), QStringLiteral("Actor")}}}},
            {QStringLiteral("Chapters"),
             QJsonArray{QJsonObject{{QStringLiteral("Name"), with(QStringLiteral(" chapter"))},
                                    {QStringLiteral("StartPositionTicks"), 0}}}},
            {QStringLiteral("MediaSources"),
             QJsonArray{QJsonObject{
                 {QStringLiteral("Id"), QStringLiteral("ms1")},
                 {QStringLiteral("Container"), with(QStringLiteral(" container"))},
                 {QStringLiteral("MediaStreams"),
                  QJsonArray{QJsonObject{
                                 {QStringLiteral("Type"), QStringLiteral("Audio")},
                                 {QStringLiteral("DisplayTitle"), with(QStringLiteral(" stream"))}},
                             QJsonObject{{QStringLiteral("Type"), QStringLiteral("Video")},
                                         {QStringLiteral("Codec"), hostile}}}}}}}};
        ui.server.itemsById.insert(kMovieId, QJsonDocument(item).toJson(QJsonDocument::Compact));
        ui.server.listingRawBody.insert(QStringLiteral("Items"), envelope(QJsonArray{item}));
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        QVERIFY(ui.openLibraryTile(kMovies));
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = Ui::itemIn(ui.item(QStringLiteral("libraryPage")),
                                       QStringLiteral("mediaCard_") + kMovieId))
                    != nullptr);
        ui.clickCenter(card);
        QTRY_VERIFY(ui.item(QStringLiteral("itemDetailsPage")) != nullptr);
        QQuickItem *hostilePage = ui.item(QStringLiteral("itemDetailsPage"));
        // The media info lives in the dialog: it is open while the labels are checked
        const QObject *hostileInfo =
            hostilePage->findChild<QObject *>(QStringLiteral("mediaInfoAction"));
        QVERIFY(hostileInfo);
        QTRY_VERIFY(hostileInfo->property("visible").toBool());
        QVERIFY(openMediaInfo(ui, hostilePage));
        // Every label that carries the markup renders it as text, never as rich text: the title and heading, the series link, and the lines the markup shares with other words
        for (const QString &part :
             {QStringLiteral(" name"), QStringLiteral(" series"), QStringLiteral(" overview"),
              QStringLiteral(" tagline"), QStringLiteral(" genre"), QStringLiteral(" person"),
              QStringLiteral(" role"), QStringLiteral(" chapter"), QStringLiteral(" container"),
              QStringLiteral(" studio"), QStringLiteral(" rating"), QStringLiteral(" stream")}) {
            QTRY_VERIFY2(!ui.itemsWithText(with(part), false).isEmpty(), qPrintable(part));
            for (QQuickItem *label : ui.itemsWithText(with(part), false)) {
                // A wrapper that hands its text to a child (Kirigami's page title) is judged by the child that renders it
                if (!label->property("textFormat").isValid()) {
                    const QString text = label->property("text").toString();
                    const QList<QQuickItem *> inside = allItems(label);
                    QVERIFY(
                        std::any_of(inside.cbegin(), inside.cend(), [&](const QQuickItem *child) {
                            return child != label && child->property("text").toString() == text
                                   && child->property("textFormat").toInt() == int(Qt::PlainText);
                        }));
                    continue;
                }
                QCOMPARE(label->property("textFormat").toInt(), int(Qt::PlainText));
            }
        }
        // An unknown codec becomes a badge, upper-cased and capped: still plain text
        QTRY_VERIFY(!ui.itemsWithText(QStringLiteral("<B>BOLD</B>"), false).isEmpty());
        for (QQuickItem *label : ui.itemsWithText(QStringLiteral("<B>BOLD</B>"), false))
            QCOMPARE(label->property("textFormat").toInt(), int(Qt::PlainText));
        QVERIFY(gWarnings.filter(QStringLiteral("evil.invalid")).isEmpty());
    }

    void detailsFactsDifferByType_data()
    {
        QTest::addColumn<QString>("id");
        QTest::addColumn<QStringList>("shown");
        QTest::addColumn<QStringList>("hidden");
        QTest::addColumn<QStringList>("texts");
        const auto words = [](const QString &list, QChar separator = QLatin1Char(' ')) {
            return list.split(separator);
        };
        QTest::newRow("movie")
            << kMovieId
            << words(QStringLiteral(
                   "factYear certificateBadge factRating factCritic factRuntime factEndsAt"))
            << words(QStringLiteral("factEpisode factStatus factSeasons factEpisodes factUnplayed "
                                    "factPlayed factFavorite"))
            << words(QStringLiteral("factYear=2012;factCritic=88%;factRuntime=18 min"),
                     QLatin1Char(';'));
        QTest::newRow("series")
            << kSeriesId
            << words(
                   QStringLiteral("factYear certificateBadge factRating factSeasons factUnplayed"))
            << words(QStringLiteral("factEpisode factStatus factEpisodes factCritic factRuntime "
                                    "factEndsAt factPlayed"))
            << words(QStringLiteral("factYear=2021–present;factSeasons=3 seasons;"
                                    "factUnplayed=8 unplayed"),
                     QLatin1Char(';'));
        QTest::newRow("season")
            << kSeasonId << words(QStringLiteral("factEpisodes factUnplayed"))
            << words(QStringLiteral("factYear factEpisode factSeasons factRuntime factEndsAt "
                                    "certificateBadge factRating"))
            << words(QStringLiteral("factEpisodes=4 episodes;factUnplayed=6 unplayed"),
                     QLatin1Char(';'));
        QTest::newRow("episode")
            << kEpisodeId << words(QStringLiteral("factEpisode factYear factRuntime factEndsAt"))
            << words(QStringLiteral("factSeasons factEpisodes factUnplayed factCritic factStatus "
                                    "certificateBadge factRating"))
            << words(QStringLiteral("factEpisode=S2:E6;factYear=%1;factRuntime=28 min")
                         .arg(QLocale().toString(QDate(2026, 2, 13), QLocale::ShortFormat)),
                     QLatin1Char(';'));
    }

    void detailsFactsDifferByType()
    {
        QFETCH(QString, id);
        QFETCH(QStringList, shown);
        QFETCH(QStringList, hidden);
        QFETCH(QStringList, texts);
        Ui ui(m_home->path());
        ui.serveMovie();
        ui.serveShow();
        ui.server.generatedEpisodeTotal = 4;
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openDetails(ui, id);
        QVERIFY(page);
        const auto fact = [page](const QString &name) {
            const QQuickItem *item = Ui::itemIn(page, name);
            return item && item->isVisible() ? item : nullptr;
        };
        for (const QString &name : shown)
            QTRY_VERIFY2(fact(name), qPrintable(name));
        for (const QString &name : hidden)
            QVERIFY2(!fact(name), qPrintable(name));
        for (const QString &pair : texts) {
            const QString name = pair.section(QLatin1Char('='), 0, 0);
            // A badge carries its words as `caption`, a label as `text`
            const auto words = [&fact, &name] {
                const QQuickItem *item = fact(name);
                if (!item)
                    return QString();
                const QVariant caption = item->property("caption");
                return (caption.isValid() ? caption : item->property("text")).toString();
            };
            QTRY_COMPARE(words(), pair.section(QLatin1Char('='), 1));
        }
    }

    // Server logos are mostly white: on a light theme the logo gets a dark shadow, on a dark one it is drawn as it is; the software scene graph of these tests draws no shader effect, so there the logo keeps no layer
    void theLogoHasAShadowOnALightThemeOnly()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        Kinefin::followColorScheme(ui.settings);
        // The palette is the process's: a failure half way must not leave the next tests of the area dark
        const auto restore = qScopeGuard([&ui] {
            ui.settings.setValue(QStringLiteral("main"), QStringLiteral("colorScheme"),
                                 QStringLiteral("auto"));
        });
        QVERIFY(ui.settings.setValue(QStringLiteral("main"), QStringLiteral("colorScheme"),
                                     QStringLiteral("light")));
        QVERIFY(ui.signIn());
        QQuickItem *page = openDetails(ui, kMovieId);
        QVERIFY(page);
        QQuickItem *logo = Ui::itemIn(page, QStringLiteral("detailsLogo"));
        QVERIFY(logo);
        QTRY_VERIFY(logo->isVisible());
        QVERIFY(logo->property("shadowed").toBool());
        QCOMPARE(ui.window->rendererInterface()->graphicsApi(), QSGRendererInterface::Software);
        QVERIFY(!QQmlProperty(logo, QStringLiteral("layer.enabled")).read().toBool());
        QVERIFY(ui.settings.setValue(QStringLiteral("main"), QStringLiteral("colorScheme"),
                                     QStringLiteral("dark")));
        QTRY_VERIFY(!logo->property("shadowed").toBool());
        QVERIFY(logo->isVisible());
    }

    void detailsCertificateIsABadgeWithAnAccessibleName()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openDetails(ui, kMovieId);
        QVERIFY(page);
        QQuickItem *badge = nullptr;
        QTRY_VERIFY((badge = Ui::itemIn(page, QStringLiteral("certificateBadge"))) != nullptr
                    && badge->isVisible());
        QCOMPARE(badge->property("accessibleName").toString(), QStringLiteral("Rated PG-13"));
        // The certificate is one plain-text label inside the badge, and nowhere else on the page
        int labels = 0;
        for (QQuickItem *label : ui.itemsWithText(QStringLiteral("PG-13"), false)) {
            if (!page->isAncestorOf(label))
                continue;
            ++labels;
            QVERIFY2(badge->isAncestorOf(label), qPrintable(Ui::describe(label)));
            QCOMPARE(label->property("textFormat").toInt(), int(Qt::PlainText));
        }
        QCOMPARE(labels, 1);
    }

    void detailsOverviewCollapsesAndExpands()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        ui.serveShow();
        QJsonObject movie = fixtureObject(QStringLiteral("movie_item"));
        QString overview;
        for (int i = 0; i < 60; ++i)
            overview += QStringLiteral("The survey ship drifts on. ");
        movie.insert(QStringLiteral("Overview"), overview);
        ui.server.itemsById.insert(kMovieId, QJsonDocument(movie).toJson(QJsonDocument::Compact));
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openDetails(ui, kMovieId);
        QVERIFY(page);
        QQuickItem *label = Ui::itemIn(page, QStringLiteral("overviewLabel"));
        QQuickItem *toggle = Ui::itemIn(page, QStringLiteral("overviewToggle"));
        QVERIFY(label && toggle);
        // Long text: four lines, elided, and a button to open it
        QCOMPARE(label->property("maximumLineCount").toInt(), 4);
        QTRY_VERIFY(label->property("truncated").toBool());
        QTRY_VERIFY(toggle->isVisible());
        QCOMPARE(toggle->property("text").toString(), QStringLiteral("Show More"));
        QVERIFY(QMetaObject::invokeMethod(toggle, "click"));
        QTRY_COMPARE(toggle->property("text").toString(), QStringLiteral("Show Less"));
        QVERIFY(label->property("maximumLineCount").toInt() > 4);
        QTRY_VERIFY(!label->property("truncated").toBool());
        QVERIFY(toggle->isVisible());
        QVERIFY(QMetaObject::invokeMethod(toggle, "click"));
        QTRY_COMPARE(toggle->property("text").toString(), QStringLiteral("Show More"));
        QCOMPARE(label->property("maximumLineCount").toInt(), 4);
        QTRY_VERIFY(label->property("truncated").toBool());
        // Folded, the last line fades out
        QVERIFY(Ui::itemIn(page, QStringLiteral("overviewFade"))->isVisible());

        // The page keeps its place when the text opens and folds again (a short window: the page stays longer than it, folded too)
        ui.window->resize(ui.window->width(), 360);
        QQuickItem *list = Ui::itemIn(page, QStringLiteral("episodesList"));
        QVERIFY(list);
        QVERIFY(QMetaObject::invokeMethod(toggle, "click"));
        QTRY_COMPARE(toggle->property("text").toString(), QStringLiteral("Show Less"));
        QTRY_VERIFY(list->property("contentHeight").toDouble() > list->height() + 60);
        // The place a click keeps is held only for a moment: a scroll after it is the user's
        QTest::qWait(400);
        const auto offset = [list] {
            return list->property("contentY").toDouble() - list->property("originY").toDouble();
        };
        QVERIFY(list->setProperty("contentY", list->property("originY").toDouble() + 60));
        QTRY_COMPARE(offset(), 60.0);
        QVERIFY(QMetaObject::invokeMethod(toggle, "click"));
        QTRY_COMPARE(toggle->property("text").toString(), QStringLiteral("Show More"));
        QTest::qWait(100);
        QVERIFY(list->property("contentHeight").toDouble() > list->height() + 60);
        QCOMPARE(offset(), 60.0);
        QVERIFY(QMetaObject::invokeMethod(toggle, "click"));
        QTRY_COMPARE(toggle->property("text").toString(), QStringLiteral("Show Less"));
        QTest::qWait(100);
        QCOMPARE(offset(), 60.0);
        QVERIFY(QMetaObject::invokeMethod(toggle, "click"));
        QTRY_COMPARE(toggle->property("text").toString(), QStringLiteral("Show More"));

        // A text that folding would cut by two lines only shows whole, with no button; three more lines fold
        const auto withOverview = [&](int lines) {
            QStringList text;
            for (int i = 0; i < lines; ++i)
                text << QStringLiteral("Line %1 of the overview").arg(i + 1);
            QJsonObject item = fixtureObject(QStringLiteral("movie_item"));
            item.insert(QStringLiteral("Overview"), text.join(QLatin1Char('\n')));
            ui.server.itemsById.insert(kMovieId,
                                       QJsonDocument(item).toJson(QJsonDocument::Compact));
        };
        // The same item already in front is not pushed again: Home first
        QObject *root = ui.engine.rootObjects().constFirst();
        const auto reopen = [&] {
            QVERIFY(QMetaObject::invokeMethod(root, "goHome"));
            QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("homePage"));
        };
        withOverview(6);
        reopen();
        QQuickItem *six = openDetails(ui, kMovieId);
        QVERIFY(six);
        QTRY_VERIFY(Ui::itemIn(six, QStringLiteral("overviewLabel"))->property("lineCount").toInt()
                    == 6);
        QVERIFY(!Ui::itemIn(six, QStringLiteral("overviewToggle"))->isVisible());
        QVERIFY(!Ui::itemIn(six, QStringLiteral("overviewLabel"))->property("truncated").toBool());
        withOverview(7);
        reopen();
        QQuickItem *seven = openDetails(ui, kMovieId);
        QVERIFY(seven);
        QTRY_VERIFY(Ui::itemIn(seven, QStringLiteral("overviewToggle"))->isVisible());
        QCOMPARE(Ui::itemIn(seven, QStringLiteral("overviewLabel"))
                     ->property("maximumLineCount")
                     .toInt(),
                 4);

        // Short text fits in four lines: no button
        QQuickItem *series = openDetails(ui, kSeriesId);
        QVERIFY(series);
        QQuickItem *shortLabel = Ui::itemIn(series, QStringLiteral("overviewLabel"));
        QVERIFY(shortLabel && shortLabel->isVisible());
        QTRY_VERIFY(!shortLabel->property("truncated").toBool());
        QVERIFY(!Ui::itemIn(series, QStringLiteral("overviewToggle"))->isVisible());
    }

    void detailsEndsAtFollowsRuntimeAndResume()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        ui.serveShow();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openDetails(ui, kMovieId);
        QVERIFY(page);
        const QDateTime now(QDate(2026, 11, 13), QTime(20, 0));
        const auto endsAt = [](int hour, int minute) {
            return QStringLiteral("Ends at %1")
                .arg(QLocale().toString(QTime(hour, minute), QLocale::ShortFormat));
        };
        // 18 minutes of runtime with 3.9 watched: 14.1 left
        QCOMPARE(endsAtText(page, now), endsAt(20, 14));
        QQuickItem *label = Ui::itemIn(page, QStringLiteral("factEndsAt"));
        QTRY_VERIFY(label && label->isVisible()
                    && label->property("text").toString().startsWith(QStringLiteral("Ends at ")));
        // The clock moves once a minute, only while the page is in view
        QObject *timer = page->findChild<QObject *>(QStringLiteral("endsAtTimer"));
        QVERIFY(timer);
        QCOMPARE(timer->property("interval").toInt(), 60000);
        QTRY_VERIFY(timer->property("running").toBool());
        // Marking it watched drops the resume point: the whole runtime counts
        QObject *mark = page->findChild<QObject *>(QStringLiteral("togglePlayedAction"));
        QVERIFY(mark);
        QVERIFY(QMetaObject::invokeMethod(mark, "trigger"));
        QTRY_COMPARE(endsAtText(page, now), endsAt(20, 18));
        QCOMPARE(endsAtText(page, now.addSecs(3600)), endsAt(21, 18));
        // A series has no runtime, and the page below it is out of view
        QQuickItem *series = openDetails(ui, kSeriesId);
        QVERIFY(series);
        QCOMPARE(endsAtText(series, now), QString());
        QVERIFY(!series->findChild<QObject *>(QStringLiteral("endsAtTimer"))
                     ->property("running")
                     .toBool());
        QTRY_VERIFY(!timer->property("running").toBool());
    }

    // A series is marked episode by episode by the server: the page offers it, the label follows, and the Continue button reads the episodes again
    void aSeriesPageMarksItsEpisodesWatchedAndUnwatched()
    {
        Ui ui(m_home->path());
        ui.serveShow();
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QQuickItem *series = openDetails(ui, kSeriesId);
        QVERIFY(series);
        QObject *mark = series->findChild<QObject *>(QStringLiteral("togglePlayedAction"));
        QVERIFY(mark);
        QTRY_VERIFY(mark->property("visible").toBool());
        QCOMPARE(mark->property("text").toString(), QStringLiteral("Mark as Watched"));
        const int nextUpReads = ui.server.listingRoutes.value(QStringLiteral("NextUp")).size();
        QVERIFY(QMetaObject::invokeMethod(mark, "trigger"));
        QTRY_COMPARE(mark->property("text").toString(), QStringLiteral("Mark as Unwatched"));
        QCOMPARE(ui.server.playedWrites.size(), 1);
        QTRY_VERIFY(ui.server.listingRoutes.value(QStringLiteral("NextUp")).size() > nextUpReads);
        QVERIFY(QMetaObject::invokeMethod(mark, "trigger"));
        QTRY_COMPARE(mark->property("text").toString(), QStringLiteral("Mark as Watched"));
        QCOMPARE(ui.server.playedWrites.size(), 2);
        // A collection has no episodes of its own: no action
        QQuickItem *boxSet = openDetails(ui, kBoxSetId);
        QVERIFY(boxSet);
        QObject *none = boxSet->findChild<QObject *>(QStringLiteral("togglePlayedAction"));
        QVERIFY(none);
        QVERIFY(!none->property("visible").toBool());
    }

    // The server says that user data changed (the stop of a playback, another device): the details page under the player shows the new state without a reload, and so does a card
    void aUserDataChangedFrameUpdatesTheOpenDetailsPageInPlace()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QQuickItem *page = openDetails(ui, kMovieId);
        QVERIFY(page);
        QObject *mark = page->findChild<QObject *>(QStringLiteral("togglePlayedAction"));
        QVERIFY(mark);
        // The fixture movie is in progress, not watched
        QTRY_COMPARE(mark->property("text").toString(), QStringLiteral("Mark as Watched"));
        QTRY_VERIFY(ui.server.lastConnection() != nullptr);

        QJsonObject movie = QJsonDocument::fromJson(ui.server.itemsById.value(kMovieId)).object();
        movie.insert(QStringLiteral("UserData"),
                     QJsonObject{{QStringLiteral("Played"), true},
                                 {QStringLiteral("PlaybackPositionTicks"), 0},
                                 {QStringLiteral("IsFavorite"), false}});
        ui.server.itemsById.insert(kMovieId, QJsonDocument(movie).toJson(QJsonDocument::Compact));
        const QJsonObject frame{
            {QStringLiteral("MessageType"), QStringLiteral("UserDataChanged")},
            {QStringLiteral("Data"),
             QJsonObject{{QStringLiteral("UserId"), ui.controller.currentUserId()},
                         {QStringLiteral("UserDataList"),
                          QJsonArray{QJsonObject{{QStringLiteral("ItemId"), kMovieId}}}}}}};
        ui.server.lastConnection()->sendText(
            QString::fromUtf8(QJsonDocument(frame).toJson(QJsonDocument::Compact)));
        QTRY_COMPARE_WITH_TIMEOUT(mark->property("text").toString(),
                                  QStringLiteral("Mark as Unwatched"), 8000);
    }

    void aMissingItemShowsNotFound()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        // The grid lists an episode the details route does not know
        const QJsonObject episode = QJsonDocument::fromJson(fixture(QStringLiteral("episode_item")))
                                        .object()
                                        .value(QStringLiteral("Items"))
                                        .toArray()
                                        .first()
                                        .toObject();
        ui.server.listingRawBody.insert(QStringLiteral("Items"), envelope(QJsonArray{episode}));
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        QVERIFY(ui.openLibraryTile(kMovies));
        QQuickItem *card = nullptr;
        QTRY_VERIFY(
            (card = Ui::itemIn(ui.item(QStringLiteral("libraryPage")),
                               QStringLiteral("mediaCard_c2c3d4e5f6a7b8c9d0e1f2a3b4c5d6e7")))
            != nullptr);
        ui.clickCenter(card);
        QTRY_VERIFY(ui.item(QStringLiteral("itemDetailsPage")) != nullptr);
        QTRY_VERIFY(ui.showsText(QStringLiteral("This item is not available")));
    }

    void aLinkOpensItsItemAfterSignIn()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        // The link arrives before the user is signed in and waits
        ui.window->setProperty("requestedItemId", kMovieId);
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("itemDetailsPage")) != nullptr);
        QTRY_VERIFY(ui.showsText(QStringLiteral("Arcturus (2012)")));
        // It is used once
        QTRY_COMPARE(ui.window->property("requestedItemId").toString(), QString());
    }

    void aLinkArrivingWhileSignedInOpensAndReplacesDetails()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        ui.window->setProperty("requestedItemId", kMovieId);
        QTRY_VERIFY(ui.item(QStringLiteral("itemDetailsPage")) != nullptr);
        QTRY_VERIFY(ui.currentDetails()
                    && ui.currentDetails()->property("itemId").toString() == kMovieId);
        QTRY_COMPARE(ui.window->property("requestedItemId").toString(), QString());
        QCOMPARE(ui.stackDepth(), 2);
        ui.settle();
        // A warm launch of the same link leaves the stack unchanged.
        ui.window->setProperty("requestedItemId", kMovieId);
        QTRY_COMPARE(ui.window->property("requestedItemId").toString(), QString());
        QCOMPARE(ui.stackDepth(), 2);
        ui.settle();
        // A different link replaces the old detail page rather than nesting it.
        ui.window->setProperty("requestedItemId", kSeriesId);
        QTRY_VERIFY(ui.currentDetails()
                    && ui.currentDetails()->property("itemId").toString() == kSeriesId);
        QCOMPARE(ui.stackDepth(), 2);
        ui.settle();
        // The same external link also works when a type tab is the root.
        QVERIFY(ui.clickTab(QStringLiteral("Movies")));
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("movies"));
        ui.window->setProperty("requestedItemId", kMovieId);
        QTRY_VERIFY(ui.currentDetails()
                    && ui.currentDetails()->property("itemId").toString() == kMovieId);
        QCOMPARE(ui.stackDepth(), 2);
        QCOMPARE(ui.rootTab(), QStringLiteral("movies"));
        ui.settle();
        // And when Favorites or Playlists is: the link opens above it at once
        for (const QString &tab : {QStringLiteral("Favorites"), QStringLiteral("Playlists")}) {
            QVERIFY(ui.clickTab(tab));
            QTRY_COMPARE(ui.rootTab(), tab.toLower());
            QTRY_VERIFY(!ui.tabSwitching());
            ui.window->setProperty("requestedItemId", kSeriesId);
            QTRY_VERIFY(ui.currentDetails()
                        && ui.currentDetails()->property("itemId").toString() == kSeriesId);
            QTRY_COMPARE(ui.window->property("requestedItemId").toString(), QString());
            QCOMPARE(ui.stackDepth(), 2);
            QCOMPARE(ui.rootTab(), tab.toLower());
            ui.settle();
        }
    }

    void aLinkDoesNotDiscardUnsavedPreferences()
    {
        Ui ui(m_home->path());
        RemotePreferences remote(ui);
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openPreferences(ui) != nullptr);
        auto *prefs = ui.controller.userConfiguration();
        prefs->setSubtitleMode(QStringLiteral("Always"));
        QTRY_VERIFY(prefs->dirty());
        QObject *dialog = ui.popup(QStringLiteral("unsavedChangesDialog"));
        QVERIFY(dialog);
        ui.window->setProperty("requestedItemId", kMovieId);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QCOMPARE(ui.stackDepth(), 2);
        QVERIFY(ui.item(QStringLiteral("itemDetailsPage")) == nullptr);
        QVERIFY(
            clickInDialog(ui, QStringLiteral("unsavedChangesDialog"), QStringLiteral("Cancel")));
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QVERIFY(prefs->dirty());
        QVERIFY(ui.item(QStringLiteral("userPreferencesForm")) != nullptr);
        // The same URL can be delivered again after Cancel.
        ui.window->setProperty("requestedItemId", kMovieId);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(
            clickInDialog(ui, QStringLiteral("unsavedChangesDialog"), QStringLiteral("Discard")));
        QTRY_VERIFY(ui.item(QStringLiteral("itemDetailsPage")) != nullptr);
        QTRY_VERIFY(ui.currentDetails()
                    && ui.currentDetails()->property("itemId").toString() == kMovieId);
        QCOMPARE(ui.stackDepth(), 2);
        QVERIFY(!prefs->dirty());
        QVERIFY(remote.posts.isEmpty());
    }

    void lossOfTheSessionClosesTheDetails()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        ui.window->setProperty("requestedItemId", kMovieId);
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("itemDetailsPage")) != nullptr);
        ui.server.denyViews = true;
        ui.controller.reloadLibraries();
        QTRY_COMPARE(ui.controller.state(), ConnectionController::NeedsLogin);
        QTRY_VERIFY(ui.item(QStringLiteral("itemDetailsPage")) == nullptr);
    }

    // The backdrop of a details page is held by a blurred picture from the BlurHash the server sent until the image is ready, and the photos of the cast ask the server only once the cover has come or has failed
    void theBackdropHasABlurredPlaceholderAndTheCastPhotosFollowIt_data()
    {
        QTest::addColumn<int>("imageStatus");
        QTest::newRow("the image comes") << 200;
        QTest::newRow("the image fails") << 404;
    }

    void theBackdropHasABlurredPlaceholderAndTheCastPhotosFollowIt()
    {
        QFETCH(int, imageStatus);
        Ui ui(m_home->path());
        ui.serveMovie();
        QJsonObject movie = QJsonDocument::fromJson(ui.server.itemsById.value(kMovieId)).object();
        const QString tag =
            movie.value(QStringLiteral("BackdropImageTags")).toArray().first().toString();
        // A hash of one component, a single colour
        movie.insert(QStringLiteral("ImageBlurHashes"),
                     QJsonObject{{QStringLiteral("Backdrop"),
                                  QJsonObject{{tag, QStringLiteral("00~~~~")}}}});
        ui.server.itemsById.insert(kMovieId, QJsonDocument(movie).toJson(QJsonDocument::Compact));
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        QVERIFY(ui.openLibraryTile(kMovies));
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = Ui::itemIn(ui.item(QStringLiteral("libraryPage")),
                                       QStringLiteral("mediaCard_") + kMovieId))
                    != nullptr);
        // The cards are drawn: from here the server answers the images of the page as the case says
        ui.server.imageStatus = imageStatus;
        ui.clickCenter(card);
        QTRY_VERIFY(ui.item(QStringLiteral("itemDetailsPage")) != nullptr);
        QQuickItem *backdrop = nullptr;
        QTRY_VERIFY((backdrop = ui.item(QStringLiteral("detailsBackdrop"))) != nullptr);
        QQuickItem *placeholder = nullptr;
        QTRY_VERIFY(([&] {
            for (QQuickItem *candidate : allItems(backdrop)) {
                if (candidate->inherits("QQuickImage")
                    && candidate->property("source").toUrl().toString().startsWith(
                        QStringLiteral("image://blurhash/")))
                    placeholder = candidate;
            }
            return placeholder != nullptr;
        }()));
        // Image.Ready
        QTRY_COMPARE(placeholder->property("status").toInt(), 1);
        // The image decides whether the placeholder stays: it fades out under a backdrop that came and holds the place of one that did not
        if (imageStatus == 200)
            QTRY_VERIFY(placeholder->property("opacity").toReal() < 0.01);
        else
            QVERIFY(placeholder->property("opacity").toReal() > 0.99);
        QTRY_VERIFY(ui.item(QStringLiteral("itemDetailsPage"))->property("coverSettled").toBool());
        // The cast photos are asked for after the cover has come or given up: the first photo of a person is requested after the backdrop
        const QByteArray personPrefix("a1b2c3d4e5f60718293a4b5c6d7e8f0");
        const auto firstRoute = [&](const QByteArray &part) {
            const QList<QByteArray> routes = ui.server.imageRoutes;
            for (qsizetype index = 0; index < routes.size(); ++index) {
                if (routes.at(index).contains(part))
                    return index;
            }
            return qsizetype(-1);
        };
        QTRY_VERIFY(firstRoute(personPrefix) >= 0);
        const qsizetype backdropAt = firstRoute("/Images/Backdrop");
        QVERIFY2(backdropAt >= 0, "the backdrop was never asked for");
        QVERIFY2(backdropAt < firstRoute(personPrefix),
                 "a cast photo was asked for before the cover");
        // An image that the server refuses is reported by QML, which is what the case is about: every card of the page is refused in turn, so the warnings are taken away once the requests have stopped
        int asked = -1;
        QVERIFY(qWaitForScaled(
            [&] {
                QTest::qWait(300);
                const int now = ui.server.imageRequests;
                return std::exchange(asked, now) == now;
            },
            15000));
        QMutexLocker locker(&gWarningsMutex);
        gWarnings.removeIf([](const QString &warning) {
            return warning.contains(QStringLiteral("Error transferring http://127.0.0.1"));
        });
    }

    void aCastCardOpensThePersonPage()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        QVERIFY(ui.openLibraryTile(kMovies));
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = Ui::itemIn(ui.item(QStringLiteral("libraryPage")),
                                       QStringLiteral("mediaCard_") + kMovieId))
                    != nullptr);
        ui.clickCenter(card);
        QTRY_VERIFY(ui.item(QStringLiteral("itemDetailsPage")) != nullptr);
        QTRY_VERIFY(ui.showsText(QStringLiteral("Cast and Crew")));
        QQuickItem *page = ui.item(QStringLiteral("itemDetailsPage"));
        QVERIFY(page);
        // The heading shows with the people, while the row builds its cards asynchronously, a few per frame
        const auto findPerson = [page]() -> QQuickItem * {
            for (QQuickItem *candidate : allItems(page)) {
                const QVariantMap data = candidate->property("modelData").toMap();
                if (data.value(QStringLiteral("name")).toString() == QStringLiteral("Mira Vale"))
                    return candidate;
            }
            return nullptr;
        };
        QQuickItem *person = nullptr;
        QTRY_VERIFY((person = findPerson()) != nullptr);
        QVERIFY(!person->property("modelData")
                     .toMap()
                     .value(QStringLiteral("id"))
                     .toString()
                     .isEmpty());
        const int depth = ui.stackDepth();
        QVERIFY(ui.revealAndClickUntil(page, person, [&] { return ui.stackDepth() == depth + 1; }));
        QQuickItem *personPage = ui.item(QStringLiteral("personPage"));
        QVERIFY(personPage);
        QTRY_COMPARE(personPage->property("personName").toString(), QStringLiteral("Mira Vale"));
        QQuickItem *grid = ui.item(QStringLiteral("personItemsGrid"));
        QVERIFY(grid);
        QTRY_VERIFY(grid->property("count").toInt() > 0);
        // The first tile does not touch the page's left edge
        QVERIFY(grid->property("leftMargin").toReal() >= gridUnitOf(ui) / 4);
        QTRY_VERIFY(firstTileClearOfTheLeftEdge(grid, gridUnitOf(ui)));
        // The page asks the server for the items with the person's id
        QVERIFY(std::any_of(ui.server.itemsRoutes.cbegin(), ui.server.itemsRoutes.cend(),
                            [](const QByteArray &route) {
                                return route.contains("personIds=a1b2c3d4e5f60718293a4b5c6d7e8f01");
                            }));
        // Back returns to the details page
        auto *stack = ui.window->property("pageStack").value<QObject *>();
        QVERIFY(QMetaObject::invokeMethod(stack, "pop", Q_ARG(QVariant, QVariant())));
        QTRY_COMPARE(ui.stackDepth(), depth);
    }

    // An administrator edits the images of a person from the person page, and the details page below reads the item again for the new cast photo
    void aPersonPageEditsTheImagesOfThePerson()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openDetails(ui, kMovieId));
        const QString personId = QStringLiteral("a1b2c3d4e5f60718293a4b5c6d7e8f01");
        QVERIFY(
            QMetaObject::invokeMethod(ui.window, "openPerson", Q_ARG(QVariant, personId),
                                      Q_ARG(QVariant, QStringLiteral("Mira Vale")),
                                      Q_ARG(QVariant, QVariant::fromValue(ui.currentDetails()))));
        QQuickItem *personPage = nullptr;
        QTRY_VERIFY((personPage = ui.item(QStringLiteral("personPage"))) != nullptr);
        QCOMPARE(personPage->property("personId").toString(), personId);
        QObject *edit = personPage->findChild<QObject *>(QStringLiteral("editPersonImagesAction"));
        QVERIFY(edit);
        QTRY_VERIFY(edit->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(edit, "trigger"));
        QQuickItem *editPage = nullptr;
        QTRY_VERIFY((editPage = ui.item(QStringLiteral("editImagesPage"))) != nullptr);
        QCOMPARE(ui.currentDetails(), editPage);
        QCOMPARE(editPage->property("itemId").toString(), personId);
        QCOMPARE(editPage->property("itemName").toString(), QStringLiteral("Mira Vale"));
        const QByteArray personImages = QByteArray("/Items/") + personId.toLatin1() + "/Images";
        QTRY_VERIFY(
            std::any_of(ui.server.itemImageRoutes.cbegin(), ui.server.itemImageRoutes.cend(),
                        [&](const QByteArray &route) { return route.contains(personImages); }));
        const QByteArray detailsQuery = QByteArray("ids=") + kMovieId.toLatin1();
        const auto detailsReads = [&] {
            return std::count_if(
                ui.server.itemsRoutes.cbegin(), ui.server.itemsRoutes.cend(),
                [&](const QByteArray &route) { return route.contains(detailsQuery); });
        };
        const auto readsBefore = detailsReads();
        const QString path = m_home->filePath(QStringLiteral("person.png"));
        QImage image(2, 2, QImage::Format_ARGB32);
        image.fill(Qt::blue);
        QVERIFY(image.save(path));
        QSignalSpy imageUpdated(&ui.controller, &ConnectionController::itemImageUpdated);
        QVERIFY(ui.controller.uploadImage(personId, QStringLiteral("Primary"), -1,
                                          QUrl::fromLocalFile(path)));
        QTRY_COMPARE(imageUpdated.size(), 1);
        QVERIFY(ui.server.imageUploads.constLast().contains(QByteArray(personImages + "/Primary")));
        QTRY_VERIFY(detailsReads() > readsBefore);
        // Another person reuses the person page, and its Edit Images follows the new person
        const QString otherId = QStringLiteral("b2c3d4e5f60718293a4b5c6d7e8f0102");
        QVERIFY(
            QMetaObject::invokeMethod(ui.window, "openPerson", Q_ARG(QVariant, otherId),
                                      Q_ARG(QVariant, QStringLiteral("Ari Stone")),
                                      Q_ARG(QVariant, QVariant::fromValue(ui.currentDetails()))));
        QTRY_COMPARE(ui.currentDetails(), personPage);
        QCOMPARE(personPage->property("personId").toString(), otherId);
        QVERIFY(QMetaObject::invokeMethod(edit, "trigger"));
        QTRY_VERIFY((editPage = ui.item(QStringLiteral("editImagesPage"))) != nullptr
                    && editPage->property("itemId").toString() == otherId);
        QCOMPARE(ui.currentDetails(), editPage);
        QCOMPARE(editPage->property("itemName").toString(), QStringLiteral("Ari Stone"));
    }

    // Edit Images opened for a person offers the Primary image alone, whatever else the server lists for the person: no other type, no card, no way to step through or reorder images
    void theEditImagesPageOfAPersonOffersThePrimaryImageAlone()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openPersonEditImagesPage(ui);
        QVERIFY(page);
        QCOMPARE(stringsOf(page->property("imageTypes")), QStringList{QStringLiteral("Primary")});
        QVERIFY(page->property("single").toBool());
        // The fixture lists backdrops, a logo and a box for every item: the model keeps the one row
        const auto *model =
            qobject_cast<QAbstractItemModel *>(page->property("imageModel").value<QObject *>());
        QVERIFY(model);
        QTRY_COMPARE(model->rowCount(), 1);
        QCOMPARE(ui.itemsStartingWith(QStringLiteral("editImagesGroup_")).size(), 1);
        QVERIFY(ui.item(QStringLiteral("editImagesGroup_Primary")) != nullptr);
        for (const char *type : {"Backdrop", "Logo", "Banner", "Thumb", "Art", "Disc", "Box",
                                 "BoxRear", "Menu", "Screenshot"}) {
            for (const char *prefix : {"editImagesGroup_", "editImageUpload_", "editImageSearch_"})
                QVERIFY2(!ui.item(QString::fromLatin1(prefix) + QLatin1String(type)), type);
        }
        for (const char *name :
             {"editImageCard_Backdrop_0", "editImageCard_Logo", "editImageCard_Box"})
            QVERIFY2(!ui.item(QString::fromLatin1(name)), name);
        // The image and its three buttons
        for (const char *name : {"editImageCard_Primary", "editImageUpload_Primary",
                                 "editImageSearch_Primary", "editImageDelete_Primary"}) {
            QQuickItem *item = ui.item(QString::fromLatin1(name));
            QVERIFY2(item && item->isVisible(), name);
            if (item->inherits("QQuickAbstractButton"))
                QVERIFY2(item->isEnabled(), name);
        }
        // Nothing steps through the images or moves them: whatever of it exists is out of sight
        for (const char *prefix : {"editImagePrevious_", "editImageNext_", "editImageEarlier_",
                                   "editImageLater_", "editImagesPlace_"}) {
            for (QQuickItem *item : ui.itemsStartingWith(QString::fromLatin1(prefix)))
                QVERIFY2(!item->isVisible(), qPrintable(item->objectName()));
        }
    }

    // The one image of a person is shown large, with no card or title around it, and its buttons stand beside it where they fit and under it where they do not
    void theEditImagesPageOfAPersonShowsItsImageLargeBesideItsButtons()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(ui.signIn());
        QQuickItem *page = openPersonEditImagesPage(ui);
        QVERIFY(page);
        QQuickItem *group = ui.item(QStringLiteral("editImagesGroup_Primary"));
        QQuickItem *card = ui.item(QStringLiteral("editImageCard_Primary"));
        QVERIFY(group && card);
        QQuickItem *frame = card->parentItem();
        QVERIFY(frame);
        // No card: no padding, no fill, no border, and no title above the image, as the page names the person
        QCOMPARE(group->property("padding").toReal(), 0.0);
        QCOMPARE(group->property("color").value<QColor>().alpha(), 0);
        QCOMPARE(QQmlProperty(group, QStringLiteral("border.width")).read().toInt(), 0);
        for (QQuickItem *item : allItems(group)) {
            if (item->inherits("QQuickText")
                && item->property("text").toString() == QLatin1String("Primary"))
                QVERIFY2(!item->isVisible(), qPrintable(Ui::describe(item)));
        }
        const QQuickItem *name = ui.item(QStringLiteral("editImagesItemName"));
        QVERIFY(name && name->isVisible());
        QCOMPARE(name->property("text").toString(), QStringLiteral("Mira Vale"));
        // The frame has the shape of a poster, 2 to 3, and the height the page asks for
        const qreal height = page->property("singlePreviewHeight").toReal();
        QVERIFY(qAbs(height - gridUnitOf(ui) * 16) <= 0.5);
        QTRY_VERIFY2(qAbs(frame->height() - height) <= 0.5
                         && qAbs(frame->width() * 3 / 2 - height) <= 1,
                     qPrintable(QStringLiteral("%1 x %2, %3 high wanted")
                                    .arg(frame->width())
                                    .arg(frame->height())
                                    .arg(height)));
        // Wide: the size and the three buttons are to the right of the image and inside its height, each button with its label and the delete button next to the others
        QTRY_VERIFY(group->property("beside").toBool());
        QQuickItem *upload = ui.item(QStringLiteral("editImageUpload_Primary"));
        QQuickItem *search = ui.item(QStringLiteral("editImageSearch_Primary"));
        QQuickItem *remove = ui.item(QStringLiteral("editImageDelete_Primary"));
        QQuickItem *info = ui.item(QStringLiteral("editImageInfo_Primary"));
        QVERIFY(upload && search && remove && info);
        const QRectF pageRect = sceneRect(page);
        const auto placement = [&](bool beside) -> QString {
            const QRectF image = sceneRect(frame);
            for (const QQuickItem *part : {upload, search, remove, info}) {
                const QRectF rect = sceneRect(part);
                if (beside
                    && (rect.left() < image.right() - 0.5 || rect.top() < image.top() - 0.5
                        || rect.bottom() > image.bottom() + 0.5))
                    return QStringLiteral("%1 is not beside the image").arg(part->objectName());
                if (!beside && rect.top() < image.bottom() - 0.5)
                    return QStringLiteral("%1 is not under the image").arg(part->objectName());
                if (rect.right() > pageRect.right() + 0.5)
                    return QStringLiteral("%1 is out of the page").arg(part->objectName());
            }
            if (sceneRect(search).left() < sceneRect(upload).right() - 0.5
                || sceneRect(remove).left() < sceneRect(search).right() - 0.5
                || sceneRect(remove).left() - sceneRect(search).right() > gridUnitOf(ui))
                return QStringLiteral("the buttons are not one row of neighbours");
            return {};
        };
        QTRY_VERIFY2(placement(true).isEmpty(), qPrintable(placement(true)));
        QVERIFY(!group->property("compact").toBool());
        QVERIFY(upload->property("display").toInt() != 0);
        // Narrow: the buttons go under the image, at the least width of the window; they lose their labels together only when the row is too narrow for them
        QVERIFY(ui.opensWindowOfWidth(ui.window->minimumWidth()));
        QTRY_VERIFY(!group->property("beside").toBool());
        QTRY_VERIFY2(placement(false).isEmpty(), qPrintable(placement(false)));
        QCOMPARE(upload->property("display").toInt() == 0, group->property("compact").toBool());
        QCOMPARE(search->property("display").toInt() == 0, group->property("compact").toBool());
        QVERIFY(qAbs(frame->height() - height) <= 0.5);
    }

    // A person with no image says so in the frame, offers Upload and Search Online, and has nothing to delete
    void theEditImagesPageOfAPersonWithNoImageHasNoDeleteButton()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        ui.server.itemImagesBody = QByteArrayLiteral("[]");
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openPersonEditImagesPage(ui, false));
        QQuickItem *none = nullptr;
        QTRY_VERIFY((none = ui.item(QStringLiteral("editImagesNone_Primary"))) != nullptr
                    && none->isVisible());
        QCOMPARE(ui.itemsStartingWith(QStringLiteral("editImagesGroup_")).size(), 1);
        QVERIFY(ui.itemsStartingWith(QStringLiteral("editImageCard_")).isEmpty());
        QVERIFY(ui.itemsStartingWith(QStringLiteral("editImageDelete_")).isEmpty());
        for (const char *name : {"editImageUpload_Primary", "editImageSearch_Primary"}) {
            QQuickItem *button = ui.item(QString::fromLatin1(name));
            QVERIFY2(button && button->isVisible() && button->isEnabled(), name);
        }
        QVERIFY(ui.item(QStringLiteral("editImageInfo_Primary"))
                    ->property("text")
                    .toString()
                    .isEmpty());
    }

    // Search Online opened for a person has no image type to pick, keeps the provider and the languages, and asks before replacing the image in words that name no type
    void theSearchOnlineOfAPersonHasNoTypeBoxAndAsksBeforeReplacingItsImage()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *editPage = openPersonEditImagesPage(ui);
        QVERIFY(editPage);
        QQuickItem *search = ui.item(QStringLiteral("editImageSearch_Primary"));
        QVERIFY(search);
        QVERIFY(QMetaObject::invokeMethod(search, "click"));
        QQuickItem *online = nullptr;
        QTRY_VERIFY((online = ui.item(QStringLiteral("remoteImagesPage"))) != nullptr);
        QTRY_COMPARE(ui.currentDetails(), online);
        QCOMPARE(stringsOf(online->property("imageTypes")), QStringList{QStringLiteral("Primary")});
        QVERIFY(online->property("single").toBool());
        QTRY_VERIFY(!ui.server.remoteImageRoutes.isEmpty());
        QVERIFY(ui.server.remoteImageRoutes.constFirst().contains("type=Primary"));
        QQuickItem *tile = nullptr;
        QTRY_VERIFY((tile = ui.item(QStringLiteral("remoteImage_0"))) != nullptr);
        // Neither the box nor its label shows, and the box has the one choice the page offers
        QQuickItem *typeBox = ui.item(QStringLiteral("remoteImagesTypeBox"));
        QVERIFY(typeBox);
        QVERIFY(!typeBox->isVisible());
        QTRY_COMPARE(typeBox->property("count").toInt(), 1);
        QVERIFY(!ui.showsText(QStringLiteral("Image type:")));
        for (const char *name : {"remoteImagesProviderBox", "remoteImagesAllLanguages"}) {
            QQuickItem *control = ui.item(QString::fromLatin1(name));
            QVERIFY2(control && control->isVisible(), name);
        }
        // The person has an image: the choice asks first, and nothing goes before the answer
        QVERIFY(ui.server.remoteImageDownloads.isEmpty());
        QVERIFY(QMetaObject::invokeMethod(tile, "click"));
        QObject *dialog = nullptr;
        QTRY_VERIFY((dialog = ui.popup(QStringLiteral("replaceImageDialog"))) != nullptr
                    && dialog->property("opened").toBool());
        QVERIFY(ui.showsText(
            QStringLiteral("Replace the current image on the server? It cannot be recovered")));
        QVERIFY(!ui.showsText(QStringLiteral(
            "Replace the current image of this type on the server? It cannot be recovered")));
        QVERIFY(ui.server.remoteImageDownloads.isEmpty());
        QObject *confirm = ui.popup(QStringLiteral("confirmReplaceImage"));
        QVERIFY(confirm);
        QVERIFY(QMetaObject::invokeMethod(confirm, "trigger"));
        QTRY_VERIFY(!ui.server.remoteImageDownloads.isEmpty());
        QVERIFY(ui.server.remoteImageDownloads.constFirst().contains("type=Primary"));
        QTRY_COMPARE(ui.currentDetails(), editPage);
    }

    // The model of the Edit Images page offers the types it is given, in that order, and every type of the item when it is given none
    void theEditImagesModelOffersOnlyTheTypesItIsGiven()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        // The models die with it before the controller, as with a page: a model releases its channel on the controller's client
        QObject owner;
        // The types of the rows of a model made for `wanted`, once it has read the list
        const auto rowTypes = [&](const QStringList &wanted) {
            Kinefin::EditImagesModel *model =
                ui.controller.createEditImages(kMovieId, &owner, wanted);
            if (!model || !qWaitForScaled([model] {
                    return model->status() == Kinefin::EditImagesModel::Ready;
                }))
                return QStringList{QStringLiteral("not ready")};
            QStringList types;
            for (int row = 0; row < model->rowCount(); ++row)
                types << model->data(model->index(row), Kinefin::EditImagesModel::ImageTypeRole)
                             .toString();
            return types;
        };
        // The fixture lists Primary, backdrops, a logo and a box
        QCOMPARE(rowTypes({QStringLiteral("Primary")}), QStringList{QStringLiteral("Primary")});
        QCOMPARE(rowTypes({QStringLiteral("Logo"), QStringLiteral("Primary")}),
                 (QStringList{QStringLiteral("Logo"), QStringLiteral("Primary")}));
        const QStringList all = rowTypes({});
        QVERIFY2(all.size() >= 8, qPrintable(all.join(QLatin1Char(','))));
        QVERIFY(all.contains(QStringLiteral("Backdrop")) && all.contains(QStringLiteral("Box")));
    }

    // The person page shows a card for each show the person only has episodes in, with their count, and that card opens the person's episodes of the show by season
    void aPersonPageGroupsGuestEpisodesIntoOneCardPerShow()
    {
        Ui ui(m_home->path());
        ui.serveShow();
        const QString personId = QStringLiteral("a1b2c3d4e5f60718293a4b5c6d7e8f01");
        const QString futurama = QStringLiteral("d1000000000000000000000000000001");
        const QString hostileShow = QStringLiteral("d2000000000000000000000000000002");
        const QString pilotId = QStringLiteral("e1000000000000000000000000000001");
        const auto episode = [](const QString &id, const QString &name, const QString &seriesId,
                                const QString &seriesName, int season, int number) {
            return QJsonObject{{QStringLiteral("Id"), id},
                               {QStringLiteral("Name"), name},
                               {QStringLiteral("Type"), QStringLiteral("Episode")},
                               {QStringLiteral("SeriesId"), seriesId},
                               {QStringLiteral("SeriesName"), seriesName},
                               {QStringLiteral("ParentIndexNumber"), season},
                               {QStringLiteral("IndexNumber"), number}};
        };
        ui.server.personItems.insert(
            QStringLiteral("Movie,Series"),
            QJsonArray{QJsonObject{{QStringLiteral("Id"), kMovieId},
                                   {QStringLiteral("Name"), QStringLiteral("Cast Film")},
                                   {QStringLiteral("Type"), QStringLiteral("Movie")}}});
        ui.server.personItems.insert(
            QStringLiteral("Episode"),
            QJsonArray{episode(QStringLiteral("e1000000000000000000000000000003"),
                               QStringLiteral("Xmas Story"), futurama, QStringLiteral("Futurama"),
                               2, 8),
                       episode(QStringLiteral("e1000000000000000000000000000002"), kHostileName,
                               futurama, QStringLiteral("Futurama"), 1, 2),
                       episode(pilotId, QStringLiteral("Space Pilot"), futurama,
                               QStringLiteral("Futurama"), 1, 1),
                       episode(kEpisodeId, QStringLiteral("The Silent Sea"), hostileShow,
                               kHostileName, 1, 1)});
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        const int depth = ui.stackDepth();
        QVERIFY(
            QMetaObject::invokeMethod(ui.window, "openPerson", Q_ARG(QVariant, personId),
                                      Q_ARG(QVariant, QStringLiteral("Mira Vale")),
                                      Q_ARG(QVariant, QVariant::fromValue(ui.currentDetails()))));
        QQuickItem *grid = nullptr;
        QTRY_VERIFY((grid = ui.item(QStringLiteral("personItemsGrid"))) != nullptr);
        // The movie and one card for each of the two shows, not one for each episode
        QTRY_COMPARE(grid->property("count").toInt(), 3);
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = Ui::itemIn(grid, QStringLiteral("mediaCard_") + futurama)) != nullptr);
        QCOMPARE(card->property("subtitle").toString(), QStringLiteral("3 episodes"));
        QQuickItem *hostileCard = nullptr;
        QTRY_VERIFY((hostileCard = Ui::itemIn(grid, QStringLiteral("mediaCard_") + hostileShow))
                    != nullptr);
        QCOMPARE(hostileCard->property("subtitle").toString(), QStringLiteral("1 episode"));
        // A guest-series card has no menu, which would act on the whole series; the movie's card keeps its own
        QVERIFY(!card->property("hasMenu").toBool());
        QQuickItem *movieCard = Ui::itemIn(grid, QStringLiteral("mediaCard_") + kMovieId);
        QVERIFY(movieCard && movieCard->property("hasMenu").toBool());
        QCOMPARE(hostileCard->property("name").toString(), kHostileName);
        QVERIFY(!ui.showsText(QStringLiteral("Xmas Story"), false));
        int found = 0;
        QStringList notPlain = ui.notPlainText(kHostileName, &found);
        QVERIFY(found >= 1);
        QVERIFY2(notPlain.isEmpty(), qPrintable(notPlain.join(QLatin1Char('\n'))));
        // The request for the episodes asks for the first page
        const auto episodeRequest = std::find_if(
            ui.server.itemsRoutes.cbegin(), ui.server.itemsRoutes.cend(),
            [](const QByteArray &route) {
                return route.contains("personIds=") && route.contains("includeItemTypes=Episode");
            });
        QVERIFY(episodeRequest != ui.server.itemsRoutes.cend());
        const QUrlQuery query = FakeJellyfin::capturedListingQuery(*episodeRequest);
        QCOMPARE(query.queryItemValue(QStringLiteral("limit")), QStringLiteral("200"));
        QCOMPARE(query.queryItemValue(QStringLiteral("startIndex")).toInt(), 0);

        // The card of a show opens the person's episodes of it, by season
        QCOMPARE(ui.stackDepth(), depth + 1);
        ui.clickCenter(card);
        QTRY_COMPARE(ui.stackDepth(), depth + 2);
        QQuickItem *list = nullptr;
        QTRY_VERIFY((list = ui.item(QStringLiteral("personSeriesEpisodesList"))) != nullptr);
        QTRY_COMPARE(list->property("count").toInt(), 3);
        QTRY_VERIFY(ui.showsText(QStringLiteral("Season 1")));
        QTRY_VERIFY(ui.showsText(QStringLiteral("Season 2")));
        QQuickItem *seasonOne = Ui::itemIn(list, QStringLiteral("personSeason_1"));
        QQuickItem *seasonTwo = Ui::itemIn(list, QStringLiteral("personSeason_2"));
        QVERIFY(seasonOne && seasonTwo);
        QVERIFY(seasonOne->mapToScene(QPointF(0, 0)).y()
                < seasonTwo->mapToScene(QPointF(0, 0)).y());
        QTRY_VERIFY(Ui::itemIn(list, QStringLiteral("episodeRow_") + pilotId) != nullptr);
        QVERIFY(Ui::itemIn(list, QStringLiteral("episodeRow_e1000000000000000000000000000003")));
        QVERIFY(Ui::itemIn(list, QStringLiteral("episodeRow_e1000000000000000000000000000002")));
        // Only this show's episodes
        QVERIFY(!Ui::itemIn(list, QStringLiteral("episodeRow_") + kEpisodeId));
        // Every row keeps the reading width, centred, in a window wider than it: the list resets the x of the delegates it lays out after the first
        QVERIFY(ui.opensWindowOfWidth(int(ui.window->property("readingWidth").toReal()) + 400));
        for (const QString &id : {pilotId, QStringLiteral("e1000000000000000000000000000002"),
                                  QStringLiteral("e1000000000000000000000000000003")}) {
            QQuickItem *row = Ui::itemIn(list, QStringLiteral("episodeRow_") + id);
            QVERIFY(row);
            QStringList problems;
            QTRY_VERIFY_WITH_TIMEOUT((problems = readingProblems(ui, row, list)).isEmpty(), 3000);
        }
        QCOMPARE(ui.currentDetails()->property("title").toString(),
                 QStringLiteral("Futurama \u00b7 Mira Vale"));
        notPlain = ui.notPlainText(kHostileName, &found);
        QVERIFY(found >= 1);
        QVERIFY2(notPlain.isEmpty(), qPrintable(notPlain.join(QLatin1Char('\n'))));
        // Back returns to the person page
        auto *stack = ui.window->property("pageStack").value<QObject *>();
        QVERIFY(QMetaObject::invokeMethod(stack, "pop", Q_ARG(QVariant, QVariant())));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("personPage"));
        // Kirigami gives the keyboard to its column while it takes the page out, and the shell hands it back to the page afterwards: the test moves it only then
        QTRY_VERIFY(ui.columnSettled());
        QTRY_VERIFY(ui.window->activeFocusItem()
                    && ui.currentDetails()->isAncestorOf(ui.window->activeFocusItem()));

        // The keys do the same: Return on the other show's card, then Return on its episode
        int row = -1;
        Kinefin::PersonItemsModel *model = ui.controller.personItems();
        for (int at = 0; at < model->rowCount(); ++at) {
            if (model->data(model->index(at, 0), Kinefin::PersonItemsModel::ItemIdRole).toString()
                == hostileShow)
                row = at;
        }
        QVERIFY(row >= 0);
        grid->forceActiveFocus();
        grid->setProperty("currentIndex", row);
        QTest::keyClick(ui.window, Qt::Key_Return);
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("personSeriesEpisodesPage"));
        QQuickItem *onlyList = nullptr;
        QTRY_VERIFY(
            (onlyList = Ui::itemIn(ui.currentDetails(), QStringLiteral("personSeriesEpisodesList")))
            != nullptr);
        QTRY_COMPARE(onlyList->property("count").toInt(), 1);
        // Kirigami keeps a page it inserts disabled until it slid in: the list takes the keys once it did
        QTRY_VERIFY(onlyList->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Return);
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("itemDetailsPage"));
        QTRY_VERIFY(ui.showsText(QStringLiteral("The Silent Sea")));
    }

    void aSeriesPageListsItsSeasonsAndOpensOne()
    {
        Ui ui(m_home->path());
        ui.serveShow();
        QVERIFY(ui.load());
        ui.window->setProperty("requestedItemId", kSeriesId);
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("itemDetailsPage")) != nullptr);
        QTRY_VERIFY(ui.showsText(QStringLiteral("Seasons")));
        QQuickItem *row = nullptr;
        QTRY_VERIFY((row = ui.item(QStringLiteral("seasonsRow"))) != nullptr);
        QTRY_COMPARE(row->property("count").toInt(), 3);
        // The delegates follow the count by a moment
        QTRY_VERIFY(Ui::itemIn(ui.currentDetails(), QStringLiteral("mediaCard_") + kSeasonId)
                    != nullptr);
        // Return on the second season opens it
        row->forceActiveFocus();
        row->setProperty("currentIndex", 1);
        // A card outside the visible part is built asynchronously: the row adopts it as current a moment later
        QTRY_VERIFY([&] {
            const QObject *current = row->property("currentItem").value<QObject *>();
            return current && current->property("itemId").toString() == kSeasonId;
        }());
        const int depth = ui.stackDepth();
        QTest::keyClick(ui.window, Qt::Key_Return);
        QTRY_COMPARE(ui.stackDepth(), depth + 1);
        QTRY_VERIFY(ui.showsText(QStringLiteral("Episodes")));
        QTRY_VERIFY(Ui::itemIn(ui.currentDetails(), QStringLiteral("episodeRow_") + kEpisodeId)
                    != nullptr);
        // Back to the series
        auto *stack = ui.window->property("pageStack").value<QObject *>();
        QVERIFY(QMetaObject::invokeMethod(stack, "pop", Q_ARG(QVariant, QVariant())));
        QTRY_COMPARE(ui.stackDepth(), depth);
    }

    void nextUpOpensItsEpisode()
    {
        Ui ui(m_home->path());
        ui.serveShow();
        QVERIFY(ui.load());
        ui.window->setProperty("requestedItemId", kSeriesId);
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.showsText(QStringLiteral("Next Up")));
        QQuickItem *page = nullptr;
        QTRY_VERIFY((page = ui.item(QStringLiteral("itemDetailsPage"))) != nullptr);
        QQuickItem *entry = nullptr;
        QTRY_VERIFY((entry = Ui::itemIn(
                         page, QStringLiteral("episodeRow_c2c3d4e5f6a7b8c9d0e1f2a3b4c5d6e7")))
                    != nullptr);
        const int depth = ui.stackDepth();
        QVERIFY(ui.revealAndClickUntil(page, entry, [&] { return ui.stackDepth() == depth + 1; }));
        QTRY_VERIFY(ui.showsText(QStringLiteral("Weightless")));
    }

    // A series has no stream of its own: Continue plays the server's Next Up episode, Play from Beginning the first one, each alone
    void aSeriesPageContinuesWithItsNextUpAndRestartsFromItsFirstEpisode()
    {
        QuickPlayStub stub;
        Ui ui(m_home->path());
        ui.serveShow();
        QVERIFY(ui.load());
        QObject *root = ui.engine.rootObjects().constFirst();
        QVERIFY(root->setProperty("player", QVariant::fromValue<QObject *>(&stub)));
        ui.window->setProperty("requestedItemId", kSeriesId);
        QVERIFY(ui.signIn());
        QQuickItem *page = nullptr;
        QTRY_VERIFY((page = ui.item(QStringLiteral("itemDetailsPage"))) != nullptr);
        QObject *play = page->findChild<QObject *>(QStringLiteral("playAction"));
        QObject *restart = page->findChild<QObject *>(QStringLiteral("playFromBeginningAction"));
        QVERIFY(play);
        QVERIFY(restart);
        QTRY_COMPARE(play->property("text").toString(), QStringLiteral("Continue"));
        QTRY_VERIFY(play->property("visible").toBool());
        // A screen reader hears which episode each button plays
        QTRY_VERIFY(
            page->property("playDescription").toString().contains(QStringLiteral("Weightless")));
        QVERIFY(page->property("startDescription")
                    .toString()
                    .contains(QStringLiteral("The Silent Sea")));
        QTRY_VERIFY(restart->property("visible").toBool());
        QTRY_VERIFY(play->property("enabled").toBool());
        QTRY_VERIFY(Ui::itemIn(page, QStringLiteral("detailsPlay")) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(play, "trigger"));
        QTRY_COMPARE(stub.streamCalls.size(), 1);
        QCOMPARE(stub.streamCalls.constLast().id,
                 QStringLiteral("c2c3d4e5f6a7b8c9d0e1f2a3b4c5d6e7"));
        QCOMPARE(stub.streamCalls.constLast().resumeTicks, qint64(0));
        QVERIFY(QMetaObject::invokeMethod(restart, "trigger"));
        QTRY_COMPARE(stub.streamCalls.size(), 2);
        QCOMPARE(stub.streamCalls.constLast().id,
                 QStringLiteral("b1b2c3d4e5f64788990a1b2c3d4e5f60"));
        QCOMPARE(stub.streamCalls.constLast().resumeTicks, qint64(0));
        // The episodes are played alone: no version goes with them
        QVERIFY(stub.streamCalls.constFirst().sourceId.isEmpty());
        QVERIFY(stub.streamCalls.constLast().sourceId.isEmpty());
    }

    // An episode the server only knows of (missing, or unaired when it premieres later) is a row with its mark that does not open: there is no page of it to play from
    void aMissingEpisodeRowIsMarkedAndDoesNotOpen()
    {
        Ui ui(m_home->path());
        ui.serveShow();
        const QJsonObject real = QJsonDocument::fromJson(fixture(QStringLiteral("episodes_page")))
                                     .object()
                                     .value(QStringLiteral("Items"))
                                     .toArray()
                                     .first()
                                     .toObject();
        const QString missingId = QStringLiteral("d1d2d3d4d5d64788990a1b2c3d4e5f61");
        const QString unairedId = QStringLiteral("d1d2d3d4d5d64788990a1b2c3d4e5f62");
        const auto virtualCopy = [&real](const QString &id, int number, int days) {
            QJsonObject episode = real;
            episode.insert(QStringLiteral("Id"), id);
            episode.insert(QStringLiteral("Name"), QStringLiteral("Not here %1").arg(number));
            episode.insert(QStringLiteral("IndexNumber"), number);
            episode.insert(QStringLiteral("LocationType"), QStringLiteral("Virtual"));
            episode.insert(
                QStringLiteral("PremiereDate"),
                QDateTime::currentDateTimeUtc().addDays(days).toString(Qt::ISODateWithMs));
            return episode;
        };
        ui.server.listingRawBody.insert(QStringLiteral("Episodes"),
                                        envelope(QJsonArray{real, virtualCopy(missingId, 98, -30),
                                                            virtualCopy(unairedId, 99, 30)}));
        QVERIFY(ui.load());
        ui.window->setProperty("requestedItemId", kSeasonId);
        QVERIFY(ui.signIn());
        QQuickItem *realRow = nullptr;
        QQuickItem *missingRow = nullptr;
        QQuickItem *unairedRow = nullptr;
        QTRY_VERIFY(
            (realRow = Ui::itemIn(ui.currentDetails(), QStringLiteral("episodeRow_") + kEpisodeId))
            != nullptr);
        QTRY_VERIFY((missingRow =
                         Ui::itemIn(ui.currentDetails(), QStringLiteral("episodeRow_") + missingId))
                    != nullptr);
        QTRY_VERIFY((unairedRow =
                         Ui::itemIn(ui.currentDetails(), QStringLiteral("episodeRow_") + unairedId))
                    != nullptr);
        QVERIFY(realRow->isEnabled());
        QCOMPARE(realRow->property("availabilityText").toString(), QString());
        QVERIFY(!missingRow->isEnabled());
        QCOMPARE(missingRow->property("availabilityText").toString(), QStringLiteral("Missing"));
        QVERIFY(!unairedRow->isEnabled());
        QCOMPARE(unairedRow->property("availabilityText").toString(), QStringLiteral("Unaired"));
        // The mark is part of what a screen reader says
        QVERIFY(
            missingRow->property("description").toString().startsWith(QStringLiteral("Missing")));
        QQuickItem *badge = Ui::itemIn(missingRow, QStringLiteral("episodeAvailability"));
        QVERIFY(badge && badge->isVisible());
        QVERIFY(!Ui::itemIn(realRow, QStringLiteral("episodeAvailability"))->isVisible());
        // A click on them opens nothing
        const int depth = ui.stackDepth();
        ui.revealAndClick(ui.currentDetails(), missingRow);
        ui.revealAndClick(ui.currentDetails(), unairedRow);
        QTest::qWait(300);
        QCOMPARE(ui.stackDepth(), depth);
        // The real one still opens
        QVERIFY(ui.revealAndClickUntil(ui.currentDetails(), realRow,
                                       [&] { return ui.stackDepth() == depth + 1; }));
    }

    // The season list asks the server for the real episodes only, and drops that when the user's DisplayMissingEpisodes is on
    void theDisplayOptionLetsMissingEpisodesIntoTheList()
    {
        for (const bool display : {false, true}) {
            Ui ui(m_home->path());
            ui.serveShow();
            QJsonObject configuration = preferencesConfiguration();
            configuration.insert(QStringLiteral("DisplayMissingEpisodes"), display);
            ui.server.usersMeRawBody = preferencesUser(configuration);
            QVERIFY(ui.load());
            QVERIFY(ui.signIn());
            // The configuration is read at sign-in: the list reads it from the session
            QTRY_VERIFY(ui.controller.userConfiguration()->loaded());
            QVERIFY(QMetaObject::invokeMethod(ui.window, "openItem", Q_ARG(QVariant, kSeasonId),
                                              Q_ARG(QVariant, QVariant())));
            QTRY_VERIFY(Ui::itemIn(ui.currentDetails(), QStringLiteral("episodeRow_") + kEpisodeId)
                        != nullptr);
            const QList<QByteArray> routes =
                ui.server.listingRoutes.value(QStringLiteral("Episodes"));
            QVERIFY(!routes.isEmpty());
            QCOMPARE(FakeJellyfin::capturedListingQuery(routes.constFirst())
                         .hasQueryItem(QStringLiteral("isMissing")),
                     !display);
        }
    }

    // An upcoming episode has no file: its card has no menu and opens its series
    void anUpcomingEpisodeCardOpensItsSeries()
    {
        Ui ui(m_home->path());
        ui.serveShow();
        QJsonObject upcoming = fixtureObject(QStringLiteral("episode_item"));
        upcoming.insert(QStringLiteral("LocationType"), QStringLiteral("Virtual"));
        upcoming.insert(QStringLiteral("SeriesId"), kSeriesId);
        ui.server.listingRawBody.insert(QStringLiteral("Upcoming"), envelope(QJsonArray{upcoming}));
        QVERIFY(ui.load());
        setSubtabSetting(ui, QStringLiteral("tv.upcoming"), true);
        QVERIFY(buildState(ui, QStringLiteral("tvTab")));
        QTRY_VERIFY(subtabButton(ui, QStringLiteral("upcoming")) != nullptr);
        settleToolbar(ui);
        QVERIFY(selectSubtab(ui, QStringLiteral("upcoming")));
        QQuickItem *grid = nullptr;
        QTRY_VERIFY((grid = ui.item(QStringLiteral("upcomingGrid"))) != nullptr);
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = Ui::itemIn(grid, QStringLiteral("mediaCard_")
                                                 + upcoming.value(QStringLiteral("Id")).toString()))
                    != nullptr);
        QVERIFY(!card->property("hasMenu").toBool());
        const int depth = ui.stackDepth();
        // Return on the current card opens the series too
        grid->forceActiveFocus();
        QTest::keyClick(ui.window, Qt::Key_Return);
        QTRY_COMPARE(ui.stackDepth(), depth + 1);
        QTRY_COMPARE(ui.currentDetails()->property("itemId").toString(), kSeriesId);
        auto *stack = ui.window->property("pageStack").value<QObject *>();
        QVERIFY(QMetaObject::invokeMethod(stack, "pop", Q_ARG(QVariant, QVariant())));
        QTRY_COMPARE(ui.stackDepth(), depth);
        // So does a click
        QVERIFY(ui.revealAndClickUntil(grid, card, [&] { return ui.stackDepth() == depth + 1; }));
        QTRY_COMPARE(ui.currentDetails()->property("itemId").toString(), kSeriesId);
    }

    // Nothing watched: the Next Up episode is the first one, so there is only Play
    void aSeriesNothingWatchedOffersOnlyPlay()
    {
        QuickPlayStub stub;
        Ui ui(m_home->path());
        ui.serveShow();
        const QJsonArray episodes =
            QJsonDocument::fromJson(fixture(QStringLiteral("episodes_page")))
                .object()
                .value(QStringLiteral("Items"))
                .toArray();
        ui.server.listingRawBody.insert(
            QStringLiteral("NextUp"),
            QJsonDocument(QJsonObject{{QStringLiteral("Items"), QJsonArray{episodes.first()}},
                                      {QStringLiteral("TotalRecordCount"), 1}})
                .toJson(QJsonDocument::Compact));
        QVERIFY(ui.load());
        QObject *root = ui.engine.rootObjects().constFirst();
        QVERIFY(root->setProperty("player", QVariant::fromValue<QObject *>(&stub)));
        ui.window->setProperty("requestedItemId", kSeriesId);
        QVERIFY(ui.signIn());
        QQuickItem *page = nullptr;
        QTRY_VERIFY((page = ui.item(QStringLiteral("itemDetailsPage"))) != nullptr);
        QObject *play = page->findChild<QObject *>(QStringLiteral("playAction"));
        QObject *restart = page->findChild<QObject *>(QStringLiteral("playFromBeginningAction"));
        QVERIFY(play);
        QVERIFY(restart);
        QTRY_VERIFY(play->property("visible").toBool());
        QTRY_VERIFY(play->property("enabled").toBool());
        QCOMPARE(play->property("text").toString(), QStringLiteral("Play"));
        QVERIFY(!restart->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(play, "trigger"));
        QTRY_COMPARE(stub.streamCalls.size(), 1);
        QCOMPARE(stub.streamCalls.constLast().id,
                 QStringLiteral("b1b2c3d4e5f64788990a1b2c3d4e5f60"));
    }

    // A season goes on with its first unplayed episode, at the saved position
    void aSeasonPageContinuesWithItsFirstUnplayedEpisode()
    {
        QuickPlayStub stub;
        Ui ui(m_home->path());
        ui.serveShow();
        const auto episode = [](int number, qint64 position) {
            return QJsonObject{
                {QStringLiteral("Id"), QStringLiteral("%1").arg(number, 32, 16, QLatin1Char('d'))},
                {QStringLiteral("Name"), QStringLiteral("Episode %1").arg(number)},
                {QStringLiteral("Type"), QStringLiteral("Episode")},
                {QStringLiteral("SeriesId"), kSeriesId},
                {QStringLiteral("ParentIndexNumber"), 1},
                {QStringLiteral("IndexNumber"), number},
                {QStringLiteral("UserData"),
                 QJsonObject{{QStringLiteral("Played"), false},
                             {QStringLiteral("PlaybackPositionTicks"), position}}}};
        };
        ui.server.itemsResponder = [&](const QByteArray &route) {
            if (!route.contains("includeItemTypes=Episode"))
                return std::pair<int, QByteArray>{};
            const QJsonArray items = route.contains("filters=IsUnplayed")
                                         ? QJsonArray{episode(3, 9'000'000'000)}
                                         : QJsonArray{episode(1, 0)};
            return std::pair<int, QByteArray>{
                200, QJsonDocument(QJsonObject{{QStringLiteral("Items"), items},
                                               {QStringLiteral("TotalRecordCount"), 1}})
                         .toJson(QJsonDocument::Compact)};
        };
        // The first episode of the season is the first of its list, which is the fake's own listing here
        ui.server.listingRawBody.insert(
            QStringLiteral("Episodes"),
            QJsonDocument(QJsonObject{{QStringLiteral("Items"), QJsonArray{episode(1, 0)}},
                                      {QStringLiteral("TotalRecordCount"), 1}})
                .toJson(QJsonDocument::Compact));
        QVERIFY(ui.load());
        QObject *root = ui.engine.rootObjects().constFirst();
        QVERIFY(root->setProperty("player", QVariant::fromValue<QObject *>(&stub)));
        ui.window->setProperty("requestedItemId", kSeasonId);
        QVERIFY(ui.signIn());
        QQuickItem *page = nullptr;
        QTRY_VERIFY((page = ui.item(QStringLiteral("itemDetailsPage"))) != nullptr);
        QObject *play = page->findChild<QObject *>(QStringLiteral("playAction"));
        QObject *restart = page->findChild<QObject *>(QStringLiteral("playFromBeginningAction"));
        QVERIFY(play);
        QVERIFY(restart);
        // The episode to go on with is in progress: Resume, at its saved position
        QTRY_COMPARE(play->property("text").toString(), QStringLiteral("Resume"));
        QTRY_VERIFY(play->property("enabled").toBool());
        QTRY_VERIFY(restart->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(play, "trigger"));
        QTRY_COMPARE(stub.streamCalls.size(), 1);
        QCOMPARE(stub.streamCalls.constLast().id,
                 QStringLiteral("%1").arg(3, 32, 16, QLatin1Char('d')));
        QCOMPARE(stub.streamCalls.constLast().resumeTicks, qint64(9'000'000'000));
        QVERIFY(QMetaObject::invokeMethod(restart, "trigger"));
        QTRY_COMPARE(stub.streamCalls.size(), 2);
        QCOMPARE(stub.streamCalls.constLast().id,
                 QStringLiteral("%1").arg(1, 32, 16, QLatin1Char('d')));
        QCOMPARE(stub.streamCalls.constLast().resumeTicks, qint64(0));
    }

    void aLongSeasonPagesOnlyWhileScrolling()
    {
        Ui ui(m_home->path());
        ui.serveShow();
        ui.server.generatedEpisodeTotal = 120;
        QVERIFY(ui.load());
        ui.window->setProperty("requestedItemId", kSeasonId);
        QVERIFY(ui.signIn());
        QQuickItem *list = nullptr;
        QTRY_VERIFY((list = ui.item(QStringLiteral("episodesList"))) != nullptr);
        QTRY_COMPARE(list->property("count").toInt(), 120);
        QTest::qWait(300);
        // Only the first page until the user scrolls
        QCOMPARE(ui.server.listingRoutes.value(QStringLiteral("Episodes")).size(), 1);
        QVERIFY(QMetaObject::invokeMethod(list, "positionViewAtEnd"));
        QTRY_VERIFY(ui.server.listingRoutes.value(QStringLiteral("Episodes"))
                        .constLast()
                        .contains("startIndex=100"));
    }

    void aSeasonOpensWithoutAnEpisodeLit()
    {
        Ui ui(m_home->path());
        ui.serveShow();
        ui.server.generatedEpisodeTotal = 12;
        QVERIFY(ui.load());
        ui.window->setProperty("requestedItemId", kSeasonId);
        QVERIFY(ui.signIn());
        QQuickItem *list = nullptr;
        QTRY_VERIFY((list = ui.item(QStringLiteral("episodesList"))) != nullptr);
        QTRY_VERIFY(list->property("count").toInt() > 1);
        QQuickItem *row = nullptr;
        QTRY_VERIFY([&] {
            return QMetaObject::invokeMethod(list, "itemAtIndex", Q_RETURN_ARG(QQuickItem *, row),
                                             Q_ARG(int, 0))
                   && row;
        }());
        // The list may take the focus, but no row is current until the user moves into it
        list->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(list->hasActiveFocus());
        QCOMPARE(list->property("currentIndex").toInt(), -1);
        QVERIFY(row);
        // cppcheck-suppress nullPointer ; QVERIFY returns on failure, which cppcheck's Qt library models as an expression with no return
        QVERIFY(!row->property("highlighted").toBool());
        Kinefin::RemoteInputServer input(QString(), QStringLiteral("test"));
        input.setWindow(ui.window);
        QVERIFY(input.dispatchKeycode(QStringLiteral("down")));
        QTRY_COMPARE(list->property("currentIndex").toInt(), 0);
    }

    void aSeasonKeepsItsEpisodesInTheReadingWidth()
    {
        Ui ui(m_home->path());
        ui.serveShow();
        // Several rows: the list resets the x of the delegates it lays out after the first
        ui.server.generatedEpisodeTotal = 5;
        QVERIFY(ui.load());
        ui.window->setProperty("requestedItemId", kSeasonId);
        QVERIFY(ui.signIn());
        QQuickItem *list = nullptr;
        QTRY_VERIFY((list = ui.item(QStringLiteral("episodesList"))) != nullptr);
        // Wider than the reading width plus the margins, so the cap is what sets the row's width
        QVERIFY(ui.opensWindowOfWidth(int(ui.window->property("readingWidth").toReal()) + 400));
        const auto episodeRows = [list] {
            QList<QQuickItem *> rows;
            for (QQuickItem *item : allItems(list)) {
                if (item->objectName().startsWith(QStringLiteral("episodeRow_"))
                    && item->isVisible())
                    rows << item;
            }
            return rows;
        };
        QTRY_VERIFY(episodeRows().size() >= 2);
        for (QQuickItem *each : episodeRows()) {
            QStringList problems;
            QTRY_VERIFY_WITH_TIMEOUT((problems = readingProblems(ui, each, list)).isEmpty(), 3000);
            QVERIFY2(problems.isEmpty(), qPrintable(each->objectName() + QLatin1String(": ")
                                                    + problems.join(QStringLiteral("; "))));
        }
    }

    void aCollectionPageListsItsItems()
    {
        Ui ui(m_home->path());
        ui.serveShow();
        QVERIFY(ui.load());
        ui.window->setProperty("requestedItemId", kBoxSetId);
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.showsText(QStringLiteral("In This Collection")));
        QQuickItem *row = nullptr;
        QTRY_VERIFY((row = ui.item(QStringLiteral("collectionRow"))) != nullptr);
        QTRY_COMPARE(row->property("count").toInt(), 3);
        // The delegates follow the count by a moment
        QTRY_VERIFY(Ui::itemIn(ui.currentDetails(), QStringLiteral("mediaCard_") + kMovieId)
                    != nullptr);
    }

    // The card menu of a collection's own row takes the item out after a confirmation, with the collection permission only, and the page reads the collection again
    void aCollectionPageRemovesAnItemWithThePermission()
    {
        for (const bool permitted : {false, true}) {
            Ui ui(m_home->path());
            ui.serveShow();
            ui.server.canManageCollections = permitted;
            QVERIFY(ui.load());
            ui.window->setProperty("requestedItemId", kBoxSetId);
            QVERIFY(ui.signIn());
            QQuickItem *card = nullptr;
            QTRY_VERIFY(
                (card = Ui::itemIn(ui.currentDetails(), QStringLiteral("mediaCard_") + kMovieId))
                != nullptr);
            QCOMPARE(card->property("collectionId").toString(), kBoxSetId);
            QVERIFY(QMetaObject::invokeMethod(card, "openMenu", Q_ARG(QVariant, 0),
                                              Q_ARG(QVariant, 0), Q_ARG(QVariant, QVariant())));
            QObject *menu = ui.popup(QStringLiteral("cardMenu"));
            QTRY_VERIFY(menu && menu->property("opened").toBool());
            QObject *remove = ui.popup(QStringLiteral("cardMenuRemoveFromCollection"));
            QVERIFY(remove);
            QCOMPARE(remove->property("visible").toBool(), permitted);
            if (!permitted) {
                QMetaObject::invokeMethod(menu, "close");
                QVERIFY(ui.server.collectionRemoves.isEmpty());
                continue;
            }
            const qsizetype reads = ui.server.listingRoutes.value(QStringLiteral("Items")).size();
            QVERIFY(QMetaObject::invokeMethod(remove, "click"));
            QObject *dialog = ui.popup(QStringLiteral("removeFromCollectionDialog"));
            QTRY_VERIFY(dialog && dialog->property("opened").toBool());
            QVERIFY(ui.server.collectionRemoves.isEmpty());
            QObject *confirm =
                dialog->findChild<QObject *>(QStringLiteral("removeFromCollectionConfirm"));
            QVERIFY(confirm);
            QVERIFY(QMetaObject::invokeMethod(confirm, "trigger"));
            QTRY_COMPARE(ui.server.collectionRemoves.size(), 1);
            const QUrl route(QString::fromLatin1(ui.server.collectionRemoves.constFirst()));
            QVERIFY(route.path().endsWith(
                QString(QStringLiteral("/Collections/") + kBoxSetId + QStringLiteral("/Items"))));
            QCOMPARE(QUrlQuery(route).queryItemValue(QStringLiteral("ids")), kMovieId);
            QTRY_VERIFY(ui.server.listingRoutes.value(QStringLiteral("Items")).size() > reads);
            QTRY_VERIFY(ui.showsText(QStringLiteral("Removed from the collection"), false));
        }
    }

    void episodeTextIsPlainText()
    {
        Ui ui(m_home->path());
        ui.serveShow();
        const QString hostile =
            QStringLiteral("<b>bold</b><img src=\"http://evil.invalid/x.png\">");
        const QJsonObject episode{
            {QStringLiteral("Id"), kEpisodeId},
            {QStringLiteral("Type"), QStringLiteral("Episode")},
            {QStringLiteral("Name"), QString(hostile + QStringLiteral(" title"))},
            {QStringLiteral("Overview"), QString(hostile + QStringLiteral(" synopsis"))},
            {QStringLiteral("SeriesId"), kSeriesId},
            {QStringLiteral("ParentIndexNumber"), 2},
            {QStringLiteral("IndexNumber"), 5}};
        ui.server.listingRawBody.insert(QStringLiteral("Episodes"), envelope(QJsonArray{episode}));
        QVERIFY(ui.load());
        ui.window->setProperty("requestedItemId", kSeasonId);
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("episodesList")) != nullptr);
        for (const QString &part : {QStringLiteral(" title"), QStringLiteral(" synopsis")}) {
            QTRY_VERIFY2(!ui.itemsWithText(QString(hostile + part), false).isEmpty(),
                         qPrintable(part));
            for (QQuickItem *label : ui.itemsWithText(QString(hostile + part), false)) {
                QVERIFY(label->property("textFormat").isValid());
                QCOMPARE(label->property("textFormat").toInt(), int(Qt::PlainText));
            }
        }
        QVERIFY(gWarnings.filter(QStringLiteral("evil.invalid")).isEmpty());
    }

    void aFailedEpisodesListOffersRetry()
    {
        Ui ui(m_home->path());
        ui.serveShow();
        ui.server.listingStatus.insert(QStringLiteral("Episodes"), 500);
        QVERIFY(ui.load());
        ui.window->setProperty("requestedItemId", kSeasonId);
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.showsText(QStringLiteral("Could not load the episodes"), false));
        ui.server.listingStatus.clear();
        auto *children = ui.currentDetails()->property("childModel").value<QObject *>();
        QVERIFY(children);
        auto *episodes = children->property("episodes").value<QObject *>();
        QVERIFY(episodes);
        QVERIFY(QMetaObject::invokeMethod(episodes, "retry"));
        QTRY_VERIFY(!ui.showsText(QStringLiteral("Could not load the episodes"), false));
        QTRY_VERIFY(Ui::itemIn(ui.currentDetails(), QStringLiteral("episodeRow_") + kEpisodeId)
                    != nullptr);
    }

    void theMetaLineIsVisibleOnAnEpisodePage()
    {
        Ui ui(m_home->path());
        ui.serveShow();
        QVERIFY(ui.load());
        ui.window->setProperty("requestedItemId", kEpisodeId);
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("itemDetailsPage")) != nullptr);
        // The series link and the metadata are shown, not only present
        QTRY_VERIFY(ui.showsText(QStringLiteral("Abyss Station")));
        QTRY_VERIFY(ui.showsText(QStringLiteral("28 min"), false));
        QTRY_VERIFY(ui.showsText(QStringLiteral("S2:E6"), false));
    }

    // The series reads at least as large as what it holds: over an episode, whose name is the largest, a step above the text and bold; over a season, as large as the season's name
    void theSeriesNameIsAsLargeAsTheSeasonAndBold_data()
    {
        QTest::addColumn<QString>("itemId");
        QTest::addColumn<bool>("episode");
        QTest::newRow("an episode") << kEpisodeId << true;
        QTest::newRow("a season") << kSeasonId << false;
    }

    void theSeriesNameIsAsLargeAsTheSeasonAndBold()
    {
        QFETCH(QString, itemId);
        QFETCH(bool, episode);
        Ui ui(m_home->path());
        ui.serveShow();
        QVERIFY(ui.load());
        ui.window->setProperty("requestedItemId", itemId);
        QVERIFY(ui.signIn());
        QQuickItem *series = nullptr;
        QTRY_VERIFY((series = Ui::itemIn(ui.currentDetails(), QStringLiteral("seriesLink")))
                    != nullptr);
        QTRY_VERIFY(series->isVisible());
        QQuickItem *title = Ui::itemIn(ui.currentDetails(), QStringLiteral("detailsTitle"));
        QVERIFY(title);
        const QFont seriesFont = series->property("font").value<QFont>();
        const QFont titleFont = title->property("font").value<QFont>();
        const qreal bodyPoints = QFontDatabase::systemFont(QFontDatabase::GeneralFont).pointSizeF();
        QVERIFY2(seriesFont.weight() >= QFont::DemiBold,
                 qPrintable(QString::number(int(seriesFont.weight()))));
        if (episode) {
            // Larger than the text and smaller than the episode's name
            QVERIFY2(seriesFont.pointSizeF() > bodyPoints * 1.05,
                     qPrintable(QString::number(seriesFont.pointSizeF())));
            QVERIFY(seriesFont.pointSizeF() < titleFont.pointSizeF());
            // The season follows it in the same size, with a mark between the two, as the path reads
            QQuickItem *season = Ui::itemIn(ui.currentDetails(), QStringLiteral("seasonLink"));
            QQuickItem *separator =
                Ui::itemIn(ui.currentDetails(), QStringLiteral("contextSeparator"));
            QVERIFY(season && separator);
            QTRY_VERIFY(season->isVisible() && separator->isVisible());
            QCOMPARE(season->property("font").value<QFont>().pointSizeF(), seriesFont.pointSizeF());
            QVERIFY(sceneRect(series).right() <= sceneRect(separator).left() + 1);
            QVERIFY(sceneRect(separator).right() <= sceneRect(season).left() + 1);
        } else {
            QVERIFY2(seriesFont.pointSizeF() >= titleFont.pointSizeF() - 0.01,
                     qPrintable(QStringLiteral("%1 against %2")
                                    .arg(seriesFont.pointSizeF())
                                    .arg(titleFont.pointSizeF())));
        }
    }

    void aSeriesLinkOpensTheSeriesWhenItIsNotBelow()
    {
        Ui ui(m_home->path());
        ui.serveShow();
        QVERIFY(ui.load());
        // A deep link straight to an episode: the series is not in the stack
        ui.window->setProperty("requestedItemId", kEpisodeId);
        QVERIFY(ui.signIn());
        QQuickItem *link = nullptr;
        QTRY_VERIFY((link = Ui::itemIn(ui.currentDetails(), QStringLiteral("seriesLink")))
                    != nullptr);
        QTRY_VERIFY(link->isVisible());
        const int depth = ui.stackDepth();
        QVERIFY(ui.revealAndClickUntil(ui.currentDetails(), link,
                                       [&] { return ui.stackDepth() == depth + 1; }));
        QTRY_COMPARE(ui.currentDetails()->property("itemId").toString(), kSeriesId);
    }

    void theSeriesLinkGoesBackUpTheStack()
    {
        Ui ui(m_home->path());
        ui.serveShow();
        QVERIFY(ui.load());
        ui.window->setProperty("requestedItemId", kSeriesId);
        QVERIFY(ui.signIn());
        QQuickItem *row = nullptr;
        QTRY_VERIFY((row = ui.item(QStringLiteral("seasonsRow"))) != nullptr);
        QTRY_COMPARE(row->property("count").toInt(), 3);
        QTRY_VERIFY(listBuilt(row));
        const int seriesDepth = ui.stackDepth();
        // The page the link opened hands the keys out once it settles, which can come after this focus under load: the key goes again until the season opens (the push is synchronous, so never twice)
        QVERIFY(qWaitForScaled(
            [&] {
                if (ui.stackDepth() > seriesDepth)
                    return true;
                row->forceActiveFocus();
                row->setProperty("currentIndex", 1);
                QTest::keyClick(ui.window, Qt::Key_Return);
                return ui.stackDepth() > seriesDepth;
            },
            5000));
        QCOMPARE(ui.stackDepth(), seriesDepth + 1);
        QQuickItem *episodeRow = nullptr;
        QTRY_VERIFY((episodeRow = Ui::itemIn(ui.currentDetails(),
                                             QStringLiteral("episodeRow_") + kEpisodeId))
                    != nullptr);
        QQuickItem *seasonList = ui.currentDetails();
        QVERIFY(ui.revealAndClickUntil(seasonList, episodeRow,
                                       [&] { return ui.stackDepth() == seriesDepth + 2; }));
        QQuickItem *link = nullptr;
        QTRY_VERIFY((link = Ui::itemIn(ui.currentDetails(), QStringLiteral("seriesLink")))
                    != nullptr);
        QTRY_VERIFY(link->isVisible());
        // The series page is already in the stack: the click goes back to it instead of pushing another
        QVERIFY(ui.revealAndClickUntil(ui.currentDetails(), link,
                                       [&] { return ui.stackDepth() == seriesDepth; }));
        QCOMPARE(ui.currentDetails()->property("itemId").toString(), kSeriesId);
    }

    void aSocketGapReadsTheDetailsPageAgainButNotWhileSomethingPlays()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("details")));
        QQuickItem *page = ui.item(QStringLiteral("itemDetailsPage"));
        QVERIFY(page);
        const auto detailRequests = [&ui] {
            return std::count_if(
                ui.server.itemsRoutes.cbegin(), ui.server.itemsRoutes.cend(),
                [](const QByteArray &route) { return route.contains("Chapters"); });
        };
        QTest::qWait(300);
        const auto before = detailRequests();
        // The socket is back after a long gap: the page in front reads what it shows again
        QMetaObject::invokeMethod(&ui.controller, "serverEventsMissed");
        QTRY_VERIFY(detailRequests() > before);

        // While something plays the end of the playback does it
        const auto afterGap = detailRequests();
        ui.window->setProperty("playbackMode", QStringLiteral("full"));
        QMetaObject::invokeMethod(&ui.controller, "serverEventsMissed");
        QTest::qWait(300);
        QCOMPARE(detailRequests(), afterGap);
        ui.window->setProperty("playbackMode", QStringLiteral("none"));
    }

    void theDetailsPageOffersRestartAndTrailer()
    {
        QuickPlayStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QJsonObject movie = QJsonDocument::fromJson(ui.server.itemsById.value(kMovieId)).object();
        movie.insert(
            QStringLiteral("RemoteTrailers"),
            QJsonArray{QJsonObject{
                {QStringLiteral("Name"), QStringLiteral("Official")},
                {QStringLiteral("Url"), QStringLiteral("https://www.youtube.com/watch?v=abc")}}});
        ui.server.itemsById.insert(kMovieId, QJsonDocument(movie).toJson(QJsonDocument::Compact));
        QVERIFY(ui.load());
        QObject *root = ui.engine.rootObjects().constFirst();
        QVERIFY(root->setProperty("player", QVariant::fromValue<QObject *>(&stub)));
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        QVERIFY(ui.openLibraryTile(kMovies));
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = Ui::itemIn(ui.item(QStringLiteral("libraryPage")),
                                       QStringLiteral("mediaCard_") + kMovieId))
                    != nullptr);
        ui.clickCenter(card);
        QTRY_VERIFY(ui.item(QStringLiteral("itemDetailsPage")) != nullptr);
        QTRY_VERIFY(ui.showsText(QStringLiteral("Cast and Crew")));
        QQuickItem *page = ui.item(QStringLiteral("itemDetailsPage"));
        QVERIFY(page);
        // The fixture movie has a resume point: Restart starts it from the first second
        QObject *restart = page->findChild<QObject *>(QStringLiteral("playFromBeginningAction"));
        QVERIFY(restart);
        QTRY_VERIFY(restart->property("visible").toBool());
        QMetaObject::invokeMethod(restart, "trigger");
        QTRY_VERIFY(!stub.streamCalls.isEmpty());
        QCOMPARE(stub.streamCalls.constLast().id, kMovieId);
        QCOMPARE(stub.streamCalls.constLast().resumeTicks, 0);
        // The trailer from the server is an action of the page; only https URLs survive the parser. With no trailer file it opens in the browser at once
        QObject *trailer = page->findChild<QObject *>(QStringLiteral("trailerAction"));
        QVERIFY(trailer);
        QTRY_VERIFY(trailer->property("visible").toBool());
        QCOMPARE(trailer->property("text").toString(), QStringLiteral("Play Trailer"));
        LinkCatcher links;
        QDesktopServices::setUrlHandler(QStringLiteral("https"), &links, "open");
        const auto cleanup =
            qScopeGuard([] { QDesktopServices::unsetUrlHandler(QStringLiteral("https")); });
        QMetaObject::invokeMethod(trailer, "trigger");
        QTRY_COMPARE(links.urls.size(), 1);
        QCOMPARE(links.urls.constFirst(),
                 QUrl(QStringLiteral("https://www.youtube.com/watch?v=abc")));
        QVERIFY(ui.server.listingRoutes.value(QStringLiteral("LocalTrailers")).isEmpty());
        QVERIFY(stub.sequenceCalls.isEmpty());
    }

    // The trailer files of an item play in the player, one after another; when they cannot be listed or played the remote trailer opens in the browser, and without one a notification says so
    void theTrailerFilesPlayInThePlayer()
    {
        QuickPlayStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QJsonObject movie = QJsonDocument::fromJson(ui.server.itemsById.value(kMovieId)).object();
        movie.insert(QStringLiteral("LocalTrailerCount"), 2);
        ui.server.itemsById.insert(kMovieId, QJsonDocument(movie).toJson(QJsonDocument::Compact));
        QVERIFY(ui.load());
        QObject *root = ui.engine.rootObjects().constFirst();
        QVERIFY(root->setProperty("player", QVariant::fromValue<QObject *>(&stub)));
        QVERIFY(ui.signIn());
        LinkCatcher links;
        QDesktopServices::setUrlHandler(QStringLiteral("https"), &links, "open");
        const auto cleanup =
            qScopeGuard([] { QDesktopServices::unsetUrlHandler(QStringLiteral("https")); });
        QQuickItem *page = openDetails(ui, kMovieId);
        QVERIFY(page);
        // The count alone shows the action, with no remote trailer
        QObject *trailer = page->findChild<QObject *>(QStringLiteral("trailerAction"));
        QVERIFY(trailer);
        QTRY_VERIFY(trailer->property("visible").toBool());
        QVERIFY(ui.server.listingRoutes.value(QStringLiteral("LocalTrailers")).isEmpty());
        // It waits for the list, then plays it whole
        QMetaObject::invokeMethod(trailer, "trigger");
        QVERIFY(!trailer->property("enabled").toBool());
        QTRY_COMPARE(stub.sequenceCalls.size(), 1);
        QCOMPARE(stub.sequenceCalls.constFirst(),
                 (QStringList{QStringLiteral("b3c3d3e3f3a30313233343536373839b"),
                              QStringLiteral("c4d4e4f4a4b40414243444546474849c")}));
        QTRY_VERIFY(trailer->property("enabled").toBool());
        QVERIFY(links.urls.isEmpty());
        // The stub refuses every play, which is said like a list that fails
        QTRY_VERIFY(ui.showsText(QStringLiteral("Could not load the trailer"), false));
        // A list that fails, with no remote trailer either, is said
        ui.server.listingStatus.insert(QStringLiteral("LocalTrailers"), 500);
        QMetaObject::invokeMethod(trailer, "trigger");
        QVERIFY(!trailer->property("enabled").toBool());
        // The failure is handled once the action is enabled again; the notification of the refused play may still be up
        QTRY_VERIFY(trailer->property("enabled").toBool());
        QCOMPARE(ui.server.listingRoutes.value(QStringLiteral("LocalTrailers")).size(), 2);
        QTRY_VERIFY(ui.showsText(QStringLiteral("Could not load the trailer"), false));
        QCOMPARE(stub.sequenceCalls.size(), 1);
        QVERIFY(links.urls.isEmpty());
        // With a remote trailer the failure opens it in the browser
        movie.insert(
            QStringLiteral("RemoteTrailers"),
            QJsonArray{QJsonObject{
                {QStringLiteral("Name"), QStringLiteral("Official")},
                {QStringLiteral("Url"), QStringLiteral("https://www.youtube.com/watch?v=abc")}}});
        ui.server.itemsById.insert(kMovieId, QJsonDocument(movie).toJson(QJsonDocument::Compact));
        QVERIFY(QMetaObject::invokeMethod(page, "refreshPage"));
        QObject *details = page->property("details").value<QObject *>();
        QVERIFY(details);
        QTRY_COMPARE(details->property("trailers").toList().size(), 1);
        QTRY_VERIFY(trailer->property("enabled").toBool());
        QMetaObject::invokeMethod(trailer, "trigger");
        QTRY_COMPARE(links.urls.size(), 1);
        QCOMPARE(stub.sequenceCalls.size(), 1);
        // Files the player refuses open it as well
        ui.server.listingStatus.remove(QStringLiteral("LocalTrailers"));
        QTRY_VERIFY(trailer->property("enabled").toBool());
        QMetaObject::invokeMethod(trailer, "trigger");
        QTRY_COMPARE(stub.sequenceCalls.size(), 2);
        QTRY_COMPARE(links.urls.size(), 2);
    }

    // Trailer files the player takes play there: the player page opens, the action is enabled again, and neither the browser nor a notification follows although a remote trailer is offered
    void aTrailerListThePlayerTakesOpensNoBrowser()
    {
        PlayerStub player;
        Ui ui(m_home->path());
        ui.serveMovie();
        QJsonObject movie = QJsonDocument::fromJson(ui.server.itemsById.value(kMovieId)).object();
        movie.insert(QStringLiteral("LocalTrailerCount"), 2);
        movie.insert(
            QStringLiteral("RemoteTrailers"),
            QJsonArray{QJsonObject{
                {QStringLiteral("Name"), QStringLiteral("Official")},
                {QStringLiteral("Url"), QStringLiteral("https://www.youtube.com/watch?v=abc")}}});
        ui.server.itemsById.insert(kMovieId, QJsonDocument(movie).toJson(QJsonDocument::Compact));
        QVERIFY(ui.load());
        QObject *root = ui.engine.rootObjects().constFirst();
        QVERIFY(root->setProperty("player", QVariant::fromValue<QObject *>(&player)));
        QVERIFY(ui.signIn());
        LinkCatcher links;
        QDesktopServices::setUrlHandler(QStringLiteral("https"), &links, "open");
        const auto cleanup =
            qScopeGuard([] { QDesktopServices::unsetUrlHandler(QStringLiteral("https")); });
        QQuickItem *page = openDetails(ui, kMovieId);
        QVERIFY(page);
        QObject *trailer = page->findChild<QObject *>(QStringLiteral("trailerAction"));
        QVERIFY(trailer);
        QTRY_VERIFY(trailer->property("visible").toBool());
        QObject *details = page->property("details").value<QObject *>();
        QVERIFY(details);
        QTRY_COMPARE(details->property("trailers").toList().size(), 1);
        QMetaObject::invokeMethod(trailer, "trigger");
        QTRY_COMPARE(player.calls,
                     QStringList{QStringLiteral("playSequence b3c3d3e3f3a30313233343536373839b "
                                                "c4d4e4f4a4b40414243444546474849c")});
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("playerPage"));
        QTRY_VERIFY(trailer->property("enabled").toBool());
        QVERIFY(links.urls.isEmpty());
        QVERIFY(!ui.showsText(QStringLiteral("Could not load the trailer"), false));
        QVERIFY(!ui.showsText(QStringLiteral("Could not open the trailer in the browser"), false));
    }

    // With Theme Songs on, a page plays its item's inherited themes from the static audio stream, a page of the same owner lets them go on, and they stop a moment after the owner's last page left
    void aThemeSongGoesOnAcrossTheSeriesPagesAndStopsWhenTheyGo()
    {
        Ui ui(m_home->path());
        ui.serveShow();
        ui.settings.setValue(QStringLiteral("library"), QStringLiteral("themeSongs"), true);
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *series = openDetails(ui, kSeriesId);
        QVERIFY(series);
        QTRY_COMPARE(ui.server.audioStreamRoutes.size(), 1);
        QVERIFY(ui.server.audioStreamRoutes.constFirst().contains(
            "/Audio/f8a8b8c8d8e80818283848586878889f/stream?static=true"));
        // The token rides only in the header
        QVERIFY(ui.server.audioStreamAuthorizations.constFirst().contains("Token="));
        QVERIFY(!ui.server.audioStreamRoutes.constFirst().contains("Token"));
        QVERIFY(!ui.server.audioStreamRoutes.constFirst().contains("api_key"));
        QTRY_VERIFY(ui.themeMedia.playing());
        QCOMPARE(ui.themeMedia.ownerId(), kSeriesId);
        QVERIFY(ui.themeMedia.page() == series);
        QObject *stop = series->findChild<QObject *>(QStringLiteral("stopThemeAction"));
        QVERIFY(stop);
        QTRY_VERIFY(stop->property("visible").toBool());
        QCOMPARE(stop->property("text").toString(), QStringLiteral("Stop Theme Song"));

        // The season inherits the series' themes: the song goes on, with no second stream
        QQuickItem *season = openDetails(ui, kSeasonId);
        QVERIFY(season);
        QTRY_VERIFY(ui.server.listingRoutes.value(QStringLiteral("ThemeMedia")).size() >= 2);
        QTRY_VERIFY(ui.themeMedia.page() == season);
        QTest::qWait(Kinefin::ThemeMediaController::LeaveGraceMs + 300);
        QVERIFY(ui.themeMedia.playing());
        QCOMPARE(ui.server.audioStreamRoutes.size(), 1);
        QObject *seasonStop = season->findChild<QObject *>(QStringLiteral("stopThemeAction"));
        QVERIFY(seasonStop);
        QTRY_VERIFY(seasonStop->property("visible").toBool());

        // Back to Home: nothing of the owner shows any more
        auto *stack = ui.window->property("pageStack").value<QObject *>();
        QVERIFY(stack);
        QVERIFY(QMetaObject::invokeMethod(stack, "pop", Q_ARG(QVariant, QVariant())));
        QVERIFY(QMetaObject::invokeMethod(stack, "pop", Q_ARG(QVariant, QVariant())));
        QTRY_VERIFY(ui.item(QStringLiteral("itemDetailsPage")) == nullptr);
        QTRY_VERIFY(!ui.themeMedia.playing());
        QCOMPARE(ui.server.audioStreamRoutes.size(), 1);
        // Theme songs are never reported
        QVERIFY(ui.server.reportLog.isEmpty());
    }

    // A playback stops the theme song, Stop Theme Song silences its owner until another owner's plays, and the switch going off stops it
    void theThemeSongStopsForAPlaybackItsStopActionAndTheSwitch()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveShow();
        ui.serveMovie();
        ui.settings.setValue(QStringLiteral("library"), QStringLiteral("themeSongs"), true);
        QVERIFY(ui.load());
        QObject *root = ui.engine.rootObjects().constFirst();
        QVERIFY(root->setProperty("player", QVariant::fromValue<QObject *>(&stub)));
        QVERIFY(ui.signIn());
        QVERIFY(openDetails(ui, kSeriesId));
        QTRY_VERIFY(ui.themeMedia.playing());
        // The stream reached the server before the playback starts
        QTRY_COMPARE(ui.server.audioStreamRoutes.size(), 1);
        // Something plays, even paused: the theme stops and nothing starts while it lasts
        stub.active = true;
        stub.paused = true;
        Q_EMIT stub.changed();
        QTRY_VERIFY(!ui.themeMedia.playing());
        QVERIFY(ui.themeMedia.blocked());
        QVERIFY(openDetails(ui, kSeasonId));
        QTest::qWait(300);
        QVERIFY(!ui.themeMedia.playing());
        QCOMPARE(ui.server.audioStreamRoutes.size(), 1);
        stub.active = false;
        Q_EMIT stub.changed();
        QTRY_VERIFY(!ui.themeMedia.blocked());

        // The next page of the owner plays it again; Stop Theme Song silences that owner on its other pages
        QQuickItem *episode = openDetails(ui, kEpisodeId);
        QVERIFY(episode);
        QTRY_VERIFY(ui.themeMedia.playing());
        QTRY_COMPARE(ui.server.audioStreamRoutes.size(), 2);
        QObject *stop = episode->findChild<QObject *>(QStringLiteral("stopThemeAction"));
        QVERIFY(stop);
        QTRY_VERIFY(stop->property("visible").toBool());
        QMetaObject::invokeMethod(stop, "trigger");
        QTRY_VERIFY(!ui.themeMedia.playing());
        QVERIFY(!stop->property("visible").toBool());
        const qsizetype themeReads =
            ui.server.listingRoutes.value(QStringLiteral("ThemeMedia")).size();
        QVERIFY(openDetails(ui, kSeriesId));
        QTRY_VERIFY(ui.server.listingRoutes.value(QStringLiteral("ThemeMedia")).size()
                    > themeReads);
        QTest::qWait(300);
        QVERIFY(!ui.themeMedia.playing());
        QCOMPARE(ui.server.audioStreamRoutes.size(), 2);

        // Another owner plays, which ends the silence; the switch going off stops it at once
        QJsonObject other =
            QJsonDocument::fromJson(fixture(QStringLiteral("theme_media"))).object();
        QJsonObject songs = other.value(QStringLiteral("ThemeSongsResult")).toObject();
        songs.insert(QStringLiteral("OwnerId"), kMovieId);
        other.insert(QStringLiteral("ThemeSongsResult"), songs);
        ui.server.listingRawBody.insert(QStringLiteral("ThemeMedia"),
                                        QJsonDocument(other).toJson(QJsonDocument::Compact));
        QVERIFY(openDetails(ui, kMovieId));
        QTRY_VERIFY(ui.themeMedia.playing());
        QCOMPARE(ui.themeMedia.ownerId(), kMovieId);
        QTRY_COMPARE(ui.server.audioStreamRoutes.size(), 3);
        ui.settings.setValue(QStringLiteral("library"), QStringLiteral("themeSongs"), false);
        QTRY_VERIFY(!ui.themeMedia.playing());
        QVERIFY(ui.server.reportLog.isEmpty());
    }

    // With Theme Videos on, the video takes the place of the songs and of the backdrop, moves to the backdrop of the next page of the same owner, and Stop Theme Video takes it away
    void aThemeVideoPlaysInTheBackdropAndMovesToThePageOfTheSameOwner()
    {
        Ui ui(m_home->path());
        ui.serveShow();
        // A stream the video opens waits: offscreen, an item opens one only where its renderer comes up
        ui.server.holdStreams = true;
        ui.settings.setValue(QStringLiteral("library"), QStringLiteral("themeSongs"), true);
        ui.settings.setValue(QStringLiteral("library"), QStringLiteral("themeVideos"), true);
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *series = openDetails(ui, kSeriesId);
        QVERIFY(series);
        QTRY_COMPARE(ui.themeMedia.kind(), QStringLiteral("video"));
        QCOMPARE(ui.themeMedia.ownerId(), kSeriesId);
        QVERIFY(ui.themeMedia.videoPage() == series);
        QTRY_VERIFY(Ui::itemIn(series, QStringLiteral("themeVideo")) != nullptr);
        QVERIFY(ui.server.audioStreamRoutes.isEmpty());
        QObject *stop = series->findChild<QObject *>(QStringLiteral("stopThemeAction"));
        QVERIFY(stop);
        QTRY_VERIFY(stop->property("visible").toBool());
        QCOMPARE(stop->property("text").toString(), QStringLiteral("Stop Theme Video"));

        // The season of the same series takes the video into its own backdrop
        QQuickItem *season = openDetails(ui, kSeasonId);
        QVERIFY(season);
        QTRY_VERIFY(ui.themeMedia.videoPage() == season);
        QTRY_VERIFY(Ui::itemIn(season, QStringLiteral("themeVideo")) != nullptr);
        QTRY_VERIFY(Ui::itemIn(series, QStringLiteral("themeVideo")) == nullptr);
        QCOMPARE(ui.themeMedia.kind(), QStringLiteral("video"));
        // Both lists stay empty when the video item gets no renderer offscreen, and then there is nothing to check
        for (const QByteArray &route : std::as_const(ui.server.streamRoutes)) {
            QVERIFY(route.contains("/Videos/a7b7c7d7e7f70717273747576777879a/stream?static=true"));
            QVERIFY(!route.contains("Token"));
        }
        for (const QByteArray &authorization : std::as_const(ui.server.streamAuthorizations))
            QVERIFY(authorization.contains("Token="));

        QObject *seasonStop = season->findChild<QObject *>(QStringLiteral("stopThemeAction"));
        QVERIFY(seasonStop);
        QTRY_VERIFY(seasonStop->property("visible").toBool());
        QMetaObject::invokeMethod(seasonStop, "trigger");
        QTRY_VERIFY(!ui.themeMedia.playing());
        QTRY_VERIFY(Ui::itemIn(season, QStringLiteral("themeVideo")) == nullptr);
        QVERIFY(ui.server.audioStreamRoutes.isEmpty());
        QVERIFY(ui.server.reportLog.isEmpty());
    }

    // A page without a backdrop has nowhere to show a theme video: its songs play, and the switch going off stops a video
    void aPageWithoutABackdropPlaysTheThemeSongsInstead()
    {
        Ui ui(m_home->path());
        ui.serveShow();
        ui.serveMovie();
        ui.server.holdStreams = true;
        QJsonObject movie = QJsonDocument::fromJson(ui.server.itemsById.value(kMovieId)).object();
        movie.remove(QStringLiteral("BackdropImageTags"));
        movie.remove(QStringLiteral("ParentBackdropImageTags"));
        ui.server.itemsById.insert(kMovieId, QJsonDocument(movie).toJson(QJsonDocument::Compact));
        ui.settings.setValue(QStringLiteral("library"), QStringLiteral("themeSongs"), true);
        ui.settings.setValue(QStringLiteral("library"), QStringLiteral("themeVideos"), true);
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openDetails(ui, kMovieId);
        QVERIFY(page);
        QTRY_COMPARE(ui.themeMedia.kind(), QStringLiteral("song"));
        QTRY_COMPARE(ui.server.audioStreamRoutes.size(), 1);
        QVERIFY(Ui::itemIn(page, QStringLiteral("themeVideo")) == nullptr);
        QObject *stop = page->findChild<QObject *>(QStringLiteral("stopThemeAction"));
        QVERIFY(stop);
        QTRY_VERIFY(stop->property("visible").toBool());
        QCOMPARE(stop->property("text").toString(), QStringLiteral("Stop Theme Song"));
        // A page with a backdrop plays the video; the switch going off stops it
        QQuickItem *series = openDetails(ui, kSeriesId);
        QVERIFY(series);
        QTRY_COMPARE(ui.themeMedia.kind(), QStringLiteral("video"));
        ui.settings.setValue(QStringLiteral("library"), QStringLiteral("themeVideos"), false);
        QTRY_VERIFY(!ui.themeMedia.playing());
        QTRY_VERIFY(Ui::itemIn(series, QStringLiteral("themeVideo")) == nullptr);
    }

    // A page of an item without themes stops the song of another owner, and with the switch off no page asks for themes
    void aPageWithoutThemesStopsTheSongAndTheSwitchOffAsksForNone()
    {
        Ui ui(m_home->path());
        ui.serveShow();
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openDetails(ui, kSeriesId));
        QTest::qWait(300);
        QVERIFY(ui.server.listingRoutes.value(QStringLiteral("ThemeMedia")).isEmpty());
        QVERIFY(!ui.themeMedia.playing());
        ui.settings.setValue(QStringLiteral("library"), QStringLiteral("themeSongs"), true);
        QVERIFY(openDetails(ui, kSeasonId));
        QTRY_VERIFY(ui.themeMedia.playing());
        QTRY_COMPARE(ui.server.audioStreamRoutes.size(), 1);
        ui.server.listingRawBody.insert(
            QStringLiteral("ThemeMedia"),
            QByteArrayLiteral(
                "{\"ThemeVideosResult\":{\"Items\":[]},\"ThemeSongsResult\":{\"Items\":[]}}"));
        QVERIFY(openDetails(ui, kMovieId));
        QTRY_VERIFY(!ui.themeMedia.playing());
        QCOMPARE(ui.server.audioStreamRoutes.size(), 1);
    }

    void theDetailsPageCopiesTheStreamUrlAndRefreshesMetadata()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        QVERIFY(ui.openLibraryTile(kMovies));
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = Ui::itemIn(ui.item(QStringLiteral("libraryPage")),
                                       QStringLiteral("mediaCard_") + kMovieId))
                    != nullptr);
        ui.clickCenter(card);
        QTRY_VERIFY(ui.item(QStringLiteral("itemDetailsPage")) != nullptr);
        QTRY_VERIFY(ui.showsText(QStringLiteral("Cast and Crew")));
        QQuickItem *page = ui.item(QStringLiteral("itemDetailsPage"));
        QVERIFY(page);
        QObject *copy = page->findChild<QObject *>(QStringLiteral("copyStreamUrlAction"));
        QObject *refresh = page->findChild<QObject *>(QStringLiteral("refreshMetadataAction"));
        QVERIFY(copy && refresh);
        QTRY_VERIFY(copy->property("visible").toBool());
        QGuiApplication::clipboard()->setText(QStringLiteral("before"));
        QVERIFY(QMetaObject::invokeMethod(copy, "trigger"));
        QTRY_VERIFY(QGuiApplication::clipboard()->text().contains(
            QStringLiteral("/Videos/") + kMovieId + QStringLiteral("/stream?static=true")));
        QVERIFY(!QGuiApplication::clipboard()->text().contains(QStringLiteral("api_key")));
        // Refresh Metadata… asks how first: an item starts from the missing metadata, with no note about a library
        QTRY_VERIFY(refresh->property("visible").toBool());
        QCOMPARE(refresh->property("text").toString(), QStringLiteral("Refresh Metadata…"));
        QVERIFY(QMetaObject::invokeMethod(refresh, "trigger"));
        QObject *dialog = ui.popup(QStringLiteral("refreshMetadataDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        const auto checked = [&ui](const QString &name) {
            const QQuickItem *found = ui.item(name);
            return found && found->property("checked").toBool();
        };
        QVERIFY(checked(QStringLiteral("refreshModeMissing")));
        QVERIFY(!checked(QStringLiteral("refreshModeScan")));
        QVERIFY(!checked(QStringLiteral("refreshModeReplaceAll")));
        const QQuickItem *note = ui.item(QStringLiteral("refreshMetadataLibraryNote"));
        QVERIFY(note);
        QVERIFY(!note->isVisible());
        QQuickItem *scan = ui.item(QStringLiteral("refreshModeScan"));
        QQuickItem *replaceAll = ui.item(QStringLiteral("refreshModeReplaceAll"));
        QQuickItem *images = ui.item(QStringLiteral("refreshReplaceImages"));
        QQuickItem *trickplay = ui.item(QStringLiteral("refreshReplaceTrickplay"));
        QVERIFY(scan && replaceAll && images && trickplay);
        QVERIFY(images->isEnabled() && trickplay->isEnabled());
        // A scan replaces no image: both boxes give way until a full refresh is chosen again
        ui.clickCenter(scan);
        QTRY_VERIFY(!images->isEnabled());
        QVERIFY(!trickplay->isEnabled());
        ui.clickCenter(replaceAll);
        QTRY_VERIFY(images->isEnabled());
        QVERIFY(checked(QStringLiteral("refreshModeReplaceAll")));
        QVERIFY(!checked(QStringLiteral("refreshModeScan")));
        ui.clickCenter(images);
        QTRY_VERIFY(images->property("checked").toBool());
        QSignalSpy refreshed(&ui.controller, &ConnectionController::itemRefreshFinished);
        QVERIFY(QMetaObject::invokeMethod(ui.popup(QStringLiteral("refreshMetadataConfirm")),
                                          "trigger"));
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QTRY_COMPARE(ui.server.refreshRequests.size(), 1);
        const QByteArray route = ui.server.refreshRequests.constLast();
        QVERIFY(route.contains(QByteArray("/Items/" + kMovieId.toUtf8() + "/Refresh?")));
        const QUrlQuery query = FakeJellyfin::capturedListingQuery(route);
        QCOMPARE(query.queryItemValue(QStringLiteral("metadataRefreshMode")),
                 QStringLiteral("FullRefresh"));
        QCOMPARE(query.queryItemValue(QStringLiteral("imageRefreshMode")),
                 QStringLiteral("FullRefresh"));
        QCOMPARE(query.queryItemValue(QStringLiteral("replaceAllMetadata")),
                 QStringLiteral("true"));
        QCOMPARE(query.queryItemValue(QStringLiteral("replaceAllImages")), QStringLiteral("true"));
        QCOMPARE(query.queryItemValue(QStringLiteral("regenerateTrickplay")),
                 QStringLiteral("false"));
        QTRY_VERIFY(ui.showsText(QStringLiteral("Metadata refresh requested")));
        // Opened again, it starts over from the missing metadata with no image replaced
        QVERIFY(QMetaObject::invokeMethod(refresh, "trigger"));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(checked(QStringLiteral("refreshModeMissing")));
        QVERIFY(!checked(QStringLiteral("refreshModeReplaceAll")));
        QVERIFY(!images->property("checked").toBool());
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QCOMPARE(ui.server.refreshRequests.size(), 1);
        // Confirmed as it opens, the default choice searches for the missing metadata and replaces nothing; the client sends one refresh at a time
        QTRY_COMPARE(refreshed.size(), 1);
        QVERIFY(QMetaObject::invokeMethod(refresh, "trigger"));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(ui.popup(QStringLiteral("refreshMetadataConfirm")),
                                          "trigger"));
        QTRY_COMPARE(ui.server.refreshRequests.size(), 2);
        const QUrlQuery missingQuery =
            FakeJellyfin::capturedListingQuery(ui.server.refreshRequests.constLast());
        QCOMPARE(missingQuery.queryItemValue(QStringLiteral("metadataRefreshMode")),
                 QStringLiteral("FullRefresh"));
        QCOMPARE(missingQuery.queryItemValue(QStringLiteral("imageRefreshMode")),
                 QStringLiteral("FullRefresh"));
        QCOMPARE(missingQuery.queryItemValue(QStringLiteral("replaceAllMetadata")),
                 QStringLiteral("false"));
        QCOMPARE(missingQuery.queryItemValue(QStringLiteral("replaceAllImages")),
                 QStringLiteral("false"));
        QCOMPARE(missingQuery.queryItemValue(QStringLiteral("regenerateTrickplay")),
                 QStringLiteral("false"));
    }

    void theDetailsPageAddsAMovieToACollection()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        QVERIFY(ui.openLibraryTile(kMovies));
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = Ui::itemIn(ui.item(QStringLiteral("libraryPage")),
                                       QStringLiteral("mediaCard_") + kMovieId))
                    != nullptr);
        ui.clickCenter(card);
        QTRY_VERIFY(ui.item(QStringLiteral("itemDetailsPage")) != nullptr);
        QTRY_VERIFY(ui.showsText(QStringLiteral("Cast and Crew")));
        QQuickItem *page = ui.item(QStringLiteral("itemDetailsPage"));
        QVERIFY(page);
        // The collection picker reads the BoxSets: one here, delivered after the details page settled
        const QJsonArray boxSets{
            QJsonObject{{QStringLiteral("Id"), QStringLiteral("aaaabbbbccccddddeeeeffff00001111")},
                        {QStringLiteral("Name"), QStringLiteral("Favorites")},
                        {QStringLiteral("Type"), QStringLiteral("BoxSet")}}};
        ui.server.listingRawBody.insert(
            QStringLiteral("Items"),
            QJsonDocument(QJsonObject{{QStringLiteral("Items"), boxSets},
                                      {QStringLiteral("TotalRecordCount"), 1}})
                .toJson(QJsonDocument::Compact));
        QObject *add = page->findChild<QObject *>(QStringLiteral("addToCollectionAction"));
        QVERIFY(add);
        QTRY_VERIFY(add->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(add, "trigger"));
        QQuickItem *row = nullptr;
        QTRY_VERIFY((row = ui.item(QStringLiteral("addToCollectionRow_0"))) != nullptr);
        ui.clickCenter(row);
        QTRY_VERIFY(!ui.server.collectionAdds.isEmpty());
        QVERIFY(ui.server.collectionAdds.constLast().contains(kMovieId.toUtf8()));
        // A new collection carries the movie in its Ids
        QVERIFY(ui.controller.createCollection(QStringLiteral("My Collection"), kMovieId));
        QTRY_VERIFY(!ui.server.collectionCreates.isEmpty());
        QVERIFY(ui.server.collectionCreates.constLast().contains("My Collection"));
        QVERIFY(ui.server.collectionCreates.constLast().contains(kMovieId.toUtf8()));
    }

    void theDetailsPageEditsMetadata()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        QVERIFY(ui.openLibraryTile(kMovies));
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = Ui::itemIn(ui.item(QStringLiteral("libraryPage")),
                                       QStringLiteral("mediaCard_") + kMovieId))
                    != nullptr);
        ui.clickCenter(card);
        QTRY_VERIFY(ui.item(QStringLiteral("itemDetailsPage")) != nullptr);
        QTRY_VERIFY(ui.showsText(QStringLiteral("Cast and Crew")));
        QQuickItem *page = ui.item(QStringLiteral("itemDetailsPage"));
        QVERIFY(page);
        QObject *edit = page->findChild<QObject *>(QStringLiteral("editMetadataAction"));
        QVERIFY(edit);
        QTRY_VERIFY(edit->property("visible").toBool());
        // The write path itself, before the dialog. The server copies every field of the posted item, so the client reads the item first: here with a field the dialog does not show
        QJsonObject stored = QJsonDocument::fromJson(ui.server.itemsById.value(kMovieId)).object();
        stored.insert(QStringLiteral("OriginalTitle"), QStringLiteral("Arktur"));
        ui.server.editableItems.insert(kMovieId,
                                       QJsonDocument(stored).toJson(QJsonDocument::Compact));
        QSignalSpy updated(&ui.controller, &ConnectionController::itemUpdated);
        QVERIFY(ui.controller.updateItem(
            kMovieId, QVariantMap{{QStringLiteral("Name"), QStringLiteral("Probe")}}));
        QTRY_COMPARE(updated.size(), 1);
        QTRY_VERIFY(!ui.server.itemUpdates.isEmpty());
        ui.server.itemUpdates.clear();
        QVERIFY(QMetaObject::invokeMethod(edit, "trigger"));
        QQuickItem *name = nullptr;
        QTRY_VERIFY((name = ui.item(QStringLiteral("editMetadataName"))) != nullptr);
        QQuickItem *year = ui.item(QStringLiteral("editMetadataYear"));
        QVERIFY(year);
        // The fields fill the width of the dialog, and the overview takes the height they leave
        QQuickItem *overview = ui.item(QStringLiteral("editMetadataOverview"));
        QQuickItem *box = ui.item(QStringLiteral("editMetadataOverviewBox"));
        QVERIFY(overview && box);
        QVERIFY(name->width() > gridUnitOf(ui) * 20);
        QVERIFY(qAbs(box->width() - name->width()) < 1);
        QTRY_VERIFY(box->height() >= gridUnitOf(ui) * 4);
        // The dialog takes its final size once it has opened and its footer is laid out
        QTest::qWait(400);
        const qreal boxHeight = box->height();
        QVERIFY(year->mapToScene(QPointF(0, 0)).y()
                >= box->mapToScene(QPointF(0, box->height())).y() - 1);
        // A long overview scrolls inside the box instead of pushing Year down
        overview->setProperty("text", QStringLiteral("A long overview line\n").repeated(40));
        QTest::qWait(200);
        QTRY_COMPARE(box->height(), boxHeight);
        QVERIFY(year->mapToScene(QPointF(0, 0)).y()
                >= box->mapToScene(QPointF(0, box->height())).y() - 1);
        // Tab leaves the overview for Year instead of typing a tab, and Backtab goes back to Name
        const QString typed = overview->property("text").toString();
        overview->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(overview->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Tab);
        QTRY_VERIFY(year->hasActiveFocus());
        overview->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(overview->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Backtab, Qt::ShiftModifier);
        QTRY_VERIFY(name->hasActiveFocus());
        QCOMPARE(overview->property("text").toString(), typed);
        name->setProperty("text", QStringLiteral("Arcturus Restored"));
        year->setProperty("value", 2013);
        QObject *dialog = ui.popup(QStringLiteral("editMetadataDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("acceptable").toBool());
        QVERIFY(QMetaObject::invokeMethod(dialog, "save"));
        QTRY_VERIFY(!ui.server.itemUpdates.isEmpty());
        const QByteArray body = ui.server.itemUpdates.constLast();
        QVERIFY(body.contains("\"Name\":\"Arcturus Restored\""));
        QVERIFY(body.contains("\"ProductionYear\":2013"));
        // The fields left alone go back as the server sent them, and the cast is left out
        const QJsonObject posted = QJsonDocument::fromJson(body).object();
        QCOMPARE(posted.value(QStringLiteral("OriginalTitle")).toString(),
                 QStringLiteral("Arktur"));
        QCOMPARE(posted.value(QStringLiteral("CriticRating")),
                 stored.value(QStringLiteral("CriticRating")));
        QVERIFY(!posted.contains(QStringLiteral("People")));
        // The dialog stays open until the server answers, then closes, to the end of its exit transition before the next opening: a popup opened again while it closes may skip its aboutToShow or stay closed
        QTRY_VERIFY(!dialog->property("visible").toBool());
        // A refusal keeps it open with the typed text
        QVERIFY(QMetaObject::invokeMethod(edit, "trigger"));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QQuickItem *again = nullptr;
        QTRY_VERIFY((again = ui.item(QStringLiteral("editMetadataName"))) != nullptr);
        again->setProperty("text", QStringLiteral("Refused Name"));
        ui.server.itemUpdateStatus = 403;
        QSignalSpy updateFailed(&ui.controller, &ConnectionController::itemUpdateFailed);
        QTRY_VERIFY(dialog->property("acceptable").toBool());
        QVERIFY(QMetaObject::invokeMethod(dialog, "save"));
        QTRY_COMPARE(updateFailed.size(), 1);
        QVERIFY(dialog->property("opened").toBool());
        QVERIFY(!dialog->property("saving").toBool());
    }

    // An overview or a genre list over the server's limits is warned about, and the dialog cannot be saved
    void theEditMetadataDialogWarnsAboutTextThatIsTooLong()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openDetails(ui, kMovieId);
        QVERIFY(page);
        QObject *edit = page->findChild<QObject *>(QStringLiteral("editMetadataAction"));
        QVERIFY(edit);
        QTRY_VERIFY(edit->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(edit, "trigger"));
        QQuickItem *name = nullptr;
        QTRY_VERIFY((name = ui.item(QStringLiteral("editMetadataName"))) != nullptr);
        QQuickItem *overview = ui.item(QStringLiteral("editMetadataOverview"));
        QQuickItem *genres = ui.item(QStringLiteral("editMetadataGenres"));
        QQuickItem *warning = ui.item(QStringLiteral("editMetadataInvalid"));
        QObject *dialog = ui.popup(QStringLiteral("editMetadataDialog"));
        QVERIFY(overview && genres && warning && dialog);
        QVERIFY(!warning->isVisible());
        name->setProperty("text", QStringLiteral("A new name"));
        QTRY_VERIFY(dialog->property("acceptable").toBool());

        overview->setProperty("text", QString(16385, QLatin1Char('x')));
        QTRY_VERIFY(warning->isVisible());
        QVERIFY(warning->property("text").toString().contains(QStringLiteral("16384")));
        QVERIFY(!dialog->property("acceptable").toBool());
        overview->setProperty("text", QStringLiteral("Short"));
        QTRY_VERIFY(!warning->isVisible());
        QTRY_VERIFY(dialog->property("acceptable").toBool());

        QStringList many;
        for (int i = 0; i < 21; ++i)
            many << QStringLiteral("Genre %1").arg(i);
        genres->setProperty("text", many.join(QStringLiteral(", ")));
        QTRY_VERIFY(warning->isVisible());
        QVERIFY(warning->property("text").toString().contains(QStringLiteral("at most 20 genres")));
        QVERIFY(!dialog->property("acceptable").toBool());
        genres->setProperty("text", many.mid(0, 20).join(QStringLiteral(", ")));
        QTRY_VERIFY(!warning->isVisible());
        QTRY_VERIFY(dialog->property("acceptable").toBool());
    }

    // Once the server's ratings arrive the rating is a list of None, the server's names and the item's own rating; the pick is what the dialog posts, and None posts an empty rating
    void theEditMetadataDialogPicksTheRatingFromTheServerList()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        ui.server.editableItems.insert(kMovieId, ui.server.itemsById.value(kMovieId));
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openDetails(ui, kMovieId);
        QVERIFY(page);
        QObject *edit = page->findChild<QObject *>(QStringLiteral("editMetadataAction"));
        QVERIFY(edit);
        QTRY_VERIFY(edit->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(edit, "trigger"));
        QQuickItem *choice = nullptr;
        QTRY_VERIFY((choice = ui.item(QStringLiteral("editMetadataRatingChoice"))) != nullptr
                    && choice->isVisible());
        QCOMPARE(ui.server.metadataEditorRequests.size(), 1);
        QQuickItem *field = ui.item(QStringLiteral("editMetadataRating"));
        QVERIFY(field && !field->isVisible());
        QCOMPARE(
            choiceTexts(choice),
            (QStringList{QStringLiteral("None"), QStringLiteral("G"), QStringLiteral("PG"),
                         QStringLiteral("R"), QStringLiteral("NC-17"), QStringLiteral("PG-13")}));
        QCOMPARE(choice->property("currentIndex").toInt(), 5);
        QObject *dialog = ui.popup(QStringLiteral("editMetadataDialog"));
        QVERIFY(dialog);
        QVERIFY(!dialog->property("acceptable").toBool());
        choice->setProperty("currentIndex", 3);
        QTRY_VERIFY(dialog->property("acceptable").toBool());
        QVERIFY(QMetaObject::invokeMethod(dialog, "save"));
        QTRY_COMPARE(ui.server.itemUpdates.size(), 1);
        QCOMPARE(QJsonDocument::fromJson(ui.server.itemUpdates.constLast())
                     .object()
                     .value(QStringLiteral("OfficialRating"))
                     .toString(),
                 QStringLiteral("R"));
        // Closed to the end of its exit transition before the next opening: a popup opened again while it closes may skip its aboutToShow or stay closed
        QTRY_VERIFY(!dialog->property("visible").toBool());

        // Each opening reads the list again, and the None row clears the rating
        QVERIFY(QMetaObject::invokeMethod(edit, "trigger"));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QTRY_COMPARE(ui.server.metadataEditorRequests.size(), 2);
        QTRY_VERIFY(choice->isVisible());
        QObject *popup = choice->property("popup").value<QObject *>();
        QVERIFY(popup);
        QVERIFY(QMetaObject::invokeMethod(popup, "open"));
        QTRY_VERIFY(popup->property("opened").toBool());
        QQuickItem *none = nullptr;
        QTRY_VERIFY((none = ui.item(QStringLiteral("editMetadataRatingChoice_0"))) != nullptr);
        QCOMPARE(none->property("text").toString(), QStringLiteral("None"));
        QVERIFY(QMetaObject::invokeMethod(none, "click"));
        QTRY_COMPARE(choice->property("currentIndex").toInt(), 0);
        QTRY_VERIFY(dialog->property("acceptable").toBool());
        QVERIFY(QMetaObject::invokeMethod(dialog, "save"));
        QTRY_COMPARE(ui.server.itemUpdates.size(), 2);
        const QJsonObject cleared =
            QJsonDocument::fromJson(ui.server.itemUpdates.constLast()).object();
        QVERIFY(cleared.contains(QStringLiteral("OfficialRating")));
        QCOMPARE(cleared.value(QStringLiteral("OfficialRating")).toString(), QString());
    }

    // A rating the server's list lacks is a row of its own and stays picked: opening and saving another change leaves it as it was
    void theEditMetadataDialogKeepsARatingTheListLacks()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        ui.server.editableItems.insert(kMovieId, ui.server.itemsById.value(kMovieId));
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openDetails(ui, kMovieId);
        QVERIFY(page);
        QObject *edit = page->findChild<QObject *>(QStringLiteral("editMetadataAction"));
        QVERIFY(edit);
        QTRY_VERIFY(edit->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(edit, "trigger"));
        QQuickItem *choice = nullptr;
        QTRY_VERIFY((choice = ui.item(QStringLiteral("editMetadataRatingChoice"))) != nullptr
                    && choice->isVisible());
        QCOMPARE(choice->property("currentText").toString(), QStringLiteral("PG-13"));
        QCOMPARE(choiceTexts(choice).count(QStringLiteral("PG-13")), 1);
        QObject *dialog = ui.popup(QStringLiteral("editMetadataDialog"));
        QVERIFY(dialog);
        QCOMPARE(dialog->property("ratingValue").toString(), QStringLiteral("PG-13"));
        QVERIFY(!dialog->property("changed").toBool());
        QQuickItem *name = ui.item(QStringLiteral("editMetadataName"));
        QVERIFY(name);
        name->setProperty("text", QStringLiteral("Arcturus Restored"));
        QTRY_VERIFY(dialog->property("acceptable").toBool());
        QVERIFY(QMetaObject::invokeMethod(dialog, "save"));
        QTRY_COMPARE(ui.server.itemUpdates.size(), 1);
        const QJsonObject posted =
            QJsonDocument::fromJson(ui.server.itemUpdates.constLast()).object();
        QCOMPARE(posted.value(QStringLiteral("Name")).toString(),
                 QStringLiteral("Arcturus Restored"));
        QCOMPARE(posted.value(QStringLiteral("OfficialRating")).toString(),
                 QStringLiteral("PG-13"));
    }

    // Without the server's list (a refusal, or a list with no rating) the rating stays a text field, and what is typed there is posted
    void theEditMetadataDialogFallsBackToTheTextFieldWhenTheListFails()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        ui.server.editableItems.insert(kMovieId, ui.server.itemsById.value(kMovieId));
        ui.server.metadataEditorStatus = 403;
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openDetails(ui, kMovieId);
        QVERIFY(page);
        QObject *edit = page->findChild<QObject *>(QStringLiteral("editMetadataAction"));
        QVERIFY(edit);
        QTRY_VERIFY(edit->property("visible").toBool());
        QObject *dialog = nullptr;
        for (const QByteArray &body :
             {QByteArray(), QByteArrayLiteral("{\"ParentalRatingOptions\":[]}")}) {
            ui.server.metadataEditorStatus = body.isEmpty() ? 403 : 200;
            ui.server.metadataEditorBody = body;
            const qsizetype requests = ui.server.metadataEditorRequests.size();
            QVERIFY(QMetaObject::invokeMethod(edit, "trigger"));
            QTRY_VERIFY((dialog = ui.popup(QStringLiteral("editMetadataDialog"))) != nullptr
                        && dialog->property("opened").toBool());
            QTRY_COMPARE(ui.server.metadataEditorRequests.size(), requests + 1);
            QTRY_VERIFY(!dialog->property("ratingsWanted").toBool());
            QQuickItem *field = ui.item(QStringLiteral("editMetadataRating"));
            QQuickItem *choice = ui.item(QStringLiteral("editMetadataRatingChoice"));
            QVERIFY(field && choice);
            QVERIFY(field->isVisible());
            QVERIFY(!choice->isVisible());
            QCOMPARE(field->property("text").toString(), QStringLiteral("PG-13"));
            if (body.isEmpty())
                QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
            else
                field->setProperty("text", QStringLiteral("TV-MA"));
            QTRY_VERIFY(body.isEmpty() ? !dialog->property("opened").toBool()
                                       : dialog->property("acceptable").toBool());
        }
        QVERIFY(QMetaObject::invokeMethod(dialog, "save"));
        QTRY_COMPARE(ui.server.itemUpdates.size(), 1);
        QCOMPARE(QJsonDocument::fromJson(ui.server.itemUpdates.constLast())
                     .object()
                     .value(QStringLiteral("OfficialRating"))
                     .toString(),
                 QStringLiteral("TV-MA"));
    }

    // The page names what it could not read: the seasons of a series, and a failed write of the watched state
    void theDetailsPageSaysWhatFailedToLoadOrToSave()
    {
        Ui ui(m_home->path());
        ui.serveShow();
        ui.serveMovie();
        ui.server.listingStatus.insert(QStringLiteral("Seasons"), 500);
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *series = openDetails(ui, kSeriesId);
        QVERIFY(series);
        QTRY_COMPARE(series->property("shownBox").toString(), QStringLiteral("seasons"));

        QQuickItem *movie = openDetails(ui, kMovieId);
        QVERIFY(movie);
        QTRY_COMPARE(movie->property("shownBox").toString(), QString());
        ui.server.playedWriteStatus = 500;
        QObject *mark = movie->findChild<QObject *>(QStringLiteral("togglePlayedAction"));
        QVERIFY(mark);
        QTRY_VERIFY(mark->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(mark, "trigger"));
        QTRY_COMPARE(movie->property("shownBox").toString(), QStringLiteral("update"));
    }

    // A subtitle language that is not two or three letters is warned about
    void theEditSubtitlesDialogWarnsAboutABadLanguageCode()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openDetails(ui, kMovieId);
        QVERIFY(page);
        QObject *edit = page->findChild<QObject *>(QStringLiteral("editSubtitlesAction"));
        QVERIFY(edit);
        QTRY_VERIFY(edit->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(edit, "trigger"));
        QQuickItem *language = nullptr;
        QTRY_VERIFY((language = ui.item(QStringLiteral("subtitleLanguage"))) != nullptr);
        QQuickItem *warning = ui.item(QStringLiteral("subtitleLanguageInvalid"));
        QObject *dialog = ui.popup(QStringLiteral("editSubtitlesDialog"));
        QVERIFY(warning && dialog);
        QVERIFY(!warning->isVisible());
        QVERIFY(dialog->property("languageValid").toBool());
        // Empty is fine, one letter is not, two are
        language->setProperty("text", QStringLiteral("e"));
        QTRY_VERIFY(!dialog->property("languageValid").toBool());
        QTRY_VERIFY(warning->isVisible());
        language->setProperty("text", QStringLiteral("en"));
        QTRY_VERIFY(dialog->property("languageValid").toBool());
        QTRY_VERIFY(!warning->isVisible());
        language->setProperty("text", QString());
        QVERIFY(dialog->property("languageValid").toBool());
    }

    // Upload and delete act on the item's own file, so the dialog lists that version's subtitles even when another version comes first
    void theEditSubtitlesDialogListsTheItemsOwnVersion()
    {
        Ui ui(m_home->path());
        ui.serveMovie(QStringLiteral("movie_item_versions"));
        QJsonObject movie = QJsonDocument::fromJson(ui.server.itemsById.value(kMovieId)).object();
        const QJsonArray sources = movie.value(QStringLiteral("MediaSources")).toArray();
        // The item's own file second, its English subtitle external so it can be deleted
        QJsonObject own = sources.at(0).toObject();
        QJsonArray streams = own.value(QStringLiteral("MediaStreams")).toArray();
        for (qsizetype i = 0; i < streams.size(); ++i) {
            QJsonObject stream = streams.at(i).toObject();
            if (stream.value(QStringLiteral("Index")).toInt() != 5)
                continue;
            stream.insert(QStringLiteral("IsExternal"), true);
            streams.replace(i, stream);
        }
        own.insert(QStringLiteral("MediaStreams"), streams);
        movie.insert(QStringLiteral("MediaSources"), QJsonArray{sources.at(1), own});
        ui.server.itemsById.insert(kMovieId, QJsonDocument(movie).toJson(QJsonDocument::Compact));
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openDetails(ui, kMovieId);
        QVERIFY(page);
        QObject *edit = page->findChild<QObject *>(QStringLiteral("editSubtitlesAction"));
        QVERIFY(edit);
        QTRY_VERIFY(edit->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(edit, "trigger"));
        QQuickItem *row = nullptr;
        QTRY_VERIFY((row = ui.item(QStringLiteral("subtitleRow_0"))) != nullptr);
        QStringList texts;
        for (QQuickItem *label : allItems(row)) {
            if (label->inherits("QQuickText"))
                texts << label->property("text").toString();
        }
        QVERIFY2(texts.contains(QStringLiteral("Italian SRT")), qPrintable(texts.join(u'|')));
        // The delete of the own file's external track names the item and that track
        QQuickItem *trackDelete = ui.item(QStringLiteral("subtitleDelete_5"));
        QVERIFY(trackDelete);
        QTRY_VERIFY(trackDelete->isVisible());
        QVERIFY(!ui.item(QStringLiteral("subtitleDelete_3")));
        ui.clickCenter(trackDelete);
        QObject *deleteDialog = ui.popup(QStringLiteral("deleteSubtitleDialog"));
        QObject *confirmDelete = ui.popup(QStringLiteral("confirmDeleteSubtitle"));
        QVERIFY(deleteDialog && confirmDelete);
        QTRY_VERIFY(deleteDialog->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(confirmDelete, "trigger"));
        QTRY_VERIFY(!ui.server.subtitleDeletes.isEmpty());
        const QByteArray route = ui.server.subtitleDeletes.constLast();
        QVERIFY2(route.contains(QByteArray(kMovieId.toLatin1() + "/Subtitles/5")),
                 route.constData());
    }

    void theDetailsPageIdentifiesAMovie()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        QVERIFY(ui.openLibraryTile(kMovies));
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = Ui::itemIn(ui.item(QStringLiteral("libraryPage")),
                                       QStringLiteral("mediaCard_") + kMovieId))
                    != nullptr);
        ui.clickCenter(card);
        QTRY_VERIFY(ui.item(QStringLiteral("itemDetailsPage")) != nullptr);
        QTRY_VERIFY(ui.showsText(QStringLiteral("Cast and Crew")));
        QQuickItem *page = ui.item(QStringLiteral("itemDetailsPage"));
        QVERIFY(page);
        QObject *identify = page->findChild<QObject *>(QStringLiteral("identifyAction"));
        QVERIFY(identify);
        QTRY_VERIFY(identify->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(identify, "trigger"));
        QQuickItem *row = nullptr;
        QTRY_VERIFY((row = ui.item(QStringLiteral("identifyRow_0"))) != nullptr);
        QTRY_VERIFY(!ui.server.remoteSearchBodies.isEmpty());
        QVERIFY(ui.server.remoteSearchBodies.constLast().contains("Arcturus"));
        QVERIFY(ui.server.remoteSearchBodies.constLast().contains("\"Year\":2012"));
        QCOMPARE(ui.server.remoteSearchRoutes.constLast(),
                 QByteArrayLiteral("/jellyfin/Items/RemoteSearch/Movie"));
        QTRY_VERIFY(ui.item(QStringLiteral("identifyYear"))->isVisible());
        // The name fills the row it shares with Search
        QQuickItem *name = ui.item(QStringLiteral("identifyName"));
        QQuickItem *search = ui.item(QStringLiteral("identifySearch"));
        QVERIFY(name && search);
        QVERIFY(name->width() > gridUnitOf(ui) * 12);
        QVERIFY(qAbs(name->mapToScene(QPointF(0, 0)).y() - search->mapToScene(QPointF(0, 0)).y())
                < gridUnitOf(ui));
        // A click selects a result, Return hands the focus to Apply Match (a button of the footer, with Cancel), and nothing goes to the server before it is pressed
        QObject *apply = ui.popup(QStringLiteral("identifyApply"));
        QVERIFY(apply);
        QVERIFY(!apply->property("enabled").toBool());
        ui.clickCenter(row);
        QTRY_VERIFY(apply->property("enabled").toBool());
        QVERIFY(ui.server.remoteSearchApplies.isEmpty());
        QQuickItem *results = ui.item(QStringLiteral("identifyResults"));
        QVERIFY(results);
        results->forceActiveFocus();
        QTRY_VERIFY(results->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Return);
        QQuickItem *applyButton = nullptr;
        QTRY_VERIFY((applyButton = footerButtonOf(ui, QStringLiteral("identifyDialog"),
                                                  QStringLiteral("identifyApply")))
                        != nullptr
                    && applyButton->hasActiveFocus());
        QVERIFY(ui.server.remoteSearchApplies.isEmpty());
        QVERIFY(QMetaObject::invokeMethod(applyButton, "click"));
        QTRY_VERIFY(!ui.server.remoteSearchApplies.isEmpty());
        QVERIFY(ui.server.remoteSearchApplies.constLast().contains("\"Tmdb\":\"123\""));
    }

    // A collection is identified on its own route by its name alone: the dialog has no year, and an applied match reads the page again
    void theDetailsPageIdentifiesACollection()
    {
        Ui ui(m_home->path());
        ui.serveShow();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openDetails(ui, kBoxSetId);
        QVERIFY(page);
        QObject *identify = page->findChild<QObject *>(QStringLiteral("identifyAction"));
        QVERIFY(identify);
        QTRY_VERIFY(identify->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(identify, "trigger"));
        QTRY_COMPARE(ui.server.remoteSearchRoutes.size(), 1);
        QCOMPARE(ui.server.remoteSearchRoutes.constLast(),
                 QByteArrayLiteral("/jellyfin/Items/RemoteSearch/BoxSet"));
        const QJsonObject info = QJsonDocument::fromJson(ui.server.remoteSearchBodies.constLast())
                                     .object()
                                     .value(QStringLiteral("SearchInfo"))
                                     .toObject();
        QCOMPARE(info.value(QStringLiteral("Name")).toString(),
                 QStringLiteral("Semaphore Collection"));
        QVERIFY(!info.contains(QStringLiteral("Year")));
        QObject *dialog = page->findChild<QObject *>(QStringLiteral("identifyDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QQuickItem *year = ui.item(QStringLiteral("identifyYear"));
        QVERIFY(year);
        QVERIFY(!year->isVisible());
        QTRY_VERIFY(ui.item(QStringLiteral("identifyRow_0")) != nullptr);
        QTRY_VERIFY(!dialog->property("searching").toBool());
        const QByteArray detailsQuery = QByteArray("ids=") + kBoxSetId.toLatin1();
        const auto detailsReads = [&] {
            return std::count_if(
                ui.server.itemsRoutes.cbegin(), ui.server.itemsRoutes.cend(),
                [&](const QByteArray &route) { return route.contains(detailsQuery); });
        };
        const auto readsBefore = detailsReads();
        QVERIFY(QMetaObject::invokeMethod(dialog, "applyResult", Q_ARG(QVariant, 0)));
        QTRY_COMPARE(ui.server.remoteSearchApplies.size(), 1);
        QTRY_VERIFY(!dialog->property("opened").toBool());
        QTRY_VERIFY(detailsReads() > readsBefore);
    }

    // An administrator identifies a person from the person page, by name alone, on the Person route
    void aPersonPageIdentifiesThePerson()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openDetails(ui, kMovieId));
        const QString personId = QStringLiteral("a1b2c3d4e5f60718293a4b5c6d7e8f01");
        QVERIFY(
            QMetaObject::invokeMethod(ui.window, "openPerson", Q_ARG(QVariant, personId),
                                      Q_ARG(QVariant, QStringLiteral("Mira Vale")),
                                      Q_ARG(QVariant, QVariant::fromValue(ui.currentDetails()))));
        QQuickItem *personPage = nullptr;
        QTRY_VERIFY((personPage = ui.item(QStringLiteral("personPage"))) != nullptr);
        QObject *identify =
            personPage->findChild<QObject *>(QStringLiteral("identifyPersonAction"));
        QVERIFY(identify);
        QTRY_VERIFY(identify->property("visible").toBool());
        QCOMPARE(identify->property("text").toString(), QStringLiteral("Identify…"));
        QVERIFY(QMetaObject::invokeMethod(identify, "trigger"));
        QTRY_COMPARE(ui.server.remoteSearchRoutes.size(), 1);
        QCOMPARE(ui.server.remoteSearchRoutes.constLast(),
                 QByteArrayLiteral("/jellyfin/Items/RemoteSearch/Person"));
        const QJsonObject body =
            QJsonDocument::fromJson(ui.server.remoteSearchBodies.constLast()).object();
        QCOMPARE(body.value(QStringLiteral("ItemId")).toString(), personId);
        const QJsonObject info = body.value(QStringLiteral("SearchInfo")).toObject();
        QCOMPARE(info.value(QStringLiteral("Name")).toString(), QStringLiteral("Mira Vale"));
        QVERIFY(!info.contains(QStringLiteral("Year")));
        QTRY_VERIFY(!ui.server.metadataEditorRequests.isEmpty());
        QCOMPARE(ui.server.metadataEditorRequests.constLast(),
                 "/jellyfin/Items/" + personId.toLatin1() + "/MetadataEditor");
        QObject *dialog = personPage->findChild<QObject *>(QStringLiteral("identifyDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        // The details page below has a dialog of its own: this one's items are looked for inside it
        auto *content = dialog->property("contentItem").value<QQuickItem *>();
        QQuickItem *dialogRoot = content ? content->parentItem() : nullptr;
        QVERIFY(dialogRoot);
        QQuickItem *year = Ui::itemIn(dialogRoot, QStringLiteral("identifyYear"));
        QVERIFY(year);
        QVERIFY(!year->isVisible());
        QTRY_VERIFY(Ui::itemIn(dialogRoot, QStringLiteral("identifyRow_0")) != nullptr);
        QTRY_VERIFY(!dialog->property("searching").toBool());
        QVERIFY(QMetaObject::invokeMethod(dialog, "applyResult", Q_ARG(QVariant, 0)));
        QTRY_COMPARE(ui.server.remoteSearchApplies.size(), 1);
        QTRY_VERIFY(!dialog->property("opened").toBool());
        // The page stays, with the name it was opened with
        QCOMPARE(ui.currentDetails(), personPage);
    }

    // The provider row lists the server's providers, a kind other than the item's in parentheses, and an id typed there searches with no name
    void theIdentifyDialogSearchesByProviderId()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openDetails(ui, kMovieId);
        QVERIFY(page);
        QObject *identify = page->findChild<QObject *>(QStringLiteral("identifyAction"));
        QVERIFY(identify);
        QTRY_VERIFY(identify->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(identify, "trigger"));
        QObject *dialog = page->findChild<QObject *>(QStringLiteral("identifyDialog"));
        QVERIFY(dialog);
        QQuickItem *row = nullptr;
        QTRY_VERIFY((row = ui.item(QStringLiteral("identifyProviderRow"))) != nullptr
                    && row->isVisible());
        QQuickItem *box = ui.item(QStringLiteral("identifyProvider"));
        QQuickItem *id = ui.item(QStringLiteral("identifyProviderId"));
        QQuickItem *name = ui.item(QStringLiteral("identifyName"));
        QQuickItem *search = ui.item(QStringLiteral("identifySearch"));
        QVERIFY(box && id && name && search);
        QCOMPARE(choiceTexts(box),
                 (QStringList{QStringLiteral("TheMovieDb"), QStringLiteral("IMDb"),
                              QStringLiteral("TheMovieDb Box Set (Collection)"),
                              QStringLiteral("MusicBrainz Album")}));
        QTRY_VERIFY(!dialog->property("searching").toBool());
        QCOMPARE(ui.server.remoteSearchBodies.size(), 1);
        box->setProperty("currentIndex", 1);
        name->setProperty("text", QString());
        QTRY_VERIFY(!search->property("enabled").toBool());
        id->setProperty("text", QStringLiteral(" tt0123456 "));
        QTRY_VERIFY(search->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(search, "click"));
        QTRY_COMPARE(ui.server.remoteSearchBodies.size(), 2);
        const QJsonObject info = QJsonDocument::fromJson(ui.server.remoteSearchBodies.constLast())
                                     .object()
                                     .value(QStringLiteral("SearchInfo"))
                                     .toObject();
        QVERIFY(!info.contains(QStringLiteral("Name")));
        QCOMPARE(info.value(QStringLiteral("ProviderIds")).toObject(),
                 (QJsonObject{{QStringLiteral("Imdb"), QStringLiteral("tt0123456")}}));
    }

    // Without the server's providers the dialog has no provider row, and a search needs a name again
    void theProviderRowHidesWithoutAList()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        ui.server.metadataEditorStatus = 403;
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openDetails(ui, kMovieId);
        QVERIFY(page);
        QObject *identify = page->findChild<QObject *>(QStringLiteral("identifyAction"));
        QVERIFY(identify);
        QTRY_VERIFY(identify->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(identify, "trigger"));
        QObject *dialog = page->findChild<QObject *>(QStringLiteral("identifyDialog"));
        QVERIFY(dialog);
        QTRY_COMPARE(ui.server.metadataEditorRequests.size(), 1);
        QTRY_VERIFY(!dialog->property("providersWanted").toBool());
        QTRY_VERIFY(!dialog->property("searching").toBool());
        QQuickItem *row = ui.item(QStringLiteral("identifyProviderRow"));
        QQuickItem *name = ui.item(QStringLiteral("identifyName"));
        QQuickItem *search = ui.item(QStringLiteral("identifySearch"));
        QVERIFY(row && name && search);
        QVERIFY(!row->isVisible());
        QVERIFY(search->property("enabled").toBool());
        name->setProperty("text", QString());
        QTRY_VERIFY(!search->property("enabled").toBool());
    }

    // The soft fade behind the title follows the text: a window wider than the reading column moves both alike, and the fade's middle stays over the text
    void theCornerFadeStaysBehindTheTitleAtEveryWidth()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(ui.opensWindowOfWidth(1400));
        QVERIFY(openDetails(ui, kMovieId));
        QQuickItem *fade = ui.item(QStringLiteral("detailsCornerFade"));
        QQuickItem *text = ui.item(QStringLiteral("detailsHeroText"));
        QVERIFY(fade && text);
        // The scale of the shape keeps the middle of its bottom edge in place: that is the centre of the ellipse
        const auto offset = [&] {
            const qreal centre = fade->mapToScene(QPointF(fade->width() / 2, fade->height())).x();
            return centre - text->mapToScene(QPointF(0, 0)).x();
        };
        // The middle of the text, once the page has laid it out, in a window as wide as the reading column and in one far wider
        const auto centredOnTheText = [&] {
            const qreal width = fade->property("textWidth").toReal();
            return fade->isVisible() && width > 0 && qAbs(offset() - width / 2) < 1;
        };
        QTRY_VERIFY2(centredOnTheText(), qPrintable(QString::number(offset())));
        const qreal wide = offset();
        QVERIFY(ui.opensWindowOfWidth(2560));
        QTRY_VERIFY2(centredOnTheText() && qAbs(offset() - wide) < 1,
                     qPrintable(QStringLiteral("%1 then %2").arg(wide).arg(offset())));
    }

    void theDetailsPageEditsImages()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        QVERIFY(ui.openLibraryTile(kMovies));
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = Ui::itemIn(ui.item(QStringLiteral("libraryPage")),
                                       QStringLiteral("mediaCard_") + kMovieId))
                    != nullptr);
        ui.clickCenter(card);
        QTRY_VERIFY(ui.item(QStringLiteral("itemDetailsPage")) != nullptr);
        QTRY_VERIFY(ui.showsText(QStringLiteral("Cast and Crew")));
        QQuickItem *page = ui.item(QStringLiteral("itemDetailsPage"));
        QVERIFY(page);
        QObject *edit = page->findChild<QObject *>(QStringLiteral("editImagesAction"));
        QVERIFY(edit);
        QTRY_VERIFY(edit->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(edit, "trigger"));
        // The images open as a page above the details page, with one section per type and its Upload button
        QTRY_VERIFY(ui.item(QStringLiteral("editImagesPage")) != nullptr);
        QTRY_VERIFY(ui.item(QStringLiteral("editImageUpload_Primary")) != nullptr);
        QCOMPARE(ui.currentDetails(), ui.item(QStringLiteral("editImagesPage")));
        // A tiny valid PNG goes through the signature check and the upload route
        const QString path = m_home->filePath(QStringLiteral("image.png"));
        QImage image(2, 2, QImage::Format_ARGB32);
        image.fill(Qt::red);
        QVERIFY(image.save(path));
        QSignalSpy imageUpdated(&ui.controller, &ConnectionController::itemImageUpdated);
        QVERIFY(ui.controller.uploadImage(kMovieId, QStringLiteral("Primary"), -1,
                                          QUrl::fromLocalFile(path)));
        QTRY_COMPARE(imageUpdated.size(), 1);
        QTRY_VERIFY(!ui.server.imageUploads.isEmpty());
        QVERIFY(ui.server.imageUploads.constLast().contains("/Images/Primary"));
        QVERIFY(ui.server.imageUploads.constLast().contains("image/png"));
        // Delete asks first: the prompt names the action, and only its Delete sends the request
        QQuickItem *posterDelete = nullptr;
        QTRY_VERIFY((posterDelete = ui.item(QStringLiteral("editImageDelete_Primary"))) != nullptr
                    && posterDelete->isVisible() && posterDelete->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(posterDelete, "click"));
        QObject *deleteDialog = ui.popup(QStringLiteral("deleteImageDialog"));
        QVERIFY(deleteDialog);
        QTRY_VERIFY(deleteDialog->property("opened").toBool());
        QVERIFY(ui.server.imageDeletes.isEmpty());
        QObject *confirmDelete = ui.popup(QStringLiteral("confirmDeleteImage"));
        QVERIFY(confirmDelete);
        QVERIFY(QMetaObject::invokeMethod(confirmDelete, "trigger"));
        QTRY_VERIFY(!ui.server.imageDeletes.isEmpty());
        QVERIFY(ui.server.imageDeletes.constLast().contains("/Images/Primary"));
        // The page and the details page below it read what changed
        QTRY_VERIFY(ui.server.itemImageRoutes.size() >= 3);
    }

    void theEditImagesPageListsEveryImageAndMovesBackdrops()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openEditImagesPage(ui);
        QVERIFY(page);
        // One card per image of the fixture, the type with several naming its place
        for (const char *name :
             {"editImageCard_Primary", "editImageCard_Backdrop_0", "editImageCard_Backdrop_1",
              "editImageCard_Backdrop_2", "editImageCard_Logo", "editImageCard_Box"})
            QVERIFY2(ui.item(QString::fromLatin1(name)) != nullptr, name);
        QVERIFY(ui.item(QStringLiteral("editImageCard_Backdrop_3")) == nullptr);
        // A type with no image says so and can still be filled
        QVERIFY(ui.item(QStringLiteral("editImagesNone_Banner")) != nullptr);
        QVERIFY(ui.item(QStringLiteral("editImagesNone_Banner"))->isVisible());
        QVERIFY(!ui.item(QStringLiteral("editImagesNone_Primary"))->isVisible());
        QVERIFY(ui.item(QStringLiteral("editImageUpload_Banner")) != nullptr);
        QVERIFY(ui.item(QStringLiteral("editImageUpload_Art"))->isEnabled());
        // Only a type with several images can be reordered
        QQuickItem *primaryEarlier = ui.item(QStringLiteral("editImageEarlier_Primary_-1"));
        QVERIFY(primaryEarlier);
        QVERIFY(!primaryEarlier->isVisible());
        QVERIFY(ui.item(QStringLiteral("editImageEarlier_Backdrop_0"))->isVisible());
        // The end of the order has nowhere to go
        QVERIFY(!ui.item(QStringLiteral("editImageEarlier_Backdrop_0"))->isEnabled());
        QVERIFY(ui.item(QStringLiteral("editImageLater_Backdrop_0"))->isEnabled());
        QVERIFY(ui.item(QStringLiteral("editImageEarlier_Backdrop_2"))->isEnabled());
        QVERIFY(!ui.item(QStringLiteral("editImageLater_Backdrop_2"))->isEnabled());
        // A thumbnail is the server's image URL of that very backdrop: its index and its tag
        QQuickItem *thumbnail = Ui::itemIn(ui.item(QStringLiteral("editImageCard_Backdrop_1")),
                                           QStringLiteral("editImageThumbnail"));
        QVERIFY(thumbnail);
        const QUrl source = thumbnail->property("source").toUrl();
        QVERIFY(source.path().endsWith(QStringLiteral("/Images/Backdrop")));
        const QUrlQuery sourceQuery(source);
        QCOMPARE(sourceQuery.queryItemValue(QStringLiteral("imageIndex")), QStringLiteral("1"));
        QCOMPARE(sourceQuery.queryItemValue(QStringLiteral("tag")),
                 QStringLiteral("bbbb1111bbbb1111bbbb1111bbbb1111"));
        QVERIFY(Kinefin::JellyfinClient::isServerImageUrl(
            ui.controller.playbackClient().serverUrl(), source));

        // Moving a backdrop later swaps it with the next one, and the page reads the list again
        const qsizetype listed = ui.server.itemImageRoutes.size();
        QVERIFY(QMetaObject::invokeMethod(ui.item(QStringLiteral("editImageLater_Backdrop_0")),
                                          "click"));
        QTRY_VERIFY(!ui.server.imageMoves.isEmpty());
        QVERIFY(ui.server.imageMoves.constLast().endsWith("/Images/Backdrop/0/Index?newIndex=1"));
        QTRY_VERIFY(ui.server.itemImageRoutes.size() > listed);
        QTRY_VERIFY(!page->property("writing").toBool());
        QTRY_VERIFY(!page->property("loading").toBool());
        QVERIFY(showImageAt(ui, QStringLiteral("Backdrop"), 2));
        QVERIFY(ui.item(QStringLiteral("editImageEarlier_Backdrop_2"))->isVisible());
        QVERIFY(QMetaObject::invokeMethod(ui.item(QStringLiteral("editImageEarlier_Backdrop_2")),
                                          "click"));
        QTRY_COMPARE(ui.server.imageMoves.size(), 2);
        QVERIFY(ui.server.imageMoves.constLast().endsWith("/Images/Backdrop/2/Index?newIndex=1"));
        QTRY_VERIFY(!page->property("writing").toBool());
        QTRY_VERIFY(!page->property("loading").toBool());

        // A failed move says so and lets the user try again
        ui.server.imageWriteStatus = 500;
        QVERIFY(showImageAt(ui, QStringLiteral("Backdrop"), 0));
        QVERIFY(QMetaObject::invokeMethod(ui.item(QStringLiteral("editImageLater_Backdrop_0")),
                                          "click"));
        QTRY_COMPARE(ui.server.imageMoves.size(), 3);
        QTRY_VERIFY(!page->property("writing").toBool());
        QTRY_VERIFY(!page->property("loading").toBool());
        ui.server.imageWriteStatus = 204;

        // A backdrop is deleted by its index, after the question
        QVERIFY(showImageAt(ui, QStringLiteral("Backdrop"), 1));
        QQuickItem *drop = ui.item(QStringLiteral("editImageDelete_Backdrop_1"));
        QVERIFY(drop);
        QVERIFY(drop->isVisible());
        QVERIFY(QMetaObject::invokeMethod(drop, "click"));
        QObject *deleteDialog = ui.popup(QStringLiteral("deleteImageDialog"));
        QVERIFY(deleteDialog);
        QTRY_VERIFY(deleteDialog->property("opened").toBool());
        QVERIFY(ui.server.imageDeletes.isEmpty());
        QObject *confirmDelete = ui.popup(QStringLiteral("confirmDeleteImage"));
        QVERIFY(confirmDelete);
        QVERIFY(QMetaObject::invokeMethod(confirmDelete, "trigger"));
        QTRY_VERIFY(!ui.server.imageDeletes.isEmpty());
        QVERIFY(ui.server.imageDeletes.constLast().endsWith("/Images/Backdrop/1"));
    }

    // A card shows one image of its type: a type with several says which one, steps through them and offers the buttons of the image in view only
    void theEditImagesCardOfATypeWithSeveralImagesStepsThroughThem()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openEditImagesPage(ui));
        const auto text = [&ui](const char *name) {
            QQuickItem *item = ui.item(QString::fromLatin1(name));
            return item ? item->property("text").toString() : QString();
        };
        const auto shows = [&ui](const char *name) {
            QQuickItem *item = ui.item(QString::fromLatin1(name));
            return item && item->isVisible();
        };
        const auto click = [&ui](const char *name) {
            QQuickItem *item = ui.item(QString::fromLatin1(name));
            return item && QMetaObject::invokeMethod(item, "click");
        };
        // The first backdrop is in view with its place and its size
        QCOMPARE(text("editImagesPlace_Backdrop"), QStringLiteral("1 of 3"));
        QVERIFY(shows("editImageCard_Backdrop_0"));
        QVERIFY(!shows("editImageCard_Backdrop_1"));
        QVERIFY(shows("editImageDelete_Backdrop_0"));
        QVERIFY(!shows("editImageDelete_Backdrop_1"));
        QVERIFY(text("editImageInfo_Backdrop").contains(QStringLiteral("1920")));
        // Both stay enabled at the ends, where a disabled button would drop the keyboard focus
        QVERIFY(ui.item(QStringLiteral("editImagePrevious_Backdrop"))->isEnabled());
        QVERIFY(ui.item(QStringLiteral("editImageNext_Backdrop"))->isEnabled());
        // Next brings the following one into the same place of the card, with its own buttons
        QVERIFY(click("editImageNext_Backdrop"));
        QTRY_COMPARE(text("editImagesPlace_Backdrop"), QStringLiteral("2 of 3"));
        QVERIFY(!shows("editImageCard_Backdrop_0"));
        QVERIFY(shows("editImageCard_Backdrop_1"));
        QVERIFY(!shows("editImageDelete_Backdrop_0"));
        QVERIFY(shows("editImageDelete_Backdrop_1"));
        QVERIFY(ui.item(QStringLiteral("editImagePrevious_Backdrop"))->isEnabled());
        QVERIFY(click("editImageNext_Backdrop"));
        QTRY_COMPARE(text("editImagesPlace_Backdrop"), QStringLiteral("3 of 3"));
        QVERIFY(shows("editImageCard_Backdrop_2"));
        QVERIFY(text("editImageInfo_Backdrop").contains(QStringLiteral("1280")));
        // Past the last comes the first, and before the first the last
        QVERIFY(click("editImageNext_Backdrop"));
        QTRY_COMPARE(text("editImagesPlace_Backdrop"), QStringLiteral("1 of 3"));
        QVERIFY(click("editImagePrevious_Backdrop"));
        QTRY_COMPARE(text("editImagesPlace_Backdrop"), QStringLiteral("3 of 3"));
        QVERIFY(click("editImagePrevious_Backdrop"));
        QTRY_COMPARE(text("editImagesPlace_Backdrop"), QStringLiteral("2 of 3"));
        // A type with one image has nothing to step through and no place, and a type with none keeps the line of its size
        QVERIFY(!shows("editImagePrevious_Primary"));
        QVERIFY(!shows("editImagesPlace_Primary"));
        QVERIFY(text("editImageInfo_Primary").contains(QStringLiteral("2000")));
        QVERIFY(ui.item(QStringLiteral("editImageInfo_Banner")) != nullptr);
        QVERIFY(text("editImageInfo_Banner").isEmpty());
        QCOMPARE(ui.item(QStringLiteral("editImageInfo_Banner"))->height(),
                 ui.item(QStringLiteral("editImageInfo_Primary"))->height());
    }

    // The cards are a grid that follows the width of the page: several on a row in a wide window, stacked in a narrow one, all of one size and inside the page
    void theEditImagesCardsFollowTheWidthOfThePage()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openEditImagesPage(ui);
        QVERIFY(page);
        const qreal minimum = page->property("cardMinWidth").toReal();
        QVERIFY(minimum > 0);
        const QString prefix = QStringLiteral("editImagesGroup_");
        QVERIFY(ui.itemsStartingWith(prefix).size() >= 7);
        const auto card = [&ui, &prefix](const char *type) {
            return ui.item(prefix + QLatin1String(type));
        };
        const auto topLeft = [](QQuickItem *item) { return item->mapToScene(QPointF(0, 0)); };
        // The cards that stand on the row of the first one
        const auto onFirstRow = [&] {
            qsizetype count = 0;
            for (QQuickItem *item : ui.itemsStartingWith(prefix)) {
                if (qAbs(topLeft(item).y() - topLeft(card("Primary")).y()) < 1)
                    ++count;
            }
            return count;
        };
        // Every card is as wide and as high as the first and lies between the edges of the page
        const auto even = [&] {
            QQuickItem *first = card("Primary");
            const QRectF pageRect = page->mapRectToScene(page->boundingRect());
            for (QQuickItem *item : ui.itemsStartingWith(prefix)) {
                const QRectF rect = item->mapRectToScene(item->boundingRect());
                if (qAbs(item->width() - first->width()) >= 1
                    || qAbs(item->height() - first->height()) >= 1 || rect.left() < pageRect.left()
                    || rect.right() > pageRect.right() + 0.5)
                    return false;
            }
            return first->width() > 0 && first->height() > 0;
        };
        // The buttons of a card lose their labels together: the cards have one width
        const auto sameLook = [&ui] {
            for (const QString &kind :
                 {QStringLiteral("editImageUpload_"), QStringLiteral("editImageSearch_")}) {
                const QList<QQuickItem *> buttons = ui.itemsStartingWith(kind);
                for (QQuickItem *button : buttons) {
                    if (button->property("display") != buttons.constFirst()->property("display"))
                        return false;
                }
            }
            return true;
        };

        // A wide window: the second card stands to the right of the first, on its row and clear of it
        QVERIFY(ui.opensWindowOfWidth(int(minimum * 3) + 400));
        QTRY_VERIFY(onFirstRow() > 1);
        QTRY_VERIFY(qAbs(topLeft(card("Backdrop")).y() - topLeft(card("Primary")).y()) < 1
                    && topLeft(card("Backdrop")).x()
                           > topLeft(card("Primary")).x() + card("Primary")->width());
        QTRY_VERIFY(even());
        QVERIFY(sameLook());
        // A movie is not a person: it offers every type, and its cards keep their padding, their border, their title and the short wide frame
        QVERIFY(!page->property("single").toBool());
        QVERIFY(stringsOf(page->property("imageTypes")).isEmpty());
        QQuickItem *primary = card("Primary");
        QVERIFY(primary->property("padding").toReal() > 0);
        QCOMPARE(QQmlProperty(primary, QStringLiteral("border.width")).read().toInt(), 1);
        bool titled = false;
        for (QQuickItem *item : allItems(primary)) {
            titled = titled
                     || (item->inherits("QQuickText")
                         && item->property("text").toString() == QLatin1String("Primary")
                         && item->isVisible());
        }
        QVERIFY(titled);
        const QQuickItem *picture = Ui::itemIn(primary, QStringLiteral("editImageCard_Primary"));
        QVERIFY(picture && picture->parentItem());
        const qreal frameHeight = picture->parentItem()->height();
        QVERIFY2(qAbs(frameHeight - page->property("previewHeight").toReal()) <= 0.5,
                 qPrintable(QString::number(frameHeight)));
        // A narrow one: one column, each card under the one before it at the same left edge
        QVERIFY(ui.opensWindowOfWidth(ui.window->minimumWidth()));
        QTRY_COMPARE(onFirstRow(), 1);
        QTRY_VERIFY(qAbs(topLeft(card("Backdrop")).x() - topLeft(card("Primary")).x()) < 1
                    && topLeft(card("Backdrop")).y()
                           >= topLeft(card("Primary")).y() + card("Primary")->height());
        QTRY_VERIFY(even());
        QVERIFY(sameLook());
    }

    void theEditImagesPageOffersARetryWhenTheListFails()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        ui.server.itemImagesStatus = 500;
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openEditImagesPage(ui, false));
        QQuickItem *error = nullptr;
        QTRY_VERIFY((error = ui.item(QStringLiteral("editImagesError"))) != nullptr
                    && error->isVisible());
        QVERIFY(ui.item(QStringLiteral("editImageCard_Primary")) == nullptr);
        ui.server.itemImagesStatus = 200;
        QVERIFY(ui.clickButton(QStringLiteral("Retry")));
        QTRY_VERIFY(ui.item(QStringLiteral("editImageCard_Primary")) != nullptr);
        QTRY_VERIFY(!error->isVisible());
    }

    void theEditImagesPageLooksForImagesOnline()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *editPage = openEditImagesPage(ui);
        QVERIFY(editPage);
        // Search Online of a type opens the page of the offers for that type, above this one
        QQuickItem *search = ui.item(QStringLiteral("editImageSearch_Backdrop"));
        QVERIFY(search);
        QVERIFY(QMetaObject::invokeMethod(search, "click"));
        QQuickItem *online = nullptr;
        QTRY_VERIFY((online = ui.item(QStringLiteral("remoteImagesPage"))) != nullptr);
        QTRY_COMPARE(ui.currentDetails(), online);
        QTRY_VERIFY(!ui.server.remoteImageRoutes.isEmpty());
        QVERIFY(ui.server.remoteImageRoutes.constFirst().contains("type=Backdrop"));
        QVERIFY(ui.server.remoteImageRoutes.constFirst().contains("limit=24"));
        QQuickItem *tile = nullptr;
        QTRY_VERIFY((tile = ui.item(QStringLiteral("remoteImage_0"))) != nullptr);
        // The fixture offers five pictures
        QVERIFY(ui.item(QStringLiteral("remoteImage_5")) == nullptr);
        // The selectors: the type asked for, and the providers that offer it
        QQuickItem *typeBox = ui.item(QStringLiteral("remoteImagesTypeBox"));
        QVERIFY(typeBox);
        // An item that is no person keeps the box, with its label and every type the providers offer
        QVERIFY(typeBox->isVisible());
        QVERIFY(ui.showsText(QStringLiteral("Image type:")));
        QVERIFY(!online->property("single").toBool());
        QTRY_VERIFY(typeBox->property("count").toInt() >= 2);
        QTRY_COMPARE(typeBox->property("currentText").toString(), QStringLiteral("Backdrop"));
        QQuickItem *providerBox = ui.item(QStringLiteral("remoteImagesProviderBox"));
        QVERIFY(providerBox);
        QTRY_COMPARE(providerBox->property("count").toInt(), 2);
        QCOMPARE(providerBox->property("currentText").toString(), QStringLiteral("All providers"));
        // A tile shows the provider, the size and the language of its picture
        QVERIFY(ui.showsText(QStringLiteral("TheMovieDb")));
        QVERIFY(ui.showsText(QStringLiteral("2000 × 3000 · en")));

        // 57 pictures, 24 a page: the bar pages through them
        QQuickItem *next = ui.item(QStringLiteral("remoteImagesNext"));
        QTRY_VERIFY(next != nullptr && next->isVisible() && next->isEnabled());
        QQuickItem *previous = ui.item(QStringLiteral("remoteImagesPrevious"));
        QVERIFY(previous);
        QVERIFY(!previous->isEnabled());
        QQuickItem *range = ui.item(QStringLiteral("remoteImagesRange"));
        QVERIFY(range);
        QCOMPARE(range->property("text").toString(), QStringLiteral("1 to 24 of 57"));
        QVERIFY(QMetaObject::invokeMethod(next, "click"));
        QTRY_VERIFY(ui.server.remoteImageRoutes.constLast().contains("startIndex=24"));
        QTRY_COMPARE(range->property("text").toString(), QStringLiteral("25 to 48 of 57"));
        QTRY_VERIFY(previous->isEnabled());

        // A provider and the languages start again from the first page
        QVERIFY(QMetaObject::invokeMethod(providerBox, "activated", Q_ARG(int, 1)));
        QTRY_VERIFY(ui.server.remoteImageRoutes.constLast().contains("providerName=TheMovieDb"));
        QVERIFY(ui.server.remoteImageRoutes.constLast().contains("startIndex=0"));
        QQuickItem *languages = ui.item(QStringLiteral("remoteImagesAllLanguages"));
        QVERIFY(languages);
        QVERIFY(QMetaObject::invokeMethod(languages, "click"));
        QTRY_VERIFY(ui.server.remoteImageRoutes.constLast().contains("includeAllLanguages=true"));
        // The new list, not the one that went: the offers are Ready before a tile is chosen
        const auto offersReady = [online] {
            QObject *offers = online->property("offers").value<QObject *>();
            return offers
                   && offers->property("status").toInt() == int(Kinefin::RemoteImagesModel::Ready);
        };
        QTRY_VERIFY(offersReady());
        QTRY_VERIFY((tile = ui.item(QStringLiteral("remoteImage_0"))) != nullptr);

        // Choosing a picture has the server download it as a backdrop, and the page goes back
        QVERIFY(ui.server.remoteImageDownloads.isEmpty());
        QVERIFY(QMetaObject::invokeMethod(tile, "click"));
        QTRY_VERIFY(!ui.server.remoteImageDownloads.isEmpty());
        QVERIFY(ui.server.remoteImageDownloads.constFirst().contains("type=Backdrop"));
        QVERIFY(ui.server.remoteImageDownloads.constFirst().contains(QUrl::toPercentEncoding(
            QStringLiteral("https://image.tmdb.org/t/p/original/poster-a.jpg"))));
        QTRY_COMPARE(ui.currentDetails(), editPage);
        // The list is read again, and nothing else was downloaded
        QTRY_VERIFY(ui.server.itemImageRoutes.size() >= 2);
        QCOMPARE(ui.server.remoteImageDownloads.size(), 1);
    }

    void theOnlineImagesPageDownloadsWithTheKeyboard()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *editPage = openEditImagesPage(ui);
        QVERIFY(editPage);
        // The button of the Primary section looks for the usual first type
        QQuickItem *search = ui.item(QStringLiteral("editImageSearch_Primary"));
        QVERIFY(search);
        QVERIFY(QMetaObject::invokeMethod(search, "click"));
        QQuickItem *grid = nullptr;
        QTRY_VERIFY((grid = ui.item(QStringLiteral("remoteImagesGrid"))) != nullptr);
        QTRY_VERIFY(ui.item(QStringLiteral("remoteImage_1")) != nullptr);
        QVERIFY(ui.server.remoteImageRoutes.constFirst().contains("type=Primary"));
        // The grid is the one tab stop and has the keys at once; the arrows move, Return picks
        QTRY_VERIFY(grid->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Right);
        QTRY_COMPARE(grid->property("currentIndex").toInt(), 1);
        QVERIFY(ui.server.remoteImageDownloads.isEmpty());
        QTest::keyClick(ui.window, Qt::Key_Return);
        // The item has a Primary image: the choice asks before it takes its place, and nothing goes before the answer
        QVERIFY(confirmReplacing(ui));
        QTRY_VERIFY(!ui.server.remoteImageDownloads.isEmpty());
        QCOMPARE(ui.server.remoteImageDownloads.constFirst(),
                 "/jellyfin/Items/" + kMovieId.toLatin1()
                     + "/RemoteImages/Download?type=Primary&imageUrl="
                     + QUrl::toPercentEncoding(
                         QStringLiteral("http://image.tmdb.org/t/p/original/poster-b.jpg")));
        QTRY_COMPARE(ui.currentDetails(), editPage);
    }

    // The drop-downs of Search Online are the shared ChoiceBox: the list that opens is a menu with one menu item per choice, each drawn by a plain label
    void theSearchOnlineBoxesAreChoiceBoxesThatOpenMenus()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *editPage = openEditImagesPage(ui);
        QVERIFY(editPage);
        QQuickItem *search = ui.item(QStringLiteral("editImageSearch_Backdrop"));
        QVERIFY(search);
        QVERIFY(QMetaObject::invokeMethod(search, "click"));
        QTRY_VERIFY(ui.item(QStringLiteral("remoteImage_0")) != nullptr);
        for (const char *name : {"remoteImagesTypeBox", "remoteImagesProviderBox"}) {
            QQuickItem *box = ui.item(QString::fromLatin1(name));
            QVERIFY2(isChoiceBox(box), name);
            QTRY_VERIFY2(box->property("count").toInt() >= 2, name);
            QObject *popup = box->property("popup").value<QObject *>();
            QVERIFY2(popup && popup->inherits("QQuickMenu"), name);
            QVERIFY(QMetaObject::invokeMethod(popup, "open"));
            QTRY_VERIFY2(popup->property("opened").toBool(), name);
            const auto rows = [popup] {
                QList<QQuickItem *> found;
                for (QQuickItem *candidate :
                     allItems(popup->property("contentItem").value<QQuickItem *>())) {
                    if (candidate->inherits("QQuickMenuItem"))
                        found.append(candidate);
                }
                return found;
            };
            QTRY_VERIFY2(rows().size() >= 2, name);
            const QString current = box->property("currentText").toString();
            bool showsCurrent = false;
            for (QQuickItem *row : rows()) {
                const QString text = row->property("text").toString();
                showsCurrent = showsCurrent || text == current;
                int drawn = 0;
                for (QQuickItem *part : allItems(row)) {
                    if (part->inherits("QQuickText") && part->property("text").toString() == text) {
                        QVERIFY2(showsPlainText(part), name);
                        ++drawn;
                    }
                }
                QVERIFY2(drawn >= 1, qPrintable(text));
            }
            QVERIFY2(showsCurrent, name);
            QVERIFY(Ui::closeMenu(popup));
        }
    }

    // The page's bar has no Search Online: each section of a type has its own button, which opens the offers for that type
    void theEditImagesBarHasNoSearchOnlineWhileEachSectionHasOne()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openEditImagesPage(ui);
        QVERIFY(page);
        QQuickItem *toolbar = ui.item(QStringLiteral("editImagesToolbar"));
        QVERIFY(toolbar);
        QQmlListReference actions(toolbar, "actions");
        QVERIFY(actions.isValid());
        QCOMPARE(actions.count(), 0);
        QVERIFY(page->findChild<QObject *>(QStringLiteral("editImagesSearchOnline")) == nullptr);
        for (QQuickItem *part : allItems(toolbar))
            QVERIFY2(!part->property("text").toString().contains(QStringLiteral("Search Online")),
                     qPrintable(Ui::describe(part)));
        const QString prefix = QStringLiteral("editImagesGroup_");
        const QList<QQuickItem *> sections = ui.itemsStartingWith(prefix);
        QVERIFY(sections.size() >= 7);
        for (QQuickItem *section : sections) {
            const QString type = section->objectName().mid(prefix.size());
            QQuickItem *button = Ui::itemIn(section, QStringLiteral("editImageSearch_") + type);
            QVERIFY2(button, qPrintable(type));
            QCOMPARE(button->property("text").toString(), QStringLiteral("Search Online…"));
        }
    }

    void aFailedDownloadStaysOnTheOnlineImagesPage()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *editPage = openEditImagesPage(ui);
        QVERIFY(editPage);
        QQuickItem *search = ui.item(QStringLiteral("editImageSearch_Primary"));
        QVERIFY(search);
        QVERIFY(QMetaObject::invokeMethod(search, "click"));
        QQuickItem *tile = nullptr;
        QTRY_VERIFY((tile = ui.item(QStringLiteral("remoteImage_0"))) != nullptr);
        const QQuickItem *online = ui.item(QStringLiteral("remoteImagesPage"));
        QQuickItem *error = ui.item(QStringLiteral("remoteImagesDownloadError"));
        QVERIFY(error);
        QVERIFY(!error->isVisible());
        ui.server.remoteImageDownloadStatus = 500;
        QVERIFY(QMetaObject::invokeMethod(tile, "click"));
        QVERIFY(confirmReplacing(ui));
        QTRY_VERIFY(error->isVisible());
        QTRY_VERIFY(!ui.item(QStringLiteral("remoteImagesDownloading"))->isVisible());
        QCOMPARE(ui.currentDetails(), online);
        const QString message = QStringLiteral(
            "The image could not be downloaded: try another one, or check the connection to the "
            "server");
        QVERIFY(ui.showsText(message));
        // Another try works, and the message goes with it
        ui.server.remoteImageDownloadStatus = 204;
        QVERIFY(QMetaObject::invokeMethod(tile, "click"));
        QVERIFY(confirmReplacing(ui, 1));
        QTRY_COMPARE(ui.currentDetails(), editPage);
        QCOMPARE(ui.server.remoteImageDownloads.size(), 2);
    }

    void theOnlineImagesPageShowsAnEmptyAndAFailedList()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *editPage = openEditImagesPage(ui);
        QVERIFY(editPage);
        ui.server.remoteImagesBody = QByteArrayLiteral("{\"Images\":[],\"TotalRecordCount\":0}");
        QQuickItem *search = ui.item(QStringLiteral("editImageSearch_Logo"));
        QVERIFY(search);
        QVERIFY(QMetaObject::invokeMethod(search, "click"));
        QQuickItem *empty = nullptr;
        QTRY_VERIFY((empty = ui.item(QStringLiteral("remoteImagesEmpty"))) != nullptr
                    && empty->isVisible());
        QVERIFY(ui.item(QStringLiteral("remoteImage_0")) == nullptr);
        QVERIFY(!ui.item(QStringLiteral("remoteImagesPager"))->isVisible());
        // A failed list says so, and Retry asks again
        ui.server.remoteImagesStatus = 500;
        QObject *online = ui.item(QStringLiteral("remoteImagesPage"));
        QVERIFY(online);
        QVERIFY(QMetaObject::invokeMethod(online, "refreshPage"));
        QQuickItem *error = nullptr;
        QTRY_VERIFY((error = ui.item(QStringLiteral("remoteImagesError"))) != nullptr
                    && error->isVisible());
        ui.server.remoteImagesStatus = 200;
        ui.server.remoteImagesBody.clear();
        QVERIFY(ui.clickButton(QStringLiteral("Retry")));
        QTRY_VERIFY(ui.item(QStringLiteral("remoteImage_0")) != nullptr);
        QTRY_VERIFY(!error->isVisible());
    }

    void theOnlineImagesPageShowsProviderTextAsPlainText()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        const QJsonArray images{QJsonObject{
            {QStringLiteral("ProviderName"), QStringLiteral("<b>Evil</b> Provider")},
            {QStringLiteral("Url"), QStringLiteral("https://image.tmdb.org/t/p/original/a.jpg")},
            {QStringLiteral("ThumbnailUrl"),
             QStringLiteral("https://image.tmdb.org/t/p/w154/a.jpg")},
            {QStringLiteral("Width"), 1000},
            {QStringLiteral("Height"), 1500},
            {QStringLiteral("Language"), QStringLiteral("en")}}};
        ui.server.remoteImagesBody =
            QJsonDocument(QJsonObject{{QStringLiteral("Images"), images},
                                      {QStringLiteral("TotalRecordCount"), 1}})
                .toJson(QJsonDocument::Compact);
        ui.server.remoteImageProvidersBody =
            QJsonDocument(
                QJsonArray{QJsonObject{
                    {QStringLiteral("Name"), QStringLiteral("<i>Odd</i>")},
                    {QStringLiteral("SupportedImages"), QJsonArray{QStringLiteral("Primary")}}}})
                .toJson(QJsonDocument::Compact);
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *editPage = openEditImagesPage(ui);
        QVERIFY(editPage);
        QQuickItem *search = ui.item(QStringLiteral("editImageSearch_Primary"));
        QVERIFY(search);
        QVERIFY(QMetaObject::invokeMethod(search, "click"));
        QTRY_VERIFY(ui.item(QStringLiteral("remoteImage_0")) != nullptr);
        QTRY_VERIFY(ui.showsText(QStringLiteral("<b>Evil</b> Provider")));
        int found = 0;
        QVERIFY(ui.notPlainText(QStringLiteral("<b>Evil</b>"), &found).isEmpty());
        QVERIFY(found >= 1);
        // The provider box lists the name as text too
        QQuickItem *providerBox = ui.item(QStringLiteral("remoteImagesProviderBox"));
        QVERIFY(providerBox);
        QTRY_COMPARE(providerBox->property("count").toInt(), 2);
        QObject *popup = providerBox->property("popup").value<QObject *>();
        QVERIFY(popup);
        QVERIFY(QMetaObject::invokeMethod(popup, "open"));
        QTRY_VERIFY(popup->property("opened").toBool());
        QTRY_VERIFY(ui.showsText(QStringLiteral("<i>Odd</i>")));
        QVERIFY(ui.notPlainText(QStringLiteral("<i>Odd</i>"), &found).isEmpty());
        QVERIFY(found >= 1);
        QVERIFY(QMetaObject::invokeMethod(popup, "close"));
    }

    void theEditImagesPagesNeedAnAdministrator()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        ui.server.administrator = false;
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        QVERIFY(!ui.controller.currentUserIsAdministrator());
        // The models are not made, and the shell does not push the pages
        QVERIFY(!ui.controller.createEditImages(kMovieId, &ui.controller));
        QVERIFY(
            !ui.controller.createEditImages(kMovieId, &ui.controller, {QStringLiteral("Primary")}));
        QVERIFY(
            !ui.controller.createRemoteImages(kMovieId, QStringLiteral("Primary"), &ui.controller));
        QVERIFY(!ui.controller.moveImage(kMovieId, QStringLiteral("Backdrop"), 0, 1));
        const int depth = ui.stackDepth();
        // The last argument is the image types the page offers, none for every type
        QVERIFY(QMetaObject::invokeMethod(ui.window, "openEditImages", Q_ARG(QVariant, kMovieId),
                                          Q_ARG(QVariant, QString()), Q_ARG(QVariant, QVariant()),
                                          Q_ARG(QVariant, QVariant())));
        QVERIFY(QMetaObject::invokeMethod(ui.window, "openEditImages", Q_ARG(QVariant, kMovieId),
                                          Q_ARG(QVariant, QString()), Q_ARG(QVariant, QVariant()),
                                          Q_ARG(QVariant, QStringList{QStringLiteral("Primary")})));
        QVERIFY(QMetaObject::invokeMethod(
            ui.window, "openRemoteImages", Q_ARG(QVariant, kMovieId), Q_ARG(QVariant, QString()),
            Q_ARG(QVariant, QStringLiteral("Primary")), Q_ARG(QVariant, QVariant())));
        QTest::qWait(150);
        QCOMPARE(ui.stackDepth(), depth);
        QVERIFY(ui.item(QStringLiteral("editImagesPage")) == nullptr);
        QVERIFY(ui.item(QStringLiteral("remoteImagesPage")) == nullptr);
        // A person page offers no Edit Images action either
        QVERIFY(QMetaObject::invokeMethod(
            ui.window, "openPerson",
            Q_ARG(QVariant, QStringLiteral("a1b2c3d4e5f60718293a4b5c6d7e8f01")),
            Q_ARG(QVariant, QStringLiteral("Mira Vale")),
            Q_ARG(QVariant, QVariant::fromValue(ui.currentDetails()))));
        QQuickItem *personPage = nullptr;
        QTRY_VERIFY((personPage = ui.item(QStringLiteral("personPage"))) != nullptr);
        QObject *editPerson =
            personPage->findChild<QObject *>(QStringLiteral("editPersonImagesAction"));
        QVERIFY(editPerson);
        QVERIFY(!editPerson->property("visible").toBool());
    }

    void theDetailsPageEditsSubtitles()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        QVERIFY(ui.openLibraryTile(kMovies));
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = Ui::itemIn(ui.item(QStringLiteral("libraryPage")),
                                       QStringLiteral("mediaCard_") + kMovieId))
                    != nullptr);
        ui.clickCenter(card);
        QTRY_VERIFY(ui.item(QStringLiteral("itemDetailsPage")) != nullptr);
        QTRY_VERIFY(ui.showsText(QStringLiteral("Cast and Crew")));
        QQuickItem *page = ui.item(QStringLiteral("itemDetailsPage"));
        QVERIFY(page);
        QObject *edit = page->findChild<QObject *>(QStringLiteral("editSubtitlesAction"));
        QVERIFY(edit);
        QTRY_VERIFY(edit->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(edit, "trigger"));
        // The upload goes through the UTF-8 and extension checks and carries base64 data
        const QString path = m_home->filePath(QStringLiteral("subtitle.srt"));
        QFile subtitle(path);
        QVERIFY(subtitle.open(QIODevice::WriteOnly));
        subtitle.write("1\n00:00:01,000 --> 00:00:02,000\nHello\n");
        subtitle.close();
        QSignalSpy subtitleUpdated(&ui.controller, &ConnectionController::itemSubtitleUpdated);
        QVERIFY(ui.controller.uploadSubtitle(kMovieId, QUrl::fromLocalFile(path),
                                             QStringLiteral("ita"), true));
        QTRY_COMPARE(subtitleUpdated.size(), 1);
        QTRY_VERIFY(!ui.server.subtitleUploads.isEmpty());
        const QByteArray body = ui.server.subtitleUploads.constLast();
        QVERIFY(body.contains("\"Language\":\"ita\""));
        QVERIFY(body.contains("\"Format\":\"srt\""));
        QVERIFY(body.contains("\"IsForced\":true"));
        QVERIFY(body.contains("\"Data\":\""));
        // Delete asks first: the prompt names the action, and only its Delete sends the request
        QQuickItem *trackDelete = nullptr;
        QTRY_VERIFY((trackDelete = ui.item(QStringLiteral("subtitleDelete_2"))) != nullptr
                    && trackDelete->isVisible());
        // A row says what the server's title says, once: the language, codec and flags are not repeated beside it
        QQuickItem *trackRow = ui.item(QStringLiteral("subtitleRow_0"));
        QVERIFY(trackRow);
        bool titleShown = false;
        for (QQuickItem *label : allItems(trackRow)) {
            if (!label->inherits("QQuickText"))
                continue;
            const QString text = label->property("text").toString();
            titleShown = titleShown || text == QStringLiteral("Italian SRT");
            QVERIFY2(!text.contains(QStringLiteral("subrip")), qPrintable(text));
        }
        QVERIFY(titleShown);
        ui.clickCenter(trackDelete);
        QObject *deleteDialog = ui.popup(QStringLiteral("deleteSubtitleDialog"));
        QVERIFY(deleteDialog);
        QTRY_VERIFY(deleteDialog->property("opened").toBool());
        QVERIFY(ui.server.subtitleDeletes.isEmpty());
        QObject *confirmDelete = ui.popup(QStringLiteral("confirmDeleteSubtitle"));
        QVERIFY(confirmDelete);
        QVERIFY(QMetaObject::invokeMethod(confirmDelete, "trigger"));
        QTRY_VERIFY(!ui.server.subtitleDeletes.isEmpty());
        QVERIFY(ui.server.subtitleDeletes.constLast().contains("/Subtitles/2"));
    }

    void theDetailsPageHidesAdministratorActions()
    {
        Ui ui(m_home->path());
        ui.serveMovie(QStringLiteral("movie_item_grouped_versions"));
        ui.server.administrator = false;
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        QVERIFY(ui.openLibraryTile(kMovies));
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = Ui::itemIn(ui.item(QStringLiteral("libraryPage")),
                                       QStringLiteral("mediaCard_") + kMovieId))
                    != nullptr);
        ui.clickCenter(card);
        QTRY_VERIFY(ui.item(QStringLiteral("itemDetailsPage")) != nullptr);
        QTRY_VERIFY(ui.showsText(QStringLiteral("Cast and Crew")));
        QQuickItem *page = ui.item(QStringLiteral("itemDetailsPage"));
        QVERIFY(page);
        for (const char *name :
             {"refreshMetadataAction", "editMetadataAction", "identifyAction", "editImagesAction",
              "editSubtitlesAction", "splitVersionsAction", "deleteMediaAction"}) {
            QObject *action = page->findChild<QObject *>(QString::fromLatin1(name));
            QVERIFY2(action, name);
            QTRY_VERIFY2(!action->property("visible").toBool(), name);
        }
        // The submenu of the server edits goes with its entries and the divider before Delete with Delete; the entries that stand on their own stay
        const auto shown = [page](const char *name) {
            QObject *action = page->findChild<QObject *>(QString::fromLatin1(name));
            return action && action->property("visible").toBool();
        };
        QVERIFY(!shown("serverEditMenuAction"));
        QVERIFY(!shown("overflowSeparatorDelete"));
        QTRY_VERIFY(shown("addToPlaylistAction"));
        QTRY_VERIFY(shown("copyStreamUrlAction"));
        // A person page has no edits either
        QVERIFY(QMetaObject::invokeMethod(
            ui.window, "openPerson",
            Q_ARG(QVariant, QStringLiteral("a1b2c3d4e5f60718293a4b5c6d7e8f01")),
            Q_ARG(QVariant, QStringLiteral("Mira Vale")),
            Q_ARG(QVariant, QVariant::fromValue(page))));
        QQuickItem *personPage = nullptr;
        QTRY_VERIFY((personPage = ui.item(QStringLiteral("personPage"))) != nullptr);
        for (const char *name : {"editPersonImagesAction", "identifyPersonAction"}) {
            QObject *action = personPage->findChild<QObject *>(QString::fromLatin1(name));
            QVERIFY2(action, name);
            QVERIFY2(!action->property("visible").toBool(), name);
        }
    }

    // Versions Group Versions linked are split from the Edit submenu after a confirmation, and the page reads the item again; a refusal is told
    void theDetailsPageSplitsGroupedVersions()
    {
        Ui ui(m_home->path());
        ui.serveMovie(QStringLiteral("movie_item_grouped_versions"));
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openDetails(ui, kMovieId);
        QVERIFY(page);
        QObject *split = page->findChild<QObject *>(QStringLiteral("splitVersionsAction"));
        QVERIFY(split);
        QTRY_VERIFY(split->property("visible").toBool());
        QCOMPARE(split->property("text").toString(), QStringLiteral("Split Versions…"));
        // In the Edit submenu, between Edit Subtitles… and Refresh Metadata…
        QObject *editMenu = page->findChild<QObject *>(QStringLiteral("serverEditMenuAction"));
        QVERIFY(editMenu);
        QStringList entries;
        QQmlListReference children(editMenu, "children");
        for (qsizetype i = 0; i < children.count(); ++i)
            entries << children.at(i)->objectName();
        QCOMPARE(entries.indexOf(QStringLiteral("splitVersionsAction")),
                 entries.indexOf(QStringLiteral("editSubtitlesAction")) + 1);
        QCOMPARE(entries.indexOf(QStringLiteral("refreshMetadataAction")),
                 entries.indexOf(QStringLiteral("splitVersionsAction")) + 1);
        const QByteArray detailsQuery = QByteArray("ids=") + kMovieId.toLatin1();
        const auto detailsReads = [&] {
            return std::count_if(
                ui.server.itemsRoutes.cbegin(), ui.server.itemsRoutes.cend(),
                [&](const QByteArray &route) { return route.contains(detailsQuery); });
        };
        const auto readsBefore = detailsReads();
        QVERIFY(QMetaObject::invokeMethod(split, "trigger"));
        QObject *dialog = ui.popup(QStringLiteral("splitVersionsDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(ui.server.versionWrites.isEmpty());
        QVERIFY(QMetaObject::invokeMethod(dialog, "confirm"));
        QTRY_COMPARE(ui.server.versionWrites.size(), 1);
        QCOMPARE(ui.server.versionWrites.constFirst(),
                 "DELETE /jellyfin/Videos/" + kMovieId.toLatin1() + "/AlternateSources");
        QTRY_VERIFY(detailsReads() > readsBefore);
        QTRY_VERIFY(ui.showsText(QStringLiteral("Versions split")));
        ui.server.versionWriteStatus = 403;
        QVERIFY(QMetaObject::invokeMethod(split, "trigger"));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(dialog, "confirm"));
        QTRY_COMPARE(ui.server.versionWrites.size(), 2);
        QTRY_VERIFY(
            ui.showsText(QStringLiteral("The server did not allow splitting these versions")));
    }

    // Versions the server found by their file names cannot be split, and an item with one version has nothing to split
    void splitVersionsIsNotOfferedForFileNameVersions_data()
    {
        QTest::addColumn<QString>("fixtureName");
        QTest::newRow("file-name versions") << QStringLiteral("movie_item_versions");
        QTest::newRow("one version") << QStringLiteral("movie_item");
    }

    void splitVersionsIsNotOfferedForFileNameVersions()
    {
        QFETCH(QString, fixtureName);
        Ui ui(m_home->path());
        ui.serveMovie(fixtureName);
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openDetails(ui, kMovieId);
        QVERIFY(page);
        QObject *edit = page->findChild<QObject *>(QStringLiteral("editSubtitlesAction"));
        QObject *split = page->findChild<QObject *>(QStringLiteral("splitVersionsAction"));
        QVERIFY(edit && split);
        QTRY_VERIFY(edit->property("visible").toBool());
        QVERIFY(!split->property("visible").toBool());
    }

    void theDetailsPageDeletesMediaAfterTheServerAgrees()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        // Only a server that says CanDelete gets a DELETE; the item reply carries it
        QJsonObject movie = QJsonDocument::fromJson(ui.server.itemsById.value(kMovieId)).object();
        movie.insert(QStringLiteral("CanDelete"), true);
        ui.server.itemsById.insert(kMovieId, QJsonDocument(movie).toJson(QJsonDocument::Compact));
        ui.server.deletableMedia.insert(kMovieId);
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        QVERIFY(ui.openLibraryTile(kMovies));
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = Ui::itemIn(ui.item(QStringLiteral("libraryPage")),
                                       QStringLiteral("mediaCard_") + kMovieId))
                    != nullptr);
        ui.clickCenter(card);
        QTRY_VERIFY(ui.item(QStringLiteral("itemDetailsPage")) != nullptr);
        QTRY_VERIFY(ui.showsText(QStringLiteral("Cast and Crew")));
        QQuickItem *page = ui.item(QStringLiteral("itemDetailsPage"));
        QVERIFY(page);
        QObject *remove = page->findChild<QObject *>(QStringLiteral("deleteMediaAction"));
        QVERIFY(remove);
        QTRY_VERIFY(remove->property("visible").toBool());
        const int depth = ui.stackDepth();
        QVERIFY(QMetaObject::invokeMethod(remove, "trigger"));
        QObject *dialog = ui.popup(QStringLiteral("deleteMediaDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(dialog, "confirm"));
        QTRY_VERIFY(!ui.server.mediaDeletes.isEmpty());
        QTRY_COMPARE(ui.stackDepth(), depth - 1);
    }

    void theDetailsPagePicksTracksBeforePlayback()
    {
        QuickPlayStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QObject *root = ui.engine.rootObjects().constFirst();
        QVERIFY(root->setProperty("player", QVariant::fromValue<QObject *>(&stub)));
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        QVERIFY(ui.openLibraryTile(kMovies));
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = Ui::itemIn(ui.item(QStringLiteral("libraryPage")),
                                       QStringLiteral("mediaCard_") + kMovieId))
                    != nullptr);
        ui.clickCenter(card);
        QTRY_VERIFY(ui.item(QStringLiteral("itemDetailsPage")) != nullptr);
        QTRY_VERIFY(ui.showsText(QStringLiteral("Cast and Crew")));
        QQuickItem *page = ui.item(QStringLiteral("itemDetailsPage"));
        QVERIFY(page);
        QQuickItem *audio = Ui::itemIn(page, QStringLiteral("audioSelector"));
        QQuickItem *subtitles = Ui::itemIn(page, QStringLiteral("subtitleSelector"));
        QVERIFY(audio);
        QVERIFY(subtitles);
        QVERIFY(isChoiceBox(audio) && isChoiceBox(subtitles));
        QTRY_VERIFY(audio->isVisible() && subtitles->isVisible());
        // The boxes line up at one width; the cap and the full track names in the popup are checked with long names in theTrackListOpensWideEnoughForLongNames
        QTRY_COMPARE(audio->width(), subtitles->width());
        // Default, then the fixture's audio track (server index 1)
        QCOMPARE(audio->property("count").toInt(), 2);
        QTRY_VERIFY(QMetaObject::invokeMethod(audio, "activated", Q_ARG(int, 1)));
        // Default, Off, then the fixture's subtitle track (server index 2)
        QCOMPARE(subtitles->property("count").toInt(), 3);
        QTRY_VERIFY(QMetaObject::invokeMethod(subtitles, "activated", Q_ARG(int, 2)));
        QObject *play = page->findChild<QObject *>(QStringLiteral("playAction"));
        QVERIFY(play);
        QTRY_VERIFY(play->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(play, "trigger"));
        QTRY_VERIFY(!stub.streamCalls.isEmpty());
        QCOMPARE(stub.streamCalls.constLast().id, kMovieId);
        QCOMPARE(stub.streamCalls.constLast().audio, 1);
        QCOMPARE(stub.streamCalls.constLast().subtitle, 2);
        // A narrow window wraps the two onto two lines: the boxes keep one width, each after its own label, inside the window
        QVERIFY(ui.opensWindowOfWidth(500));
        QTRY_VERIFY(subtitles->mapToScene(QPointF(0, 0)).y()
                    > audio->mapToScene(QPointF(0, 0)).y() + audio->height() / 2);
        QTRY_COMPARE(audio->width(), subtitles->width());
        QTRY_VERIFY(ui.insideWindow(audio) && ui.insideWindow(subtitles));
        // The track list opens with plain rows, drawn by the style's delegate with a plain label
        QObject *popup = audio->property("popup").value<QObject *>();
        QVERIFY(popup);
        QVERIFY(QMetaObject::invokeMethod(popup, "open"));
        QTRY_VERIFY(ui.item(QStringLiteral("audioChoice_1")) != nullptr);
        // Short names: the list is never narrower than its box
        QTRY_VERIFY(popup->property("width").toReal() >= audio->width());
    }

    // The boxes are capped, so a long track name is cut in the box; the list that opens under it is as wide as the longest name needs, never narrower than the box
    void theTrackListOpensWideEnoughForLongNames()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QJsonObject movie = QJsonDocument::fromJson(ui.server.itemsById.value(kMovieId)).object();
        QJsonArray sources = movie.value(QStringLiteral("MediaSources")).toArray();
        QJsonObject source = sources.at(0).toObject();
        QJsonArray streams = source.value(QStringLiteral("MediaStreams")).toArray();
        for (qsizetype i = 0; i < streams.size(); ++i) {
            QJsonObject stream = streams.at(i).toObject();
            if (stream.value(QStringLiteral("Type")).toString() == QLatin1String("Audio")) {
                stream.insert(QStringLiteral("DisplayTitle"),
                              QStringLiteral("English Dolby Digital Plus 5.1 with Dolby Atmos, "
                                             "Director's Commentary and Isolated Score Edition"));
                streams.replace(i, stream);
            }
        }
        source.insert(QStringLiteral("MediaStreams"), streams);
        sources.replace(0, source);
        movie.insert(QStringLiteral("MediaSources"), sources);
        ui.server.itemsById.insert(kMovieId, QJsonDocument(movie).toJson(QJsonDocument::Compact));
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        QVERIFY(ui.openLibraryTile(kMovies));
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = Ui::itemIn(ui.item(QStringLiteral("libraryPage")),
                                       QStringLiteral("mediaCard_") + kMovieId))
                    != nullptr);
        ui.clickCenter(card);
        QTRY_VERIFY(ui.item(QStringLiteral("itemDetailsPage")) != nullptr);
        QTRY_VERIFY(ui.showsText(QStringLiteral("Cast and Crew")));
        QQuickItem *page = ui.item(QStringLiteral("itemDetailsPage"));
        QQuickItem *audio = Ui::itemIn(page, QStringLiteral("audioSelector"));
        QVERIFY(audio);
        QTRY_VERIFY(audio->isVisible());
        QObject *popup = audio->property("popup").value<QObject *>();
        QVERIFY(popup);
        QVERIFY(QMetaObject::invokeMethod(popup, "open"));
        QQuickItem *choice = nullptr;
        QTRY_VERIFY((choice = ui.item(QStringLiteral("audioChoice_1"))) != nullptr);
        QTRY_VERIFY(popup->property("opened").toBool());
        // The whole name fits in its row: the row's label is not cut
        const QList<QQuickItem *> labels = allItems(choice);
        bool checked = false;
        for (QQuickItem *label : labels) {
            if (label->property("text").toString().contains(QStringLiteral("Isolated Score"))) {
                QVERIFY(!label->property("truncated").toBool());
                checked = true;
            }
        }
        QVERIFY(checked);
        QVERIFY(popup->property("width").toReal() > audio->width());
        QVERIFY(popup->property("width").toReal() <= page->width());
    }

    void theVersionSelectorListsDefaultThenEachVersionWithItsFacts()
    {
        QuickPlayStub stub;
        Ui ui(m_home->path());
        QQuickItem *page = openVersionsPage(ui, stub);
        QVERIFY(page);
        QQuickItem *versions = Ui::itemIn(page, QStringLiteral("versionSelector"));
        QQuickItem *audio = Ui::itemIn(page, QStringLiteral("audioSelector"));
        QVERIFY(versions && audio);
        QVERIFY(isChoiceBox(versions));
        QTRY_VERIFY(versions->isVisible() && audio->isVisible());
        QVERIFY(page->property("severalVersions").toBool());
        QCOMPARE(accessibleNameOf(versions), QStringLiteral("Version to play"));
        QVERIFY(versions->isEnabled());
        // Default stands for the server's first version, then each version with its name and its resolution, size and container
        const QString cutSize = QLocale().formattedDataSize(62'500'000'000, 1);
        const QString theatricalSize = QLocale().formattedDataSize(10'148'168'896, 1);
        QCOMPARE(
            choiceTexts(versions),
            (QStringList{QStringLiteral("Default"),
                         QStringLiteral("Director's Cut (4K, %1, MKV)").arg(cutSize),
                         QStringLiteral("Theatrical Cut (1080p, %1, MP4)").arg(theatricalSize)}));
        QCOMPARE(versions->property("currentIndex").toInt(), 0);
        // The version comes first: before the audio box on the same line, or on a line above it
        const QPointF versionAt = versions->mapToScene(QPointF(0, 0));
        const QPointF audioAt = audio->mapToScene(QPointF(0, 0));
        QVERIFY(versionAt.y() < audioAt.y() - 1
                || (qAbs(versionAt.y() - audioAt.y()) <= 1 && versionAt.x() < audioAt.x()));
        // The popup rows are plain text, named like the entries
        QObject *popup = versions->property("popup").value<QObject *>();
        QVERIFY(popup);
        QVERIFY(QMetaObject::invokeMethod(popup, "open"));
        QTRY_VERIFY(ui.item(QStringLiteral("versionChoice_2")) != nullptr);
        QTRY_VERIFY(popup->property("width").toReal() >= versions->width());
    }

    void aVersionWithoutANameShowsItsFactsOrItsNumber()
    {
        QuickPlayStub stub;
        Ui ui(m_home->path());
        ui.serveMovie(QStringLiteral("movie_item_versions"));
        QJsonObject movie = QJsonDocument::fromJson(ui.server.itemsById.value(kMovieId)).object();
        QJsonArray sources = movie.value(QStringLiteral("MediaSources")).toArray();
        QJsonObject unnamed = sources.at(0).toObject();
        unnamed.remove(QStringLiteral("Name"));
        sources.replace(0, unnamed);
        // A source that tells nothing: no name, size, container or video
        sources.replace(1, QJsonObject{{QStringLiteral("Id"), kTheatricalSourceId}});
        movie.insert(QStringLiteral("MediaSources"), sources);
        ui.server.itemsById.insert(kMovieId, QJsonDocument(movie).toJson(QJsonDocument::Compact));
        QQuickItem *page = openVersionsPage(ui, stub, false);
        QVERIFY(page);
        QQuickItem *versions = Ui::itemIn(page, QStringLiteral("versionSelector"));
        QVERIFY(versions);
        QTRY_VERIFY(versions->isVisible());
        QCOMPARE(
            choiceTexts(versions),
            (QStringList{
                QStringLiteral("Default"),
                QStringLiteral("4K, %1, MKV").arg(QLocale().formattedDataSize(62'500'000'000, 1)),
                QStringLiteral("Version 2")}));
    }

    // One version is the usual item: no selector, and Play sends what it always sent
    void anItemWithOneVersionHasNoVersionSelector()
    {
        QuickPlayStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QObject *root = ui.engine.rootObjects().constFirst();
        QVERIFY(root->setProperty("player", QVariant::fromValue<QObject *>(&stub)));
        QVERIFY(ui.signIn());
        QQuickItem *page = openDetails(ui, kMovieId);
        QVERIFY(page);
        QQuickItem *audio = Ui::itemIn(page, QStringLiteral("audioSelector"));
        QVERIFY(audio);
        QTRY_VERIFY(audio->isVisible());
        QVERIFY(!page->property("severalVersions").toBool());
        const QQuickItem *versions = Ui::itemIn(page, QStringLiteral("versionSelector"));
        QVERIFY(!versions || !versions->isVisible());
        QVERIFY(QMetaObject::invokeMethod(audio, "activated", Q_ARG(int, 1)));
        QTRY_COMPARE(page->property("audioStreamIndex").toInt(), 1);
        QVERIFY(page->property("playSourceId").toString().isEmpty());
        QObject *play = page->findChild<QObject *>(QStringLiteral("playAction"));
        QVERIFY(play);
        QTRY_VERIFY(play->property("enabled").toBool());
        QCOMPARE(play->property("text").toString(), QStringLiteral("Resume"));
        QVERIFY(QMetaObject::invokeMethod(play, "trigger"));
        QTRY_COMPARE(stub.streamCalls.size(), 1);
        QCOMPARE(stub.streamCalls.constLast().id, kMovieId);
        QCOMPARE(stub.streamCalls.constLast().resumeTicks, qint64(2'340'000'000));
        QCOMPARE(stub.streamCalls.constLast().audio, 1);
        QVERIFY(stub.streamCalls.constLast().sourceId.isEmpty());
    }

    void pickingAVersionShowsItsTracksAndItsBadges()
    {
        QuickPlayStub stub;
        Ui ui(m_home->path());
        QQuickItem *page = openVersionsPage(ui, stub);
        QVERIFY(page);
        QQuickItem *versions = Ui::itemIn(page, QStringLiteral("versionSelector"));
        QQuickItem *audio = Ui::itemIn(page, QStringLiteral("audioSelector"));
        QQuickItem *subtitles = Ui::itemIn(page, QStringLiteral("subtitleSelector"));
        QVERIFY(versions && audio && subtitles);
        QTRY_VERIFY(versions->isVisible() && audio->isVisible() && subtitles->isVisible());
        // Default is the server's first version: its tracks, its badges
        QCOMPARE(audio->property("count").toInt(), 3);
        QVERIFY(choiceTexts(audio).join(QLatin1Char('|')).contains(QStringLiteral("Italian AC3")));
        QCOMPARE(subtitles->property("count").toInt(), 4);
        QVERIFY(
            choiceTexts(subtitles).join(QLatin1Char('|')).contains(QStringLiteral("English SRT")));
        QTRY_COMPARE(
            badgeCaptions(page),
            (QStringList{QStringLiteral("4K"), QStringLiteral("HDR10"), QStringLiteral("HEVC"),
                         QStringLiteral("Dolby Digital Plus 5.1"), QStringLiteral("2 subtitles")}));
        // The second version has its own tracks and badges, and the box shows the pick
        QVERIFY(pickVersion(page, 2));
        QTRY_COMPARE(page->property("selectedSourceId").toString(), kTheatricalSourceId);
        QTRY_COMPARE(versions->property("currentIndex").toInt(), 2);
        QTRY_COMPARE(audio->property("count").toInt(), 2);
        QVERIFY(!choiceTexts(audio).join(QLatin1Char('|')).contains(QStringLiteral("Italian AC3")));
        QVERIFY(choiceTexts(audio).join(QLatin1Char('|')).contains(QStringLiteral("English AAC")));
        QTRY_COMPARE(subtitles->property("count").toInt(), 4);
        QVERIFY(
            choiceTexts(subtitles).join(QLatin1Char('|')).contains(QStringLiteral("French SRT")));
        QTRY_COMPARE(badgeCaptions(page),
                     (QStringList{QStringLiteral("1080p"), QStringLiteral("H.264"),
                                  QStringLiteral("AAC 2.0"), QStringLiteral("2 subtitles")}));
        // Default again is the first version again
        QVERIFY(pickVersion(page, 0));
        QTRY_VERIFY(page->property("selectedSourceId").toString().isEmpty());
        QTRY_COMPARE(versions->property("currentIndex").toInt(), 0);
        QTRY_COMPARE(audio->property("count").toInt(), 3);
        QTRY_COMPARE(badgeCaptions(page).value(0), QStringLiteral("4K"));
    }

    void aChosenTrackTheNewVersionDoesNotListGoesBackToTheDefault()
    {
        QuickPlayStub stub;
        Ui ui(m_home->path());
        QQuickItem *page = openVersionsPage(ui, stub);
        QVERIFY(page);
        QQuickItem *audio = Ui::itemIn(page, QStringLiteral("audioSelector"));
        QQuickItem *subtitles = Ui::itemIn(page, QStringLiteral("subtitleSelector"));
        QVERIFY(audio && subtitles);
        QTRY_VERIFY(audio->isVisible() && subtitles->isVisible());
        // The tracks with the server indexes 1 (audio) and 2 (subtitles) are in both versions: they stay
        QVERIFY(QMetaObject::invokeMethod(audio, "activated", Q_ARG(int, 1)));
        QVERIFY(QMetaObject::invokeMethod(subtitles, "activated", Q_ARG(int, 2)));
        QTRY_COMPARE(page->property("audioStreamIndex").toInt(), 1);
        QTRY_COMPARE(page->property("subtitleStreamIndex").toInt(), 2);
        QVERIFY(pickVersion(page, 2));
        QTRY_COMPARE(page->property("selectedSourceId").toString(), kTheatricalSourceId);
        QCOMPARE(page->property("audioStreamIndex").toInt(), 1);
        QCOMPARE(page->property("subtitleStreamIndex").toInt(), 2);
        // The first version's audio 4 and subtitles 5 are in no other
        QVERIFY(pickVersion(page, 0));
        QTRY_VERIFY(page->property("selectedSourceId").toString().isEmpty());
        QTRY_COMPARE(audio->property("count").toInt(), 3);
        QVERIFY(QMetaObject::invokeMethod(audio, "activated", Q_ARG(int, 2)));
        QVERIFY(QMetaObject::invokeMethod(subtitles, "activated", Q_ARG(int, 3)));
        QTRY_COMPARE(page->property("audioStreamIndex").toInt(), 4);
        QTRY_COMPARE(page->property("subtitleStreamIndex").toInt(), 5);
        QVERIFY(pickVersion(page, 2));
        QTRY_COMPARE(page->property("audioStreamIndex").toInt(), -1);
        QTRY_COMPARE(page->property("subtitleStreamIndex").toInt(), -2);
        QTRY_COMPARE(audio->property("currentIndex").toInt(), 0);
        QTRY_COMPARE(subtitles->property("currentIndex").toInt(), 0);
    }

    void aReloadThatDropsThePickedVersionGoesBackToDefault()
    {
        QuickPlayStub stub;
        Ui ui(m_home->path());
        QQuickItem *page = openVersionsPage(ui, stub);
        QVERIFY(page);
        QVERIFY(pickVersion(page, 2));
        QTRY_COMPARE(page->property("selectedSourceId").toString(), kTheatricalSourceId);
        // The server no longer lists the second version
        ui.serveMovie();
        QObject *details = page->property("details").value<QObject *>();
        QVERIFY(details);
        QVERIFY(QMetaObject::invokeMethod(details, "reload"));
        QTRY_VERIFY(page->property("selectedSourceId").toString().isEmpty());
        QTRY_VERIFY(!page->property("severalVersions").toBool());
        const QQuickItem *versions = Ui::itemIn(page, QStringLiteral("versionSelector"));
        QVERIFY(!versions || !versions->isVisible());
    }

    // Play sends the version it will play: the pick; the first one when a track of its list was chosen; else nothing, for the server's choice. Another version has its own resume point, so it starts over
    void playSendsTheVersionItPlaysAndAnotherVersionStartsOver()
    {
        QuickPlayStub stub;
        Ui ui(m_home->path());
        QQuickItem *page = openVersionsPage(ui, stub);
        QVERIFY(page);
        QQuickItem *audio = Ui::itemIn(page, QStringLiteral("audioSelector"));
        QQuickItem *subtitles = Ui::itemIn(page, QStringLiteral("subtitleSelector"));
        QObject *play = page->findChild<QObject *>(QStringLiteral("playAction"));
        QObject *restart = page->findChild<QObject *>(QStringLiteral("playFromBeginningAction"));
        QVERIFY(audio && subtitles && play && restart);
        QTRY_VERIFY(audio->isVisible() && subtitles->isVisible());
        QTRY_VERIFY(play->property("enabled").toBool());
        const auto trigger = [&stub](QObject *action) {
            const qsizetype before = stub.streamCalls.size();
            return QMetaObject::invokeMethod(action, "trigger")
                   && QTest::qWaitFor([&] { return stub.streamCalls.size() == before + 1; });
        };
        const qint64 resume = 2'340'000'000;

        // Default with no choice: the server picks the file and its resume point holds
        QCOMPARE(play->property("text").toString(), QStringLiteral("Resume"));
        QVERIFY(restart->property("visible").toBool());
        QVERIFY(trigger(play));
        QCOMPARE(stub.streamCalls.constLast().id, kMovieId);
        QCOMPARE(stub.streamCalls.constLast().resumeTicks, resume);
        QCOMPARE(stub.streamCalls.constLast().audio, -1);
        QCOMPARE(stub.streamCalls.constLast().subtitle, -2);
        QVERIFY(stub.streamCalls.constLast().sourceId.isEmpty());

        // Default with a chosen audio track: the tracks are the first version's, so the first version plays
        QVERIFY(QMetaObject::invokeMethod(audio, "activated", Q_ARG(int, 1)));
        QTRY_COMPARE(page->property("playSourceId").toString(), kMovieId);
        QVERIFY(trigger(play));
        QCOMPARE(stub.streamCalls.constLast().audio, 1);
        QCOMPARE(stub.streamCalls.constLast().resumeTicks, resume);
        QCOMPARE(stub.streamCalls.constLast().sourceId, kMovieId);
        QVERIFY(trigger(restart));
        QCOMPARE(stub.streamCalls.constLast().resumeTicks, qint64(0));
        QCOMPARE(stub.streamCalls.constLast().sourceId, kMovieId);
        // Subtitles Off is a choice as well
        QVERIFY(QMetaObject::invokeMethod(audio, "activated", Q_ARG(int, 0)));
        QTRY_VERIFY(page->property("playSourceId").toString().isEmpty());
        QVERIFY(QMetaObject::invokeMethod(subtitles, "activated", Q_ARG(int, 1)));
        QTRY_COMPARE(page->property("playSourceId").toString(), kMovieId);
        QVERIFY(trigger(play));
        QCOMPARE(stub.streamCalls.constLast().subtitle, -1);
        QCOMPARE(stub.streamCalls.constLast().sourceId, kMovieId);
        QVERIFY(QMetaObject::invokeMethod(subtitles, "activated", Q_ARG(int, 0)));
        QTRY_VERIFY(page->property("playSourceId").toString().isEmpty());

        // Another version: Play, from the start, with that version; Play from Beginning would do the same, so it goes
        QVERIFY(pickVersion(page, 2));
        QTRY_COMPARE(play->property("text").toString(), QStringLiteral("Play"));
        QTRY_VERIFY(!restart->property("visible").toBool());
        QVERIFY(trigger(play));
        QCOMPARE(stub.streamCalls.constLast().id, kMovieId);
        QCOMPARE(stub.streamCalls.constLast().resumeTicks, qint64(0));
        QCOMPARE(stub.streamCalls.constLast().sourceId, kTheatricalSourceId);
        QTRY_COMPARE(audio->property("count").toInt(), 2);
        QVERIFY(QMetaObject::invokeMethod(audio, "activated", Q_ARG(int, 1)));
        QTRY_COMPARE(page->property("audioStreamIndex").toInt(), 1);
        QVERIFY(trigger(play));
        QCOMPARE(stub.streamCalls.constLast().audio, 1);
        QCOMPARE(stub.streamCalls.constLast().sourceId, kTheatricalSourceId);
        QVERIFY(QMetaObject::invokeMethod(audio, "activated", Q_ARG(int, 0)));
        QTRY_COMPARE(page->property("audioStreamIndex").toInt(), -1);

        // The first version picked by hand is the usual one, with the explicit id
        QVERIFY(pickVersion(page, 1));
        QTRY_COMPARE(play->property("text").toString(), QStringLiteral("Resume"));
        QTRY_VERIFY(restart->property("visible").toBool());
        QVERIFY(trigger(play));
        QCOMPARE(stub.streamCalls.constLast().resumeTicks, resume);
        QCOMPARE(stub.streamCalls.constLast().sourceId, kMovieId);

        // Back to Default: nothing is sent again
        QVERIFY(pickVersion(page, 0));
        QTRY_VERIFY(page->property("playSourceId").toString().isEmpty());
        QVERIFY(trigger(play));
        QCOMPARE(stub.streamCalls.constLast().resumeTicks, resume);
        QVERIFY(stub.streamCalls.constLast().sourceId.isEmpty());
    }

    void theVersionSelectorIsDisabledWhileFollowingAGroup()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        QQuickItem *page = openVersionsPage(ui, stub);
        QVERIFY(page);
        QQuickItem *versions = Ui::itemIn(page, QStringLiteral("versionSelector"));
        QQuickItem *audio = Ui::itemIn(page, QStringLiteral("audioSelector"));
        QQuickItem *subtitles = Ui::itemIn(page, QStringLiteral("subtitleSelector"));
        QVERIFY(versions && audio && subtitles);
        QTRY_VERIFY(versions->isVisible());
        QVERIFY(versions->isEnabled() && audio->isEnabled() && subtitles->isEnabled());
        QVERIFY(syncPlayJoined(ui));
        QTRY_VERIFY(ui.engine.rootObjects().constFirst()->property("groupRouting").toBool());
        // The group decides what plays: the version is not the user's to pick, like the tracks
        QTRY_VERIFY(!versions->isEnabled());
        QVERIFY(!audio->isEnabled() && !subtitles->isEnabled());
    }

    void castPassesTheChosenVersionToTheDevice_data()
    {
        QTest::addColumn<int>("pick");
        QTest::addColumn<QString>("call");
        QTest::newRow("Default") << 0
                                 << QStringLiteral("playItemOn local %1 2340000000").arg(kMovieId);
        QTest::newRow("the first version by hand")
            << 1 << QStringLiteral("playItemOn local %1 2340000000 %1").arg(kMovieId);
        QTest::newRow("another version, from the start")
            << 2 << QStringLiteral("playItemOn local %1 0 %2").arg(kMovieId, kTheatricalSourceId);
    }

    void castPassesTheChosenVersionToTheDevice()
    {
        QFETCH(int, pick);
        QFETCH(QString, call);
        PlayerStub stub;
        Ui ui(m_home->path());
        QQuickItem *page = openVersionsPage(ui, stub);
        QVERIFY(page);
        QQuickItem *versions = Ui::itemIn(page, QStringLiteral("versionSelector"));
        QVERIFY(versions);
        QTRY_VERIFY(versions->isVisible());
        if (pick > 0) {
            QVERIFY(pickVersion(page, pick));
            QTRY_VERIFY(!page->property("selectedSourceId").toString().isEmpty());
        }
        QObject *cast = page->findChild<QObject *>(QStringLiteral("playOnAction"));
        QVERIFY(cast);
        QTRY_VERIFY(cast->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(cast, "trigger"));
        QObject *dialog = ui.popup(QStringLiteral("castDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QQuickItem *row = nullptr;
        QTRY_VERIFY((row = ui.item(QStringLiteral("castThisComputer"))) != nullptr
                    && row->isVisible());
        QVERIFY(QMetaObject::invokeMethod(row, "clicked"));
        QTRY_VERIFY(!dialog->property("opened").toBool());
        QVERIFY2(stub.calls.contains(call), qPrintable(stub.calls.join(QLatin1Char('|'))));
    }

    void castStartsTheItemOnAnotherJellyfinAppWithTheChosenVersionAndTracks()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        QQuickItem *page = openVersionsPage(ui, stub);
        QVERIFY(page);
        QQuickItem *audio = Ui::itemIn(page, QStringLiteral("audioSelector"));
        QVERIFY(audio);
        QTRY_VERIFY(audio->isVisible());
        // A track among the first version's: the first version plays, from the resume point
        QVERIFY(QMetaObject::invokeMethod(audio, "activated", Q_ARG(int, 1)));
        QTRY_COMPARE(page->property("playSourceId").toString(), kMovieId);
        QObject *cast = page->findChild<QObject *>(QStringLiteral("playOnAction"));
        QVERIFY(cast);
        QTRY_VERIFY(cast->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(cast, "trigger"));
        QObject *dialog = ui.popup(QStringLiteral("castDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());

        // The fixture's Kinefin session takes commands and plays video; its browser takes no commands
        const QString session = QStringLiteral("11111111222233334444555566667777");
        QQuickItem *row = nullptr;
        QTRY_VERIFY((row = ui.item(QStringLiteral("castSession_") + session)) != nullptr
                    && row->isVisible());
        QVERIFY(!ui.item(QStringLiteral("castSession_88888888999900001111222233334444")));
        QVERIFY(ui.showsText(QStringLiteral("Jellyfin Apps")));
        QVERIFY(QMetaObject::invokeMethod(row, "clicked"));
        QTRY_VERIFY(!dialog->property("opened").toBool());

        // One command with the item, the resume point, the version and the track, the token only in the header
        QTRY_COMPARE(ui.server.sessionPlayRoutes.size(), 1);
        const QByteArray route = ui.server.sessionPlayRoutes.constFirst();
        QVERIFY2(route.contains(QByteArray(QByteArrayLiteral("/Sessions/") + session.toLatin1()
                                           + QByteArrayLiteral("/Playing?"))),
                 route.constData());
        const QUrlQuery wire = FakeJellyfin::capturedListingQuery(route);
        QCOMPARE(wire.queryItemValue(QStringLiteral("playCommand")), QStringLiteral("PlayNow"));
        QCOMPARE(wire.queryItemValue(QStringLiteral("itemIds")), kMovieId);
        QCOMPARE(wire.queryItemValue(QStringLiteral("startPositionTicks")),
                 QStringLiteral("2340000000"));
        QCOMPARE(wire.queryItemValue(QStringLiteral("mediaSourceId")), kMovieId);
        QCOMPARE(wire.queryItemValue(QStringLiteral("audioStreamIndex")), QStringLiteral("1"));
        QVERIFY(!wire.hasQueryItem(QStringLiteral("subtitleStreamIndex")));
        QVERIFY(!route.contains(kFixtureToken));
        QVERIFY(ui.server.sessionPlayAuthorizations.constFirst().contains(kTokenField));
        // Nothing plays on this computer or on a device
        for (const QString &call : std::as_const(stub.calls))
            QVERIFY2(!call.startsWith(QStringLiteral("playItemOn")), qPrintable(call));
        // The notification offers the Remote Sessions dialog, which controls the app from there
        QTRY_VERIFY(ui.showsText(QStringLiteral("Playing on Kinefin test")));
    }

    // Down and Up walk This Computer and the Jellyfin apps, each row brought into view, and Return starts the item on the app the keys are on
    void theCastDialogWalksTheJellyfinAppsWithTheKeys()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        // More apps than the dialog shows at once
        constexpr int apps = 12;
        const auto sessionId = [](int i) {
            return QStringLiteral("%1").arg(i + 1, 32, 16, QLatin1Char('0'));
        };
        QJsonArray sessions;
        for (int i = 0; i < apps; ++i)
            sessions.append(QJsonObject{
                {QStringLiteral("Id"), sessionId(i)},
                {QStringLiteral("DeviceId"), QStringLiteral("room-%1").arg(i)},
                {QStringLiteral("DeviceName"), QStringLiteral("Room %1").arg(i)},
                {QStringLiteral("Client"), QStringLiteral("Kinefin")},
                {QStringLiteral("SupportsRemoteControl"), true},
                {QStringLiteral("PlayableMediaTypes"), QJsonArray{QStringLiteral("Video")}}});
        ui.server.listingRawBody.insert(QStringLiteral("Sessions"),
                                        QJsonDocument(sessions).toJson(QJsonDocument::Compact));
        QQuickItem *page = openVersionsPage(ui, stub);
        QVERIFY(page);
        QObject *cast = page->findChild<QObject *>(QStringLiteral("playOnAction"));
        QVERIFY(cast);
        QTRY_VERIFY(cast->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(cast, "trigger"));
        QObject *dialog = ui.popup(QStringLiteral("castDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QTRY_COMPARE(dialog->property("sessionCount").toInt(), apps);
        QQuickItem *list = ui.item(QStringLiteral("castTargets"));
        QQuickItem *thisComputer = ui.item(QStringLiteral("castThisComputer"));
        QVERIFY(list && thisComputer);
        QTRY_VERIFY(list->hasActiveFocus());
        QVERIFY(thisComputer->property("highlighted").toBool());
        // A row is in view when the list shows all of it
        const auto inView = [list](QQuickItem *row) {
            const qreal top = row->mapToItem(list, QPointF(0, 0)).y();
            return top >= 0 && top + row->height() <= list->height() + 0.5;
        };
        const auto sessionRow = [&](int i) {
            return ui.item(QStringLiteral("castSession_") + sessionId(i));
        };
        for (int i = 0; i < apps; ++i) {
            QTest::keyClick(ui.window, Qt::Key_Down);
            QTRY_COMPARE(dialog->property("headerRow").toInt(), i + 1);
            QQuickItem *row = sessionRow(i);
            QVERIFY(row);
            QVERIFY(row->property("highlighted").toBool());
            QTRY_VERIFY2(inView(row), qPrintable(QString::number(i)));
        }
        QVERIFY(!thisComputer->property("highlighted").toBool());
        QVERIFY(!inView(thisComputer));
        // A Jellyfin app is never the current target: its row is not checkable for a screen reader, This Computer's is
        QVERIFY(!sessionRow(0)->property("markable").toBool());
        QVERIFY(thisComputer->property("markable").toBool());
        for (int i = apps - 1; i >= 0; --i) {
            QTest::keyClick(ui.window, Qt::Key_Up);
            QTRY_COMPARE(dialog->property("headerRow").toInt(), i);
        }
        QVERIFY(thisComputer->property("highlighted").toBool());
        QTRY_VERIFY(inView(thisComputer));
        // Return on the second app starts the item there
        QTest::keyClick(ui.window, Qt::Key_Down);
        QTest::keyClick(ui.window, Qt::Key_Down);
        QTRY_COMPARE(dialog->property("headerRow").toInt(), 2);
        QTest::keyClick(ui.window, Qt::Key_Return);
        QTRY_VERIFY(!dialog->property("opened").toBool());
        QTRY_COMPARE(ui.server.sessionPlayRoutes.size(), 1);
        const QByteArray route = ui.server.sessionPlayRoutes.constFirst();
        QVERIFY2(route.contains(QByteArray(QByteArrayLiteral("/Sessions/") + sessionId(1).toLatin1()
                                           + QByteArrayLiteral("/Playing?"))),
                 route.constData());
        for (const QString &call : std::as_const(stub.calls))
            QVERIFY2(!call.startsWith(QStringLiteral("playItemOn")), qPrintable(call));
    }

    // A failed listing of the Jellyfin apps says so instead of hiding their section, and Try Again asks the server again
    void theCastDialogSaysWhenTheJellyfinAppsCannotBeListed()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.server.listingStatus.insert(QStringLiteral("Sessions"), 500);
        QQuickItem *page = openVersionsPage(ui, stub);
        QVERIFY(page);
        QObject *cast = page->findChild<QObject *>(QStringLiteral("playOnAction"));
        QVERIFY(cast);
        QTRY_VERIFY(cast->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(cast, "trigger"));
        QObject *dialog = ui.popup(QStringLiteral("castDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QQuickItem *box = nullptr;
        QTRY_VERIFY((box = ui.item(QStringLiteral("castSessionsFailed"))) != nullptr
                    && box->isVisible());
        QQuickItem *heading = ui.item(QStringLiteral("castSessionsHeading"));
        QVERIFY(heading);
        QVERIFY(!heading->isVisible());
        QVERIFY(ui.item(QStringLiteral("castThisComputer"))->isVisible());
        ui.server.listingStatus.remove(QStringLiteral("Sessions"));
        QObject *retry = box->findChild<QObject *>(QStringLiteral("castSessionsRetry"));
        QVERIFY(retry);
        QVERIFY(QMetaObject::invokeMethod(retry, "trigger"));
        QTRY_VERIFY(!box->isVisible());
        QTRY_VERIFY(heading->isVisible());
        QTRY_VERIFY(ui.item(QStringLiteral("castSession_11111111222233334444555566667777")));
    }

    void aMovieWithExtrasShowsTheirRowAndACardPlaysItsExtra()
    {
        QuickPlayStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QObject *root = ui.engine.rootObjects().constFirst();
        QVERIFY(root->setProperty("player", QVariant::fromValue<QObject *>(&stub)));
        QVERIFY(ui.signIn());
        const QString extraId = QStringLiteral("5be0a1b2c3d4e5f60718293a4b5c6d01");

        // The fixture movie counts no extras: no request and no row
        QQuickItem *page = openDetails(ui, kMovieId);
        QVERIFY(page);
        QTRY_VERIFY(ui.showsText(QStringLiteral("More Like This")));
        QVERIFY(!ui.showsText(QStringLiteral("Special Features")));
        QVERIFY(!Ui::itemIn(page, QStringLiteral("mediaCard_") + extraId));
        QVERIFY(ui.server.listingRoutes.value(QStringLiteral("SpecialFeatures")).isEmpty());

        // Once the server counts some, the row lists them with their kind in words
        QJsonObject movie = QJsonDocument::fromJson(ui.server.itemsById.value(kMovieId)).object();
        movie.insert(QStringLiteral("SpecialFeatureCount"), 2);
        ui.server.itemsById.insert(kMovieId, QJsonDocument(movie).toJson(QJsonDocument::Compact));
        QVERIFY(QMetaObject::invokeMethod(page, "refreshPage"));
        QTRY_VERIFY(ui.showsText(QStringLiteral("Special Features")));
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = Ui::itemIn(page, QStringLiteral("mediaCard_") + extraId)) != nullptr
                    && card->isVisible());
        QTRY_VERIFY(ui.showsText(QStringLiteral("Building the Ship")));
        QTRY_VERIFY(ui.showsText(QStringLiteral("Behind the scenes")));
        QTRY_VERIFY(ui.showsText(QStringLiteral("Deleted scene")));
        QCOMPARE(ui.server.listingRoutes.value(QStringLiteral("SpecialFeatures")).size(), 1);

        // A card plays its extra in the player, not a details page of its own
        QVERIFY(QMetaObject::invokeMethod(card, "clicked"));
        QTRY_COMPARE(stub.calls.size(), 1);
        QCOMPARE(stub.calls.constFirst().id, extraId);
        QCOMPARE(stub.calls.constFirst().resumeTicks, qint64(0));
        QCOMPARE(ui.currentDetails(), page);
    }

    void aMovieListsItsCollections()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        // The collection itself behind the details route
        ui.serveShow();
        QJsonObject collections =
            QJsonDocument::fromJson(fixture(QStringLiteral("item_collections"))).object();
        QJsonArray entries = collections.value(QStringLiteral("Items")).toArray();
        QJsonObject hostile = entries.at(1).toObject();
        hostile.insert(QStringLiteral("Name"), QStringLiteral("<b>Harbour</b> Lights"));
        entries.replace(1, hostile);
        collections.insert(QStringLiteral("Items"), entries);
        ui.server.listingRawBody.insert(QStringLiteral("ItemCollections"),
                                        QJsonDocument(collections).toJson(QJsonDocument::Compact));
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openDetails(ui, kMovieId);
        QVERIFY(page);
        const auto headingShown = [page] {
            for (QQuickItem *each : allItems(page)) {
                if (each->isVisible()
                    && each->property("text").toString() == QLatin1String("Collections"))
                    return true;
            }
            return false;
        };

        // The row lists the collections of the movie, their names as plain text
        QQuickItem *row = nullptr;
        QTRY_VERIFY((row = Ui::itemIn(page, QStringLiteral("itemCollectionsRow"))) != nullptr
                    && row->isVisible());
        QTRY_COMPARE(row->property("count").toInt(), 2);
        QVERIFY(headingShown());
        QTRY_VERIFY(Ui::itemIn(page, QStringLiteral("mediaCard_") + kBoxSetId) != nullptr);
        int found = 0;
        QTRY_VERIFY(ui.showsText(QStringLiteral("<b>Harbour</b> Lights")));
        QVERIFY(ui.notPlainText(QStringLiteral("<b>Harbour</b>"), &found).isEmpty());
        QVERIFY(found >= 1);
        const QList<QByteArray> routes =
            ui.server.listingRoutes.value(QStringLiteral("ItemCollections"));
        QCOMPARE(routes.size(), 1);
        QVERIFY(routes.constFirst().contains(
            QByteArray(QByteArrayLiteral("/Items/") + kMovieId.toLatin1() + "/Collections?")));

        // A movie in no collection has no row and no heading
        ui.server.listingRawBody.insert(QStringLiteral("ItemCollections"), envelope(QJsonArray()));
        QVERIFY(QMetaObject::invokeMethod(page, "refreshPage"));
        QTRY_VERIFY(!row->isVisible());
        QVERIFY(!headingShown());

        // Back in a collection, a card opens the collection's own page
        ui.server.listingRawBody.remove(QStringLiteral("ItemCollections"));
        ui.server.listingFixtures.insert(QStringLiteral("ItemCollections"),
                                         QStringLiteral("item_collections"));
        QVERIFY(QMetaObject::invokeMethod(page, "refreshPage"));
        QTRY_VERIFY(row->isVisible());
        QVERIFY(headingShown());
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = Ui::itemIn(page, QStringLiteral("mediaCard_") + kBoxSetId)) != nullptr
                    && card->isVisible());
        QVERIFY(QMetaObject::invokeMethod(card, "clicked"));
        QTRY_VERIFY(ui.currentDetails() != nullptr
                    && ui.currentDetails()->property("itemId").toString() == kBoxSetId);
        QTRY_VERIFY(ui.showsText(QStringLiteral("In This Collection")));
    }

    void downloadPassesOnlyAnExplicitVersion_data()
    {
        QTest::addColumn<int>("pick");
        QTest::addColumn<QString>("recorded");
        QTest::newRow("Default") << 0 << QString();
        QTest::newRow("another version") << 2 << kTheatricalSourceId;
    }

    void downloadPassesOnlyAnExplicitVersion()
    {
        QFETCH(int, pick);
        QFETCH(QString, recorded);
        QuickPlayStub stub;
        Ui ui(m_home->path());
        // The server holds the file back: the download stays in the queue with the version it was asked for
        ui.server.holdDownload = true;
        QQuickItem *page = openVersionsPage(ui, stub);
        QVERIFY(page);
        QQuickItem *versions = Ui::itemIn(page, QStringLiteral("versionSelector"));
        QVERIFY(versions);
        QTRY_VERIFY(versions->isVisible());
        if (pick > 0) {
            QVERIFY(pickVersion(page, pick));
            QTRY_VERIFY(!page->property("selectedSourceId").toString().isEmpty());
        }
        QObject *download = page->findChild<QObject *>(QStringLiteral("downloadAction"));
        QVERIFY(download);
        QTRY_VERIFY(download->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(download, "trigger"));
        Kinefin::DownloadsController *downloads = ui.controller.downloads();
        std::optional<Kinefin::DownloadRecord> record;
        QTRY_VERIFY((record = downloads->store()->find(downloads->ownerServerId(),
                                                       downloads->ownerUserId(), kMovieId))
                        .has_value());
        QCOMPARE(record->mediaSourceId, recorded);
    }

    void theDetailsPageCanMarkAMovieWatchedAndUnwatched()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("details")));
        QQmlListReference actions(ui.item(QStringLiteral("itemDetailsPage")), "actions");
        const auto action = [&actions](const QString &name) -> QObject * {
            for (qsizetype i = 0; i < actions.count(); ++i) {
                if (actions.at(i)->objectName() == name)
                    return actions.at(i);
            }
            return nullptr;
        };
        QObject *mark = action(QStringLiteral("togglePlayedAction"));
        QVERIFY(mark);
        QTRY_COMPARE(mark->property("text").toString(), QStringLiteral("Mark as Watched"));
        QVERIFY(mark->property("visible").toBool());
        QVERIFY(mark->property("enabled").toBool());
        QMetaObject::invokeMethod(mark, "trigger");
        QTRY_COMPARE(ui.server.playedWrites.size(), 1);
        QTRY_COMPARE(mark->property("text").toString(), QStringLiteral("Mark as Unwatched"));
        QTRY_VERIFY(mark->property("enabled").toBool());
        // The page shows its own state: no notification with Undo, which is for the cards
        QVERIFY(!ui.showsText(QStringLiteral("Marked as watched")));
        QMetaObject::invokeMethod(mark, "trigger");
        QTRY_COMPARE(ui.server.playedWrites.size(), 2);
        QTRY_COMPARE(mark->property("text").toString(), QStringLiteral("Mark as Watched"));
    }

    void theDetailsPageAddsItsItemToTheQueue()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("details")));
        // The hero shows these actions inline: the page keeps them out of its toolbar
        QQuickItem *page = ui.item(QStringLiteral("itemDetailsPage"));
        const auto action = [page](const QString &text) {
            const QString name = text == QStringLiteral("Add to Queue")
                                     ? QStringLiteral("addToQueueAction")
                                     : QStringLiteral("playNextAction");
            QObject *found = page->findChild<QObject *>(name);
            return found && found->property("text").toString() == text ? found : nullptr;
        };
        QVERIFY(action(QStringLiteral("Add to Queue")));
        QVERIFY(action(QStringLiteral("Play Next")));
        QVERIFY(action(QStringLiteral("Add to Queue"))->property("visible").toBool());
        QMetaObject::invokeMethod(action(QStringLiteral("Add to Queue")), "trigger");
        QTRY_COMPARE(ui.controller.queue()->count(), 1);
        QCOMPARE(ui.controller.queue()
                     ->data(ui.controller.queue()->index(0), Kinefin::PlayQueue::ItemIdRole)
                     .toString(),
                 kMovieId);
        // Adding it again with Play Next keeps one row
        QTRY_VERIFY(action(QStringLiteral("Play Next"))->property("enabled").toBool());
        QMetaObject::invokeMethod(action(QStringLiteral("Play Next")), "trigger");
        QTRY_VERIFY(!ui.controller.queue()->busy());
        QCOMPARE(ui.controller.queue()->count(), 1);
    }

    void aSeriesPageQueuesItsEpisodes()
    {
        Ui ui(m_home->path());
        ui.serveShow();
        ui.server.generatedEpisodeTotal = 4;
        ui.server.listingRawBody.insert(QStringLiteral("NextUp"), envelope({}));
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(QMetaObject::invokeMethod(ui.engine.rootObjects().constFirst(), "openItem",
                                          Q_ARG(QVariant, kSeriesId), Q_ARG(QVariant, QVariant())));
        QTRY_VERIFY(ui.item(QStringLiteral("itemDetailsPage")) != nullptr);
        QObject *playNext = nullptr;
        QTRY_VERIFY([&] {
            playNext = ui.item(QStringLiteral("itemDetailsPage"))
                           ->findChild<QObject *>(QStringLiteral("playNextAction"));
            return playNext && playNext->property("visible").toBool();
        }());
        QMetaObject::invokeMethod(playNext, "trigger");
        QTRY_COMPARE(ui.controller.queue()->count(), 4);
    }

    void theDetailsHeroKeepsPlayAndTheToolbarTheRest()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openDetails(ui, kMovieId);
        QVERIFY(page);
        QTRY_VERIFY(Ui::itemIn(page, QStringLiteral("detailsPlay")) != nullptr);
        QVERIFY(!Ui::itemIn(page, QStringLiteral("detailsActions")));
        // Wide: Play ends the facts row, on its line and to the right of the facts; narrow: the whole width below
        QVERIFY(ui.opensWindowOfWidth(1400));
        QQuickItem *play = Ui::itemIn(page, QStringLiteral("detailsPlay"));
        QQuickItem *narrowPlay = Ui::itemIn(page, QStringLiteral("detailsPlayNarrow"));
        QQuickItem *facts = Ui::itemIn(page, QStringLiteral("detailsFacts"));
        QVERIFY(play && narrowPlay && facts);
        QTRY_VERIFY(play->isVisible() && !narrowPlay->isVisible());
        const auto centreY = [](QQuickItem *item) {
            return item->mapToScene(QPointF(0, item->height() / 2)).y();
        };
        QTRY_VERIFY(qAbs(centreY(play) - centreY(facts)) < facts->height() / 2 + 1);
        QVERIFY(play->mapToScene(QPointF(0, 0)).x()
                >= facts->mapToScene(QPointF(facts->width(), 0)).x() - 1);
        // At the end of the hero's text, on its margin
        QQuickItem *heroText = Ui::itemIn(page, QStringLiteral("detailsHeroText"));
        QVERIFY(heroText);
        QVERIFY(qAbs(play->mapToScene(QPointF(play->width(), 0)).x()
                     - heroText->mapToScene(QPointF(heroText->width(), 0)).x())
                < 1);
        QStringList wideProblems;
        QTRY_VERIFY_WITH_TIMEOUT((wideProblems = ui.layoutProblems()).isEmpty(), 3000);
        QVERIFY2(wideProblems.isEmpty(), qPrintable(wideProblems.join(QStringLiteral("; "))));
        // A Tab stop like the button it replaces
        QVERIFY(play->activeFocusOnTab());
        // The fixture movie has a resume point: Play from Beginning is in the hero, on the left of Resume
        QQuickItem *restart = Ui::itemIn(page, QStringLiteral("detailsPlayFromBeginning"));
        QVERIFY(restart);
        QTRY_VERIFY(restart->isVisible());
        QVERIFY(restart->mapToScene(QPointF(restart->width(), 0)).x()
                <= play->mapToScene(QPointF(0, 0)).x());
        // Between the narrow and the wide layout the bar shows labels beside its icons, and its buttons and the ⋮ button must still fit
        for (const int width : {660, 700, 760, 900}) {
            QVERIFY(ui.opensWindowOfWidth(width));
            QTest::qWait(600);
            QStringList problems;
            QTRY_VERIFY2((problems = ui.layoutProblems()).isEmpty(),
                         qPrintable(QStringLiteral("%1 px: ").arg(width)
                                    + problems.join(QStringLiteral("; "))));
        }
        QVERIFY(ui.opensWindowOfWidth(500));
        QTRY_VERIFY(!play->isVisible() && narrowPlay->isVisible());
        // On a narrow window the two share the width, Play from Beginning first
        QQuickItem *narrowRestart =
            Ui::itemIn(page, QStringLiteral("detailsPlayFromBeginningNarrow"));
        QVERIFY(narrowRestart);
        QTRY_VERIFY(narrowRestart->isVisible());
        QTRY_VERIFY(narrowPlay->width() > facts->width() / 3);
        QVERIFY(narrowRestart->mapToScene(QPointF(narrowRestart->width(), 0)).x()
                <= narrowPlay->mapToScene(QPointF(0, 0)).x());
        QTest::qWait(1000);
        QStringList narrowProblems;
        QTRY_VERIFY2((narrowProblems = ui.layoutProblems()).isEmpty(),
                     qPrintable(narrowProblems.join(QStringLiteral("; "))));
        QVERIFY(narrowPlay->activeFocusOnTab());
        QStringList names;
        QStringList texts;
        QQmlListReference actions(page, "actions");
        for (qsizetype i = 0; i < actions.count(); ++i) {
            names << actions.at(i)->objectName();
            texts << actions.at(i)->property("text").toString();
        }
        // The bar keeps Cast, Download (the Download… menu of a series or a season), the favorite toggle, the watched state and Media Info; the ⋮ menu has Trailer, Stop Theme Song, the queue entries, Add to Playlist and Collection, Stop Automatic Downloads, the Edit submenu and Copy Stream URL, then Delete Media behind a separator (the favorite action is objectName toggleFavoriteAction; Play from Beginning is a hero button, not an action of the page)
        QCOMPARE(
            names,
            (QStringList{
                QStringLiteral("playOnAction"), QStringLiteral("downloadAction"),
                QStringLiteral("downloadMenuAction"), QStringLiteral("toggleFavoriteAction"),
                QStringLiteral("togglePlayedAction"), QStringLiteral("mediaInfoAction"),
                QStringLiteral("trailerAction"), QStringLiteral("stopThemeAction"),
                QStringLiteral("playNextAction"), QStringLiteral("addToQueueAction"),
                QStringLiteral("addToPlaylistAction"), QStringLiteral("addToCollectionAction"),
                QStringLiteral("stopDownloadsAction"), QStringLiteral("serverEditMenuAction"),
                QStringLiteral("copyStreamUrlAction"), QStringLiteral("overflowSeparatorDelete"),
                QStringLiteral("deleteMediaAction")}));
        // The entries show for an administrator, the Edit submenu with the entries it holds
        for (const char *name :
             {"addToPlaylistAction", "addToCollectionAction", "serverEditMenuAction",
              "copyStreamUrlAction", "mediaInfoAction"}) {
            QObject *action = page->findChild<QObject *>(QString::fromLatin1(name));
            QVERIFY2(action, name);
            QTRY_VERIFY2(action->property("visible").toBool(), name);
        }
        const auto childNames = [page](const char *menu) {
            QStringList list;
            QObject *action = page->findChild<QObject *>(QString::fromLatin1(menu));
            QQmlListReference children(action, "children");
            for (qsizetype i = 0; i < children.count(); ++i)
                list << children.at(i)->objectName();
            return list;
        };
        QCOMPARE(
            childNames("serverEditMenuAction"),
            (QStringList{QStringLiteral("editMetadataAction"), QStringLiteral("identifyAction"),
                         QStringLiteral("editImagesAction"), QStringLiteral("editSubtitlesAction"),
                         QStringLiteral("splitVersionsAction"),
                         QStringLiteral("refreshMetadataAction")}));
        const auto textOf = [page](const char *name) {
            return page->findChild<QObject *>(QString::fromLatin1(name))
                ->property("text")
                .toString();
        };
        QCOMPARE(textOf("serverEditMenuAction"), QStringLiteral("Edit"));
        QCOMPARE(textOf("addToPlaylistAction"), QStringLiteral("Add to Playlist…"));
        QCOMPARE(textOf("addToCollectionAction"), QStringLiteral("Add to Collection…"));
        // Refresh is the main menu's, for every page
        QVERIFY(!texts.contains(QStringLiteral("Refresh")));
    }
};

int main(int argc, char *argv[])
{
    return runUiTests<TestUiDetails>(argc, argv);
}
#include "moc_UiHarness.cpp"
#include "test_ui_details.moc"
