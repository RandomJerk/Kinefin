// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Host-side export names: separators, control and format characters never reach a path, the layout mirrors the library, the extension comes from the type's allowlist, the whole file name stays within the byte cap (multibyte text included) and collisions get a suffix
#include "downloads/ExportNames.h"

#include <QDir>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest/QtTest>

using Kinefin::DownloadRecord;
using Kinefin::ExportNames;

namespace {
DownloadRecord movie()
{
    DownloadRecord record;
    record.serverId = QStringLiteral("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    record.userId = QStringLiteral("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");
    record.itemId = QStringLiteral("00000000000000000000000000000001");
    record.name = QStringLiteral("Point Break");
    record.type = QStringLiteral("Movie");
    record.container = QStringLiteral("mkv");
    record.year = 1991;
    return record;
}
} // namespace

class TestDownloadExport : public QObject {
    Q_OBJECT
  private Q_SLOTS:
    void sanitisesComponents()
    {
        QCOMPARE(
            ExportNames::component(QStringLiteral("A/B\\C:D*E?F\"G<H>I|J"), QStringLiteral("x")),
            QStringLiteral("A B C D E F G H I J"));
        QCOMPARE(ExportNames::component(QStringLiteral("  ..name..  "), QStringLiteral("x")),
                 QStringLiteral("name"));
        QCOMPARE(ExportNames::component(QStringLiteral("..."), QStringLiteral("item")),
                 QStringLiteral("item"));
        QVERIFY(ExportNames::component(QString(500, QLatin1Char('a')), QStringLiteral("x"))
                    .toUtf8()
                    .size()
                <= ExportNames::MaxComponentBytes);
    }

    void dropsFormatCharacters_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("expected");
        QTest::newRow("right-to-left override")
            << QStringLiteral("Holiday\u202Egpj.sh") << QStringLiteral("Holidaygpj.sh");
        QTest::newRow("embeddings and pop")
            << QStringLiteral("\u202AAbyss\u202C \u202BStation\u202C\u202D")
            << QStringLiteral("Abyss Station");
        QTest::newRow("isolates") << QStringLiteral("\u2066Abyss\u2069 \u2067Sta\u2068tion\u2069")
                                  << QStringLiteral("Abyss Station");
        QTest::newRow("zero width")
            << QStringLiteral("Point\u200BBre\u200C\u200Dak") << QStringLiteral("PointBreak");
        QTest::newRow("marks and byte order mark")
            << QStringLiteral("\uFEFF\u200ENa\u00ADme\u200F\u061C") << QStringLiteral("Name");
        QTest::newRow("tag characters")
            << QString::fromUcs4(U"Flag\U000E0067\U000E0062\U000E007F") << QStringLiteral("Flag");
        // A hidden dot file stays impossible behind an invisible first character
        QTest::newRow("before a dot")
            << QStringLiteral("\u200B.hidden\u2060.") << QStringLiteral("hidden");
        QTest::newRow("combining marks and variation selectors stay")
            << QStringLiteral("Ame\u0301lie \u2615\uFE0F")
            << QStringLiteral("Ame\u0301lie \u2615\uFE0F");
    }

    void dropsFormatCharacters()
    {
        QFETCH(QString, text);
        QFETCH(QString, expected);
        QCOMPARE(ExportNames::component(text, QStringLiteral("x")), expected);
    }

    void fallsBackWhenOnlyFormatCharactersRemain()
    {
        const QString invisible = QString::fromUcs4(U"\u202E\u200B\u2066\u2069\uFEFF\U000E0041");
        QCOMPARE(ExportNames::component(invisible, QStringLiteral("item")), QStringLiteral("item"));
        QCOMPARE(ExportNames::component(invisible + QStringLiteral(" . "), QStringLiteral("item")),
                 QStringLiteral("item"));

        DownloadRecord film = movie();
        film.name = invisible;
        QCOMPARE(ExportNames::relativePath(film),
                 QStringLiteral("Movies/%1 (1991).mkv").arg(film.itemId));

        DownloadRecord episode = movie();
        episode.type = QStringLiteral("Episode");
        episode.seriesName = invisible;
        episode.name = invisible;
        episode.seasonNumber = 1;
        episode.episodeNumber = 2;
        QCOMPARE(ExportNames::relativePath(episode),
                 QStringLiteral("Series/Season 01/Series - S01E02 - %1.mkv").arg(episode.itemId));
    }

    void layoutsMoviesAndEpisodes()
    {
        const DownloadRecord film = movie();
        QCOMPARE(ExportNames::relativePath(film), QStringLiteral("Movies/Point Break (1991).mkv"));
        DownloadRecord episode = film;
        episode.type = QStringLiteral("Episode");
        episode.seriesName = QStringLiteral("Abyss Station");
        episode.name = QStringLiteral("Weightless");
        episode.seasonNumber = 2;
        episode.episodeNumber = 6;
        QCOMPARE(ExportNames::relativePath(episode),
                 QStringLiteral("Series/Season 02/Abyss Station - S02E06 - Weightless.mkv"));
    }

    void numbersSpecialsAsSeasonZero()
    {
        DownloadRecord episode = movie();
        episode.type = QStringLiteral("Episode");
        episode.seriesName = QStringLiteral("Abyss Station");
        episode.name = QStringLiteral("Recap");
        episode.seasonNumber = 0;
        episode.episodeNumber = 3;
        QCOMPARE(ExportNames::relativePath(episode),
                 QStringLiteral("Series/Season 00/Abyss Station - S00E03 - Recap.mkv"));

        // An unknown season stays unknown and the code falls back to the item id
        episode.seasonNumber = -1;
        QCOMPARE(ExportNames::relativePath(episode),
                 QStringLiteral("Series/Season Unknown/Abyss Station - %1 - Recap.mkv")
                     .arg(episode.itemId));
    }

    void capsTheWholeEpisodeFileName()
    {
        DownloadRecord episode = movie();
        episode.type = QStringLiteral("Episode");
        episode.seriesName = QString(300, QLatin1Char('S'));
        episode.name = QString(300, QLatin1Char('E'));
        episode.seasonNumber = 12;
        episode.episodeNumber = 34;
        const QString relative = ExportNames::relativePath(episode);
        const QString fileName = QFileInfo(relative).fileName();
        QVERIFY(fileName.toUtf8().size() <= ExportNames::MaxFileNameBytes);
        QVERIFY(fileName.contains(QStringLiteral(" - S12E34 - ")));
        QVERIFY(fileName.endsWith(QStringLiteral(".mkv")));
        // The collision suffix still fits a 255 byte file name
        QVERIFY(fileName.toUtf8().size() + QByteArray(" (999)").size() <= 255);
    }

    void capsTheWholeMultibyteFileName()
    {
        DownloadRecord episode = movie();
        episode.type = QStringLiteral("Episode");
        // Two and three bytes per character, so every cut can land inside a code point
        episode.seriesName = QStringLiteral("a") + QString(200, QChar(0x00E9));
        episode.name = QStringLiteral("b") + QString(200, QChar(0x20AC));
        episode.seasonNumber = 1;
        episode.episodeNumber = 2;
        const QString fileName = QFileInfo(ExportNames::relativePath(episode)).fileName();
        QVERIFY(fileName.toUtf8().size() <= ExportNames::MaxFileNameBytes);
        QVERIFY(!fileName.contains(QChar::ReplacementCharacter));
        QCOMPARE(QString::fromUtf8(fileName.toUtf8()), fileName);
        QVERIFY(fileName.endsWith(QStringLiteral(".mkv")));
    }

    void capsALongMovieTitleKeepingTheYear()
    {
        DownloadRecord film = movie();
        film.name = QString(500, QLatin1Char('T'));
        const QString fileName = QFileInfo(ExportNames::relativePath(film)).fileName();
        QVERIFY(fileName.toUtf8().size() <= ExportNames::MaxFileNameBytes);
        QVERIFY(fileName.endsWith(QStringLiteral(" (1991).mkv")));
    }

    void cutsComponentsOnACodePoint_data()
    {
        QTest::addColumn<QString>("text");
        QTest::newRow("2 bytes") << QStringLiteral("a") + QString(200, QChar(0x00E9));
        QTest::newRow("3 bytes") << QStringLiteral("a") + QString(200, QChar(0x20AC));
        QTest::newRow("4 bytes") << QStringLiteral("a")
                                        + QString::fromUcs4(U"\U0001F600").repeated(100);
        QTest::newRow("exactly at the cap")
            << QString(ExportNames::MaxComponentBytes / 2, QChar(0x00E9));
    }

    void cutsComponentsOnACodePoint()
    {
        QFETCH(QString, text);
        const QString clean = ExportNames::component(text, QStringLiteral("x"));
        const int bytes = int(clean.toUtf8().size());
        QVERIFY(bytes <= ExportNames::MaxComponentBytes);
        // At most one character (4 bytes) short of the cap
        QVERIFY(bytes > ExportNames::MaxComponentBytes - 4);
        QVERIFY(!clean.contains(QChar::ReplacementCharacter));
        QCOMPARE(QString::fromUtf8(clean.toUtf8()), clean);
    }

    void keepsOnlyListedExtensions_data()
    {
        QTest::addColumn<QString>("type");
        QTest::addColumn<QString>("container");
        QTest::addColumn<QString>("extension");
        QTest::newRow("mkv") << QStringLiteral("Movie") << QStringLiteral("mkv")
                             << QStringLiteral("mkv");
        QTest::newRow("mp4") << QStringLiteral("Episode") << QStringLiteral("mp4")
                             << QStringLiteral("mp4");
        QTest::newRow("m2ts") << QStringLiteral("Video") << QStringLiteral("m2ts")
                              << QStringLiteral("m2ts");
        QTest::newRow("upper case")
            << QStringLiteral("Movie") << QStringLiteral("WebM") << QStringLiteral("webm");
        QTest::newRow("desktop entry")
            << QStringLiteral("Movie") << QStringLiteral("desktop") << QStringLiteral("bin");
        QTest::newRow("shell script")
            << QStringLiteral("Episode") << QStringLiteral("sh") << QStringLiteral("bin");
        QTest::newRow("executable")
            << QStringLiteral("Video") << QStringLiteral("exe") << QStringLiteral("bin");
        QTest::newRow("web page") << QStringLiteral("Movie") << QStringLiteral("html")
                                  << QStringLiteral("bin");
        QTest::newRow("playlist") << QStringLiteral("Movie") << QStringLiteral("m3u")
                                  << QStringLiteral("bin");
        QTest::newRow("empty") << QStringLiteral("Movie") << QString() << QStringLiteral("bin");
        QTest::newRow("a list") << QStringLiteral("Movie") << QStringLiteral("mkv,webm")
                                << QStringLiteral("bin");
        QTest::newRow("padded") << QStringLiteral("Movie") << QStringLiteral(" mkv")
                                << QStringLiteral("bin");
        QTest::newRow("dotted") << QStringLiteral("Movie") << QStringLiteral(".mkv")
                                << QStringLiteral("bin");
        QTest::newRow("invisible character")
            << QStringLiteral("Movie") << QStringLiteral("mk\u200Bv") << QStringLiteral("bin");
        QTest::newRow("listed one as a prefix")
            << QStringLiteral("Movie") << QStringLiteral("mkvsh") << QStringLiteral("bin");
        QTest::newRow("a type with no list")
            << QStringLiteral("Series") << QStringLiteral("mkv") << QStringLiteral("bin");
    }

    void keepsOnlyListedExtensions()
    {
        QFETCH(QString, type);
        QFETCH(QString, container);
        QFETCH(QString, extension);
        QCOMPARE(DownloadRecord::fileExtension(type, container), extension);
    }

    void exportsAnUnlistedContainerAsBin()
    {
        // An earlier version stored any letters and digits the server sent
        DownloadRecord film = movie();
        film.container = QStringLiteral("desktop");
        QCOMPARE(ExportNames::relativePath(film), QStringLiteral("Movies/Point Break (1991).bin"));

        DownloadRecord episode = movie();
        episode.type = QStringLiteral("Episode");
        episode.container = QStringLiteral("sh");
        episode.seriesName = QStringLiteral("Abyss Station");
        episode.name = QStringLiteral("Weightless");
        episode.seasonNumber = 2;
        episode.episodeNumber = 6;
        QCOMPARE(ExportNames::relativePath(episode),
                 QStringLiteral("Series/Season 02/Abyss Station - S02E06 - Weightless.bin"));

        // A title that ends like a script stays a part of the name
        film.name = QStringLiteral("Run.desktop");
        film.year = 0;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QCOMPARE(ExportNames::availablePath(dir.path(), film),
                 dir.path() + QStringLiteral("/Movies/Run.desktop.bin"));
    }

    void suffixesCollisions()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const DownloadRecord film = movie();
        const QString first = ExportNames::availablePath(dir.path(), film);
        QVERIFY(QDir().mkpath(QFileInfo(first).absolutePath()));
        QVERIFY(QFile(first).open(QIODevice::WriteOnly));
        const QString second = ExportNames::availablePath(dir.path(), film);
        QCOMPARE(second, dir.path() + QStringLiteral("/Movies/Point Break (1991) (2).mkv"));
    }
};

QTEST_GUILESS_MAIN(TestDownloadExport)
#include "test_download_export.moc"
