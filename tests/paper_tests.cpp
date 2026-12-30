#include <QFontInfo>
#include <cmath>
#include <atomic>
#include <thread>
#include <optional>
#include <QBuffer>
#include <QClipboard>
#include <QDirIterator>
#include <QtWebEngineQuick/qtwebenginequickglobal.h>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>

#include <QQuickTextDocument>
#include <QTextDocument>

#include "articlehtml.h"
#include "backend.h"
#include "fakeminiflux.h"
#include "instance.h"
#include "mcp.h"
#include "swipegesture.h"
#include "wheelclock.h"
#include "theme.h"
#include "translator.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

// The window's item with this objectName. What a Repeater, ListView or Loader
// makes isn't a QObject child of the window, so findChild never finds it; walk
// the items instead. Popups aren't items: find those with findChild.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

// A hyprctl that answers with response-<option>.json beside it, or else
// response.json, and counts its calls by option.
QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    const QByteArray dir = directory.toUtf8();
    write(command, "#!/bin/bash\necho \"$3\" >> '" + dir + "/calls'\nf='" + dir + "/response-'\"$3\".json\n"
                   "[ -f \"$f\" ] || f='" + dir + "/response.json'\ncat \"$f\"\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readJson(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

// The placeholders in a text, sorted: %1 to %99, and the count (%n, %Ln).
QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

// Every text the sources hand to qsTr() or tr(), and whether a call passes it
// a count. It walks the code a token at a time, so a string never hides a
// comment or the other way round, C++'s adjacent literals join, and QML's
// single quotes count. A text that isn't a literal can't be in a catalog.
QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                // The arguments after the text, to the call's closing parenthesis.
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

class FakePicker : public FilePicker {
public:
    QUrl next;
    void openOpml() override { emit openSelected(next); }
    void saveOpml(const QUrl &) override { emit saveSelected(next); }
};

// A Backend set up for the fake server, once its first lists have loaded.
std::unique_ptr<Backend> connected(FakeMiniflux &server, QTemporaryDir &dir, FilePicker *picker = nullptr) {
    const QString config = dir.filePath("config.json");
    write(config, QJsonDocument(QJsonObject{{"server", server.url()}, {"api_key", server.apiKey}}).toJson());
    auto backend = std::make_unique<Backend>(config, picker);
    const bool loaded = QTest::qWaitFor([&] {
        return backend->sources()->rowCount() > 0 && !backend->loading() && backend->entries()->rowCount() > 0;
    });
    return loaded ? std::move(backend) : nullptr;
}

// QTest::keyClicks takes only widgets; a Quick window gets one key at a time.
void typeText(QWindow *window, const QString &text) {
    for (const QChar c : text)
        QTest::keyClick(window, c.toLatin1());
}

// The real Main.qml with a real Theme, Translator and Backend, in temp
// directories so the desktop's own theme, language and config never count,
// collecting every warning the engine reports.
struct Window {
    Translator translator;
    Theme theme;
    std::unique_ptr<Backend> backend;
    SwipeGesture swipe, paneSwipe;
    WheelClock wheelClock;
    QQmlApplicationEngine engine;
    QStringList warnings;
    QQuickWindow *window = nullptr;

    Window(QTemporaryDir &dir, FakeMiniflux *server, const QJsonObject &settings = {})
        : translator(dir.filePath("language")), theme(dir.path()) {
        const QString config = dir.filePath("config.json");
        if (server) {
            QJsonObject saved{{"server", server->url()}, {"api_key", server->apiKey}};
            for (auto it = settings.begin(); it != settings.end(); ++it)
                saved.insert(it.key(), it.value());
            write(config, QJsonDocument(saved).toJson());
        }
        backend = std::make_unique<Backend>(config);
        QCoreApplication::installTranslator(&translator);
        QObject::connect(&engine, &QQmlEngine::warnings, [this](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", backend.get());
        engine.rootContext()->setContextProperty("swipe", &swipe);
        engine.rootContext()->setContextProperty("paneSwipe", &paneSwipe);
        engine.rootContext()->setContextProperty("wheelClock", &wheelClock);
        engine.addImageProvider("article", backend->takeImageProvider());
        engine.load(QUrl("qrc:/Main.qml"));
        if (engine.rootObjects().isEmpty())
            return;
        window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        if (!window || !QTest::qWaitForWindowExposed(window))
            return;
        window->requestActivate();
        if (!QTest::qWaitForWindowActive(window))
            window = nullptr;
    }
    ~Window() { QCoreApplication::removeTranslator(&translator); }
};

} // namespace

class PaperTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    // The sanitizer is the line between a feed and the window: nothing that
    // runs, styles, frames or phones home gets through, and the text does.
    void articleHtmlKeepsTheTextAndDropsTheRest() {
        const auto article = ArticleHtml::sanitize(
            "<h1 class=\"x\" style=\"color:red\">Title &amp; more</h1>"
            "<p onclick=\"steal()\">Hello <a href=\"javascript:alert(1)\">bad</a> "
            "<a href=\"/about\" target=_blank>good</a> <a href='mailto:a@b.example'>mail</a></p>"
            "<script>document.write('<p>injected</p>')</script><style>p{color:red}</style>"
            "<!-- <p>comment</p> --><iframe src=\"https://evil.example/\"><p>inside</p></iframe>"
            "<iframe src=\"https://www.youtube.com/embed/abcDEF12345\"></iframe>"
            "<form><input value=x><button>Go</button></form>"
            "<figure><img src=\"pic.jpg\" onerror=\"x()\"><figcaption>Caption</figcaption></figure>"
            "<img data-src=\"https://cdn.example/lazy.png\" src=\"data:image/gif;base64,R0lGOD\">"
            "<p>1 < 2 and <unknown>kept</unknown> <svg><text>gone</text></svg></p>",
            QUrl("https://site.example/posts/1"));
        const QString &html = article.html;
        for (const char *banned : {"script", "style", "onclick", "onerror", "javascript", "injected", "comment",
                                   "inside", "evil", "button", "input", "svg", "gone", "class=\"x\"", "target", "data:"})
            QVERIFY2(!html.contains(banned, Qt::CaseInsensitive), banned);
        QVERIFY(html.contains("<h2>Title &amp; more</h2>"));
        QVERIFY(html.contains("<a href=\"https://site.example/about\">good</a>"));
        QVERIFY(html.contains("<a href=\"mailto:a@b.example\">mail</a>"));
        QVERIFY(html.contains("<a>bad</a>"));
        QVERIFY(html.contains("https://www.youtube.com/watch?v=abcDEF12345"));
        QVERIFY(html.contains("<p class=\"caption\">Caption</p>"));
        QVERIFY(html.contains("1 &lt; 2 and kept"));
        QCOMPARE(article.images, (QList<QUrl>{QUrl("https://site.example/posts/pic.jpg"),
                                              QUrl("https://cdn.example/lazy.png")}));

        // Footnotes open where they are read: a link to one becomes note:N
        // with its text kept, the way back (↩) goes, and a link to the same
        // page written in full counts too. Code is one block of lines.
        const auto notes = ArticleHtml::sanitize(
            "<p>Claim.<sup id=\"fnref:1\"><a href=\"#fn:1\">1</a></sup> More."
            "<sup><a href=\"https://site.example/posts/1#fn:2\">2</a></sup> <a href=\"#top\">Top</a></p>"
            "<pre><code>\nfirst line\n  second &lt;b&gt;\n</code></pre>"
            "<ol><li id=\"fn:1\"><p>The <em>first</em> note. <a href=\"#fnref:1\">&#8617;&#xFE0E;</a></p></li>"
            "<li id=\"fn:2\">Second note.</li></ol>",
            QUrl("https://site.example/posts/1"));
        QVERIFY2(notes.html.contains("<a class=\"note\" href=\"note:0\">1</a>"), qPrintable(notes.html));
        QVERIFY(notes.html.contains("<a class=\"note\" href=\"note:1\">2</a>"));
        QCOMPARE(notes.notes.value("0"), QString("The first note."));
        QCOMPARE(notes.notes.value("1"), QString("Second note."));
        // Notes aren't links; the place in the original is.
        QCOMPARE(ArticleHtml::links(notes.html).size(), 1);
        QVERIFY2(notes.html.contains("<a href=\"https://site.example/posts/1#top\">Top</a></p>"), qPrintable(notes.html));
        QVERIFY(!notes.html.contains(QChar(0x21A9)));
        QVERIFY2(notes.html.contains("<pre><code>first line<br>  second &lt;b&gt;</code></pre>"), qPrintable(notes.html));
        QCOMPARE(ArticleHtml::excerpt(notes.html.left(notes.html.indexOf("<pre>"))), QString("Claim. More. Top"));
        // A table of contents is no footnote: it goes to the place in the
        // article, marked there. A number set inside its link is one, and a note cited
        // twice is one note. A long note is cut, not kept whole.
        const auto more = ArticleHtml::sanitize(
            "<p><a href=\"#intro\">Introduction</a></p><h2 id=\"intro\">Introduction</h2>"
            "<p>Once<a href=\"#n3\"><sup>3</sup></a> and again<sup><a href=\"#n3\">3</a></sup>"
            " and <a class=\"footnote-ref\" href=\"#n4\">[4]</a>.</p>"
            "<ol><li id=\"n3\">Third.</li><li id=\"n4\">" + QString(4000, 'x') + "</li></ol>",
            QUrl("https://site.example/posts/1"));
        QVERIFY2(more.html.contains("<a href=\"section:0\">Introduction</a>"), qPrintable(more.html));
        QVERIFY2(more.html.contains("<h2><a name=\"s:0\"></a>Introduction</h2>"), qPrintable(more.html));
        QVERIFY(ArticleHtml::links(more.html).isEmpty());
        QVERIFY2(more.html.contains("<a class=\"note\" href=\"note:0\"><sup>3</sup></a>"), qPrintable(more.html));
        QVERIFY(more.html.contains("<sup><a class=\"note\" href=\"note:0\">3</a></sup>"));
        QVERIFY(more.html.contains("<a class=\"note\" href=\"note:1\">[4]</a>"));
        QCOMPARE(more.notes.size(), 2);
        QCOMPARE(more.notes.value("0"), QString("Third."));
        QCOMPARE(more.notes.value("1").size(), 2000);

        // A control character in a link's target, the picture marker among
        // them, can't reach the text: rendering ends, with the words.
        for (const QString &hostile : {QStringLiteral("<p>Hi <a href=\"#&#1;\">there"), QStringLiteral("<p>Hi <a href=\"#%01\">there"),
                                      QStringLiteral("<p><a href=\"https://x.example/&#1;5&#1;\">x</a> <img src=\"https://x.example/a.png\"></p>")}) {
            const auto marked = ArticleHtml::sanitize(hostile, QUrl("https://site.example/posts/1"));
            QCOMPARE(marked.html.count(QChar(1)), marked.images.size() * 2);
            const QString shown = ArticleHtml::render(marked, 600, [](int) { return ArticleHtml::Picture{}; });
            QVERIFY2(shown.size() < 400, qPrintable(shown));
        }

        // Written self-closing, as XHTML has them, they hold nothing: the
        // article goes on after them.
        const QString xhtml = ArticleHtml::sanitize(
            "<p>Before</p><iframe src=\"https://www.youtube.com/embed/abcDEF12345\"/><svg width=\"2\"/>"
            "<script src=\"x.js\"/><p>After</p>", QUrl("https://site.example/")).html;
        QVERIFY2(xhtml.contains("<p>After</p>"), qPrintable(xhtml));
        QVERIFY(xhtml.contains("https://www.youtube.com/watch?v=abcDEF12345"));
        QVERIFY(!xhtml.contains("x.js"));

        // A page fetched in full repeats the headline and the date Paper
        // already shows: dropped when they are surely the same, kept if not.
        const QDateTime at = QDateTime::fromString("2026-12-18T22:55:43Z", Qt::ISODate);
        const QString page = "<h2>Notes on compost, again</h2><p>Fri, 18 Dec 2026 22:55:43 +0000</p><p>The heap.</p>";
        QCOMPARE(ArticleHtml::dropRepeatedHeader(page, "Notes on Compost, Again!", at), QString("<p>The heap.</p>"));
        QCOMPARE(ArticleHtml::dropRepeatedHeader(page, "Notes on compost", at), page);
        QCOMPARE(ArticleHtml::dropRepeatedHeader(page, "Notes on compost, again", at.addDays(1)),
                 QString("<p>Fri, 18 Dec 2026 22:55:43 +0000</p><p>The heap.</p>"));
    }

    // Each image is drawn as the backend says, never wider than the column;
    // the feed's own sizes are kept as hints, and tracking pixels dropped.
    void articleImagesFitTheColumn() {
        const auto article = ArticleHtml::sanitize("<p><img src=\"https://a.example/wide.jpg\">"
                                                   "<img src=\"https://a.example/small.png\">"
                                                   "<img src=\"https://a.example/pending.png\" width=\"800\" height=\"400\">"
                                                   "<img src=\"https://a.example/pixel.gif\" width=\"1\" height=\"1\"></p>");
        QCOMPARE(article.images.size(), 3);
        QCOMPARE(article.hints, (QList<QSize>{QSize(0, 0), QSize(0, 0), QSize(800, 400)}));
        const QString html = ArticleHtml::render(article, 600, [](int index) -> ArticleHtml::Picture {
            if (index == 0)
                return {"image://article/wide.jpg", QSize(1600, 900)};
            if (index == 1)
                return {"image://article/small.png", QSize(120, 40)};
            return {};
        });
        QCOMPARE(html, QString("<p><img src=\"image://article/wide.jpg\" width=\"600\" height=\"337\">"
                               "<img src=\"image://article/small.png\" width=\"120\" height=\"40\"></p>"));

        // A picture that couldn't load says what it showed, in the caption
        // style; not when the figure's own caption says it already, or when
        // it said nothing.
        const auto failed = ArticleHtml::sanitize(
            "<p><img src=\"https://a.example/a.jpg\" alt=\"A heron & its catch\"></p>"
            "<figure><img src=\"https://a.example/b.jpg\" alt=\"The harbour at dawn\">"
            "<figcaption>The harbour at dawn</figcaption></figure>"
            "<p><img src=\"https://a.example/c.jpg\"></p>");
        const QString said = ArticleHtml::render(failed, 600, [](int) { return ArticleHtml::Picture{{}, {}, true}; });
        QCOMPARE(said.count("class=\"caption\""), 2); // the heron, and the figure's own caption
        QVERIFY2(said.contains("<span class=\"caption\">A heron &amp; its catch</span>"), qPrintable(said));
        QCOMPARE(said.count("The harbour at dawn"), 1);
    }

    void excerptAndThumbnailComeFromTheContent() {
        const QString content = "<figure><img src=\"https://t.example/p.gif\" width=\"1\" height=\"1\">"
                                "<img src=\"/hero.jpg\"><figcaption>Not this</figcaption></figure>"
                                "<p>First&nbsp;line &mdash; with   space.</p><p>Second line.</p>";
        QCOMPARE(ArticleHtml::excerpt(content), QString("First line — with space. Second line."));
        QCOMPARE(ArticleHtml::excerpt("<p>" + QString("word ").repeated(100) + "</p>", 22),
                 QString("word word word word…"));
        QCOMPARE(ArticleHtml::firstImage(content, QUrl("https://site.example/a/")),
                 QString("https://site.example/hero.jpg"));
        // Lazy markup leaves src empty, and a dropped player's poster isn't the article's.
        QCOMPARE(ArticleHtml::firstImage("<object><img src=\"/poster.jpg\"></object>"
                                         "<img src=\"\" data-src=\"/lazy.jpg\">",
                                         QUrl("https://site.example/a/")),
                 QString("https://site.example/lazy.jpg"));
    }

    void serverAddressesAreNormalized() {
        QCOMPARE(Miniflux::normalizeServer("rss.example.org"), QUrl("https://rss.example.org"));
        QCOMPARE(Miniflux::normalizeServer(" https://rss.example.org/v1/ "), QUrl("https://rss.example.org"));
        QCOMPARE(Miniflux::normalizeServer("http://host:8080/miniflux/"), QUrl("http://host:8080/miniflux"));
        QVERIFY(!Miniflux::normalizeServer("ftp://host").isValid());
        QVERIFY(!Miniflux::normalizeServer("").isValid());
    }

    void setupChecksTheKeyAndKeepsItPrivate() {
        FakeMiniflux server;
        QTemporaryDir dir;
        const QString config = dir.filePath("paper-reader/config.json");
        Backend backend(config);
        QVERIFY(!backend.configured());

        backend.connectToServer(server.url(), "wrong-key");
        QVERIFY(backend.connecting());
        QTRY_VERIFY(!backend.connecting());
        QCOMPARE(backend.setupError(), QString("The server didn't accept the API key."));
        QVERIFY(!backend.configured());
        QVERIFY(!QFile::exists(config));

        // Cancelled while waiting, a key that works is still not kept.
        server.delayMs = 200;
        backend.connectToServer(server.url(), "test-key");
        backend.cancelSetup();
        QVERIFY(!backend.connecting());
        QTest::qWait(400);
        QVERIFY(!backend.configured());
        QVERIFY(!QFile::exists(config));
        server.delayMs = 0;

        backend.connectToServer("not a url", "key");
        QCOMPARE(backend.setupError(), QString("That doesn't look like a server address."));

        backend.connectToServer(server.url() + "/v1/", "test-key");
        QTRY_VERIFY(backend.configured());
        QVERIFY(backend.setupError().isEmpty());
        // Owner bits only: nothing for the group or anyone else.
        QCOMPARE(QFileInfo(config).permissions() & 0x0fff, QFile::ReadUser | QFile::WriteUser);
        QCOMPARE(QFileInfo(dir.filePath("paper-reader")).permissions() & 0x0fff,
                 QFile::ReadUser | QFile::WriteUser | QFile::ExeUser);
        QFile file(config);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QJsonObject saved = QJsonDocument::fromJson(file.readAll()).object();
        QCOMPARE(saved.value("server").toString(), server.url());
        QCOMPARE(saved.value("api_key").toString(), QString("test-key"));

        // A second Backend starts from the saved file.
        Backend again(config);
        QVERIFY(again.configured());
        QCOMPARE(again.serverUrl(), server.url());
    }

    // A redirect to another server never carries the key there, during
    // setup or after it.
    void theKeyStaysWithItsServer() {
        FakeMiniflux elsewhere;
        FakeMiniflux server;
        server.seed();
        server.redirectTo = elsewhere.url();
        QTemporaryDir dir;
        Backend setup(dir.filePath("setup.json"));
        setup.connectToServer(server.url(), "test-key");
        QTRY_VERIFY(!setup.connecting());
        QVERIFY(!setup.configured());
        QVERIFY(!setup.setupError().isEmpty());

        const QString config = dir.filePath("config.json");
        write(config, QJsonDocument(QJsonObject{{"server", server.url()}, {"api_key", server.apiKey}}).toJson());
        Backend backend(config);
        QSignalSpy notices(&backend, &Backend::notice);
        QTRY_VERIFY(notices.size() > 0);
        QTest::qWait(200);
        QVERIFY(!server.tokens.isEmpty());
        QVERIFY(!elsewhere.tokens.contains("test-key"));
    }

    // Switching servers forgets the old one's articles, and an answer
    // from it that arrives late changes nothing on the new one.
    void aNewAccountForgetsTheOldOne() {
        FakeMiniflux first;
        first.seed();
        FakeMiniflux second;
        QTemporaryDir dir;
        auto backend = connected(first, dir);
        QVERIFY(backend);
        backend->selectEntry(0);
        backend->selectSource(1);
        QTRY_VERIFY(!backend->loading() && backend->entries()->rowCount() > 0);

        // Changes still being saved hold the switch, and say so.
        QTRY_COMPARE(first.requests.filter("PUT /v1/entries").size(), 1);
        first.delayMs = 300;
        const int marks = first.requests.filter("PUT /v1/entries").size();
        backend->markAllRead(backend->listKey());
        backend->connectToServer(second.url(), "test-key");
        QVERIFY(!backend->setupError().isEmpty());
        QCOMPARE(backend->serverUrl(), first.url());
        QTRY_COMPARE(first.requests.filter("PUT /v1/entries").size(), marks + 1);
        QTest::qWait(400);

        // Reads still on their way are dropped by the switch instead.
        backend->reload();
        backend->connectToServer(second.url(), "test-key");
        QTRY_COMPARE(backend->serverUrl(), second.url());
        QCOMPARE(backend->entries()->rowCount(), 0);
        QCOMPARE(backend->entryIndex(), -1);
        QVERIFY(backend->articleHtml().isEmpty());
        QTest::qWait(600);
        QCOMPARE(first.requests.filter("PUT /v1/entries").size(), marks + 1);
        QVERIFY(second.requests.filter("PUT").isEmpty());
        QCOMPARE(backend->entries()->rowCount(), 0);
    }

    // A proxy's sign-in page is not Miniflux saying yes.
    void aSignInPageIsNotAnAnswer() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        auto backend = connected(server, dir);
        QVERIFY(backend);
        QSignalSpy notices(backend.get(), &Backend::notice);
        const int rows = backend->entries()->rowCount();
        server.signIn = true;
        backend->reload();
        QTRY_VERIFY(!backend->loading());
        QTRY_VERIFY(notices.size() > 0);
        QCOMPARE(backend->entries()->rowCount(), rows);
        QCOMPARE(backend->sources()->rowCount() > 3, true);

        backend->selectEntry(1);
        const bool starred = backend->entries()->at(1).starred;
        backend->toggleStar();
        QTRY_COMPARE(backend->entries()->at(1).starred, starred);
    }

    void sourcesListSmartListsThenCategoriesWithCounts() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        auto backend = connected(server, dir);
        QVERIFY(backend);
        const QList<Source> &rows = backend->sources()->rows();
        QStringList titles;
        QList<int> counts;
        for (const Source &source : rows) {
            titles << source.title;
            counts << source.unread;
        }
        // Feeds sort within their category; an empty one is listed, for
        // feeds to be moved into.
        QCOMPARE(titles, (QStringList{"Inbox", "Starred", "Today", "Design", "Field Notes", "The Margin",
                                      "Empty", "Science", "Low Orbit"}));
        QCOMPARE(counts[0], 9);
        QCOMPARE(counts[1], 3); // starred and unread
        QCOMPARE(counts[3], 6);
        QCOMPARE(counts[4], 3);
        // Miniflux's own "All", for feeds given no category, is left out
        // of the sidebar while empty, but feeds can still move into it.
        QCOMPARE(backend->categories().size(), 4);
        QCOMPARE(backend->categories().last().toMap().value("title").toString(), QString("Uncategorized"));
        // Given a feed, it shows, after the other categories.
        backend->moveFeed(10, 1);
        QTRY_VERIFY(backend->sources()->find(Source::Category, 1) >= 0);
        QCOMPARE(backend->sources()->rows().at(backend->sources()->find(Source::Category, 1)).title,
                 QString("Uncategorized"));
        QCOMPARE(backend->sources()->find(Source::Category, 1), backend->sources()->rowCount() - 2);
        QCOMPARE(backend->sources()->rows().last().id, 10);
        backend->moveFeed(10, 11);
        QTRY_COMPARE(backend->sources()->find(Source::Category, 1), -1);
        // Renamed, it is the user's own; a later "All" is theirs too.
        server.categories[0].second = "Unsorted";
        server.categories.append({60, "All"});
        backend->reload();
        QTRY_VERIFY(backend->sources()->find(Source::Category, 60) >= 0);
        QCOMPARE(backend->sources()->rows().at(backend->sources()->find(Source::Category, 60)).title, QString("All"));
        QCOMPARE(backend->sources()->rows().at(backend->sources()->find(Source::Category, 1)).title, QString("Unsorted"));
        server.categories[0].second = "All";
        server.categories.removeLast();
        backend->reload();
        QTRY_COMPARE(backend->sources()->find(Source::Category, 1), -1);
        // Feeds with an icon show it; the others are drawn as their initial.
        const QModelIndex margin = backend->sources()->index(backend->sources()->find(Source::Feed, 10));
        QTRY_VERIFY(margin.data(SourceModel::IconRole).toString().startsWith("image://article/icon-0-10-"));
        QCOMPARE(backend->sources()->index(4).data(SourceModel::IconRole).toString(), QString());
        const int marginEntry = backend->entries()->find(101);
        QCOMPARE(backend->entries()->index(marginEntry).data(EntryModel::FeedIconRole).toString(),
                 margin.data(SourceModel::IconRole).toString());
        QCOMPARE(backend->listTitle(), QString("Inbox"));
        QCOMPARE(backend->entries()->rowCount(), 9);
    }

    void eachSourceAsksForItsOwnArticles() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        auto backend = connected(server, dir);
        QVERIFY(backend);
        // Its read articles too.
        backend->setShowAll(true);
        const auto load = [&](int row) {
            backend->selectSource(row);
            return QTest::qWaitFor([&] { return !backend->loading(); });
        };
        QVERIFY(load(1));
        QCOMPARE(backend->entries()->rowCount(), 3);
        QVERIFY(server.requests.filter("GET /v1/entries?").last().contains("starred=true"));
        QVERIFY(load(3));
        QCOMPARE(backend->listTitle(), QString("Design"));
        QCOMPARE(backend->entries()->rowCount(), 8);
        QVERIFY(server.requests.filter("GET /v1/entries?").last().contains("category_id=11"));
        QVERIFY(load(backend->sources()->find(Source::Feed, 20)));
        QCOMPARE(backend->entries()->rowCount(), 4);
        QVERIFY(server.requests.filter("GET /v1/entries?").last().contains("feed_id=20"));
        QVERIFY(backend->listIsFeed());
        // Newest first.
        const auto &entries = backend->entries()->entries();
        QVERIFY(std::is_sorted(entries.begin(), entries.end(),
                               [](const Entry &a, const Entry &b) { return a.published > b.published; }));
    }

    void longListsLoadAPageAtATime() {
        FakeMiniflux server;
        server.seed();
        for (int i = 0; i < 70; ++i)
            server.entries.append(server.entry(1000 + i, server.feeds[0], QStringLiteral("Old %1").arg(i),
                                               QDateTime::currentDateTimeUtc().addDays(-30 - i), true, false));
        QTemporaryDir dir;
        auto backend = connected(server, dir);
        QVERIFY(backend);
        QCOMPARE(backend->entries()->rowCount(), 50);
        QVERIFY(backend->canLoadMore());
        // Reading near the end of the page fetches the next one.
        backend->selectEntry(47);
        // The next page waits for the mark, then starts one row sooner:
        // the article read has left the server's Unread.
        QTRY_COMPARE(backend->entries()->rowCount(), 79);
        QCOMPARE(server.requests.filter("offset=49").size(), 1);
        QVERIFY(server.requests.filter("offset=50").isEmpty());
        QTRY_VERIFY(!backend->canLoadMore());

    }

    // Starred with read ones hidden: read, then unstarred, an article
    // left the server's list once, and the next page starts one sooner.
    // A row that leaves the server's list as it is read or unstarred
    // starts the next page one sooner; in All, reading leaves nothing.
    void aDepartureMovesTheNextPage() {
        FakeMiniflux server;
        server.seed();
        for (int i = 0; i < 60; ++i)
            server.entries.append(server.entry(1000 + i, server.feeds[0], QStringLiteral("Kept %1").arg(i),
                                               QDateTime::currentDateTimeUtc().addDays(-30 - i), true, true));
        QTemporaryDir dir;
        auto backend = connected(server, dir);
        QVERIFY(backend);
        // The first unread row, so that reading it changes something.
        const auto unreadRow = [&] {
            for (int row = 0; row < backend->entries()->rowCount(); ++row)
                if (backend->entries()->at(row).unread && row != backend->entryIndex())
                    return row;
            return -1;
        };
        // The request for the next page, once the article read has gone.
        const auto nextPageAt = [&](int row) -> QString {
            const qsizetype asked = server.requests.filter("GET /v1/entries?").size();
            backend->selectEntry(row);
            if (!QTest::qWaitFor([&] { return backend->m_sending == 0 && !backend->loading(); }))
                return {};
            backend->loadMore();
            if (!QTest::qWaitFor([&] { return server.requests.filter("GET /v1/entries?").size() > asked && !backend->loading(); }))
                return {};
            return server.requests.filter("GET /v1/entries?").last();
        };
        // Unread, in a feed as in Inbox.
        backend->selectSource(backend->sources()->find(Source::Feed, server.feeds[0].id));
        QTRY_VERIFY(!backend->listPending() && !backend->loading() && backend->entries()->rowCount() == 50);
        QVERIFY(nextPageAt(unreadRow()).contains("offset=49"));
        // All: what is read stays listed.
        backend->setShowAll(true);
        QTRY_VERIFY(!backend->listPending() && !backend->loading() && backend->entries()->rowCount() == 50);
        QVERIFY(nextPageAt(unreadRow()).contains("offset=50"));
        // Starred, whichever is chosen: unstarring leaves it, reading doesn't.
        backend->setShowAll(false);
        backend->selectSource(backend->sources()->find(Source::Starred, 0));
        QTRY_VERIFY(!backend->listPending() && !backend->loading() && backend->entries()->rowCount() == 50);
        backend->toggleStarAt(3);
        QVERIFY(nextPageAt(unreadRow()).contains("offset=49"));
    }

    // A list that can't come in as All leaves the Unread one, chosen and paged
    // as it was, and nothing saved.
    void aFailedChoiceLeavesTheListAsItWas() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        auto backend = connected(server, dir);
        QVERIFY(backend);
        const QString key = backend->listKey();
        server.down = true;
        backend->setShowAll(true);
        QVERIFY(backend->showAll());
        QTRY_VERIFY(!backend->showAll() && !backend->listPending());
        QCOMPARE(backend->listKey(), key);
        QVERIFY(backend->unreadOnly(backend->shownView()));
        QFile config(dir.filePath("config.json"));
        QVERIFY(config.open(QIODevice::ReadOnly));
        QVERIFY(!QJsonDocument::fromJson(config.readAll()).object().contains("show_all"));
    }

    // Space at the end of what's loaded carries on into the next page,
    // rather than saying there is nothing more.
    void nextUnreadWaitsForTheNextPage() {
        FakeMiniflux server;
        server.seed();
        for (int i = 0; i < 70; ++i)
            server.entries.append(server.entry(1000 + i, server.feeds[0], QStringLiteral("Old %1").arg(i),
                                               QDateTime::currentDateTimeUtc().addDays(-30 - i), true, false));
        QTemporaryDir dir;
        auto backend = connected(server, dir);
        QVERIFY(backend);
        server.delayMs = 200;
        backend->selectEntry(49);
        QVERIFY(backend->nextUnread());
        QTRY_COMPARE(backend->entryIndex(), 50);
        QCOMPARE(backend->entries()->at(50).title, QString("Old 41"));
    }

    void readingAnArticleMarksItReadAndCountsFollow() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        auto backend = connected(server, dir);
        QVERIFY(backend);
        const Entry first = backend->entries()->at(0);
        const int feedRow = backend->sources()->find(Source::Feed, first.feedId);
        const int feedUnread = backend->sources()->at(feedRow).unread;

        backend->selectEntry(0);
        QCOMPARE(backend->entryIndex(), 0);
        QCOMPARE(backend->article().value("title").toString(), first.title);
        QVERIFY(!backend->entries()->at(0).unread);
        QCOMPARE(backend->sources()->at(0).unread, 8);
        QCOMPARE(backend->sources()->at(feedRow).unread, feedUnread - 1);
        QTRY_COMPARE(server.find(first.id)->value("status").toString(), QString("read"));

        backend->toggleRead();
        QVERIFY(backend->article().value("unread").toBool());
        QCOMPARE(backend->sources()->at(0).unread, 9);
        QTRY_COMPARE(server.find(first.id)->value("status").toString(), QString("unread"));

        const bool starred = first.starred;
        backend->toggleStar();
        QCOMPARE(backend->article().value("starred").toBool(), !starred);
        QTRY_COMPARE(server.find(first.id)->value("starred").toBool(), !starred);
    }

    void aFailedActionIsUndoneAndReported() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        auto backend = connected(server, dir);
        QVERIFY(backend);
        QSignalSpy notices(backend.get(), &Backend::notice);
        // Refused: a server failing for a while keeps the change instead.
        server.failWrites = true;
        server.failStatus = 422;
        backend->selectEntry(0);
        QVERIFY(!backend->entries()->at(0).unread);
        QTRY_VERIFY(backend->entries()->at(0).unread);
        QCOMPARE(backend->sources()->at(0).unread, 9);
        QCOMPARE(notices.size(), 1);
        QCOMPARE(notices[0][0].toString(), QString("Couldn't mark as read: store: unable to update"));
        QVERIFY(notices[0][1].toBool());

        const bool starred = backend->entries()->at(0).starred;
        backend->toggleStar();
        QTRY_COMPARE(notices.size(), 2);
        QCOMPARE(backend->entries()->at(0).starred, starred);

        // Undone even when its list has gone: the counts come back.
        QTRY_COMPARE(backend->sources()->at(0).unread, 9);
        server.delayMs = 150;
        backend->selectEntry(1);
        QCOMPARE(backend->sources()->at(0).unread, 8);
        backend->selectSource(2);
        QTRY_COMPARE(notices.size(), 3);
        QTRY_COMPARE(backend->sources()->at(0).unread, 9);
    }

    // A list being loaded doesn't take the name of the one still shown.
    void aListLoadingKeepsTheRowsShown() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        auto backend = connected(server, dir);
        QVERIFY(backend);
        const qint64 first = backend->entries()->at(0).id;
        server.delayMs = 200;
        backend->selectSource(backend->sources()->find(Source::Feed, 20));
        // The source shows as chosen and named; the rows are still Unread's.
        QCOMPARE(backend->sourceIndex(), backend->sources()->find(Source::Feed, 20));
        QCOMPARE(backend->listTitle(), QString("Low Orbit"));
        QCOMPARE(backend->listUnread(), 3);
        QCOMPARE(backend->entries()->at(0).id, first);
        QTRY_VERIFY(!backend->listPending());
        QCOMPARE(backend->listTitle(), QString("Low Orbit"));
        QVERIFY(backend->entries()->rowCount() > 0);
        for (const Entry &entry : backend->entries()->entries())
            QCOMPARE(entry.feedId, qint64(20));
    }

    // Read and star changes made together, a reload while they're on their
    // way, and a mark made after Mark All all end as the user left them.
    void writesAndReloadsAgree() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        auto backend = connected(server, dir);
        QVERIFY(backend);
        int row = -1;
        for (int i = 0; i < backend->entries()->rowCount() && row < 0; ++i)
            if (backend->entries()->at(i).unread && !backend->entries()->at(i).starred)
                row = i;
        QVERIFY(row >= 0);
        const qint64 id = backend->entries()->at(row).id;
        const int starredUnread = backend->sources()->at(1).unread;

        // Open (reads it), star, then mark unread before anything is back.
        server.delayMs = 150;
        backend->selectEntry(row);
        backend->toggleStar();
        backend->toggleRead();
        // A reload asked for meanwhile doesn't put back the old flags.
        backend->reload();
        QTRY_VERIFY(server.find(id)->value("starred").toBool()
                    && server.find(id)->value("status").toString() == "unread");
        QTRY_VERIFY(!backend->loading());
        QTest::qWait(400);
        const int at = backend->entries()->find(id);
        QVERIFY(at >= 0);
        QVERIFY(backend->entries()->at(at).unread);
        QVERIFY(backend->entries()->at(at).starred);
        // Starred counts it: starred and unread.
        QTRY_COMPARE(backend->sources()->at(1).unread, starredUnread + 1);

        // Mark All in a feed, then M on one of its articles: M wins.
        server.delayMs = 0;
        backend->selectSource(backend->sources()->find(Source::Feed, 10));
        QTRY_VERIFY(!backend->loading() && backend->listTitle() == "The Margin");
        backend->selectEntry(0);
        QTRY_VERIFY(!server.requests.filter("PUT /v1/entries").isEmpty());
        QTest::qWait(100);
        server.delayMs = 150;
        backend->markAllRead(backend->listKey());
        backend->toggleRead();
        const qint64 kept = backend->entries()->at(0).id;
        QTRY_VERIFY(!server.requests.filter("/v1/entries/ids?").isEmpty());
        QTRY_COMPARE(server.find(kept)->value("status").toString(), QString("unread"));
        QTest::qWait(400);
        QCOMPARE(server.find(kept)->value("status").toString(), QString("unread"));
        QVERIFY(backend->entries()->at(0).unread);
    }

    // A reload that finishes while a mark is still being applied waits for
    // it, so the next page of Unread starts in the right place.
    void aReloadDuringAMarkKeepsPaging() {
        FakeMiniflux server;
        server.seed();
        for (int i = 0; i < 70; ++i)
            server.entries.append(server.entry(1000 + i, server.feeds[0], QStringLiteral("Old %1").arg(i),
                                               QDateTime::currentDateTimeUtc().addDays(-30 - i), true, false));
        QTemporaryDir dir;
        auto backend = connected(server, dir);
        QVERIFY(backend);
        server.holdWritesMs = 300;
        backend->selectEntry(0);
        backend->reload();
        QTest::qWait(100);
        // The reload's answer (still listing the article) waits for the mark.
        QVERIFY(backend->loading());
        QTRY_VERIFY_WITH_TIMEOUT(!backend->loading(), 3000);
        server.holdWritesMs = 0;
        backend->loadMore();
        QTRY_VERIFY(!backend->loading() && !backend->canLoadMore());
        // Every article still unread on the server is listed, once.
        QSet<qint64> ids;
        for (const Entry &entry : backend->entries()->entries())
            ids.insert(entry.id);
        QCOMPARE(ids.size(), backend->entries()->rowCount());
        int unread = 0;
        for (const QJsonObject &entry : server.entries) {
            if (entry.value("status").toString() != "unread")
                continue;
            ++unread;
            QVERIFY2(ids.contains(entry.value("id").toInteger()), qPrintable(entry.value("title").toString()));
        }
        QCOMPARE(unread, 78);
    }

    // Quick changes are sent one at a time, and the last one wins.
    void rapidChangesEndAsTheLastOne() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        auto backend = connected(server, dir);
        QVERIFY(backend);
        backend->selectEntry(0);
        QTRY_COMPARE(server.requests.filter("PUT /v1/entries").size(), 1);
        const bool starred = backend->entries()->at(0).starred;
        const int stars = backend->sources()->at(1).unread;
        server.delayMs = 100;
        const int before = server.requests.filter("PUT /v1/entries").size();
        backend->toggleStar();
        backend->toggleStar();
        backend->toggleStar();
        QCOMPARE(backend->entries()->at(0).starred, !starred);
        QTRY_COMPARE(server.requests.filter("PUT /v1/entries").size(), before + 1);
        QTest::qWait(400);
        QCOMPARE(server.requests.filter("PUT /v1/entries").size(), before + 1);
        const qint64 id = backend->entries()->at(0).id;
        QCOMPARE(server.find(id)->value("starred").toBool(), !starred);
        QCOMPARE(backend->sources()->at(1).unread, stars);
    }

    void anUnreachableServerKeepsWhatWasLoaded() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        auto backend = connected(server, dir);
        QVERIFY(backend);
        backend->selectEntry(1);
        QTRY_VERIFY(backend->articleHtml().contains("<img") && !backend->articleHtml().contains("placeholder"));
        const QString html = backend->articleHtml();
        QVERIFY(html.contains("First paragraph"));

        server.down = true;
        QSignalSpy notices(backend.get(), &Backend::notice);
        backend->selectEntry(2);
        QTRY_VERIFY(backend->offline());
        QTRY_VERIFY(!notices.isEmpty());
        // The mark waits rather than being undone.
        QVERIFY2(notices[0][0].toString().startsWith("You're offline."), qPrintable(notices[0][0].toString()));
        const qint64 marked = backend->entries()->at(2).id;
        QVERIFY(!backend->entries()->at(2).unread);
        // Everything loaded is still there to read.
        QCOMPARE(backend->entries()->rowCount(), 9);
        backend->selectEntry(1);
        QCOMPARE(backend->articleHtml(), html);

        // Going to another list offline stays on this one.
        backend->selectSource(1);
        QTRY_COMPARE(backend->sourceIndex(), 0);
        QVERIFY(!backend->loading());
        QCOMPARE(backend->listTitle(), QString("Inbox"));
        QCOMPARE(backend->entries()->rowCount(), 9);
        QCOMPARE(backend->articleHtml(), html);

        backend->refresh();
        QTRY_VERIFY(!backend->refreshing());
        QVERIFY(backend->offline());

        server.down = false;
        backend->refresh();
        QTRY_VERIFY(!backend->refreshing());
        QTRY_VERIFY(!backend->offline());
        // Back: the mark made offline reaches the server.
        QTRY_COMPARE(server.find(marked)->value("status").toString(), QString("read"));
        QTRY_COMPARE(backend->pendingChanges(), 0);
    }

    void markAllReadMarksWhatWasListed() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        auto backend = connected(server, dir);
        QVERIFY(backend);

        // A feed in one call.
        backend->selectSource(backend->sources()->find(Source::Feed, 20));
        QTRY_VERIFY(!backend->loading());

        // Asked about one list, answered once another shows: nothing happens.
        QSignalSpy notices(backend.get(), &Backend::notice);
        const QString feedList = backend->listKey();
        backend->selectSource(0);
        backend->markAllRead(feedList);
        QCOMPARE(notices.size(), 1);
        QVERIFY(notices[0][1].toBool());
        QTRY_VERIFY(!backend->loading());
        QVERIFY(server.requests.filter("mark-all-as-read").isEmpty());

        // A feed by the ids of its unread articles, which Z can put back.
        backend->selectSource(backend->sources()->find(Source::Feed, 20));
        QTRY_VERIFY(!backend->loading());
        QSignalSpy offered(backend.get(), &Backend::undoOffered);
        backend->markAllRead(backend->listKey());
        QTRY_COMPARE(backend->sources()->at(backend->sources()->find(Source::Feed, 20)).unread, 0);
        QVERIFY(server.requests.filter("/v1/entries/ids?").value(0).contains("feed_id=20"));
        QCOMPARE(backend->sources()->at(0).unread, 6);
        QCOMPARE(offered.size(), 1);
        QVERIFY(backend->undoable());
        for (int row = 0; row < backend->entries()->rowCount(); ++row)
            QVERIFY(!backend->entries()->at(row).unread);
        // Undo puts back exactly those three: the one read before stays read.
        backend->undoMarkRead();
        QVERIFY(!backend->undoable());
        QTRY_COMPARE(backend->sources()->at(backend->sources()->find(Source::Feed, 20)).unread, 3);
        QCOMPARE(server.find(112)->value("status").toString(), QString("read"));
        int unreadRows = 0;
        for (int row = 0; row < backend->entries()->rowCount(); ++row)
            unreadRows += backend->entries()->at(row).unread;
        QCOMPARE(unreadRows, 3);

        // Starred by the ids of its unread articles: the others stay unread.
        backend->selectSource(1);
        QTRY_VERIFY(!backend->loading());
        backend->markAllRead(backend->listKey());
        QTRY_COMPARE(backend->sources()->at(1).unread, 0);
        const QString asked = server.requests.filter("/v1/entries/ids?").last();
        QVERIFY(asked.contains("starred=true") && asked.contains("status=unread"));
        QTRY_COMPARE(backend->sources()->at(0).unread, 6);
    }

    void markOlderReadLeavesNewerOnes() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        auto backend = connected(server, dir);
        QVERIFY(backend);

        // In Unread, from the third article down: the two above stay unread,
        // and the ones read leave the list without breaking its paging.
        QTRY_VERIFY(!backend->loading() && backend->entries()->rowCount() == 9);
        backend->selectEntry(2);
        const QDateTime from = backend->entries()->at(2).published;
        QTRY_VERIFY(server.requests.filter("PUT /v1/entries").size() == 1);
        backend->markOlderRead();
        QTRY_VERIFY(backend->undoable());
        for (const QJsonObject &entry : server.entries) {
            const QDateTime published = QDateTime::fromString(entry.value("published_at").toString(), Qt::ISODate);
            if (published.toSecsSinceEpoch() < from.toSecsSinceEpoch())
                QCOMPARE(entry.value("status").toString(), QString("read"));
        }
        QVERIFY(backend->entries()->at(0).unread);
        QVERIFY(backend->entries()->at(1).unread);
        QVERIFY(!backend->entries()->at(3).unread);
        QTRY_COMPARE(backend->sources()->at(0).unread, 2);
        QVERIFY(!backend->canLoadMore());
        QCOMPARE(backend->entries()->rowCount(), 9);
    }

    void listOptionsShapeTheList() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        // Hide Read Articles, as an older Paper kept it: Unread decides now.
        // One starred article already read.
        for (QJsonObject &entry : server.entries)
            if (entry.value("status").toString() == "read") {
                entry.insert("starred", true);
                break;
            }
        const QJsonObject older{{"4:20", QJsonObject{{"hide_read", true}}},
                                {"4:10", QJsonObject{{"hide_read", true}, {"oldest_first", true}}}};
        QVERIFY(write(dir.filePath("config.json"),
                      QJsonDocument(QJsonObject{{"server", server.url()}, {"api_key", server.apiKey}, {"list_options", older}})
                          .toJson()));
        auto backend = std::make_unique<Backend>(dir.filePath("config.json"));
        QTRY_VERIFY(backend->sources()->rowCount() > 0 && !backend->loading() && backend->entries()->rowCount() > 0);
        const int margin = backend->sources()->find(Source::Feed, 10);

        // Unread only, at first, in a feed as in Inbox; All shows the rest.
        QVERIFY(!backend->showAll());
        backend->selectSource(margin);
        QTRY_VERIFY(!backend->loading() && backend->entries()->rowCount() == 3);
        QVERIFY(server.requests.filter("GET /v1/entries?").last().contains("status=unread"));
        QVERIFY(server.requests.filter("GET /v1/entries?").last().contains("direction=asc"));
        backend->setShowAll(true);
        QTRY_VERIFY(!backend->loading() && backend->entries()->rowCount() == 4);
        QVERIFY(!server.requests.filter("GET /v1/entries?").last().contains("status=unread"));
        const qint64 oldest = backend->entries()->at(0).id;

        // The old choice is out of the file, the order kept.
        const auto saved = [&] {
            QFile file(dir.filePath("config.json"));
            return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
        };
        QCOMPARE(saved().value("list_options").toObject(),
                 (QJsonObject{{"4:10", QJsonObject{{"oldest_first", true}}}}));
        QVERIFY(saved().value("show_all").toBool());

        // Newest first again; both choices kept with the settings.
        backend->setListOption(Source::Feed, 10, "oldestFirst", false);
        QTRY_VERIFY(!backend->loading() && backend->entries()->at(3).id == oldest);
        {
            Backend again(dir.path() + "/config.json");
            QVERIFY(again.showAll());
            QCOMPARE(again.listOptions(Source::Feed, 10).value("oldestFirst").toBool(), false);
        }
        // Starred shows every starred article, whichever is chosen.
        backend->setShowAll(false);
        backend->selectSource(backend->sources()->find(Source::Starred, 0));
        QTRY_VERIFY(!backend->loading() && backend->entries()->rowCount() == 4);
        QVERIFY(!backend->listFiltersRead());
        QVERIFY(!server.requests.filter("GET /v1/entries?").last().contains("status=unread"));

        // Reading one in a feed takes it out of the list's paging, as in Inbox.
        backend->selectSource(margin);
        QTRY_VERIFY(!backend->loading() && backend->entries()->rowCount() == 3);
        QVERIFY(backend->listFiltersRead());
        backend->selectEntry(0);
        QTRY_COMPARE(backend->sources()->at(margin).unread, 2);
        QCOMPARE(backend->entries()->rowCount(), 3);
        QVERIFY(!backend->canLoadMore());
    }

    void placesLastAcrossRestarts() {
        FakeMiniflux server, other;
        server.seed();
        other.seed();
        QTemporaryDir dir;
        const QVariantMap where{{"words", "Paragraph 12 says"}, {"pos", 2140}, {"offset", 36.5}};
        {
            auto backend = connected(server, dir);
            QVERIFY(backend);
            backend->setPlace(101, where);
            backend->setPlace(102, where);
            backend->setPlace(102, {});
        }
        // Kept for this server, and the one read to its end forgotten.
        auto backend = connected(server, dir);
        QVERIFY(backend);
        QCOMPARE(backend->place(101).value("words").toString(), QString("Paragraph 12 says"));
        QCOMPARE(backend->place(101).value("pos").toInt(), 2140);
        QCOMPARE(backend->place(101).value("offset").toDouble(), 36.5);
        QVERIFY(backend->place(102).isEmpty());

        // Another server's article 101 is another article.
        backend->connectToServer(other.url(), "test-key");
        QTRY_COMPARE(backend->serverUrl(), other.url());
        QVERIFY(backend->place(101).isEmpty());
    }

    void feedsCanBeMended() {
        FakeMiniflux server;
        server.seed();
        server.feeds[1].error = "dial tcp: lookup orbit.example: no such host";
        QTemporaryDir dir;
        auto backend = connected(server, dir);
        QVERIFY(backend);

        const int row = backend->sources()->find(Source::Feed, 20);
        QCOMPARE(backend->sources()->rowAt(row).value("error").toString(), server.feeds[1].error);
        QCOMPARE(backend->feedInfo(20).value("feedUrl").toString(), QString("https://orbit.example/feed"));

        QSignalSpy updated(backend.get(), &Backend::feedUpdated);
        const int request = backend->updateFeed(20, {{"title", "  Low Orbit Daily "}, {"scraperRules", "article"},
                                                     {"disabled", true}});
        QTRY_COMPARE(updated.size(), 1);
        QCOMPARE(updated[0][0].toInt(), request);
        QCOMPARE(updated[0][1].toString(), QString());
        QCOMPARE(server.feeds[1].title, QString("Low Orbit Daily"));
        QCOMPARE(server.feeds[1].scraper, QString("article"));
        QVERIFY(server.feeds[1].disabled);
        // The address was left alone, as it wasn't asked to change.
        QCOMPARE(server.feeds[1].url, QString("https://orbit.example/feed"));
        QTRY_COMPARE(backend->sources()->rowAt(backend->sources()->find(Source::Feed, 20)).value("title").toString(),
                     QString("Low Orbit Daily"));
        QVERIFY(backend->sources()->rowAt(backend->sources()->find(Source::Feed, 20)).value("disabled").toBool());
    }

    void searchLooksThroughEverything() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        auto backend = connected(server, dir);
        QVERIFY(backend);
        // Its read articles too.
        backend->setShowAll(true);
        backend->selectSource(backend->sources()->find(Source::Feed, 20));
        QTRY_VERIFY(!backend->loading());
        backend->search("  margin   article ");
        // The field and the list's name show the search at once.
        QCOMPARE(backend->searchText(), QString("margin article"));
        QCOMPARE(backend->listTitle(), QString("“margin article”"));
        QTRY_VERIFY(!backend->loading());
        QCOMPARE(backend->listTitle(), QString("“margin article”"));
        QCOMPARE(backend->entries()->rowCount(), 4);
        QVERIFY(server.requests.filter("GET /v1/entries?").last().contains("search=margin article"));
        QVERIFY(!server.requests.filter("GET /v1/entries?").last().contains("feed_id"));
        backend->clearSearch();
        QTRY_VERIFY(!backend->loading());
        QCOMPARE(backend->listTitle(), QString("Low Orbit"));
        QCOMPARE(backend->entries()->rowCount(), 4);

        // Its words reach the server as typed, + and ; and % among them,
        // read the way Miniflux reads a query.
        server.entries.prepend(server.entry(950, server.feeds[0], "Notes on C++; 100% a+b",
                                            QDateTime::currentDateTimeUtc(), true, false));
        backend->search("c++; 100% a+b");
        QTRY_VERIFY(!backend->loading());
        QCOMPARE(backend->entries()->rowCount(), 1);
        QVERIFY(server.requests.filter("GET /v1/entries?").last().contains("search=c%2B%2B%3B 100%25 a%2Bb"));
    }

    void searchShowsThePassageThatMatched() {
        QString filler;
        for (int i = 0; i < 20; ++i)
            filler += "Filler words go here. ";
        const QString html = "<p>" + filler + "</p><p>The quiet <em>lighthouse</em> keeper &amp; his dog &lt;3.</p>";
        // From the sentence the words are in, escaped, with them in bold.
        QCOMPARE(ArticleHtml::matchExcerpt(html, "Lighthouse  \"keeper\""),
                 QString("…The quiet <b>lighthouse</b> <b>keeper</b> &amp; his dog &lt;3."));
        // Near the start, from the start; a long text is cut at a word.
        QCOMPARE(ArticleHtml::matchExcerpt(html, "filler").left(17), QString("<b>Filler</b> wor"));
        QVERIFY(ArticleHtml::matchExcerpt(html, "filler").endsWith(QChar(0x2026)));
        // Search operators aren't words, and only whole words count.
        const QString port = ArticleHtml::matchExcerpt("<p>The north port has a ferry.</p>", "lighthouse OR ferry");
        QCOMPARE(port, QString("The north port has a <b>ferry</b>."));
        QCOMPARE(ArticleHtml::matchExcerpt("<p>The quiet lighthouse keeper.</p>", "\"lighthouse keeper\""),
                 QString("The quiet <b>lighthouse keeper</b>."));
        QCOMPARE(ArticleHtml::matchExcerpt("<p>Ferryman.</p>", "ferry"), QString());
        // Words Miniflux matched only by their stem are not invented.
        QCOMPARE(ArticleHtml::matchExcerpt("<p>Reading slowly.</p>", "reads"), QString());

        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        auto backend = connected(server, dir);
        QVERIFY(backend);
        backend->search("second");
        QTRY_VERIFY(!backend->loading() && backend->listTitle() == "“second”");
        const QModelIndex first = backend->entries()->index(0);
        QVERIFY(backend->entries()->data(first, EntryModel::MatchedRole).toString().contains("<b>Second</b> paragraph."));
        backend->clearSearch();
        QTRY_VERIFY(!backend->loading() && backend->searchText().isEmpty());
        QCOMPARE(backend->entries()->data(backend->entries()->index(0), EntryModel::MatchedRole).toString(), QString());
    }

    void aFeedCanBeKeptForBrowsing() {
        FakeMiniflux server;
        server.seed();
        // Low Orbit, three of its four unread, kept out of the global lists.
        server.feeds[1].hidden = true;
        QTemporaryDir dir;
        auto backend = connected(server, dir);
        QVERIFY(backend);
        // Its read articles too.
        backend->setShowAll(true);
        const auto unread = [&](Source::Kind kind, qint64 id = 0) {
            return backend->sources()->at(backend->sources()->find(kind, id)).unread;
        };
        QCOMPARE(unread(Source::Unread), 6);
        QCOMPARE(unread(Source::Feed, 20), 3);
        QCOMPARE(backend->entries()->rowCount(), 6);
        for (const Entry &entry : backend->entries()->entries())
            QVERIFY(entry.feedId != 20);
        QVERIFY(server.requests.filter("published_after").filter("limit=1").last().contains("globally_visible=true"));
        QVERIFY(backend->feedInfo(20).value("hideGlobally").toBool());

        // Read in its own list, it leaves Unread's count alone.
        backend->selectSource(backend->sources()->find(Source::Feed, 20));
        QTRY_VERIFY(!backend->listPending() && backend->entries()->rowCount() == 4);
        backend->selectEntry(0);
        QTRY_COMPARE(unread(Source::Feed, 20), 2);
        QCOMPARE(unread(Source::Unread), 6);

        // Mark All in Unread leaves it unread.
        backend->selectSource(0);
        QTRY_VERIFY(!backend->listPending() && !backend->loading());
        backend->markAllRead(backend->listKey());
        QTRY_COMPARE(unread(Source::Unread), 0);
        int left = 0;
        for (const QJsonObject &entry : server.entries)
            left += entry.value("status").toString() == "unread";
        QCOMPARE(left, 2);

        // A hidden category's feeds are left out too, and reading one
        // there leaves Unread and Today alone.
        server.hiddenCategories = {11};
        backend->reload();
        QTRY_VERIFY(backend->sources()->rowAt(backend->sources()->find(Source::Feed, 10)).value("hidden").toBool());
        QVERIFY(backend->sources()->rowAt(backend->sources()->find(Source::Feed, 30)).value("hidden").toBool());
        QVERIFY(!backend->feedInfo(10).value("hideGlobally").toBool());
        server.hiddenCategories.clear();

        // Shown again, its articles are back in Inbox.
        backend->setShowAll(false);
        QSignalSpy updated(backend.get(), &Backend::feedUpdated);
        backend->updateFeed(20, {{"hideGlobally", false}});
        QTRY_COMPARE(updated.size(), 1);
        QVERIFY(!server.feeds[1].hidden);
        QTRY_COMPARE(unread(Source::Unread), 2);
        QTRY_VERIFY(!backend->loading() && backend->entries()->rowCount() == 2);
    }

    void linkBlogsOpenTheirLinks() {
        FakeMiniflux server;
        server.seed();
        // A Margin post that points elsewhere; its others are its own.
        for (QJsonObject &entry : server.entries)
            if (entry.value("id").toInteger() == 101)
                entry.insert("url", "https://elsewhere.example/story");
        QTemporaryDir dir;
        auto backend = connected(server, dir);
        QVERIFY(backend);
        // Its read articles too.
        backend->setShowAll(true);
        backend->selectSource(backend->sources()->find(Source::Feed, 10));
        QTRY_VERIFY(!backend->listPending() && backend->entries()->rowCount() == 4);
        const int linked = backend->entries()->find(101);
        backend->selectEntry(linked);
        QCOMPARE(backend->linkedPage(), QString());
        backend->setOpensLinks(10, true);
        QCOMPARE(backend->linkedPage(), QString("https://elsewhere.example/story"));
        backend->selectEntry(linked == 0 ? 1 : 0);
        QCOMPARE(backend->linkedPage(), QString());
        Backend again(dir.path() + "/config.json");
        QVERIFY(again.opensLinks(10));
        QVERIFY(!again.opensLinks(20));
    }

    // What is kept offline is measured, and Clear lets it go but for the
    // article open; unsent changes stay.
    void offlineCopiesAreMeasuredAndCleared() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        auto backend = connected(server, dir);
        QVERIFY(backend);
        QTRY_VERIFY(readJson(dir.filePath("config.json")).contains("user_id"));
        QTRY_VERIFY(!backend->loading());
        backend->selectEntry(0);
        backend->selectEntry(1);
        backend->selectEntry(2);
        const qint64 open = backend->article().value("id").toLongLong();
        // Written a moment after they change.
        QTRY_VERIFY(!QDir(dir.filePath("cache")).entryList({"articles-*.json"}).isEmpty());
        backend->measureStorage();
        QTRY_VERIFY(backend->storage().value("measured").toBool());
        QCOMPARE(backend->storage().value("articles").toInt(), 3);
        QVERIFY(backend->storage().value("bytes").toDouble() > 0);
        server.down = true;
        backend->toggleStar();
        QTRY_COMPARE(backend->pendingChanges(), 1);
        backend->clearStorage();
        QCOMPARE(backend->storage().value("articles").toInt(), 1);
        QCOMPARE(backend->recentArticles().size(), 1);
        QCOMPARE(backend->recentArticles().at(0).toMap().value("id").toLongLong(), open);
        QCOMPARE(backend->pendingChanges(), 1);
        QVERIFY(!backend->article().isEmpty());
    }

    // A server too busy for a change gets it again after a while, not
    // with every list that loads meanwhile.
    void aBusyServerGetsTheChangeAgainLater() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        auto backend = connected(server, dir);
        QVERIFY(backend);
        backend->m_retryDelay = 600;
        const qint64 id = backend->entries()->at(1).id;
        const bool starred = backend->entries()->at(1).starred;
        server.failWrites = true;
        server.failStatus = 503;
        backend->toggleStarAt(1);
        QTRY_COMPARE(backend->pendingChanges(), 1);
        const auto puts = [&] { return server.requests.filter("PUT /v1/entries").size(); };
        const int tried = puts();
        backend->reload();
        QTRY_VERIFY(!backend->loading());
        backend->reload();
        QTRY_VERIFY(!backend->loading());
        QCOMPARE(puts(), tried);
        server.failWrites = false;
        QTRY_COMPARE(server.find(id)->value("starred").toBool(), !starred);
        QTRY_COMPARE(backend->pendingChanges(), 0);
        QCOMPARE(puts(), tried + 1);
    }

    // A quit waiting on a change stops when that change can't be kept on
    // disk, and the next Q says it will be lost before quitting.
    void aQuitStopsForAChangeOnlyInMemory() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        auto backend = connected(server, dir);
        QVERIFY(backend);
        backend->selectEntry(0);
        const qint64 open = backend->article().value("id").toLongLong();
        QTRY_VERIFY(std::any_of(server.entries.cbegin(), server.entries.cend(), [open](const QJsonObject &entry) {
            return entry.value("id").toInteger() == open && entry.value("status").toString() == "read";
        }));
        QTRY_COMPARE(backend->m_held, 0);
        // A file where the state folder would be: nothing can be written.
        QDir(dir.filePath("state")).removeRecursively();
        write(dir.filePath("state"), "not a folder");
        QSignalSpy notices(backend.get(), &Backend::notice);
        server.down = true;
        backend->toggleStar();
        backend->quitWhenIdle();
        QVERIFY(backend->m_quitting);
        QTRY_COMPARE(backend->pendingChanges(), 1);
        QVERIFY(!backend->m_quitting);
        notices.clear();
        backend->quitWhenIdle();
        QCOMPARE(notices.size(), 1);
        QVERIFY(notices.at(0).at(0).toString().contains("will be lost"));
        QVERIFY(!backend->m_quitting);
    }

    // A headline kept for the start without its text, too long for that
    // cache, isn't read by opening it offline; it is once the text comes.
    void anArticleWithoutItsTextStaysUnread() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        qint64 id = 0;
        {
            auto backend = connected(server, dir);
            QVERIFY(backend);
            QTRY_VERIFY(!backend->loading() && backend->entries()->rowCount() > 1);
            id = backend->entries()->at(1).id;
            server.find(id)->insert("content", "<p>" + QString(1100 * 1024, 'x') + "</p>");
            backend->refresh();
            QTRY_VERIFY(!backend->refreshing() && !backend->loading());
            QTRY_VERIFY(QFile(dir.filePath("cache/start.json")).size() > 0);
            QTest::qWait(2500);
        }
        server.down = true;
        Backend backend(dir.path() + "/config.json");
        const int row = backend.entries()->find(id);
        QVERIFY(row >= 0);
        QVERIFY(backend.entries()->at(row).textMissing);
        QTRY_VERIFY(backend.offline());
        backend.selectEntry(backend.entries()->find(id));
        QVERIFY(backend.article().value("textMissing").toBool());
        QTest::qWait(200);
        QVERIFY(backend.entries()->at(backend.entries()->find(id)).unread);
        QCOMPARE(backend.pendingChanges(), 0);
        // Another article, and back: still without its text, still unread.
        backend.selectEntry(backend.entries()->find(id) == 0 ? 1 : 0);
        const qint64 other = backend.article().value("id").toLongLong();
        backend.selectEntry(backend.entries()->find(id));
        QVERIFY(backend.article().value("textMissing").toBool());
        QVERIFY(backend.entries()->at(backend.entries()->find(id)).unread);
        QTRY_COMPARE(backend.pendingChanges(), 1); // the other one's read mark
        QVERIFY(backend.entries()->find(other) >= 0);
        QCOMPARE(server.find(id)->value("status").toString(), QString("unread"));
        // Back online, the list brings the text, and now it's read.
        server.down = false;
        backend.refresh();
        QTRY_VERIFY(!backend.article().value("textMissing").toBool());
        QTRY_COMPARE(server.find(id)->value("status").toString(), QString("read"));
    }

    void startsFromWhatWasShownLast() {
        FakeMiniflux server, other;
        server.seed();
        other.seed();
        // Miniflux's fetching secrets, in a feed and in an article's feed.
        server.feeds[1].secret = "hunter2-secret";
        for (QJsonObject &entry : server.entries) {
            QJsonObject feed = entry.value("feed").toObject();
            feed.insert("cookie", "hunter2-secret");
            entry.insert("feed", feed);
        }
        QTemporaryDir dir;
        qint64 read = 0;
        {
            auto backend = connected(server, dir);
            QVERIFY(backend);
            // Its read articles too.
            backend->setShowAll(true);
            backend->selectSource(backend->sources()->find(Source::Feed, 20));
            QTRY_VERIFY(!backend->listPending() && !backend->loading() && backend->entries()->rowCount() == 4);
            read = backend->entries()->at(0).id;
            // The Margin's icon has come from the server.
            QTRY_VERIFY(!backend->sources()->rowAt(backend->sources()->find(Source::Feed, 10)).value("icon").toString().isEmpty());
            backend->selectEntry(0);
            QTRY_VERIFY(!server.find(read)->value("status").toString().contains("unread"));
            // Another list shown last, the read mark is kept all the same.
            backend->search("zzz");
            QTRY_VERIFY(!backend->loading() && backend->searchText() == "zzz");
        }
        QFile start(dir.filePath("cache/start.json"));
        QVERIFY(start.open(QIODevice::ReadOnly));
        const QByteArray kept = start.readAll();
        QVERIFY(!kept.contains("hunter2"));
        QVERIFY(!kept.contains("orbit.example/feed"));
        QCOMPARE(start.permissions() & (QFile::ReadGroup | QFile::ReadOther | QFile::WriteGroup | QFile::WriteOther),
                 QFile::Permissions());
        QCOMPARE(QFile::permissions(dir.filePath("cache")) & (QFile::ReadOther | QFile::ExeOther | QFile::ReadGroup),
                 QFile::Permissions());
        // The server can't be reached: the last list shows at once anyway,
        // with the article read there still read, and stays.
        server.down = true;
        Backend backend(dir.path() + "/config.json");
        QCOMPARE(backend.listTitle(), QString("Low Orbit"));
        QCOMPARE(backend.sourceIndex(), backend.sources()->find(Source::Feed, 20));
        QCOMPARE(backend.entries()->rowCount(), 4);
        QCOMPARE(backend.entries()->at(0).id, read);
        QVERIFY(!backend.entries()->at(0).unread);
        // Its icon shows at once too; a feed that has none still has none.
        QVERIFY(!backend.sources()->rowAt(backend.sources()->find(Source::Feed, 10)).value("icon").toString().isEmpty());
        QVERIFY(backend.sources()->rowAt(backend.sources()->find(Source::Feed, 20)).value("icon").toString().isEmpty());
        QVERIFY(backend.loading());
        QTRY_VERIFY(backend.offline());
        QCOMPARE(backend.entries()->rowCount(), 4);

        // Editing waits for the server: the cache keeps no address.
        QVERIFY(backend.feedInfo(20).isEmpty());

        // Another server starts empty.
        write(dir.filePath("config.json"), QJsonDocument(QJsonObject{{"server", other.url()}, {"api_key", other.apiKey}}).toJson());
        Backend elsewhere(dir.path() + "/config.json");
        QCOMPARE(elsewhere.sources()->rowCount(), 0);
        QCOMPARE(elsewhere.entries()->rowCount(), 0);
    }

    // Another account on the same server inherits nothing: not the cached
    // list, nor which feeds open their links.
    void anotherAccountStartsAfresh() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        {
            auto backend = connected(server, dir);
            QVERIFY(backend);
            backend->setOpensLinks(10, true);
            backend->setServiceServer("reader", QUrl(server.url()));
            QSignalSpy connectedService(backend.get(), &Backend::serviceConnectFinished);
            backend->connectService("reader", "rw-token");
            QTRY_COMPARE(connectedService.size(), 1);
            QVERIFY(backend->canSave());
            backend->setPlace(101, {{"words", "First paragraph"}, {"pos", 3}, {"offset", 1.0}});
            server.userId = 8;
            // The new account's lists are slow to come.
            server.delayMs = 1500;
            backend->connectToServer(server.url(), server.apiKey);
            QTRY_VERIFY_WITH_TIMEOUT(!backend->connecting(), 5000);
            QVERIFY(!backend->opensLinks(10));
            QVERIFY(backend->place(101).isEmpty());
            // Another account's library is never this one's.
            QVERIFY(!backend->canSave());
            // Quit before the new account's lists arrive.
        }
        server.down = true;
        Backend backend(dir.path() + "/config.json");
        QCOMPARE(backend.sources()->rowCount(), 0);
        QVERIFY(!backend.opensLinks(10));
        QVERIFY(backend.place(101).isEmpty());
    }

    // An article opened from the cache before the server answers stays open,
    // though reading it takes it out of the Unread the server sends.
    void anArticleOpenedAtStartStaysOpen() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        { QVERIFY(connected(server, dir)); }
        server.delayMs = 400;
        Backend backend(dir.path() + "/config.json");
        QVERIFY(backend.entries()->rowCount() > 0);
        const qint64 id = backend.entries()->at(0).id;
        backend.selectEntry(0);
        QTRY_VERIFY(!backend.loading());
        QTest::qWait(500);
        QVERIFY(!backend.loading());
        QCOMPARE(backend.article().value("id").toLongLong(), id);
        QCOMPARE(backend.entries()->at(backend.entryIndex()).id, id);
        QVERIFY(server.find(id)->value("status").toString() == "read");
    }

    // A mark made offline waits on disk, as made, across a restart, and
    // goes only to the account it was made in. Only the field changed goes:
    // a star given elsewhere meanwhile stays.
    void offlineChangesWaitForTheirAccount() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        const QString config = dir.filePath("config.json");
        qint64 id = 0;
        {
            auto backend = connected(server, dir);
            QVERIFY(backend);
            QTRY_VERIFY(readJson(config).contains("user_id"));
            QVERIFY(backend->entries()->at(1).unread);
            id = backend->entries()->at(1).id;
            server.down = true;
            QSignalSpy notices(backend.get(), &Backend::notice);
            backend->selectEntry(1);
            QTRY_COMPARE(backend->pendingChanges(), 1);
            // Not put back, and said once, quietly.
            QVERIFY(!backend->entries()->at(1).unread);
            QCOMPARE(notices.size(), 1);
            QVERIFY(!notices[0][1].toBool());
            QVERIFY(QDir(dir.filePath("state")).entryList({"pending-*.json"}).size() == 1);
        }
        QCOMPARE(server.find(id)->value("status").toString(), QString("unread"));

        // Offline again: the article open, read, and the change still waiting.
        {
            Backend backend(config);
            QCOMPARE(backend.article().value("id").toLongLong(), id);
            QVERIFY(!backend.entries()->at(backend.entryIndex()).unread);
            QCOMPARE(backend.pendingChanges(), 1);
            QTRY_VERIFY(backend.offline());
        }

        // Another account with the same article ids: nothing goes to it,
        // and the first account's change stays for it.
        server.down = false;
        server.userId = 8;
        {
            Backend backend(config);
            QTRY_COMPARE(readJson(config).value("user_id").toInteger(), qint64(8));
            QTRY_VERIFY(!backend.loading() && backend.entries()->rowCount() > 0);
            QTest::qWait(300);
            QCOMPARE(backend.pendingChanges(), 0);
            QVERIFY(backend.entries()->at(backend.entries()->find(id)).unread);
        }
        QCOMPARE(server.find(id)->value("status").toString(), QString("unread"));
        QCOMPARE(QDir(dir.filePath("state")).entryList({"pending-*.json"}).size(), 1);

        // Back to the first account, starred meanwhile on a phone.
        server.userId = 7;
        server.find(id)->insert("starred", true);
        {
            Backend backend(config);
            QTRY_COMPARE(server.find(id)->value("status").toString(), QString("read"));
            QVERIFY(server.find(id)->value("starred").toBool());
            QTRY_COMPARE(backend.pendingChanges(), 0);
            QTRY_COMPARE(QDir(dir.filePath("state")).entryList({"pending-*.json"}).size(), 0);
        }
    }

    // Another account behind the key: nothing of the first one's stays on
    // screen, not even the article that was open, nor answers that raced
    // the check.
    void anotherAccountLeavesNoArticleBehind() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        const QString config = dir.filePath("config.json");
        qint64 id = 0;
        {
            auto backend = connected(server, dir);
            QVERIFY(backend);
            QTRY_VERIFY(readJson(config).contains("user_id"));
            backend->selectEntry(0);
            id = backend->entries()->at(0).id;
            backend->fetchFullContent();
            QTRY_COMPARE(backend->entries()->at(0).content, server.fullContent);
            QTRY_COMPARE(server.find(id)->value("status").toString(), QString("read"));
        }
        // The server is slow to say whose the key is.
        server.userId = 8;
        server.meDelayMs = 400;
        server.requests.clear();
        Backend backend(config);
        QCOMPARE(backend.article().value("id").toLongLong(), id);
        // The lists wait for the account: the cached one shows meanwhile.
        QTest::qWait(250);
        QVERIFY(server.requests.contains("GET /v1/me"));
        QVERIFY(server.requests.filter("GET /v1/entries").isEmpty());
        QTRY_COMPARE(readJson(config).value("user_id").toInteger(), qint64(8));
        QTRY_VERIFY(!backend.loading() && backend.entries()->rowCount() > 0);
        QTest::qWait(300);
        QCOMPARE(backend.entryIndex(), -1);
        QVERIFY(backend.article().value("id").toLongLong() == 0);
        QCOMPARE(backend.entries()->find(id), -1);
        for (const Entry &entry : backend.entries()->entries())
            QVERIFY(entry.content != server.fullContent);
        QVERIFY(backend.recentArticles().isEmpty());
    }

    // How often to sync is kept, and only the intervals offered are taken;
    // the lists come up to date when it's time, not before, and a list
    // scrolled down waits until it's back at its top.
    void syncIntervalIsKept() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        const QString config = dir.filePath("config.json");
        {
            auto backend = connected(server, dir);
            QVERIFY(backend);
            QTRY_VERIFY(!backend->loading() && !backend->m_viewPending);
            QCOMPARE(backend->syncMinutes(), 15);
            auto *timer = backend->findChild<QTimer *>("syncTimer");
            QVERIFY(timer && timer->isActive() && timer->remainingTime() > 14 * 60000);
            // The list's pages, not the one-row asks that count Starred and Today.
            const auto entries = [&] {
                return server.requests.filter(QRegularExpression("^GET /v1/entries\\?(?!.*limit=1$)")).size();
            };
            const auto counters = [&] { return server.requests.filter("/v1/feeds/counters").size(); };
            const auto fire = [&] { QVERIFY(QMetaObject::invokeMethod(timer, "timeout")); };
            const auto due = [&] { backend->m_lastLoad = QDateTime::currentDateTimeUtc().addSecs(-16 * 60); };

            // Early, the window coming forward or the timer leave the lists be.
            server.requests.clear();
            backend->refreshQuietly();
            fire();
            QTest::qWait(200);
            QCOMPARE(counters(), 0);
            QVERIFY(timer->isActive() && timer->remainingTime() > 14 * 60000);
            // Due, both lists load, and the next sync is an interval on.
            due();
            fire();
            QTRY_VERIFY(entries() > 0);
            QTRY_VERIFY(counters() > 0);
            QVERIFY(timer->remainingTime() > 14 * 60000);
            QTRY_VERIFY(!backend->loading());
            // Scrolled down, the counts come up to date and the articles wait.
            backend->setListResting(false);
            server.requests.clear();
            due();
            fire();
            QTRY_VERIFY(counters() > 0);
            QTest::qWait(200);
            QVERIFY2(entries() == 0, qPrintable(server.requests.join("\n")));
            backend->setListResting(true);
            QTRY_VERIFY(entries() > 0);
            QTRY_VERIFY(!backend->loading());
            // Busy, it tries again shortly instead of an interval on.
            backend->m_refreshing = true;
            due();
            fire();
            QVERIFY2(timer->isActive() && timer->remainingTime() <= 11000, qPrintable(QString("%1 %2").arg(timer->isActive()).arg(timer->remainingTime())));
            backend->m_refreshing = false;
            // A refresh counts as a sync.
            due();
            server.requests.clear();
            backend->refresh();
            QTRY_VERIFY(!backend->refreshing());
            QVERIFY(timer->remainingTime() > 14 * 60000);
            // Only at startup: no timer, and the window coming forward
            // doesn't sync either; back to fifteen, past due, it syncs soon.
            backend->setSyncMinutes(7);
            QCOMPARE(backend->syncMinutes(), 15);
            QVERIFY(!readJson(config).contains("sync_minutes"));
            backend->setSyncMinutes(0);
            QCOMPARE(readJson(config).value("sync_minutes").toInt(-1), 0);
            QVERIFY(!timer->isActive());
            due();
            server.requests.clear();
            backend->refreshQuietly();
            QTest::qWait(200);
            QCOMPARE(counters(), 0);
            backend->setSyncMinutes(15);
            QVERIFY2(timer->isActive() && timer->remainingTime() <= 1100, qPrintable(QString("%1 %2 %3").arg(timer->isActive()).arg(timer->remainingTime()).arg(backend->m_lastLoad.toString())));
            QTRY_VERIFY(counters() > 0);
            backend->setSyncMinutes(0);
        }
        Backend backend(config);
        QCOMPARE(backend.syncMinutes(), 0);
        QTRY_VERIFY(!backend.loading() && backend.entries()->rowCount() > 0);
        backend.setSyncMinutes(60);
        QCOMPARE(readJson(config).value("sync_minutes").toInt(), 60);
    }

    // An account check that failed is asked again with the next change,
    // and what waited for it goes then.
    void anAccountCheckIsAskedAgain() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        const QString config = dir.filePath("config.json");
        qint64 id = 0;
        {
            auto backend = connected(server, dir);
            QVERIFY(backend);
            QTRY_VERIFY(readJson(config).contains("user_id"));
            id = backend->entries()->at(1).id;
            QTRY_VERIFY(QFile::exists(dir.filePath("cache/start.json")));
        }
        server.meStatus = 502;
        server.requests.clear();
        Backend backend(config);
        // Whose the key is unknown, the cached lists show and nothing live
        // is asked for or shown.
        QVERIFY(backend.entries()->rowCount() > 0);
        QTRY_VERIFY(server.requests.contains("GET /v1/me"));
        QTest::qWait(300);
        QVERIFY(server.requests.filter("GET /v1/entries").isEmpty());
        QVERIFY(server.requests.filter("GET /v1/feeds").isEmpty());
        backend.selectEntry(backend.entries()->find(id));
        QTRY_COMPARE(backend.pendingChanges(), 1);
        QSignalSpy notices(&backend, &Backend::notice);
        backend.markAllRead(backend.listKey());
        QTRY_VERIFY(!notices.isEmpty());
        QVERIFY(notices.last()[0].toString().contains("checking your account"));
        server.meStatus = 0;
        backend.toggleStar();
        QTRY_COMPARE(server.find(id)->value("status").toString(), QString("read"));
        QTRY_VERIFY(server.find(id)->value("starred").toBool());
        QTRY_COMPARE(backend.pendingChanges(), 0);
        // Answered, the live lists load.
        QTRY_VERIFY(!server.requests.filter("GET /v1/entries").isEmpty());
    }

    // An account that can't be reached can't be trusted on its return:
    // the server's lists and the changes made meanwhile wait for /me, and
    // a key that now names another account sends nothing of this one's.
    void aReturnAfterAnOutageAsksWhoseTheKeyIs() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        auto backend = connected(server, dir);
        QVERIFY(backend);
        QTRY_VERIFY(readJson(dir.filePath("config.json")).contains("user_id"));
        QTRY_VERIFY(!backend->loading());
        const qint64 id = backend->entries()->at(1).id;
        server.down = true;
        backend->selectEntry(1);
        QTRY_VERIFY(backend->offline());
        QTRY_COMPARE(backend->pendingChanges(), 1);
        // Back, but the key now names someone else, and /me is slow.
        server.down = false;
        server.userId = 99;
        server.meDelayMs = 300;
        server.requests.clear();
        backend->networkReturned();
        QTest::qWait(150);
        QVERIFY(server.requests.filter("PUT /v1/entries").isEmpty());
        QVERIFY(server.requests.filter("GET /v1/entries").isEmpty());
        QTRY_VERIFY(server.requests.contains("GET /v1/me"));
        QTest::qWait(500);
        QVERIFY(server.requests.filter("PUT /v1/entries").isEmpty());
        QCOMPARE(server.find(id)->value("status").toString(), QString("unread"));
    }

    // Bulk marks asked for behind a write go one after another, in the
    // order asked: the last one asked for is the one that stands.
    void bulkMarksGoInTurn() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        auto backend = connected(server, dir);
        QVERIFY(backend);
        QTRY_VERIFY(readJson(dir.filePath("config.json")).contains("user_id"));
        backend->selectEntry(0);
        QTRY_COMPARE(server.find(backend->entries()->at(0).id)->value("status").toString(), QString("read"));
        backend->markAllRead(backend->listKey());
        QTRY_VERIFY(backend->undoable());
        server.holdWritesMs = 300;
        backend->toggleStar();
        backend->undoMarkRead();
        backend->markAllRead(backend->listKey());
        QTest::qWait(2000);
        QTRY_VERIFY(!backend->loading());
        for (const QJsonObject &entry : server.entries)
            QVERIFY2(entry.value("status").toString() == "read", qPrintable(entry.value("title").toString()));
    }

    // A mark made from the cache before the server has said whose the key
    // is waits for it, and never goes to another account.
    void freshChangesWaitForTheAccount() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        const QString config = dir.filePath("config.json");
        qint64 id = 0;
        {
            auto backend = connected(server, dir);
            QVERIFY(backend);
            QTRY_VERIFY(readJson(config).contains("user_id"));
            QVERIFY(backend->entries()->at(1).unread);
            id = backend->entries()->at(1).id;
        }
        server.meDelayMs = 800;
        {
            Backend backend(config);
            QVERIFY(backend.entries()->find(id) >= 0);
            server.requests.clear();
            backend.selectEntry(backend.entries()->find(id));
            backend.toggleStar();
            QTest::qWait(400);
            QVERIFY(server.requests.filter("PUT /v1/entries").isEmpty());
            QCOMPARE(backend.pendingChanges(), 2);
            // Still as made on screen, over the list the server sent.
            QVERIFY(!backend.entries()->at(backend.entries()->find(id)).unread);
            QTRY_COMPARE(server.find(id)->value("status").toString(), QString("read"));
            QTRY_VERIFY(server.find(id)->value("starred").toBool());
            QTRY_COMPARE(backend.pendingChanges(), 0);
        }
        server.find(id)->insert("status", "unread");
        server.find(id)->insert("starred", false);
        server.userId = 8;
        server.requests.clear();
        {
            Backend backend(config);
            QCOMPARE(backend.article().value("id").toLongLong(), id);
            backend.toggleStar();
            QTRY_COMPARE(readJson(config).value("user_id").toInteger(), qint64(8));
            QTRY_VERIFY(!backend.loading());
            QTest::qWait(300);
            QVERIFY(server.requests.filter("PUT /v1/entries").isEmpty());
            QVERIFY(!server.find(id)->value("starred").toBool());
            QCOMPARE(QDir(dir.filePath("state")).entryList({"pending-*.json"}).size(), 1);
        }
    }

    // After the server couldn't be reached, what it had is no longer known:
    // a change taken back is still sent, as the latest wish.
    void aChangeTakenBackOfflineStillGoes() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        auto backend = connected(server, dir);
        QVERIFY(backend);
        QTRY_VERIFY(readJson(dir.filePath("config.json")).contains("user_id"));
        const qint64 id = backend->entries()->at(1).id;
        server.down = true;
        backend->selectEntry(1);
        QTRY_COMPARE(backend->pendingChanges(), 1);
        // Read on a phone meanwhile; marked unread again here.
        server.find(id)->insert("status", "read");
        backend->toggleRead();
        QTRY_COMPARE(backend->pendingChanges(), 1);
        QCOMPARE(QDir(dir.filePath("state")).entryList({"pending-*.json"}).size(), 1);
        server.down = false;
        backend->refresh();
        QTRY_COMPARE(server.find(id)->value("status").toString(), QString("unread"));
        QTRY_COMPARE(backend->pendingChanges(), 0);
        QTRY_COMPARE(QDir(dir.filePath("state")).entryList({"pending-*.json"}).size(), 0);
    }

    // The network back, what waited goes at once, without a sync or R,
    // and the count of waiting changes says so as it goes.
    void waitingChangesGoWhenTheNetworkReturns() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        auto backend = connected(server, dir);
        QVERIFY(backend);
        QTRY_VERIFY(readJson(dir.filePath("config.json")).contains("user_id"));
        QSignalSpy waiting(backend.get(), &Backend::waitingChanged);
        const qint64 id = backend->entries()->at(1).id;
        server.down = true;
        backend->selectEntry(1);
        QTRY_COMPARE(backend->waiting(), 1);
        QTRY_VERIFY(backend->offline());
        QVERIFY(waiting.size() >= 1);
        server.down = false;
        server.requests.clear();
        backend->networkReturned();
        QTRY_COMPARE(server.find(id)->value("status").toString(), QString("read"));
        QTRY_COMPARE(backend->waiting(), 0);
        QTRY_VERIFY(!backend->offline());
        QVERIFY(server.requests.filter("/refresh").isEmpty());
    }

    // Mark All never runs ahead of marks still waiting; a waiting mark the
    // server refuses goes from memory and disk alike.
    void bulkMarksWaitAndRefusedChangesGo() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        const QString config = dir.filePath("config.json");
        qint64 id = 0;
        int unread = 0;
        {
            auto backend = connected(server, dir);
            QVERIFY(backend);
            QTRY_VERIFY(readJson(config).contains("user_id"));
            id = backend->entries()->at(1).id;
            server.down = true;
            backend->selectEntry(1);
            QTRY_COMPARE(backend->pendingChanges(), 1);
            for (const QJsonObject &entry : server.entries)
                unread += entry.value("status").toString() == "unread";
            QSignalSpy notices(backend.get(), &Backend::notice);
            backend->markAllRead(backend->listKey());
            QTRY_VERIFY(!notices.isEmpty());
            QVERIFY(notices.last()[1].toBool());
            QVERIFY(!backend->undoable());

            // A server failing for a while (a proxy while Miniflux restarts)
            // keeps them, on disk too.
            server.down = false;
            server.failWrites = true;
            backend->m_retryDelay = 300;
            backend->reload();
            QTRY_VERIFY(server.requests.filter("PUT /v1/entries").size() > 0);
            QTRY_COMPARE(backend->pendingChanges(), 1);
            QCOMPARE(QDir(dir.filePath("state")).entryList({"pending-*.json"}).size(), 1);
            QVERIFY(!backend->entries()->at(backend->entries()->find(id)).unread);
            // Refused outright when tried again, they go.
            server.failStatus = 422;
            QTRY_COMPARE(backend->pendingChanges(), 0);
            QTRY_COMPARE(QDir(dir.filePath("state")).entryList({"pending-*.json"}).size(), 0);
            QTRY_VERIFY(backend->entries()->at(backend->entries()->find(id)).unread);
        }
        server.failWrites = false;
        {
            Backend backend(config);
            QTRY_VERIFY(!backend.loading() && backend.entries()->rowCount() > 0);
            QTest::qWait(300);
        }
        int still = 0;
        for (const QJsonObject &entry : server.entries)
            still += entry.value("status").toString() == "unread";
        QCOMPARE(still, unread);
        QCOMPARE(server.find(id)->value("status").toString(), QString("unread"));
    }

    // An article opened from history is not one of the list's: starring it
    // never moves where the next page starts.
    void historyRowsLeavePagingAlone() {
        FakeMiniflux server;
        server.seed();
        for (int i = 0; i < 60; ++i)
            server.entries.append(server.entry(1000 + i, server.feeds[0], QStringLiteral("Starred %1").arg(i),
                                               QDateTime::currentDateTimeUtc().addDays(-30 - i), false, true));
        // Older than every starred one, unread, and not starred.
        server.entries.append(server.entry(2000, server.feeds[0], "An old one",
                                           QDateTime::currentDateTimeUtc().addDays(-365), true, false));
        QTemporaryDir dir;
        auto backend = connected(server, dir);
        QVERIFY(backend);
        QTRY_VERIFY(readJson(dir.filePath("config.json")).contains("user_id"));
        backend->selectEntry(backend->entries()->find(2000));
        QTRY_COMPARE(server.find(2000)->value("status").toString(), QString("read"));
        backend->selectSource(1); // Starred
        QTRY_VERIFY(!backend->loading() && backend->listTitle() == "Starred");
        QCOMPARE(backend->entries()->rowCount(), 50);
        backend->openRecent(2000);
        QCOMPARE(backend->article().value("id").toLongLong(), qint64(2000));
        backend->toggleStar();
        QTRY_VERIFY(server.find(2000)->value("starred").toBool());
        QTRY_VERIFY(backend->canLoadMore());
        server.requests.clear();
        backend->loadMore();
        QTRY_VERIFY(!backend->loading() && !backend->canLoadMore());
        QCOMPARE(server.requests.filter("offset=50").size(), 1);
        QSet<qint64> ids;
        for (const Entry &entry : backend->entries()->entries())
            ids.insert(entry.id);
        QCOMPARE(ids.size(), backend->entries()->rowCount());
        for (const QJsonObject &entry : server.entries)
            if (entry.value("starred").toBool())
                QVERIFY2(ids.contains(entry.value("id").toInteger()), qPrintable(entry.value("title").toString()));
    }

    // Articles opened stay readable offline as they were shown, full text
    // included; Alt+Left retraces them without marking them read, and
    // Recently opened finds them.
    void openedArticlesStayAndRetrace() {
        FakeMiniflux server;
        server.seed();
        server.entries[2].insert("comments_url", "https://news.example/item?id=3");
        QTemporaryDir dir;
        const QString config = dir.filePath("config.json");
        qint64 first = 0, second = 0, third = 0;
        {
            auto backend = connected(server, dir);
            QVERIFY(backend);
            QTRY_VERIFY(readJson(config).contains("user_id"));
            backend->selectEntry(0);
            first = backend->entries()->at(0).id;
            backend->fetchFullContent();
            QTRY_COMPARE(backend->entries()->at(0).content, server.fullContent);
            backend->selectEntry(2);
            second = backend->entries()->at(2).id;
            // Marked unread again on purpose.
            QTRY_COMPARE(server.find(second)->value("status").toString(), QString("read"));
            backend->toggleRead();
            QTRY_COMPARE(server.find(second)->value("status").toString(), QString("unread"));
            backend->selectEntry(3);
            third = backend->entries()->at(3).id;

            QVERIFY(backend->retrace(-1));
            QCOMPARE(backend->article().value("id").toLongLong(), second);
            QVERIFY(backend->retrace(-1));
            QCOMPARE(backend->article().value("id").toLongLong(), first);
            QVERIFY(!backend->retrace(-1));
            QVERIFY(backend->retrace(1));
            QCOMPARE(backend->article().value("id").toLongLong(), second);
            QTest::qWait(200);
            QCOMPARE(server.find(second)->value("status").toString(), QString("unread"));
            QVERIFY(backend->article().value("unread").toBool());

            // Its discussion, when it has its own page.
            const qint64 discussed = server.entries[2].value("id").toInteger();
            backend->openRecent(discussed);
            if (backend->article().value("id").toLongLong() != discussed)
                backend->selectEntry(backend->entries()->find(discussed));
            QCOMPARE(backend->article().value("comments").toString(), QString("https://news.example/item?id=3"));

            // Copied as Markdown: the passage, then the linked title.
            backend->selectEntry(backend->entries()->find(third));
            const QVariantMap article = backend->article();
            backend->copyMarkdown(QString("A first line") + QChar(0x2029) + "and a second");
            QCOMPARE(QGuiApplication::clipboard()->text(),
                     QString("> A first line\n> and a second\n\n") + QChar(0x2014) + " [" + article.value("title").toString()
                         + "](" + article.value("url").toString() + "), " + article.value("feed").toString());
            backend->copyMarkdown({});
            QCOMPARE(QGuiApplication::clipboard()->text(),
                     "[" + article.value("title").toString() + "](" + article.value("url").toString() + ")");

            // G F: its feed listed, the article still open.
            backend->showArticleFeed();
            QTRY_COMPARE(backend->listTitle(), article.value("feed").toString());
            QTRY_VERIFY(!backend->loading());
            QCOMPARE(backend->article().value("id").toLongLong(), third);

            // From another list, a recent article opens in it.
            backend->selectSource(1); // Starred
            QTRY_VERIFY(!backend->loading() && backend->listTitle() == "Starred");
            backend->openRecent(first);
            QCOMPARE(backend->article().value("id").toLongLong(), first);
        }

        // Offline: the article last open, Recently opened, and the full text.
        server.down = true;
        Backend backend(config);
        QCOMPARE(backend.article().value("id").toLongLong(), first);
        QCOMPARE(backend.entries()->at(backend.entryIndex()).content, server.fullContent);
        QList<qint64> recent;
        for (const QVariant &row : backend.recentArticles())
            recent.append(row.toMap().value("id").toLongLong());
        QCOMPARE(recent.first(), first);
        QVERIFY(recent.contains(second) && recent.contains(third));
        backend.openRecent(third);
        QCOMPARE(backend.article().value("id").toLongLong(), third);
    }

    // A config written by every Paper so far still opens the same way.
    void configsFromEveryVersionLoad() {
        FakeMiniflux server;
        server.seed();
        const QJsonObject base{{"server", server.url()}, {"api_key", server.apiKey}};
        auto with = [&base](const QJsonObject &more) {
            QJsonObject config = base;
            for (auto it = more.begin(); it != more.end(); ++it)
                config.insert(it.key(), it.value());
            return config;
        };
        const QJsonObject v02{{"user_id", 7}, {"folded_categories", QJsonArray{2}}, {"reading_scale", 1.2},
                              {"list_options", QJsonObject{{"4:10", QJsonObject{{"oldestFirst", true}}}}}};
        QJsonObject v03 = with(v02);
        v03.insert("open_links", QJsonArray{10});
        v03.insert("readwise_token", "rw-token");
        QJsonObject v04 = v03;
        v04.insert("keyring", QJsonArray{});
        v04.insert("raindrop_token", "rd-token");
        v04.insert("save_target", "raindrop");
        v04.insert("raindrop_collection", QJsonObject{{"id", 11}, {"title", "Notes"}});
        v04.insert("shortcuts", QJsonObject{{"save", "B"}});
        const QList<QJsonObject> configs{base, with(v02), v03, v04};
        for (int version = 0; version < configs.size(); ++version) {
            QTemporaryDir dir;
            write(dir.filePath("config.json"), QJsonDocument(configs[version]).toJson());
            Backend backend(dir.filePath("config.json"));
            QVERIFY2(backend.configured(), qPrintable(QString("0.%1").arg(version + 1)));
            QTRY_VERIFY(!backend.loading() && backend.entries()->rowCount() > 0);
            QCOMPARE(backend.readingScale(), version >= 1 ? 1.2 : 1.0);
            QCOMPARE(backend.opensLinks(10), version >= 2);
            QCOMPARE(backend.canSave(), version >= 2);
            QCOMPARE(backend.saveTarget(), version == 3 ? QString("raindrop") : version == 2 ? QString("reader") : QString());
            QCOMPARE(backend.saveShortcut(), version == 3 ? QString("B") : QString("W"));
        }
    }

    void discoveryListsAWebsitesFeeds() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        auto backend = connected(server, dir);
        QVERIFY(backend);
        QSignalSpy found(backend.get(), &Backend::discoverFinished);

        // A website: both its feeds, and an address without a scheme gets https.
        backend->discover("blog.example");
        QTRY_COMPARE(found.size(), 1);
        QVariantList feeds = found[0][1].toList();
        QCOMPARE(feeds.size(), 2);
        QCOMPARE(feeds[0].toMap().value("url").toString(), QString("https://blog.example/feed"));
        QCOMPARE(feeds[0].toMap().value("title").toString(), QString("Example Blog"));
        QCOMPARE(feeds[1].toMap().value("type").toString(), QString("ATOM"));
        QVERIFY(!feeds[0].toMap().value("subscribed").toBool());
        QCOMPARE(found[0][2].toString(), QString());

        // A feed already subscribed to says so.
        backend->discover("https://margin.example");
        QTRY_COMPARE(found.size(), 2);
        QVERIFY(found[1][1].toList()[0].toMap().value("subscribed").toBool());
        QVERIFY(!found[1][1].toList()[1].toMap().value("subscribed").toBool());

        backend->discover("nothing.example");
        QTRY_COMPARE(found.size(), 3);
        QVERIFY(found[2][1].toList().isEmpty());
        QCOMPARE(found[2][2].toString(), QString("No feeds found at nothing.example."));

        // Only the newest search answers.
        backend->discover("first.example");
        backend->discover("second.example");
        QTRY_COMPARE(found.size(), 4);
        QTest::qWait(200);
        QCOMPARE(found.size(), 4);
        QVERIFY(found[3][1].toList()[0].toMap().value("url").toString().contains("second"));

        // Each answer names its search, and a cancelled one never answers.
        const int request = backend->discover("blog.example");
        QTRY_COMPARE(found.size(), 5);
        QCOMPARE(found[4][0].toInt(), request);
        backend->discover("blog.example");
        backend->cancelDiscover();
        QTest::qWait(200);
        QCOMPARE(found.size(), 5);
    }

    void subscribingAddsTheChosenFeedsAndUnsubscribingRemovesThem() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        auto backend = connected(server, dir);
        QVERIFY(backend);
        QSignalSpy finished(backend.get(), &Backend::subscribeFinished);

        backend->subscribe({"https://blog.example/feed", "https://blog.example/comments/feed"}, 2);
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(finished[0][1].toString(), QString());
        QCOMPARE(finished[0][2].toStringList().size(), 2);
        QCOMPARE(server.feeds.size(), 5);
        QCOMPARE(server.feeds.last().category, qint64(2));
        QTRY_COMPARE(backend->listTitle(), QString("New Feed"));

        // What fails is named, and what worked still counts.
        backend->subscribe({"https://ok.example/feed", "https://broken.example/x"}, 1);
        QTRY_COMPARE(finished.size(), 2);
        QCOMPARE(finished[1][1].toString(),
                 QString("Couldn't subscribe to https://broken.example/x: parser: unable to detect feed format"));
        QCOMPARE(finished[1][2].toStringList(), QStringList{"https://ok.example/feed"});

        backend->unsubscribe(10);
        QTRY_COMPARE(backend->sources()->find(Source::Feed, 10), -1);
        QVERIFY(server.requests.contains("DELETE /v1/feeds/10"));
    }

    // A file from a feed's site larger than any picture is dropped as it
    // arrives; one of a usual size comes whole.
    void anOversizedFileIsDroppedOnTheWay() {
        FakeMiniflux server;
        server.files.insert("/icons/huge.png", QByteArray(Miniflux::FetchBytes + 1024 * 1024, 'x'));
        server.files.insert("/icons/small.png", QByteArray(4096, 'y'));
        Miniflux client;
        QObject context;
        std::optional<Miniflux::Reply> huge, small;
        client.fetch(QUrl(server.url() + "/icons/huge.png"), &context, [&](const Miniflux::Reply &reply) { huge = reply; });
        client.fetch(QUrl(server.url() + "/icons/small.png"), &context, [&](const Miniflux::Reply &reply) { small = reply; });
        QTRY_VERIFY_WITH_TIMEOUT(huge && small, 20000);
        QVERIFY(!huge->ok());
        QVERIFY(!huge->unreachable);
        QVERIFY(huge->body.size() <= Miniflux::FetchBytes);
        QVERIFY(small->ok());
        QCOMPARE(small->body, QByteArray(4096, 'y'));
    }

    // A feed's icon is its site's touch icon when it has one big enough,
    // sharp where Miniflux's favicon blurs, and Miniflux's otherwise.
    void feedIconsPreferTheSitesTouchIcon() {
        FakeMiniflux server;
        server.seed();
        auto png = [](int size) {
            QImage image(size, size, QImage::Format_RGB32);
            image.fill(Qt::darkCyan);
            QByteArray data;
            QBuffer buffer(&data);
            buffer.open(QIODevice::WriteOnly);
            image.save(&buffer, "PNG");
            return data;
        };
        server.files.insert("/site/10", "<html><head><link rel=\"icon\" href=\"/icons/fav.png\">"
                                        "<link rel=\"apple-touch-icon\" href=\"/icons/touch.png\"></head></html>");
        server.files.insert("/icons/touch.png", png(180));
        server.files.insert("/icons/fav.png", png(16));
        // Feed 30's site answers every path with its page, which names an
        // icon that is that page again.
        const QByteArray shell = "<html><head><link rel=\"apple-touch-icon\" href=\"/loop.png\"></head></html>";
        server.files.insert("/site/30", shell);
        server.files.insert("/loop.png", shell);
        QTemporaryDir dir;
        auto backend = connected(server, dir);
        QVERIFY(backend);
        auto icon = [&](qint64 feed) {
            return backend->sources()->at(backend->sources()->find(Source::Feed, feed)).icon;
        };
        QTRY_VERIFY(icon(10).startsWith("image://article/touch-"));
        // Feed 20's site has no page and no touch icon, and Miniflux no icon.
        QTRY_VERIFY(server.requests.contains("GET /apple-touch-icon.png"));
        QTest::qWait(100);
        QVERIFY(icon(20).isEmpty());
        QVERIFY(!server.requests.contains("GET /icons/fav.png"));
        QTRY_VERIFY(server.requests.contains("GET /loop.png"));
        QTest::qWait(300);
        QCOMPARE(server.requests.filter("GET /loop.png").size(), 1);

        QCOMPARE(ArticleHtml::touchIcon("<link rel=\"icon\" sizes=\"32x32\" href=\"a.png\">"
                                        "<link rel=\"icon\" sizes=\"192x192\" href=\"b.png\">"
                                        "<link rel=\"apple-touch-icon\" href=\"c.png\">", QUrl("https://s.example/x/")),
                 QUrl("https://s.example/x/b.png"));
    }

    // Categories are made, renamed and filled from Paper. One that still
    // holds feeds is never deleted: Miniflux would delete the feeds too.
    void categoriesAreMadeFilledAndEmptied() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        auto backend = connected(server, dir);
        QVERIFY(backend);
        SourceModel &sources = *backend->sources();
        QSignalSpy created(backend.get(), &Backend::categoryCreated);
        QSignalSpy notices(backend.get(), &Backend::notice);

        const int request = backend->createCategory("  Reading  ");
        QTRY_COMPARE(created.size(), 1);
        QCOMPARE(created[0][0].toInt(), request);
        QCOMPARE(created[0][2].toString(), QString());
        const qint64 reading = created[0][1].toLongLong();
        QVERIFY(reading > 0);
        const int row = sources.find(Source::Category, reading);
        QVERIFY(row > 0);
        QCOMPARE(sources.at(row).title, QString("Reading"));

        backend->createCategory("Design");
        QTRY_COMPARE(created.size(), 2);
        QCOMPARE(created[1][1].toLongLong(), 0);
        QVERIFY2(created[1][2].toString().contains("already exists"), qPrintable(created[1][2].toString()));

        // A feed moved goes under its new category.
        backend->moveFeed(10, reading);
        QTRY_COMPARE(sources.at(sources.find(Source::Feed, 10)).categoryId, reading);
        QCOMPARE(sources.find(Source::Feed, 10), sources.find(Source::Category, reading) + 1);

        // Design still holds Field Notes: it stays, and so do its feeds.
        backend->deleteCategory(11);
        QTRY_VERIFY(!notices.isEmpty());
        QVERIFY(notices.last()[1].toBool());
        QVERIFY(server.requests.filter("DELETE /v1/categories").isEmpty());
        QVERIFY(sources.find(Source::Category, 11) > 0);

        // Emptied, it goes, and the feeds it held stay subscribed.
        backend->moveFeed(30, reading);
        QTRY_COMPARE(sources.at(sources.find(Source::Feed, 30)).categoryId, reading);
        backend->deleteCategory(11);
        QTRY_COMPARE(sources.find(Source::Category, 11), -1);
        QVERIFY(sources.find(Source::Feed, 10) > 0 && sources.find(Source::Feed, 30) > 0);

        // The sidebar can be out of date: a feed moved in and the delete
        // asked for straight after, or a feed added from another client.
        // Miniflux is asked just before, and the category stays.
        backend->moveFeed(10, 3);
        backend->deleteCategory(3);
        QTRY_COMPARE(sources.at(sources.find(Source::Feed, 10)).categoryId, qint64(3));
        QTRY_VERIFY(server.requests.filter("GET /v1/categories/3/feeds").size() == 1);
        QTest::qWait(100);
        QVERIFY(server.requests.filter("DELETE /v1/categories/3").isEmpty());
        backend->moveFeed(10, 2);
        QTRY_COMPARE(sources.at(sources.find(Source::Feed, 10)).categoryId, qint64(2));
        server.feeds.append({40, "Elsewhere", 3, "https://elsewhere.example/feed"});
        backend->deleteCategory(3);
        QTRY_VERIFY(server.requests.filter("GET /v1/categories/3/feeds").size() == 2);
        QTest::qWait(100);
        QVERIFY(server.requests.filter("DELETE /v1/categories/3").isEmpty());
        QVERIFY(std::any_of(server.feeds.begin(), server.feeds.end(), [](const auto &feed) { return feed.id == 40; }));

        QSignalSpy renamed(backend.get(), &Backend::categoryRenamed);
        const int rename = backend->renameCategory(reading, "Later");
        QTRY_COMPARE(renamed.size(), 1);
        QCOMPARE(renamed[0][0].toInt(), rename);
        QCOMPARE(renamed[0][1].toString(), QString());
        QCOMPARE(sources.at(sources.find(Source::Category, reading)).title, QString("Later"));
        // A name taken already is refused, and the answer says why.
        backend->renameCategory(reading, "Science");
        QTRY_COMPARE(renamed.size(), 2);
        QVERIFY2(renamed[1][1].toString().contains("already exists"), qPrintable(renamed[1][1].toString()));
        QCOMPARE(sources.at(sources.find(Source::Category, reading)).title, QString("Later"));
    }

    void servicesAreCheckedKeptAndUsed() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        const QString config = dir.filePath("config.json");
        // Paper 0.3 kept a Readwise token: it stays where W saves.
        write(config, QJsonDocument(QJsonObject{{"server", server.url()}, {"api_key", server.apiKey},
                                                {"readwise_token", "rw-token"}}).toJson());
        auto backend = std::make_unique<Backend>(config);
        QTRY_VERIFY(backend->entries()->rowCount() > 0 && !backend->loading());
        for (const QString id : {"reader", "raindrop"})
            backend->setServiceServer(id, QUrl(server.url()));
        QCOMPARE(backend->saveTarget(), QString("reader"));
        const auto saved = [&] {
            QFile file(config);
            return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
        };
        QSignalSpy answered(backend.get(), &Backend::serviceConnectFinished);
        QSignalSpy notices(backend.get(), &Backend::notice);
        QSignalSpy reconnect(backend.get(), &Backend::serviceNeedsReconnect);

        // A token Raindrop refuses is reported and never kept.
        const int wrong = backend->connectService("raindrop", "not-it");
        QTRY_COMPARE(answered.size(), 1);
        QCOMPARE(answered[0][0].toInt(), wrong);
        QVERIFY(!answered[0][1].toString().isEmpty());
        QVERIFY(!saved().contains("raindrop_token"));

        // A good one is kept, readable only by you; W still saves to Reader.
        backend->connectService("raindrop", "rd-token");
        QTRY_COMPARE(answered.size(), 2);
        QCOMPARE(answered[1][1].toString(), QString());
        QCOMPARE(saved().value("raindrop_token").toString(), QString("rd-token"));
        QCOMPARE(QFileInfo(config).permissions() & 0x0fff, QFile::ReadUser | QFile::WriteUser);
        QCOMPARE(backend->saveTarget(), QString("reader"));
        // Each collection once, though both lists name the top one.
        QTRY_COMPARE(backend->raindropCollections().size(), 3);
        // Two named alike: the nested one says where it is.
        const QVariantList collections = backend->raindropCollections();
        QVERIFY(std::any_of(collections.cbegin(), collections.cend(),
                            [](const QVariant &c) { return c.toMap().value("title") == "Design notes / Reading"; }));
        QCOMPARE(Backend(config).saveTarget(), QString("reader"));

        // The answer names the article saved, even once another is open.
        server.saveDelayMs = 300;
        backend->selectEntry(1);
        const Entry first = backend->entries()->at(1);
        backend->save(backend->saveTarget());
        backend->selectEntry(2);
        QTRY_COMPARE(server.saved.size(), 1);
        QCOMPARE(server.saved[0].value("url").toString(), first.url);
        QTRY_VERIFY(!notices.isEmpty() && notices.last()[0].toString() == QString("Saved “%1” to Readwise Reader.").arg(first.title));
        server.saveDelayMs = 0;
        backend->selectEntry(1);
        backend->save("reader");
        QTRY_VERIFY(notices.last()[0].toString() == QString("“%1” is already in Reader.").arg(first.title));

        // Raindrop: to the collection chosen, or one picked for this article.
        backend->setSaveTarget("raindrop");
        backend->setRaindropCollection(10, "Reading");
        QCOMPARE(backend->saveTargetName(), QString("Reading in Raindrop"));
        backend->save(backend->saveTarget());
        QTRY_COMPARE(server.raindrops.size(), 1);
        QCOMPARE(server.raindrops[0].value("link").toString(), first.url);
        QCOMPARE(server.raindrops[0].value("collection").toObject().value("$id").toInteger(), 10);
        backend->save("raindrop", -1);
        QTRY_COMPARE(server.raindrops.size(), 2);
        QCOMPARE(server.raindrops[1].value("collection").toObject().value("$id").toInteger(), -1);
        QCOMPARE(Backend(config).saveTargetName(), QString("Reading in Raindrop"));
        // The page the browser went on to, by its own address and title; a
        // page that isn't a web page goes nowhere.
        backend->save("raindrop", -2, {}, "https://elsewhere.example/post?id=3", "  A linked   post ");
        QTRY_COMPARE(server.raindrops.size(), 3);
        QCOMPARE(server.raindrops[2].value("link").toString(), QString("https://elsewhere.example/post?id=3"));
        QCOMPARE(server.raindrops[2].value("title").toString(), QString("A linked post"));
        QTRY_VERIFY(notices.last()[0].toString().startsWith("Saved “A linked post”"));
        backend->save("raindrop", -2, {}, "file:///etc/passwd", "x");
        QTest::qWait(150);
        QCOMPARE(server.raindrops.size(), 3);
        backend->copyMarkdown("ignored passage", "https://elsewhere.example/post?id=3", "A [linked] post");
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("[A \\[linked\\] post](https://elsewhere.example/post?id=3)"));

        // A token revoked there offers to reconnect, never "saved".
        server.raindropToken = "revoked";
        backend->save("raindrop");
        QTRY_COMPARE(reconnect.size(), 1);
        QCOMPARE(reconnect[0][0].toString(), QString("raindrop"));
        QVERIFY(reconnect[0][1].toString().startsWith("Couldn't save"));

        // Disconnected, W goes back to the only one left.
        backend->disconnectService("raindrop");
        QVERIFY(!saved().contains("raindrop_token"));
        QCOMPARE(backend->saveTarget(), QString("reader"));
        backend->disconnectService("reader");
        QVERIFY(!backend->canSave());
        QCOMPARE(saved().value("api_key").toString(), server.apiKey);
    }

    // T: a TL;DR from each provider in its own request and answer format,
    // with a quick model chosen from the key's list. Nothing goes to a
    // provider before T, and a summary is asked for once and kept.
    void summariesComeFromEachProvider() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        const QString config = dir.filePath("config.json");
        write(config, QJsonDocument(QJsonObject{{"server", server.url()}, {"api_key", server.apiKey}}).toJson());
        const auto saved = [&] {
            QFile file(config);
            return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
        };
        auto backend = std::make_unique<Backend>(config);
        QTRY_VERIFY(backend->entries()->rowCount() > 3 && !backend->loading());
        const QStringList ids{"claude", "openai", "gemini", "openrouter"};
        for (const QString &id : ids)
            backend->setServiceServer(id, QUrl(server.url() + "/ai/" + id));
        QSignalSpy answered(backend.get(), &Backend::serviceConnectFinished);
        QSignalSpy notices(backend.get(), &Backend::notice);
        const auto provider = [&](const QString &id) {
            for (const QVariant &row : backend->aiProviders())
                if (row.toMap().value("id") == id)
                    return row.toMap();
            return QVariantMap();
        };

        // With no provider, T only says where to connect one.
        backend->selectEntry(0);
        backend->toggleSummary();
        QVERIFY(!backend->canSummarize());
        QVERIFY(backend->summary().isEmpty());
        QVERIFY(notices.last()[1].toBool());

        // A key the provider refuses is said so, and never kept.
        backend->connectService("claude", "wrong");
        QTRY_COMPARE(answered.size(), 1);
        QCOMPARE(answered[0][1].toString(), QString("Claude didn't accept the key."));
        QVERIFY(!saved().contains("ai_claude_key"));

        // Each key is kept, and a quick, settled model chosen from its list:
        // never a pro, a preview, or one that can't write.
        for (int i = 0; i < ids.size(); ++i) {
            backend->connectService(ids[i], " ai-key ");
            QTRY_COMPARE(answered.size(), i + 2);
            QCOMPARE(answered.last()[1].toString(), QString());
        }
        QTRY_COMPARE(provider("openrouter").value("model").toString(), QString("google/gemini-9-flash"));
        QCOMPARE(provider("claude").value("model").toString(), QString("claude-haiku-9"));
        QCOMPARE(provider("openai").value("model").toString(), QString("gpt-9-mini"));
        QCOMPARE(provider("gemini").value("model").toString(), QString("gemini-9-flash"));
        QCOMPARE(provider("openai").value("models").toStringList(), QStringList({"gpt-9", "gpt-9-mini"}));
        QCOMPARE(provider("gemini").value("models").toStringList(), QStringList({"gemini-9-pro", "gemini-9-flash", "gemini-9-flash-preview"}));
        // OpenRouter: the key's own list, without batch variants or models
        // that draw.
        QCOMPARE(provider("openrouter").value("models").toStringList(), QStringList({"openai/gpt-9", "google/gemini-9-flash"}));
        QCOMPARE(saved().value("ai_gemini_key").toString(), QString("ai-key"));
        // The first connected is the one T uses.
        QVERIFY(provider("claude").value("active").toBool());
        QCOMPARE(saved().value("ai").toObject().value("provider").toString(), QString("claude"));
        QVERIFY(server.aiCalls.isEmpty());

        // Each provider's own request and answer, for its own article.
        const QString tidy = "The main point.\n• First detail\n• Second detail";
        for (int i = 0; i < ids.size(); ++i) {
            const QString id = ids[i];
            backend->setAiProvider(id);
            backend->selectEntry(i);
            const Entry entry = backend->entries()->at(i);
            backend->toggleSummary();
            QCOMPARE(backend->summary().value("loading").toBool(), true);
            QTRY_COMPARE(backend->summary().value("text").toString(), tidy);
            QCOMPARE(server.aiCalls.size(), i + 1);
            const FakeMiniflux::AiCall call = server.aiCalls.last();
            const QJsonObject body = call.body;
            QString system, article;
            if (id == "claude") {
                QCOMPARE(call.path, QString("/v1/messages"));
                QCOMPARE(call.headers.value("anthropic-version"), QByteArray("2023-06-01"));
                QCOMPARE(body.value("model").toString(), QString("claude-haiku-9"));
                QVERIFY(body.value("max_tokens").toInt() > 0);
                system = body.value("system").toString();
                article = body.value("messages").toArray().at(0).toObject().value("content").toString();
            } else if (id == "gemini") {
                QCOMPARE(call.path, QString("/v1beta/models/gemini-9-flash:generateContent"));
                system = body.value("systemInstruction").toObject().value("parts").toArray().at(0).toObject().value("text").toString();
                article = body.value("contents").toArray().at(0).toObject().value("parts").toArray().at(0).toObject().value("text").toString();
            } else {
                QCOMPARE(call.path, id == "openai" ? QString("/v1/chat/completions") : QString("/api/v1/chat/completions"));
                QCOMPARE(body.value("model").toString(), id == "openai" ? QString("gpt-9-mini") : QString("google/gemini-9-flash"));
                const QJsonArray messages = body.value("messages").toArray();
                QCOMPARE(messages.at(0).toObject().value("role").toString(), QString("system"));
                system = messages.at(0).toObject().value("content").toString();
                article = messages.at(1).toObject().value("content").toString();
                if (id == "openrouter")
                    QCOMPARE(call.headers.value("x-title"), QByteArray("Paper"));
            }
            QVERIFY2(system.contains("English") && system.contains("TL;DR"), qPrintable(system));
            QVERIFY2(article.contains("Title: " + entry.title) && article.contains("First paragraph of"), qPrintable(article));
            // The article's text as Markdown, without what sanitizing removes.
            QVERIFY(!article.contains("alert(1)"));
        }

        // T hides it and shows it again, without asking twice.
        backend->toggleSummary();
        QVERIFY(backend->summary().isEmpty());
        backend->toggleSummary();
        QCOMPARE(backend->summary().value("text").toString(), tidy);
        QCOMPARE(server.aiCalls.size(), 4);

        // Written in the desktop's language.
        backend->setLanguage("da");
        backend->setAiProvider("claude");
        backend->selectEntry(4);
        backend->toggleSummary();
        QTRY_VERIFY(!backend->summary().value("text").toString().isEmpty());
        QVERIFY(server.aiCalls.last().body.value("system").toString().contains("Danish"));

        // A failure is said where the summary would be; T puts it away,
        // and T again tries once more.
        server.aiStatus = 529;
        backend->selectEntry(5);
        backend->toggleSummary();
        QTRY_COMPARE(backend->summary().value("error").toString(), QString("Claude: The model is busy."));
        backend->toggleSummary();
        QVERIFY(backend->summary().isEmpty());
        server.aiStatus = 0;
        backend->toggleSummary();
        QTRY_COMPARE(backend->summary().value("text").toString(), tidy);

        // Kept with the article: shown again on the next run, not asked for.
        const qint64 kept = backend->entries()->at(0).id;
        const qint64 changed = backend->entries()->at(1).id;
        backend.reset();
        // As 1.4.0 kept them, with Qt's hash of the text: still shown, but
        // not over text that changed since.
        for (const QFileInfo &file : QDir(dir.filePath("cache")).entryInfoList({"articles-*.json"})) {
            QFile in(file.filePath());
            QVERIFY(in.open(QIODevice::ReadOnly));
            QJsonObject saved = QJsonDocument::fromJson(in.readAll()).object();
            in.close();
            QJsonArray articles = saved.value("articles").toArray();
            for (int i = 0; i < articles.size(); ++i) {
                QJsonObject article = articles.at(i).toObject();
                if (!article.contains("summaryOf"))
                    continue;
                const QJsonObject entry = article.value("entry").toObject();
                article.insert("summaryOf", entry.value("id").toInteger() == changed
                                                ? QStringLiteral("123")
                                                : QString::number(qHash(entry.value("content").toString(), 0)));
                // Too long to keep, as Paper keeps those: only the headline.
                if (entry.value("id").toInteger() == kept) {
                    QJsonObject headline = entry;
                    headline.remove("content");
                    article.insert("entry", headline);
                    article.remove("full");
                }
                articles.replace(i, article);
            }
            saved.insert("articles", articles);
            write(file.filePath(), QJsonDocument(saved).toJson());
        }
        backend = std::make_unique<Backend>(config);
        for (const QString &id : ids)
            backend->setServiceServer(id, QUrl(server.url() + "/ai/" + id));
        QTRY_VERIFY(backend->entries()->rowCount() > 3 && !backend->loading());
        QVERIFY(backend->canSummarize());
        backend->openRecent(kept);
        QTRY_COMPARE(backend->article().value("id").toLongLong(), kept);
        QCOMPARE(backend->summary().value("text").toString(), tidy);
        QCOMPARE(server.aiCalls.size(), 7);
        // Its text, too long to keep, comes from the server: 1.4.0's note
        // still matches it, and is noted as a digest once the article is kept.
        backend->setShowAll(true);
        QTRY_VERIFY(!backend->loading() && backend->entries()->find(kept) >= 0);
        backend->selectEntry(backend->entries()->find(kept));
        QVERIFY(!backend->article().value("textMissing").toBool());
        QCOMPARE(backend->summary().value("text").toString(), tidy);
        backend->selectEntry(backend->entries()->find(kept) == 0 ? 1 : 0);
        backend->selectEntry(backend->entries()->find(kept));
        // Noted again as a digest, on disk at once.
        QTRY_VERIFY([&] {
            for (const QFileInfo &file : QDir(dir.filePath("cache")).entryInfoList({"articles-*.json"})) {
                QFile in(file.filePath());
                if (!in.open(QIODevice::ReadOnly))
                    continue;
                for (const QJsonValue &article : QJsonDocument::fromJson(in.readAll()).object().value("articles").toArray())
                    if (article.toObject().value("entry").toObject().value("id").toInteger() == kept)
                        return article.toObject().value("summaryOf").toString().startsWith("sha256:");
            }
            return false;
        }());
        backend->openRecent(changed);
        QTRY_COMPARE(backend->article().value("id").toLongLong(), changed);
        QVERIFY(backend->summary().isEmpty());

        // A provider disconnected while it writes: its answer is dropped,
        // and the article isn't left loading.
        backend->setAiProvider("openrouter");
        server.aiDelayMs = 400;
        for (int row = 0; row < backend->entries()->rowCount(); ++row) {
            backend->selectEntry(row);
            if (backend->summary().isEmpty())
                break;
        }
        QVERIFY(backend->summary().isEmpty());
        backend->toggleSummary();
        QVERIFY2(backend->summary().value("loading").toBool(), qPrintable(QJsonDocument(QJsonObject::fromVariantMap(backend->summary())).toJson()));
        backend->disconnectService("openrouter");
        QVERIFY(backend->summary().isEmpty());
        QTest::qWait(700);
        QVERIFY(backend->summary().isEmpty());
        server.aiDelayMs = 0;

        // Disconnected, T goes on to another one connected.
        backend->disconnectService("claude");
        QVERIFY(!saved().contains("ai_claude_key"));
        QCOMPARE(saved().value("ai").toObject().value("provider").toString(), QString("openai"));
        QVERIFY(provider("openai").value("active").toBool());
        QCOMPARE(saved().value("api_key").toString(), server.apiKey);

        // A short paragraph instead: the TL;DR in key points (1.4.0's, noted
        // again) no longer shows, T asks for a paragraph and gets one line of
        // prose, the paragraph never passes for key points, and the next run
        // keeps the choice.
        backend->setSummaryStyle("paragraph");
        QCOMPARE(saved().value("summary_style").toString(), QString("paragraph"));
        backend->selectEntry(backend->entries()->find(kept));
        QVERIFY(backend->summary().isEmpty());
        const qsizetype calls = server.aiCalls.size();
        server.aiSummary = "Summary: The main point, told plainly.\n\n- It goes on in a second line.";
        backend->toggleSummary();
        QTRY_COMPARE(backend->summary().value("text").toString(), QString("The main point, told plainly. It goes on in a second line."));
        QCOMPARE(server.aiCalls.size(), calls + 1);
        const QString system = server.aiCalls.last().body.value("messages").toArray().at(0).toObject().value("content").toString();
        QVERIFY2(system.contains("one concise paragraph") && !system.contains("starting with"), qPrintable(system));
        backend->setSummaryStyle("points");
        QCOMPARE(saved().value("summary_style").toString(), QString("points"));
        QVERIFY(backend->summary().isEmpty());
        backend->setSummaryStyle("paragraph");
        QCOMPARE(backend->summary().value("text").toString(), QString("The main point, told plainly. It goes on in a second line."));
        backend.reset();
        backend = std::make_unique<Backend>(config);
        QCOMPARE(backend->summaryStyle(), QString("paragraph"));
    }

    // A key the settings say is in the keyring, which won't let it go (here,
    // there's no keyring at all), is named in the settings and tried again,
    // until it goes or the same key is back in the keyring for its account.
    void oldKeysWaitForTheKeyring() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        const QString config = dir.filePath("config.json");
        const auto saved = [&] {
            QFile file(config);
            return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
        };
        write(config, QJsonDocument(QJsonObject{{"server", server.url()}, {"api_key", server.apiKey}, {"user_id", 1},
                                                {"keyring", QJsonArray{"ai_claude_key"}}}).toJson());
        QString account;
        {
            Backend backend(config);
            QSignalSpy notices(&backend, &Backend::notice);
            backend.disconnectService("claude");
            const QJsonArray retiring = saved().value("keyring_retire").toArray();
            QCOMPARE(retiring.size(), 1);
            QCOMPARE(retiring.at(0).toObject().value("key").toString(), QString("ai_claude_key"));
            account = retiring.at(0).toObject().value("account").toString();
            QVERIFY(account.endsWith("#1"));
            QVERIFY(!saved().contains("ai_claude_key"));
            QVERIFY(!notices.isEmpty() && notices.last()[1].toBool());
        }
        // Still locked at the next start: still named, never the secret.
        { Backend again(config); }
        QCOMPARE(saved().value("keyring_retire").toArray().size(), 1);
        // The same key back in the keyring for that account: it stays there.
        QJsonObject back = saved();
        back.insert("keyring", QJsonArray{"ai_claude_key"});
        write(config, QJsonDocument(back).toJson());
        { Backend reconnected(config); }
        QVERIFY(!saved().contains("keyring_retire"));

        // A new key going to the file, the keyring locked: the old one in
        // the keyring is retired too.
        QJsonObject locked = saved();
        locked.insert("keyring", QJsonArray{"ai_openai_key"});
        write(config, QJsonDocument(locked).toJson());
        Backend backend(config);
        QTRY_VERIFY(backend.entries()->rowCount() > 0 && !backend.loading());
        backend.setServiceServer("openai", QUrl(server.url() + "/ai/openai"));
        QSignalSpy answered(&backend, &Backend::serviceConnectFinished);
        backend.connectService("openai", "ai-key");
        QTRY_COMPARE(answered.size(), 1);
        QCOMPARE(saved().value("ai_openai_key").toString(), QString("ai-key"));
        const QJsonArray retiring = saved().value("keyring_retire").toArray();
        QCOMPARE(retiring.size(), 1);
        QCOMPARE(retiring.at(0).toObject().value("key").toString(), QString("ai_openai_key"));
    }

    // A token check answers only for the account and the request that
    // asked; W never moves to another service on its own; a save counts
    // only when the service says so.
    void servicesStayWithTheirAccount() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        const QString config = dir.filePath("config.json");
        const auto saved = [&] {
            QFile file(config);
            return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
        };
        // Reader chosen, but its token is in a keyring that isn't open;
        // Raindrop's is at hand. W asks rather than going to Raindrop.
        write(config, QJsonDocument(QJsonObject{{"server", server.url()}, {"api_key", server.apiKey}, {"user_id", 1},
                                                {"keyring", QJsonArray{"readwise_token"}}, {"save_target", "reader"},
                                                {"raindrop_token", "rd-token"}}).toJson());
        {
            Backend locked(config);
            QVERIFY(locked.canSave());
            QCOMPARE(locked.saveTarget(), QString());
        }

        write(config, QJsonDocument(QJsonObject{{"server", server.url()}, {"api_key", server.apiKey}}).toJson());
        auto backend = std::make_unique<Backend>(config);
        QTRY_VERIFY(backend->entries()->rowCount() > 0 && !backend->loading());
        for (const QString id : {"reader", "raindrop"})
            backend->setServiceServer(id, QUrl(server.url()));
        QSignalSpy answered(backend.get(), &Backend::serviceConnectFinished);

        // Let go before it answers: never connected, even though the token is good.
        backend->connectService("raindrop", "rd-token");
        backend->cancelServiceConnect();
        QTest::qWait(300);
        QVERIFY(answered.isEmpty());
        QVERIFY(!backend->canSave());
        QVERIFY(!saved().contains("raindrop_token"));
        // Another sign-in while it's on its way: dropped too.
        server.checkDelayMs = 400;
        backend->connectService("raindrop", "rd-token");
        backend->connectToServer(server.url(), server.apiKey);
        QTRY_VERIFY(!backend->connecting());
        QTest::qWait(700);
        QVERIFY(!backend->canSave());
        server.checkDelayMs = 0;

        // Disconnecting the one W uses moves W to the other, and it stays
        // there when the first comes back.
        backend->connectService("reader", "rw-token");
        QTRY_COMPARE(backend->saveTarget(), QString("reader"));
        backend->connectService("raindrop", "rd-token");
        QTRY_VERIFY(backend->services().at(1).toMap().value("connected").toBool());
        backend->disconnectService("reader");
        QCOMPARE(backend->saveTarget(), QString("raindrop"));
        QCOMPARE(saved().value("save_target").toString(), QString("raindrop"));
        backend->connectService("reader", "rw-token");
        QTRY_VERIFY(backend->services().at(0).toMap().value("connected").toBool());
        QCOMPARE(backend->saveTarget(), QString("raindrop"));

        // A 200 that doesn't say it saved is no save.
        QSignalSpy notices(backend.get(), &Backend::notice);
        backend->selectEntry(0);
        server.raindropResult = false;
        backend->save("raindrop");
        QTRY_VERIFY(!notices.isEmpty());
        QVERIFY2(notices.last()[0].toString().startsWith("Couldn't confirm"), qPrintable(notices.last()[0].toString()));
        QVERIFY(notices.last()[1].toBool());
    }

    void fullContentSwitchesWithTheFeedsVersion() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        auto backend = connected(server, dir);
        QVERIFY(backend);
        backend->selectEntry(0);
        backend->fetchFullContent();
        QVERIFY(backend->fetchingContent());
        QTRY_VERIFY(!backend->fetchingContent());
        QCOMPARE(backend->articleHtml(), QString("<p>The whole article, fetched from its site.</p>"));
        QVERIFY(backend->showingFullContent());
        const QString full = backend->articleHtml();

        // F again goes back to the feed's version, and then to the full text,
        // without asking the server a second time.
        backend->fetchFullContent();
        QVERIFY(!backend->fetchingContent());
        QVERIFY(!backend->showingFullContent());
        QVERIFY(backend->articleHtml().contains("First paragraph of"));
        backend->fetchFullContent();
        QVERIFY(backend->showingFullContent());
        QCOMPARE(backend->articleHtml(), full);
        QCOMPARE(server.requests.filter("fetch-content").size(), 1);

        // Another article opens as its feed has it; back here, still in full.
        backend->selectEntry(1);
        QVERIFY(!backend->showingFullContent());
        backend->selectEntry(0);
        QVERIFY(backend->showingFullContent());
        QCOMPARE(backend->articleHtml(), full);
    }

    // A feed set to full text has Miniflux fetch every article from its
    // site, the ones stored already too, and set back, the feed's own again.
    void feedSetToFullTextShowsItsArticlesInFull() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        auto backend = connected(server, dir);
        QVERIFY(backend);
        // Its read articles too.
        backend->setShowAll(true);
        SourceModel &sources = *backend->sources();
        backend->selectSource(sources.find(Source::Feed, 10));
        QTRY_VERIFY(backend->entries()->rowCount() == 4 && !backend->loading());
        backend->selectEntry(0);
        // The full text fetched by hand before is out of date after.
        backend->fetchFullContent();
        QTRY_VERIFY(backend->showingFullContent());

        backend->setFullText(10, true);
        QTRY_VERIFY(sources.at(sources.find(Source::Feed, 10)).fullText);
        QTRY_VERIFY2(backend->articleHtml().contains("Full text of The Margin"), qPrintable(backend->articleHtml()));
        QVERIFY(!backend->showingFullContent());
        QVERIFY(!sources.at(sources.find(Source::Feed, 20)).fullText);
        QCOMPARE(server.requests.filter("PUT /v1/feeds/10/refresh?force=true").size(), 1);

        // Off again, the full texts fetched stay: only new articles change.
        backend->setFullText(10, false);
        QTRY_VERIFY(!sources.at(sources.find(Source::Feed, 10)).fullText);
        QTest::qWait(100);
        QVERIFY(backend->articleHtml().contains("Full text of The Margin"));
        QCOMPARE(server.requests.filter("PUT /v1/feeds/10/refresh?force=true").size(), 1);

        // A failed fetch keeps the setting and says what didn't happen.
        QSignalSpy notices(backend.get(), &Backend::notice);
        server.failWrites = true;
        backend->refetchFullText(10);
        QTRY_VERIFY(!notices.isEmpty());
        QVERIFY2(notices.last()[0].toString().contains("couldn't be fetched"), qPrintable(notices.last()[0].toString()));
        server.failWrites = false;
    }

    void articleImagesLoadAndFitTheColumn() {
        FakeMiniflux server;
        server.seed();
        QImage picture(1200, 600, QImage::Format_RGB32);
        picture.fill(Qt::darkCyan);
        QBuffer png;
        png.open(QIODevice::WriteOnly);
        picture.save(&png, "PNG");
        QTemporaryDir dir;
        auto backend = connected(server, dir);
        QVERIFY(backend);
        server.files.insert(QStringLiteral("/img/%1.png").arg(backend->entries()->at(0).id), png.data());
        backend->setImageWidth(400);
        backend->setPlaceholder({{"fill", QColor("#202020")}, {"ink", QColor("#404040")}, {"radius", 8}});
        backend->selectEntry(0);
        // On its way, the picture holds a place across the column.
        QVERIFY(backend->articleHtml().contains(
            "src=\"image://article/placeholder/400x250/ff202020/ff404040/8\" width=\"400\" height=\"250\""));
        QTRY_VERIFY(backend->articleHtml().contains("width=\"400\" height=\"200\""));
        QVERIFY(!backend->articleHtml().contains("placeholder"));
        QVERIFY(backend->articleHtml().contains("src=\"image://article/"));
        backend->setImageWidth(1600);
        QVERIFY(backend->articleHtml().contains("width=\"1200\" height=\"600\""));
    }

    // The pictures in the next few articles are fetched before any is
    // opened, and more as reading moves down the list, into a cache on
    // disk: the next run asks for none of them again, and an article shows
    // its picture with the server gone.
    void articlePicturesAreFetchedAheadAndKept() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        {
            auto backend = connected(server, dir);
            QVERIFY(backend);
            QTRY_COMPARE(server.requests.filter("GET /img/").size(), 8);
            QTest::qWait(100);
            QCOMPARE(server.requests.filter("GET /img/").size(), 8);
            QCOMPARE(backend->entryIndex(), -1);
            backend->selectEntry(4);
            QTRY_COMPARE(server.requests.filter("GET /img/").size(), backend->entries()->rowCount());
            // Asked for is not yet kept: the last answers may be on their way.
            const auto kept = [&] {
                int files = 0;
                for (QDirIterator it(dir.filePath("cache/images"), QDir::Files, QDirIterator::Subdirectories); it.hasNext(); it.next())
                    ++files;
                return files;
            };
            QTRY_COMPARE(kept(), backend->entries()->rowCount());
        }
        const int fetched = server.requests.filter("GET /img/").size();
        auto backend = connected(server, dir);
        QVERIFY(backend);
        QTest::qWait(300);
        QCOMPARE(server.requests.filter("GET /img/").size(), fetched);

        server.down = true;
        backend->selectEntry(1);
        QTRY_VERIFY(backend->articleHtml().contains("src=\"image://article/"));
    }

    void opmlGoesThroughTheFilePicker() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        FakePicker picker;
        auto backend = connected(server, dir, &picker);
        QVERIFY(backend);
        QSignalSpy notices(backend.get(), &Backend::notice);

        QVERIFY(write(dir.filePath("in.opml"), "<opml version=\"2.0\"><body><outline xmlUrl=\"x\"/></body></opml>"));
        picker.next = QUrl::fromLocalFile(dir.filePath("in.opml"));
        backend->importOpml();
        QTRY_COMPARE(server.imported, QByteArray("<opml version=\"2.0\"><body><outline xmlUrl=\"x\"/></body></opml>"));
        QTRY_COMPARE(notices.size(), 1);
        QCOMPARE(notices[0][0].toString(), QString("Subscriptions imported."));

        picker.next = QUrl::fromLocalFile(dir.filePath("out.opml"));
        backend->exportOpml();
        QTRY_COMPARE(notices.size(), 2);
        QCOMPARE(notices[1][0].toString(), QString("Subscriptions exported to out.opml."));
        QFile out(dir.filePath("out.opml"));
        QVERIFY(out.open(QIODevice::ReadOnly));
        QVERIFY(out.readAll().contains("<opml"));
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
        // Square windows still get a gently rounded box.
        QCOMPARE(theme.corner(), 6);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    // D shows a dark desktop theme light with Paper's own light palette,
    // keeping the theme's accent only where it still reads on it; Paper
    // remembers the choice, and a second D follows the desktop again.
    void appearanceTogglesAndIsRemembered() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        // A pale accent, lost on a light page; then a deep one, which isn't.
        QVERIFY(write(dir.path() + "/theme/colors.toml", "accent = \"#f0e68c\"\n"
                                                         "background = \"#101010\"\n"
                                                         "foreground = \"#eeeeee\"\n"));
        {
            Theme theme(dir.path());
            QVERIFY(!theme.light());
            QSignalSpy changed(&theme, &Theme::changed);
            theme.toggleAppearance();
            QCOMPARE(changed.size(), 1);
            QVERIFY(theme.light());
            QCOMPARE(theme.appearance(), QString("light"));
            QVERIFY(theme.background().lightness() > 230);
            QVERIFY(theme.foreground().lightness() < 40);
            QVERIFY(theme.accent() != QColor("#f0e68c"));
        }
        QVERIFY(write(dir.path() + "/theme/colors.toml", "accent = \"#7a1f9c\"\n"
                                                         "background = \"#101010\"\n"
                                                         "foreground = \"#eeeeee\"\n"));
        Theme theme(dir.path());
        QVERIFY(theme.light());
        QCOMPARE(theme.accent(), QColor("#7a1f9c"));
        theme.toggleAppearance();
        QCOMPARE(theme.appearance(), QString("desktop"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.background(), QColor("#101010"));
        QCOMPARE(Theme(dir.path()).appearance(), QString("desktop"));
    }

    // Quiet text is as quiet as asked, until that would drop below 4.5:1
    // against what it sits on, a selected row included.
    void quietTextKeepsItsContrast() {
        const auto contrast = [](QColor a, QColor b) {
            const auto lum = [](QColor c) {
                const auto f = [](double v) { return v <= .04045 ? v / 12.92 : std::pow((v + .055) / 1.055, 2.4); };
                return .2126 * f(c.redF()) + .7152 * f(c.greenF()) + .0722 * f(c.blueF());
            };
            const double x = lum(a), y = lum(b);
            return (std::max(x, y) + .05) / (std::min(x, y) + .05);
        };
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "background = \"#ffffff\"\nforeground = \"#000000\"\n"
                                                         "selection_background = \"#c8c8c8\"\n"));
        Theme light(dir.path());
        const QColor selection("#c8c8c8");
        QVERIFY(contrast(light.quiet(0.2), QColor("#ffffff")) >= 4.5);
        QVERIFY(contrast(light.quiet(0.4, selection), selection) >= 4.5);
        QVERIFY(contrast(light.quiet(0.2, selection, 3), selection) >= 3);
        // Already enough: left as asked, black at 90% on white.
        QCOMPARE(light.quiet(0.9).name(), QColor::fromRgbF(0.1, 0.1, 0.1).name());

        Theme dark; // the fallback palette
        QVERIFY(contrast(dark.quiet(0.4), dark.background()) >= 4.5);
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        // The fake Hyprland lives outside the theme directory, whose changes
        // the Theme also follows.
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        // Once on start, and again when the event socket connects: the
        // rounding and the animations, the round started over when the
        // socket comes before the first answer.
        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_VERIFY(lines(hypr.filePath("calls")) >= 3);
        QTRY_COMPARE(theme.radius(), 4);
        QTest::qWait(300);
        const int asked = lines(hypr.filePath("calls"));
        QFile calls(hypr.filePath("calls"));
        QVERIFY(calls.open(QIODevice::ReadOnly));
        QVERIFY(calls.readAll().contains("animations:enabled"));
        QVERIFY(theme.motion());
        QCOMPARE(theme.ms(160), 160);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QVERIFY(write(hypr.filePath("response-animations:enabled.json"), "{\"int\":0}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), asked);
        // Events arrive in pieces; only a whole configreloaded line counts.
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), asked);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(theme.corner(), 10);
        // Animations off in Hyprland: Paper's motion is instant.
        QTRY_VERIFY(!theme.motion());
        QCOMPARE(theme.ms(160), 0);
        QCOMPARE(lines(hypr.filePath("calls")), asked + 2);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        // Before the first pick there is no ~/.config/omarchy to watch.
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        // An untranslated counted string falls back to English, with English rules.
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        // en.json is what translators work from: every text the sources
        // translate is in it, as itself or, when counted, as its English
        // plural forms, and nothing else is.
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readJson(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        // A catalog may lack a string (it shows in English meanwhile), but what
        // it has translates something in en.json, with the same placeholders,
        // and a counted string has every form its language uses.
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readJson(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readJson(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            // Some languages reach a form only at a million ("many" in French).
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    // A form other than "other" may say its number in words.
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    // An article opened by id, as an assistant or --open asks, comes from
    // the server when Paper hasn't kept it, and stays unread: opening it
    // this way changes nothing on the server.
    void backendOpensAnArticleByIdAsItWas() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        auto backend = connected(server, dir);
        QVERIFY(backend);
        backend->selectSource(backend->sources()->find(Source::Feed, 20));
        QTRY_VERIFY(!backend->loading() && backend->listFeedId() == 20);
        QCOMPARE(backend->entries()->find(101), -1);
        server.requests.clear();
        backend->openArticle(101);
        QTRY_COMPARE(backend->article().value("id").toLongLong(), qint64(101));
        QVERIFY(backend->article().value("unread").toBool());
        QCOMPARE(server.requests.filter("/v1/entries/101").size(), 1);
        QVERIFY(server.requests.filter("PUT").isEmpty());
        QCOMPARE(server.find(101)->value("status").toString(), QString("unread"));
        // Its text, as an assistant reads it: sanitized, as Markdown.
        const QJsonObject reading = backend->readingNow();
        QCOMPARE(reading.value("title").toString(), QString("The Margin article 1"));
        QVERIFY(reading.value("text").toString().contains("First paragraph of The Margin article 1."));
        QVERIFY(!reading.value("text").toString().contains("alert"));
    }

    // An assistant, through `paper-reader --mcp`, reads what Paper has
    // open, finds articles and opens one, only while Enable MCP is on;
    // with Paper closed, it gets the article that was open last.
    void mcpAnswersAnAssistant() {
        FakeMiniflux server;
        server.seed();
        // Pictures held, the article is drawn once, and a selection stays.
        server.holdPictures = true;
        QTemporaryDir dir;
        auto w = std::make_unique<Window>(dir, &server, QJsonObject{{"mcp", true}});
        QVERIFY(w->window);
        Backend &backend = *w->backend;
        QTRY_VERIFY(backend.entries()->rowCount() == 9 && !backend.loading());
        const QString socket = McpServer::socketPath(dir.path());
        auto listener = std::make_unique<McpListener>(&backend, w->window, socket);
        McpServer mcp(dir.filePath("config.json"), dir.path());
        QStringList launched;
        mcp.launch = [&launched](const QStringList &arguments) {
            launched = arguments;
            return true;
        };
        int id = 0;
        const auto ask = [&](const QString &method, const QJsonObject &params = {}) {
            QJsonObject answer;
            mcp.handle({{"jsonrpc", "2.0"}, {"id", ++id}, {"method", method}, {"params", params}},
                       [&answer](const QJsonObject &message) { answer = message; });
            if (!QTest::qWaitFor([&answer] { return !answer.isEmpty(); }))
                answer = {{"error", "no answer"}};
            return answer;
        };
        const auto tool = [&](const QString &name, const QJsonObject &arguments = {}) {
            const QJsonObject result = ask("tools/call", {{"name", name}, {"arguments", arguments}}).value("result").toObject();
            return qMakePair(result.value("content").toArray().at(0).toObject().value("text").toString(),
                             result.value("isError").toBool());
        };

        QCOMPARE(ask("initialize", {{"protocolVersion", "2025-06-18"}}).value("result").toObject().value("protocolVersion"),
                 QJsonValue("2025-06-18"));
        QStringList names;
        for (const QJsonValue &listed : ask("tools/list").value("result").toObject().value("tools").toArray())
            names << listed.toObject().value("name").toString();
        QCOMPARE(names, (QStringList{"reading_now", "find_articles", "get_article", "open_article"}));
        QCOMPARE(ask("resources/list").value("error").toObject().value("code").toInt(), -32601);

        // The article open, with a passage selected.
        backend.selectEntry(0);
        const Entry open = backend.entries()->at(0);
        auto *body = item(w->window->contentItem(), "articleBody");
        QVERIFY(body);
        QTRY_VERIFY(body->property("text").toString().contains("First paragraph"));
        QMetaObject::invokeMethod(body, "selectAll");
        QTRY_VERIFY(body->property("selectedText").toString().contains("Second paragraph"));
        auto [text, failed] = tool("reading_now");
        QVERIFY(!failed);
        QVERIFY2(text.startsWith("# " + open.title + "\n"), qPrintable(text));
        QVERIFY(text.contains("Article id: " + QString::number(open.id)));
        QVERIFY2(text.contains("The user has selected this passage:\n> First paragraph of " + open.title), qPrintable(text));
        QVERIFY(text.contains("Second paragraph."));
        QVERIFY(!text.contains("alert(1)"));

        // Starred articles, from the server's search.
        server.requests.clear();
        std::tie(text, failed) = tool("find_articles", {{"query", "Orbit"}});
        QVERIFY(!failed);
        QCOMPARE(server.requests.filter("starred=true").filter("search=Orbit").size(), 1);
        QVERIFY2(text.contains("1. Low Orbit article 2\n") && text.contains("id 106 · starred"), qPrintable(text));
        QVERIFY(!text.contains("The Margin article 2"));
        // Those opened lately, from what Paper keeps, without the server.
        server.requests.clear();
        QTRY_VERIFY(tool("find_articles", {{"scope", "recent"}, {"query", open.title.toUpper()}}).first.contains(
            "id " + QString::number(open.id)));
        QVERIFY(server.requests.filter("/v1/entries").isEmpty());

        std::tie(text, failed) = tool("get_article", {{"id", 107}});
        QVERIFY(!failed);
        QVERIFY(text.startsWith("# Low Orbit article 3\nLow Orbit · by A. Writer · "));
        QVERIFY(text.contains("First paragraph of Low Orbit article 3."));
        std::tie(text, failed) = tool("get_article", {{"id", 99999}});
        QVERIFY(failed && text.contains("No article has id 99999."));

        // Opened by the running Paper, as it takes any launch, leaving the
        // article unread; nothing is started.
        std::tie(text, failed) = tool("open_article", {{"id", 106}});
        QVERIFY2(!failed && text.startsWith("Paper is opening \"Low Orbit article 2\""), qPrintable(text));
        // Asked for what's open from an MCP session turned off since, it
        // says nothing.
        QVERIFY(listener->answer({{"op", "reading"}, {"account", backend.account()}, {"generation", backend.mcpGeneration() + 1}})
                    .value("stale").toBool());
        QVERIFY(listener->answer({{"op", "reading"}, {"account", backend.account()}, {"generation", backend.mcpGeneration()}})
                    .value("open").toBool());
        // Paper started by an assistant opens the article only for the
        // account and MCP session it was asked in; the user's own open always.
        QMetaObject::invokeMethod(w->window, "handleRequest",
                                  QVariant(QVariantMap{{"open", 107}, {"mcpAccount", backend.account()},
                                                       {"mcpGeneration", backend.mcpGeneration() + 1}}));
        QTest::qWait(300);
        QCOMPARE(backend.article().value("id").toLongLong(), qint64(106));
        QMetaObject::invokeMethod(w->window, "handleRequest",
                                  QVariant(QVariantMap{{"open", 107}, {"mcpAccount", backend.account()},
                                                       {"mcpGeneration", backend.mcpGeneration()}}));
        QTRY_COMPARE(backend.article().value("id").toLongLong(), qint64(107));
        QMetaObject::invokeMethod(w->window, "handleRequest", QVariant(QVariantMap{{"open", 106}}));
        QTRY_COMPARE(backend.article().value("id").toLongLong(), qint64(106));
        // Asked for another account's article by its id, Paper refuses.
        QCOMPARE(listener->answer({{"op", "open"}, {"id", 107}, {"account", "http://elsewhere.example#9"}}).value("opened").toBool(), false);
        QCOMPARE(backend.article().value("id").toLongLong(), qint64(106));
        QVERIFY(launched.isEmpty());
        QTRY_COMPARE(backend.article().value("id").toLongLong(), qint64(106));
        QVERIFY(backend.article().value("unread").toBool());
        QCOMPARE(server.find(106)->value("status").toString(), QString("unread"));

        // Arguments of the wrong kind are said, not taken for defaults; a
        // message that isn't a request is refused; a batch is answered whole.
        std::tie(text, failed) = tool("find_articles", {{"query", 42}});
        QVERIFY(failed && text == "query is text.");
        std::tie(text, failed) = tool("find_articles", {{"limit", 0}});
        QVERIFY(failed && text.startsWith("limit is from 1"));
        QJsonObject refused;
        mcp.handle({{"jsonrpc", "1.0"}, {"id", 77}, {"method", "ping"}}, [&refused](const QJsonObject &m) { refused = m; });
        QCOMPARE(refused.value("error").toObject().value("code").toInt(), -32600);
        // Says whether it answers: never a response or a notification, always
        // a malformed message.
        QVERIFY(!mcp.handle({{"jsonrpc", "2.0"}, {"id", 5}, {"result", QJsonObject{}}}, [](const QJsonObject &) {}));
        QVERIFY(!mcp.handle({{"jsonrpc", "2.0"}, {"method", "notifications/initialized"}}, [](const QJsonObject &) {}));
        QVERIFY(mcp.handle(QJsonObject{}, [](const QJsonObject &) {}));
        // A server that can't be reached is said without its address.
        const QString config = dir.filePath("config.json");
        QFile configFile(config);
        QVERIFY(configFile.open(QIODevice::ReadOnly));
        const QJsonObject settings = QJsonDocument::fromJson(configFile.readAll()).object();
        configFile.close();
        QJsonObject elsewhere = settings;
        elsewhere.insert("server", "http://unreachable.invalid");
        write(config, QJsonDocument(elsewhere).toJson());
        std::tie(text, failed) = tool("find_articles", {{"scope", "all"}});
        write(config, QJsonDocument(settings).toJson());
        QVERIFY2(failed && text.contains("Couldn't reach Paper's Miniflux server") && !text.contains("unreachable.invalid"),
                 qPrintable(text));

        // Turned off and on again while a search waits on the server: what
        // it finds isn't sent.
        server.delayMs = 400;
        QJsonObject late;
        mcp.handle({{"jsonrpc", "2.0"}, {"id", 900}, {"method", "tools/call"},
                    {"params", QJsonObject{{"name", "find_articles"}, {"arguments", QJsonObject{{"scope", "all"}}}}}},
                   [&late](const QJsonObject &message) { late = message; });
        backend.setMcpEnabled(false);
        backend.setMcpEnabled(true);
        QTRY_VERIFY(!late.isEmpty());
        server.delayMs = 0;
        QVERIFY(late.value("result").toObject().value("isError").toBool());
        QVERIFY(late.value("result").toObject().value("content").toArray().at(0).toObject().value("text").toString().contains("turned off"));

        // Off, nothing is answered, and Paper stops listening.
        // Each change is confirmed, as a copy is.
        QSignalSpy notices(&backend, &Backend::notice);
        backend.setMcpEnabled(false);
        QVERIFY(!QFile::exists(socket));
        std::tie(text, failed) = tool("find_articles");
        QVERIFY(failed && text.contains("Enable MCP"));
        backend.setMcpEnabled(true);
        QVERIFY(QFile::exists(socket));
        QCOMPARE(notices.size(), 2);
        QCOMPARE(notices.at(0), (QVariantList{"MCP disabled.", false}));
        QCOMPARE(notices.at(1), (QVariantList{"MCP enabled.", false}));

        // Paper quits with the article open: it is the one reported.
        listener.reset();
        w.reset();
        std::tie(text, failed) = tool("reading_now");
        QVERIFY(!failed);
        QVERIFY2(text.startsWith("Paper is closed.") && text.contains("# Low Orbit article 2\n"), qPrintable(text));
        // Closed, it is started on the article, by `paper-reader --open`.
        const QByteArray display = qgetenv("WAYLAND_DISPLAY");
        qputenv("WAYLAND_DISPLAY", "wayland-test");
        std::tie(text, failed) = tool("open_article", {{"id", 106}});
        qputenv("WAYLAND_DISPLAY", display);
        QVERIFY2(!failed && text.startsWith("Started Paper"), qPrintable(text));
        QCOMPARE(launched.mid(0, 3), (QStringList{"--open", "106", "--mcp-account"}));
        QCOMPARE(launched.value(4), QString("--mcp-generation"));
    }

    // The MCP server fetches only once Miniflux says the key is the
    // account Paper's settings name: a key Paper couldn't yet save as
    // another account's, or one whose account can't be checked, fetches
    // nothing. Calls that come together ask once, and the answer is kept.
    void mcpChecksWhoseKeyItIs() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        const QString config = dir.filePath("config.json");
        QVERIFY(write(config, QJsonDocument(QJsonObject{{"server", server.url()}, {"api_key", server.apiKey},
                                                        {"user_id", 7}, {"mcp", true}}).toJson()));
        int id = 0;
        const auto send = [&id](McpServer &mcp, const QString &name, const QJsonObject &arguments, QJsonObject *answer) {
            mcp.handle({{"jsonrpc", "2.0"}, {"id", ++id}, {"method", "tools/call"},
                        {"params", QJsonObject{{"name", name}, {"arguments", arguments}}}},
                       [answer](const QJsonObject &message) { *answer = message; });
        };
        const auto text = [](const QJsonObject &answer) {
            return answer.value("result").toObject().value("content").toArray().at(0).toObject().value("text").toString();
        };
        const auto failed = [](const QJsonObject &answer) { return answer.value("result").toObject().value("isError").toBool(); };

        // Another account's key.
        server.userId = 8;
        {
            McpServer mcp(config, dir.path());
            QJsonObject found, article;
            send(mcp, "find_articles", {{"scope", "all"}}, &found);
            send(mcp, "get_article", {{"id", 107}}, &article);
            QTRY_VERIFY(!found.isEmpty() && !article.isEmpty());
            QVERIFY2(failed(found) && text(found).contains("belongs to another account"), qPrintable(text(found)));
            QVERIFY2(failed(article) && text(article).contains("belongs to another account"), qPrintable(text(article)));
            QVERIFY(server.requests.filter("/v1/entries").isEmpty());
        }
        // Whose it is unknown: a proxy fails the question while articles
        // would come.
        server.userId = 7;
        server.meStatus = 502;
        {
            McpServer mcp(config, dir.path());
            QJsonObject found;
            send(mcp, "find_articles", {{"scope", "all"}}, &found);
            QTRY_VERIFY(!found.isEmpty());
            QVERIFY2(failed(found) && text(found).contains("couldn't check which Miniflux account"), qPrintable(text(found)));
            QVERIFY(server.requests.filter("/v1/entries").isEmpty());
        }
        // The account the settings name: asked once, for both calls.
        server.meStatus = 0;
        server.requests.clear();
        McpServer mcp(config, dir.path());
        QJsonObject found, article;
        send(mcp, "find_articles", {{"scope", "all"}}, &found);
        send(mcp, "get_article", {{"id", 107}}, &article);
        QTRY_VERIFY(!found.isEmpty() && !article.isEmpty());
        QVERIFY2(!failed(found) && text(found).contains("id 107"), qPrintable(text(found)));
        QVERIFY2(!failed(article) && text(article).startsWith("# Low Orbit article 3"), qPrintable(text(article)));
        found = {};
        send(mcp, "find_articles", {{"scope", "starred"}}, &found);
        QTRY_VERIFY(!found.isEmpty());
        QVERIFY(!failed(found));
        QCOMPARE(server.requests.filter("/v1/me").size(), 1);
    }

    // The real window, against the fake server: the keyboard reads, marks,
    // stars, collapses panes and searches, and no QML warning is reported.
    void windowReadsFromTheKeyboard() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        Window w(dir, &server);
        QVERIFY(w.window);
        Backend &backend = *w.backend;
        QTRY_VERIFY(backend.entries()->rowCount() == 9 && !backend.loading());
        QQuickWindow *window = w.window;

        QTest::keyClick(window, Qt::Key_J);
        QCOMPARE(backend.entryIndex(), 0);
        auto *title = item(window->contentItem(), "articleTitle");
        QVERIFY(title);
        QCOMPARE(title->property("text").toString(), backend.entries()->at(0).title);
        QTest::keyClick(window, Qt::Key_J);
        QTest::keyClick(window, Qt::Key_K);
        QCOMPARE(backend.entryIndex(), 0);

        QVERIFY(!backend.article().value("unread").toBool());
        QTest::keyClick(window, Qt::Key_M);
        QVERIFY(backend.article().value("unread").toBool());
        const bool starred = backend.article().value("starred").toBool();
        QTest::keyClick(window, Qt::Key_S);
        QCOMPARE(backend.article().value("starred").toBool(), !starred);

        // H moves to the sources, where J picks the next one.
        QTest::keyClick(window, Qt::Key_H);
        QTest::keyClick(window, Qt::Key_J);
        QCOMPARE(backend.sourceIndex(), 1);
        QTRY_VERIFY(!backend.loading());
        QCOMPARE(backend.listTitle(), QString("Starred"));
        QTest::keyClick(window, Qt::Key_L);
        QTest::keyClick(window, Qt::Key_J);
        QCOMPARE(backend.entryIndex(), 0);

        // Shift with J or K steps through the sources from the articles, and
        // G with a letter goes to a smart list, leaving the keyboard where it is.
        QTest::keyClick(window, Qt::Key_J, Qt::ShiftModifier);
        QCOMPARE(backend.sourceIndex(), 2);
        QTest::keyClick(window, Qt::Key_K, Qt::ShiftModifier);
        QCOMPARE(backend.sourceIndex(), 1);
        QTest::keyClick(window, Qt::Key_G);
        QTest::keyClick(window, Qt::Key_U);
        QCOMPARE(backend.sourceIndex(), 0);
        QTRY_VERIFY(!backend.loading() && !backend.listPending());
        // With an article open, S here finishes G S: it stars nothing.
        QTest::keyClick(window, Qt::Key_J);
        QVERIFY(backend.entryIndex() >= 0);
        QTest::qWait(200);
        const int writes = server.requests.filter("PUT /v1/entries").size();
        QTest::keyClick(window, Qt::Key_G);
        QTest::keyClick(window, Qt::Key_S);
        QCOMPARE(backend.sourceIndex(), 1);
        QCOMPARE(window->property("focusPane").toInt(), 1);
        QTRY_VERIFY(!backend.loading() && !backend.listPending());
        QTest::qWait(100);
        QCOMPARE(server.requests.filter("PUT /v1/entries").size(), writes);
        QTest::keyClick(window, Qt::Key_J);
        QCOMPARE(backend.entryIndex(), 0);

        auto *sources = item(window->contentItem(), "sources");
        auto *entries = item(window->contentItem(), "entries");
        auto *reader = item(window->contentItem(), "reader");
        // Both faces ship with Paper: Literata to read, Instrument Sans for the rest.
        QCOMPARE(reader->property("readingFamily").toString(), QString("Literata"));
        QCOMPARE(window->property("font").value<QFont>().family(), QString("Instrument Sans"));
        QFont italic("Literata");
        italic.setItalic(true);
        QVERIFY(QFontInfo(italic).italic() && QFontInfo(italic).family() == "Literata");
        QTest::keyClick(window, Qt::Key_2);
        QTRY_VERIFY(!sources->isVisible());
        QVERIFY(entries->isVisible());
        QTest::keyClick(window, Qt::Key_1);
        QTRY_VERIFY(!entries->isVisible());
        QVERIFY(reader->width() > window->width() - 2);
        QTest::keyClick(window, Qt::Key_3);
        QTRY_VERIFY(sources->isVisible() && entries->isVisible());

        // While the search field has the keyboard, letters are text.
        const qint64 before = backend.article().value("id").toLongLong();
        QVERIFY(before != 0);
        QTest::keyClick(window, '/');
        auto *field = item(window->contentItem(), "searchField");
        QTRY_VERIFY(field->hasActiveFocus());
        const int index = backend.entryIndex();
        typeText(window, "jk orbit");
        QCOMPARE(backend.entryIndex(), index);
        QCOMPARE(field->property("text").toString(), QString("jk orbit"));
        field->setProperty("text", "orbit");
        QTest::keyClick(window, Qt::Key_Return);
        QCOMPARE(backend.searchText(), QString("orbit"));
        QTRY_VERIFY(!backend.loading());
        QCOMPARE(backend.entries()->rowCount(), 4);
        QVERIFY(!field->hasActiveFocus());
        // A result read, letting the search go opens the article read
        // before it again, though it has left Unread meanwhile.
        for (int i = 0; i < 4 && backend.article().value("id").toLongLong() == before; ++i) {
            QTest::keyClick(window, Qt::Key_J);
            QTest::qWait(50);
        }
        QTRY_VERIFY(backend.article().value("id").toLongLong() != before);
        QTest::keyClick(window, Qt::Key_Escape);
        QCOMPARE(backend.searchText(), QString());
        QTRY_VERIFY(!backend.loading() && !backend.listPending() && backend.entries()->rowCount() > 0);
        QCOMPARE(backend.article().value("id").toLongLong(), before);
        QVERIFY(backend.entryIndex() >= 0);

        // Mark all read acts at once and offers to take it back, which Z does.
        auto *toast = window->findChild<QObject *>("toast");
        const int unread = backend.sources()->at(0).unread;
        QTest::keyClick(window, Qt::Key_A);
        QTRY_VERIFY(backend.undoable());
        QTRY_VERIFY(toast->property("shown").toBool());
        QVERIFY(toast->property("actionText").toString().startsWith("Undo"));
        QTRY_VERIFY(backend.sources()->at(0).unread < unread);
        QTest::keyClick(window, Qt::Key_Z);
        QVERIFY(!backend.undoable());
        QTRY_COMPARE(backend.sources()->at(0).unread, unread);

        // A question asked is answered no by Escape, and by Return on Cancel.
        auto *confirm = window->findChild<QObject *>("confirm");
        QMetaObject::invokeMethod(window, "askUnsubscribe", Q_ARG(QVariant, 20), Q_ARG(QVariant, "Low Orbit"));
        QTRY_VERIFY(confirm->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!confirm->property("visible").toBool());
        QMetaObject::invokeMethod(window, "askUnsubscribe", Q_ARG(QVariant, 20), Q_ARG(QVariant, "Low Orbit"));
        QTRY_VERIFY(confirm->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Tab);
        QTRY_COMPARE(window->activeFocusItem()->objectName(), QString("cancelButton"));
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!confirm->property("visible").toBool());
        QTest::qWait(100);
        QVERIFY(server.requests.filter("DELETE").isEmpty());

        auto *subscribe = window->findChild<QObject *>("subscribeDialog");
        QTest::keyClick(window, Qt::Key_N);
        QTRY_VERIFY(subscribe->property("opened").toBool());
        typeText(window, "q");
        QVERIFY(subscribe->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!subscribe->property("visible").toBool());

        auto *help = window->findChild<QObject *>("help");
        QTest::keyClick(window, '?');
        QTRY_VERIFY(help->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        QVERIFY2(w.warnings.isEmpty(), qPrintable(w.warnings.join('\n')));
    }

    // A wheel's notch scrolls a few lines even though Wayland also reports it
    // as 15 px, which is all Qt would scroll; a touchpad's gesture goes
    // further than the fingers, and on after them.
    void windowKeepsThePlaceAndFindsTheWay() {
        FakeMiniflux server;
        server.seed();
        // A long article with links and two figures, newest of all.
        QString body;
        for (int i = 0; i < 80; ++i)
            body += QStringLiteral("<p>Paragraph %1 says something worth reading slowly, at length, and "
                                   "then a little more.</p>").arg(i);
        body.insert(body.indexOf("<p>Paragraph 3 "), QStringLiteral("<p><img src=\"%1/img/900.png\" alt=\"A chart\"></p>").arg(server.url()));
        body.insert(body.indexOf("<p>Paragraph 50 "), QStringLiteral("<p><img src=\"%1/img/901.png\" title=\"A map\"></p>").arg(server.url()));
        // A contents link, to a section further down.
        body += "<p><a href=\"#results\">Back to the results</a></p>";
        body.insert(body.indexOf("<p>Paragraph 62 "), "<h2 id=\"results\">Results</h2>");
        body += "<p>See <a href=\"https://margin.example/one\">the first essay</a> and "
                "<a href=\"https://elsewhere.example/two\">another</a>.</p>";
        QJsonObject long_ = server.entry(900, server.feeds[0], "A long one", QDateTime::currentDateTimeUtc().addSecs(60), true, false);
        long_.insert("content", body);
        server.entries.append(long_);
        for (const char *name : {"/img/900.png", "/img/901.png"}) {
            QImage picture(800, 500, QImage::Format_RGB32);
            picture.fill(Qt::darkCyan);
            QBuffer buffer;
            buffer.open(QIODevice::WriteOnly);
            picture.save(&buffer, "PNG");
            server.files.insert(name, buffer.data());
        }
        QTemporaryDir dir;
        Window w(dir, &server);
        QVERIFY(w.window);
        QTRY_VERIFY(w.backend->entries()->rowCount() == 10 && !w.backend->loading());
        auto *reader = item(w.window->contentItem(), "reader");
        auto *body_ = item(w.window->contentItem(), "articleBody");
        QQuickItem *flick = body_;
        while (flick && !flick->inherits("QQuickFlickable"))
            flick = flick->parentItem();
        QVERIFY(flick);

        w.backend->selectEntry(0);
        QTRY_COMPARE(w.backend->figures().size(), 2);
        QCOMPARE(w.backend->figures().at(0).toMap().value("caption").toString(), QString("A chart"));
        QCOMPARE(w.backend->figures().at(1).toMap().value("caption").toString(), QString("A map"));

        // The words at the top of the view, in the article's text.
        const auto topWords = [&] {
            const qreal y = flick->property("contentY").toReal() - body_->mapToItem(flick->property("contentItem").value<QQuickItem *>(), QPointF()).y();
            int pos = 0;
            QMetaObject::invokeMethod(body_, "positionAt", Q_RETURN_ARG(int, pos), Q_ARG(qreal, 1), Q_ARG(qreal, y + 4));
            QString words;
            QMetaObject::invokeMethod(body_, "getText", Q_RETURN_ARG(QString, words), Q_ARG(int, pos), Q_ARG(int, pos + 16));
            return words;
        };
        QTRY_VERIFY(flick->property("contentHeight").toReal() > 3000);
        flick->setProperty("contentY", 1800);
        QTest::qWait(200);
        const QString reading = topWords();
        QVERIFY2(reading.contains("Paragraph"), qPrintable(reading));

        // Narrower and wider: the same line stays at the top.
        w.window->resize(1000, 800);
        QTRY_COMPARE(topWords(), reading);
        w.window->resize(1280, 800);
        QTRY_COMPARE(topWords(), reading);
        // A larger reading size, the same.
        QTest::keyClick(w.window, Qt::Key_Equal, Qt::ControlModifier);
        QTRY_COMPARE(w.backend->readingScale(), 1.1);
        QTRY_COMPARE(topWords(), reading);
        // Another article starts at its top; coming back returns to the place.
        w.backend->selectEntry(1);
        QTRY_COMPARE(flick->property("contentY").toReal(), 0.0);
        w.backend->selectEntry(0);
        QTRY_COMPARE(topWords(), reading);
        QTest::keyClick(w.window, Qt::Key_0, Qt::ControlModifier);
        QTRY_COMPARE(w.backend->readingScale(), 1.0);
        // The menu's Text Size row steps it and stays open.
        auto *menu = w.window->findChild<QObject *>("optionsMenu");
        QTest::keyClick(w.window, Qt::Key_O);
        QTRY_VERIFY(menu->property("opened").toBool());
        auto *larger = w.window->findChild<QQuickItem *>("textLarger");
        QVERIFY(larger);
        QTest::mouseClick(w.window, Qt::LeftButton, {}, larger->mapToScene(QPointF(larger->width() / 2, larger->height() / 2)).toPoint());
        QTRY_COMPARE(w.backend->readingScale(), 1.1);
        QVERIFY(menu->property("visible").toBool());
        QTRY_COMPARE(topWords(), reading);
        QTest::keyClick(w.window, Qt::Key_Escape);
        QTRY_VERIFY(!menu->property("visible").toBool());
        w.backend->setReadingScale(1.0);

        // I shows a figure; J steps to the next, Esc puts it back.
        auto *figure = item(w.window->contentItem(), "figureView");
        flick->setProperty("contentY", 0);
        QTest::keyClick(w.window, Qt::Key_I);
        QTRY_VERIFY(reader->property("figureShown").toBool());
        QCOMPARE(figure->property("index").toInt(), 0);
        QTest::keyClick(w.window, Qt::Key_J);
        QCOMPARE(figure->property("index").toInt(), 1);
        QCOMPARE(item(w.window->contentItem(), "figureCaption")->property("text").toString(), QString("A map"));
        // While it shows, J doesn't move the list.
        QCOMPARE(w.backend->entryIndex(), 0);
        QTest::keyClick(w.window, Qt::Key_Escape);
        QTRY_VERIFY(!reader->property("figureShown").toBool());

        // Ctrl+F finds words from the view down, steps with Enter and
        // Shift+Enter, and Esc goes back to where the reading was.
        auto *finder = item(w.window->contentItem(), "findBar");
        flick->setProperty("contentY", 0);
        QTest::keyClick(w.window, Qt::Key_F, Qt::ControlModifier);
        QTRY_VERIFY(finder->property("shown").toBool());
        // Typed, not taken as shortcuts: the A in it marks nothing read.
        typeText(w.window, "paragraph 6");
        QCOMPARE(finder->property("matches").toList().size(), 11);
        QCOMPARE(body_->property("selectedText").toString(), QString("Paragraph 6"));
        QVERIFY(!w.backend->undoable());
        QTest::keyClick(w.window, Qt::Key_Return);
        QCOMPARE(finder->property("match").toInt(), 1);
        QTRY_VERIFY(topWords().contains("Paragraph 5"));
        QTest::keyClick(w.window, Qt::Key_Return, Qt::ShiftModifier);
        QCOMPARE(finder->property("match").toInt(), 0);
        QTest::keyClick(w.window, Qt::Key_Return, Qt::ShiftModifier);
        QCOMPARE(finder->property("match").toInt(), 10);
        QTRY_VERIFY(flick->property("contentY").toReal() > 2000);
        // A letter more that matches nothing: Esc still goes back.
        typeText(w.window, "x");
        QCOMPARE(finder->property("matches").toList().size(), 0);
        QTest::keyClick(w.window, Qt::Key_Escape);
        QTRY_VERIFY(!finder->property("shown").toBool());
        QTRY_COMPARE(flick->property("contentY").toReal(), 0.0);
        QCOMPARE(body_->property("selectedText").toString(), QString());
        // Ctrl+Enter stays at the match, and the keys are Paper's again.
        QTest::keyClick(w.window, Qt::Key_F, Qt::ControlModifier);
        QTRY_VERIFY(finder->property("shown").toBool());
        typeText(w.window, "paragraph 6");
        QTest::keyClick(w.window, Qt::Key_Return, Qt::ShiftModifier);
        QTRY_VERIFY(flick->property("contentY").toReal() > 2000);
        QTest::keyClick(w.window, Qt::Key_Return, Qt::ControlModifier);
        QTRY_VERIFY(!finder->property("shown").toBool());
        QTest::qWait(250);
        QVERIFY(flick->property("contentY").toReal() > 2000);
        // Ctrl+Shift+Enter stays with the match's whole paragraph selected.
        QTest::keyClick(w.window, Qt::Key_F, Qt::ControlModifier);
        QTRY_VERIFY(finder->property("shown").toBool());
        typeText(w.window, "paragraph 6");
        QTest::keyClick(w.window, Qt::Key_Return, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_VERIFY(!finder->property("shown").toBool());
        const QString paragraph = body_->property("selectedText").toString();
        QVERIFY2(paragraph.startsWith("Paragraph 6") && paragraph.size() > 40, qPrintable(paragraph));
        QVERIFY(!paragraph.contains("Paragraph 7") && !paragraph.contains(QChar::ParagraphSeparator));
        QMetaObject::invokeMethod(body_, "deselect");
        QTest::keyClick(w.window, Qt::Key_I);
        QTRY_VERIFY(reader->property("figureShown").toBool());
        QTest::keyClick(w.window, Qt::Key_Escape);
        QTRY_VERIFY(!reader->property("figureShown").toBool());

        // G L lists the links; Return opens one in the reader.
        auto *picker = w.window->findChild<QObject *>("picker");
        QTest::keyClick(w.window, Qt::Key_G);
        QTest::keyClick(w.window, Qt::Key_L);
        QTRY_VERIFY(picker->property("opened").toBool());
        QCOMPARE(picker->property("items").toList().size(), 3);
        typeText(w.window, "another");
        QCOMPARE(picker->property("matches").toList().size(), 1);
        QTest::keyClick(w.window, Qt::Key_Return);
        QTRY_VERIFY(!picker->property("visible").toBool());
        QCOMPARE(reader->property("page").toString(), QString("https://elsewhere.example/two"));
        QTest::keyClick(w.window, Qt::Key_Escape);
        QTRY_COMPARE(reader->property("page").toString(), QString());

        // A heading in G L goes to its section; Alt+Left comes back to the
        // line left, then the contents link at the top does the same.
        const auto nearTop = [&](const QString &words) {
            const qreal y = flick->property("contentY").toReal() - body_->mapToItem(flick->property("contentItem").value<QQuickItem *>(), QPointF()).y();
            int pos = 0;
            QMetaObject::invokeMethod(body_, "positionAt", Q_RETURN_ARG(int, pos), Q_ARG(qreal, 1), Q_ARG(qreal, y + 4));
            QString text;
            QMetaObject::invokeMethod(body_, "getText", Q_RETURN_ARG(QString, text), Q_ARG(int, pos), Q_ARG(int, pos + 140));
            return text.contains(words);
        };
        flick->setProperty("contentY", 0);
        QTest::qWait(50);
        QTest::keyClick(w.window, Qt::Key_G);
        QTest::keyClick(w.window, Qt::Key_L);
        QTRY_VERIFY(picker->property("opened").toBool());
        typeText(w.window, "results");
        QCOMPARE(picker->property("matches").toList().size(), 1);
        QTest::keyClick(w.window, Qt::Key_Return);
        QTRY_VERIFY(!picker->property("visible").toBool());
        QTRY_VERIFY(nearTop("Results"));
        QTest::keyClick(w.window, Qt::Key_Left, Qt::AltModifier);
        QTRY_VERIFY(flick->property("contentY").toReal() < 5);
        QVERIFY(QMetaObject::invokeMethod(body_, "linkActivated", Q_ARG(QString, "section:0")));
        QTRY_VERIFY(nearTop("Results"));
        QTest::keyClick(w.window, Qt::Key_Left, Qt::AltModifier);
        QTRY_VERIFY(flick->property("contentY").toReal() < 5);
        QCOMPARE(w.backend->article().value("id").toLongLong(), qint64(900));

        // G G goes to a source by part of its name.
        QTest::keyClick(w.window, Qt::Key_G);
        QTest::keyClick(w.window, Qt::Key_G);
        QTRY_VERIFY(picker->property("opened").toBool());
        typeText(w.window, "orb");
        QTest::keyClick(w.window, Qt::Key_Return);
        QTRY_COMPARE(w.backend->listTitle(), QString("Low Orbit"));

        // Untyped, it lists the latest 60 articles kept; typed, all of them.
        for (int i = 0; i < 70; ++i)
            w.backend->m_kept.append(QJsonObject{{"entry", QJsonObject{
                {"id", 5000 + i}, {"feed_id", 10},
                {"title", i == 69 ? QStringLiteral("An almanac from long ago") : QStringLiteral("Kept %1").arg(i)},
                {"feed", QJsonObject{{"title", "The Margin"}}}}}});
        const auto shown = [&] { return picker->property("matches").toList(); };
        const auto lists = [&](qint64 id) {
            const QVariantList items = shown();
            return std::any_of(items.cbegin(), items.cend(), [id](const QVariant &item) {
                return item.toMap().value("value").toMap().value("id").toLongLong() == id;
            });
        };
        QTRY_VERIFY(!picker->property("visible").toBool());
        QMetaObject::invokeMethod(w.window, "jumpToSource");
        QTRY_VERIFY(picker->property("opened").toBool());
        QVERIFY(!lists(5069));
        typeText(w.window, "almanac");
        QTRY_VERIFY(lists(5069));
        QTest::keyClick(w.window, Qt::Key_Escape);
        QTRY_VERIFY(!picker->property("visible").toBool());
        w.backend->m_kept.resize(w.backend->m_kept.size() - 70);

        // A folded category hides its feeds, but not the one being read.
        w.backend->setFolded(2, true);
        auto *list = item(w.window->contentItem(), "sourceList");
        QTRY_VERIFY(list);
        w.backend->setFolded(11, true);
        w.backend->selectSource(0);
        QTRY_VERIFY(!w.backend->listPending());
        // Down from Inbox: Starred, Today, then the categories, past
        // their folded feeds.
        auto *sources = item(w.window->contentItem(), "sources");
        QMetaObject::invokeMethod(sources, "step", Q_ARG(QVariant, 3));
        QTRY_COMPARE(w.backend->sourceIndex(), w.backend->sources()->find(Source::Category, 11));
        QMetaObject::invokeMethod(sources, "step", Q_ARG(QVariant, 1));
        QTRY_COMPARE(w.backend->sourceIndex(), w.backend->sources()->find(Source::Category, 3));
        QVERIFY2(w.warnings.isEmpty(), qPrintable(w.warnings.join('\n')));
    }

    void windowScrollsANotchAtATime() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        Window w(dir, &server);
        QVERIFY(w.window);
        QTRY_VERIFY(w.backend->entries()->rowCount() == 9 && !w.backend->loading());
        w.window->resize(1280, 460);
        auto *list = item(w.window->contentItem(), "entryList");
        QTRY_VERIFY(list->property("contentHeight").toReal() > list->height() + 300);
        const QPointF centre = list->mapToScene(QPointF(list->width() / 2, list->height() / 2));
        // Each event 16 ms after the last by the compositor's clock.
        ulong clock = 1000;
        auto wheel = [&](QPoint pixels, QPoint angle, Qt::ScrollPhase phase) {
            QWheelEvent event(centre, w.window->mapToGlobal(centre), pixels, angle, Qt::NoButton, Qt::NoModifier,
                              phase, false);
            event.setTimestamp(clock += 16);
            QGuiApplication::sendEvent(w.window, &event);
        };

        wheel({0, -15}, {0, -120}, Qt::NoScrollPhase);
        QTRY_VERIFY(list->property("contentY").toReal() >= 60);
        QTest::qWait(250);
        const qreal notch = list->property("contentY").toReal();
        // Two more notches straight after each other go twice as far again.
        wheel({0, -15}, {0, -120}, Qt::NoScrollPhase);
        wheel({0, -15}, {0, -120}, Qt::NoScrollPhase);
        QTRY_COMPARE(list->property("contentY").toReal(), notch * 3);

        // A touchpad, as Wayland reports it: phased, with the angle twelve
        // times the pixels. Five moves of 6 px go twelve times as far, as
        // Chromium takes them, and none of them counts as a notch.
        const qreal before = list->property("contentY").toReal();
        // They come in one burst, as a busy window reads them: the fingers'
        // speed is still told from their times.
        wheel({0, 0}, {0, 0}, Qt::ScrollBegin);
        for (int i = 0; i < 5; ++i)
            wheel({0, -6}, {0, -72}, Qt::ScrollUpdate);
        QTRY_COMPARE(list->property("contentY").toReal(), before + 360);
        // Lifted while still moving, the page carries on, and comes to rest;
        // the same end again does not stop it.
        wheel({0, 0}, {0, 0}, Qt::ScrollEnd);
        wheel({0, 0}, {0, 0}, Qt::ScrollEnd);
        // A sideways tick as the fingers lift comes as a gesture of its own.
        wheel({0, 0}, {0, 0}, Qt::ScrollBegin);
        wheel({1, 0}, {12, 0}, Qt::ScrollUpdate);
        wheel({0, 0}, {0, 0}, Qt::ScrollEnd);
        QTRY_VERIFY(list->property("contentY").toReal() > before + 360 + 20);
        qreal last = -1;
        QTRY_VERIFY_WITH_TIMEOUT([&] {
            const qreal now = list->property("contentY").toReal();
            const bool still = qFuzzyCompare(now, last);
            last = now;
            return still;
        }(), 3000);

        // Fingers that rest before lifting meant to stop there.
        const qreal rested = list->property("contentY").toReal();
        wheel({0, 0}, {0, 0}, Qt::ScrollBegin);
        for (int i = 0; i < 5; ++i)
            wheel({0, 6}, {0, 72}, Qt::ScrollUpdate);
        QTRY_COMPARE(list->property("contentY").toReal(), rested - 360);
        clock += 300;
        wheel({0, 0}, {0, 0}, Qt::ScrollEnd);
        QTest::qWait(150);
        QCOMPARE(list->property("contentY").toReal(), rested - 360);

        QVERIFY2(w.warnings.isEmpty(), qPrintable(w.warnings.join('\n')));
    }

    // V shows the article's original in the reader, in place of the article;
    // Esc, V again, or another article goes back to reading.
    // Fingers pulling the article list down past its top stretch it; let go
    // far enough, and Paper refreshes, the list held open on a turning ring
    // until it has. A short pull, or a fling into the top, does nothing.
    // The menu's Offline row clears from the keyboard too, and once only
    // the article open is left, there is nothing more to clear.
    void windowClearsOfflineCopiesFromTheKeyboard() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        Window w(dir, &server);
        QVERIFY(w.window);
        Backend *backend = w.backend.get();
        QTRY_VERIFY(backend->entries()->rowCount() == 9 && !backend->loading());
        backend->selectEntry(0);
        backend->selectEntry(1);
        QTRY_COMPARE(backend->storage().value("articles").toInt(), 2);
        auto *menu = w.window->findChild<QObject *>("optionsMenu");
        QTest::keyClick(w.window, Qt::Key_O);
        QTRY_VERIFY(menu->property("opened").toBool());
        auto *row = item(w.window->contentItem(), "storageRow");
        if (!row)
            row = menu->findChild<QQuickItem *>("storageRow");
        QVERIFY(row);
        // Text Size on the way, stepped from the keyboard.
        auto *sizeRow = menu->findChild<QQuickItem *>("textSizeRow");
        QVERIFY(sizeRow);
        for (int i = 0; i < 30 && !sizeRow->hasActiveFocus(); ++i)
            QTest::keyClick(w.window, Qt::Key_Down);
        QVERIFY(sizeRow->hasActiveFocus());
        QTest::keyClick(w.window, Qt::Key_Right);
        QTRY_COMPARE(backend->readingScale(), 1.1);
        backend->setReadingScale(1.0);
        for (int i = 0; i < 30 && !row->hasActiveFocus(); ++i)
            QTest::keyClick(w.window, Qt::Key_Down);
        QVERIFY(row->hasActiveFocus());
        QVERIFY(backend->storage().value("clearable").toBool());
        QTest::keyClick(w.window, Qt::Key_Return);
        QTRY_COMPARE(backend->storage().value("articles").toInt(), 1);
        QVERIFY(!backend->storage().value("clearable").toBool() || backend->m_pictureBytes > 0);
        QVERIFY(menu->property("visible").toBool());
        QVERIFY2(w.warnings.isEmpty(), qPrintable(w.warnings.join('\n')));
    }

    // Unread and All, at the head of the list: a click or U, and no choice
    // to make in Starred.
    void windowShowsUnreadOrAll() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        Window w(dir, &server);
        QVERIFY(w.window);
        Backend *backend = w.backend.get();
        QTRY_VERIFY(backend->entries()->rowCount() == 9 && !backend->loading());
        backend->selectSource(backend->sources()->find(Source::Feed, 10));
        QTRY_VERIFY(!backend->listPending() && !backend->loading() && backend->entries()->rowCount() == 3);
        auto *filter = item(w.window->contentItem(), "readFilter");
        auto *all = item(w.window->contentItem(), "showAll");
        QVERIFY(filter && all);
        QTRY_VERIFY(filter->isVisible());
        QTest::mouseClick(w.window, Qt::LeftButton, {}, all->mapToScene(QPointF(all->width() / 2, all->height() / 2)).toPoint());
        QTRY_VERIFY(backend->showAll() && !backend->loading() && backend->entries()->rowCount() == 4);
        QTest::keyClick(w.window, Qt::Key_U);
        QTRY_VERIFY(!backend->showAll() && !backend->loading() && backend->entries()->rowCount() == 3);
        QTest::keyClick(w.window, Qt::Key_U);
        QTRY_VERIFY(backend->showAll() && !backend->loading() && backend->entries()->rowCount() == 4);
        auto *unread = item(w.window->contentItem(), "showUnread");
        QTest::mouseClick(w.window, Qt::LeftButton, {}, unread->mapToScene(QPointF(unread->width() / 2, unread->height() / 2)).toPoint());
        QTRY_VERIFY(!backend->showAll() && !backend->loading() && backend->entries()->rowCount() == 3);
        // G I goes to Inbox, as G U did.
        QTest::keyClick(w.window, Qt::Key_G);
        QTest::keyClick(w.window, Qt::Key_I);
        QTRY_COMPARE(backend->sourceIndex(), 0);
        backend->selectSource(backend->sources()->find(Source::Starred, 0));
        QTRY_VERIFY(!backend->listPending() && !filter->isVisible());
        QTest::keyClick(w.window, Qt::Key_U);
        QVERIFY(!backend->showAll());
        QVERIFY2(w.warnings.isEmpty(), qPrintable(w.warnings.join('\n')));
    }

    // Another list chosen, the rows of the one left go at once, before the
    // new one's arrive; the same list asked for again keeps its rows.
    void windowClearsTheListForAnother() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        Window w(dir, &server);
        QVERIFY(w.window);
        Backend *backend = w.backend.get();
        QTRY_VERIFY(backend->entries()->rowCount() == 9 && !backend->loading());
        auto *rows = item(w.window->contentItem(), "entryList");
        backend->selectSource(backend->sources()->find(Source::Starred, 0));
        QTRY_VERIFY(!backend->listPending() && !backend->loading() && backend->entries()->rowCount() > 0);
        QVERIFY(rows->isVisible());

        // Starred to Inbox: gone at once, back with Inbox's own.
        server.delayMs = 500;
        QTest::keyClick(w.window, Qt::Key_G);
        QTest::keyClick(w.window, Qt::Key_I);
        QVERIFY(backend->listPending());
        QVERIFY(!rows->isVisible());
        QCOMPARE(item(w.window->contentItem(), "listTitle")->property("text").toString(), QString("Inbox"));
        QVERIFY(item(w.window->contentItem(), "switchingLoading")->isVisible());
        // Nothing of Starred's to step to, open or read on to meanwhile.
        w.window->setProperty("focusPane", 1);
        QTest::keyClick(w.window, Qt::Key_Down);
        QTest::keyClick(w.window, Qt::Key_Return);
        QTest::keyClick(w.window, Qt::Key_Space);
        QCOMPARE(backend->entryIndex(), -1);
        QVERIFY(backend->listPending());
        QTRY_VERIFY(!backend->listPending());
        QVERIFY(rows->isVisible());
        QCOMPARE(backend->entries()->rowCount(), 9);

        // A row pressed before Starred is chosen and let go after opens
        // nothing: it is Inbox's, out of sight.
        const QPoint row = rows->mapToScene(QPointF(rows->width() / 2, 40)).toPoint();
        QTest::mousePress(w.window, Qt::LeftButton, {}, row);
        QTest::keyClick(w.window, Qt::Key_G);
        QTest::keyClick(w.window, Qt::Key_S);
        QVERIFY(backend->listPending() && !rows->isVisible());
        QTest::mouseRelease(w.window, Qt::LeftButton, {}, row);
        QCOMPARE(backend->entryIndex(), -1);
        QTRY_VERIFY(!backend->listPending());
        QTest::keyClick(w.window, Qt::Key_G);
        QTest::keyClick(w.window, Qt::Key_I);
        QTRY_VERIFY(!backend->listPending() && backend->entries()->rowCount() == 9);

        // Unread or All is the same list: its rows stay until the others come.
        backend->setShowAll(true);
        QVERIFY(backend->listPending());
        QTest::qWait(100);
        QVERIFY(rows->isVisible() && backend->entries()->rowCount() == 9);
        QTRY_VERIFY(!backend->listPending() && !backend->loading());
        QVERIFY(rows->isVisible());
        server.delayMs = 0;

        // A list that can't come in leaves the last one's rows, shown again.
        const int shown = backend->entries()->rowCount();
        server.signIn = true;
        backend->selectSource(backend->sources()->find(Source::Feed, 10));
        QVERIFY(!rows->isVisible());
        QTRY_VERIFY(!backend->listPending());
        QVERIFY(rows->isVisible());
        QCOMPARE(backend->entries()->rowCount(), shown);
        QCOMPARE(backend->listTitle(), QString("Inbox"));
        QVERIFY2(w.warnings.isEmpty(), qPrintable(w.warnings.join('\n')));
    }

    // A right click on a headline opens its menu, which acts on that row
    // and leaves the article open as it was.
    void windowActsOnARowFromItsMenu() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        Window w(dir, &server);
        QVERIFY(w.window);
        Backend *backend = w.backend.get();
        QTRY_VERIFY(backend->entries()->rowCount() == 9 && !backend->loading());
        backend->selectEntry(0);
        const qint64 open = backend->article().value("id").toLongLong();
        auto *list = item(w.window->contentItem(), "entryList");
        QVERIFY(list);
        const auto rowItem = [&](int index) {
            QQuickItem *found = nullptr;
            QMetaObject::invokeMethod(list, "itemAtIndex", Q_RETURN_ARG(QQuickItem *, found), Q_ARG(int, index));
            return found;
        };
        QQuickItem *second = nullptr;
        QTRY_VERIFY((second = rowItem(2)));
        const bool starred = backend->entries()->at(2).starred;
        const QPoint at = second->mapToScene(QPointF(second->width() / 2, second->height() / 2)).toPoint();
        QTest::mouseClick(w.window, Qt::RightButton, {}, at);
        auto *menu = w.window->findChild<QObject *>("articleMenu");
        QTRY_VERIFY(menu->property("opened").toBool());
        QCOMPARE(menu->property("row").toInt(), 2);
        auto *star = menu->findChild<QObject *>("rowStarItem");
        QVERIFY(star);
        QCOMPARE(star->property("hint").toString(), QString());
        QMetaObject::invokeMethod(star, "triggered");
        QTRY_COMPARE(backend->entries()->at(2).starred, !starred);
        QCOMPARE(backend->article().value("id").toLongLong(), open);
        QTRY_COMPARE(server.find(backend->entries()->at(2).id)->value("starred").toBool(), !starred);
        QMetaObject::invokeMethod(menu, "close");
        QTRY_VERIFY(!menu->property("visible").toBool());
        // The open article's own menu teaches its keys.
        QTest::mouseClick(w.window, Qt::RightButton, {},
                          rowItem(0)->mapToScene(QPointF(40, 20)).toPoint());
        QTRY_VERIFY(menu->property("opened").toBool());
        QCOMPARE(menu->findChild<QObject *>("rowStarItem")->property("hint").toString(), QString("S"));
        // Rows coming in under it would move its row onto another article:
        // it closes instead.
        server.entries.prepend(server.entry(901, server.feeds[0], "Pushed in", QDateTime::currentDateTimeUtc(), true, false));
        backend->reload();
        QTRY_VERIFY(!menu->property("visible").toBool());
        QVERIFY2(w.warnings.isEmpty(), qPrintable(w.warnings.join('\n')));
    }

    // Space past the last unread says which end it is: newer articles a
    // sync held back, which the next Space loads and opens; or the end.
    void windowSaysWhichEndSpaceReached() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        Window w(dir, &server);
        QVERIFY(w.window);
        Backend *backend = w.backend.get();
        QTRY_VERIFY(backend->entries()->rowCount() == 9 && !backend->loading());
        auto *toastText = item(w.window->contentItem(), "toastText");
        const auto spaceUntil = [&](const QString &words) {
            for (int i = 0; i < 30 && !toastText->property("text").toString().startsWith(words); ++i) {
                QTest::keyClick(w.window, Qt::Key_Space);
                QTest::qWait(30);
            }
            return toastText->property("text").toString();
        };
        backend->selectEntry(backend->entries()->rowCount() - 1);
        QTRY_VERIFY(!backend->loading());
        QCOMPARE(spaceUntil("No more"), QString("No more unread articles here."));

        // A sync while the article is open: the counts move, the list waits.
        server.entries.prepend(server.entry(900, server.feeds[0], "Fresh off the press",
                                            QDateTime::currentDateTimeUtc(), true, false));
        backend->m_lastLoad = QDateTime::currentDateTimeUtc().addSecs(-16 * 60);
        QVERIFY(QMetaObject::invokeMethod(backend->findChild<QTimer *>("syncTimer"), "timeout"));
        QTRY_VERIFY(backend->listStale());
        QCOMPARE(backend->entries()->find(900), -1);
        QCOMPARE(spaceUntil("Synced"), QString("Synced · Space shows what's new"));
        QTest::keyClick(w.window, Qt::Key_Space);
        QTRY_COMPARE(backend->article().value("id").toLongLong(), qint64(900));
        QVERIFY(!backend->listStale());

        // Offline, the end is the end of what was downloaded.
        backend->selectEntry(backend->entries()->rowCount() - 1);
        server.down = true;
        backend->refresh();
        QTRY_VERIFY(backend->offline());
        QCOMPARE(spaceUntil("End of"), QString("End of downloaded articles."));
        QVERIFY2(w.warnings.isEmpty(), qPrintable(w.warnings.join('\n')));
    }

    void windowPullsToRefresh() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        Window w(dir, &server);
        QVERIFY(w.window);
        QTRY_VERIFY(w.backend->entries()->rowCount() == 9 && !w.backend->loading());
        auto *list = item(w.window->contentItem(), "entryList");
        auto *scroll = item(w.window->contentItem(), "entryScroll");
        auto *ring = item(w.window->contentItem(), "syncRing");
        const QPointF centre = list->mapToScene(QPointF(list->width() / 2, list->height() / 2));
        ulong clock = 1000;
        auto wheel = [&](int pixels, Qt::ScrollPhase phase) {
            QWheelEvent event(centre, w.window->mapToGlobal(centre), {0, pixels}, {0, pixels * 12}, Qt::NoButton,
                              Qt::NoModifier, phase, false);
            event.setTimestamp(clock += 16);
            QGuiApplication::sendEvent(w.window, &event);
        };
        const qreal threshold = scroll->property("pullThreshold").toReal();
        auto refreshes = [&] { return server.requests.filter("/refresh").size(); };

        // A short pull goes back and asks nothing.
        wheel(0, Qt::ScrollBegin);
        wheel(4, Qt::ScrollUpdate);
        QTRY_VERIFY(scroll->property("pull").toReal() > 0);
        QVERIFY(scroll->property("pull").toReal() < threshold);
        QVERIFY(ring->isVisible());
        wheel(0, Qt::ScrollEnd);
        QTRY_COMPARE(scroll->property("pull").toReal(), 0.0);
        QCOMPARE(refreshes(), 0);
        QCOMPARE(list->property("contentY").toReal(), list->property("originY").toReal());

        // Far enough: the ring is whole, and letting go refreshes.
        server.delayMs = 400;
        wheel(0, Qt::ScrollBegin);
        for (int i = 0; i < 12; ++i)
            wheel(6, Qt::ScrollUpdate);
        QTRY_VERIFY(scroll->property("pull").toReal() >= threshold);
        QVERIFY(ring->property("armed").toBool());
        wheel(0, Qt::ScrollEnd);
        QTRY_VERIFY(refreshes() > 0);
        QVERIFY(ring->property("spinning").toBool());
        QTest::qWait(300);
        QVERIFY(scroll->property("pull").toReal() > 0);
        QVERIFY(ring->isVisible());
        QTRY_VERIFY_WITH_TIMEOUT(!w.backend->refreshing() && !w.backend->loading(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(scroll->property("pull").toReal(), 0.0, 3000);
        QVERIFY(!ring->isVisible());
        server.delayMs = 0;

        // R shows the same ring while it syncs.
        const int before = refreshes();
        server.delayMs = 300;
        QTest::keyClick(w.window, Qt::Key_R);
        QTRY_VERIFY(scroll->property("pull").toReal() > 0);
        QVERIFY(ring->property("spinning").toBool());
        QTRY_VERIFY_WITH_TIMEOUT(refreshes() > before && !w.backend->refreshing(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(scroll->property("pull").toReal(), 0.0, 3000);
        server.delayMs = 0;

        // Scrolled down, fingers moving up the page never pull.
        w.window->resize(1280, 460);
        QTRY_VERIFY(list->property("contentHeight").toReal() > list->height() + 300);
        wheel(0, Qt::ScrollBegin);
        for (int i = 0; i < 5; ++i)
            wheel(-6, Qt::ScrollUpdate);
        wheel(0, Qt::ScrollEnd);
        QTRY_VERIFY(list->property("contentY").toReal() > 100);
        QCOMPARE(scroll->property("pull").toReal(), 0.0);

        QVERIFY2(w.warnings.isEmpty(), qPrintable(w.warnings.join('\n')));
    }

    // In the single reading column, the way back waits with the other
    // actions for the pointer in the margin: nothing shows at rest.
    void windowHidesTheWayBackUntilThePointerComes() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        Window w(dir, &server);
        QVERIFY(w.window);
        QTRY_VERIFY(w.backend->entries()->rowCount() == 9 && !w.backend->loading());
        w.backend->selectEntry(0);
        QTest::keyClick(w.window, Qt::Key_1);
        auto *back = item(w.window->contentItem(), "backButton");
        QVERIFY(back);
        QTRY_VERIFY(back->isVisible());
        // Once the panes have finished closing.
        QTest::qWait(800);
        QTest::mouseMove(w.window, QPoint(w.window->width() / 2, w.window->height() - 20));
        QTRY_COMPARE(back->opacity(), 0.0);
        const QPoint over = back->mapToScene(QPointF(back->width() / 2, back->height() / 2)).toPoint();
        for (int x = w.window->width() / 2; x > over.x(); x -= 40) {
            QTest::mouseMove(w.window, QPoint(x, over.y()));
            QTest::qWait(20);
        }
        QTest::mouseMove(w.window, over);
        QTest::qWait(50);
        QTest::mouseMove(w.window, over + QPoint(1, 1));
        QTRY_COMPARE(back->opacity(), 1.0);
        QVERIFY2(w.warnings.isEmpty(), qPrintable(w.warnings.join('\n')));
    }

    void windowShowsTheOriginalInTheReader() {
        FakeMiniflux server;
        server.seed();
        // The Margin links elsewhere: to another host than its site's.
        for (QJsonObject &entry : server.entries)
            if (entry.value("feed_id").toInteger() == 10)
                entry.insert("url", QString(server.url()).replace("127.0.0.1", "localhost") + "/page/"
                                        + QString::number(entry.value("id").toInteger()));
        QTemporaryDir dir;
        Window w(dir, &server);
        QVERIFY(w.window);
        Backend &backend = *w.backend;
        QTRY_VERIFY(backend.entries()->rowCount() == 9 && !backend.loading());
        QQuickWindow *window = w.window;
        auto *reader = item(window->contentItem(), "reader");
        auto *column = item(window->contentItem(), "articleColumn");

        QTest::keyClick(window, Qt::Key_J);
        const QString original = backend.article().value("url").toString();
        QTest::keyClick(window, Qt::Key_V);
        QVERIFY(reader->property("browsing").toBool());
        QObject *view = nullptr;
        QTRY_VERIFY((view = item(window->contentItem(), "webView")));
        QCOMPARE(view->property("url").toUrl(), QUrl(original));
        QTRY_COMPARE(view->property("title").toString(), "Original " + QString::number(backend.article().value("id").toLongLong()));
        QTRY_VERIFY(!column->isVisible());

        // N offers the page's site, never its path, and asks the server
        // nothing until Return.
        server.requests.clear();
        auto *subscribe = window->findChild<QObject *>("subscribeDialog");
        QTest::keyClick(window, Qt::Key_N);
        QTRY_VERIFY(subscribe->property("opened").toBool());
        QCOMPARE(item(window->contentItem(), "subscribeField")->property("text").toString(),
                 QUrl(original).adjusted(QUrl::RemovePath | QUrl::RemoveQuery | QUrl::RemoveFragment).toString());
        QTest::qWait(200);
        QVERIFY(server.requests.filter("discover").isEmpty());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!subscribe->property("visible").toBool());
        QVERIFY(reader->property("browsing").toBool());

        // A page with the keyboard still lets the pane keys through, and
        // Esc closes it and gives the keyboard back.
        QMetaObject::invokeMethod(view, "forceActiveFocus");
        QTRY_VERIFY(reader->property("webFocused").toBool());
        QTest::keyClick(window, Qt::Key_1);
        QCOMPARE(window->property("panes").toInt(), 1);
        QTest::keyClick(window, Qt::Key_3);
        QCOMPARE(window->property("panes").toInt(), 3);
        QTest::keyClick(window, Qt::Key_Escape);
        QVERIFY(!reader->property("browsing").toBool());
        QVERIFY(!reader->property("webFocused").toBool());
        QTRY_VERIFY(column->isVisible());

        QTest::keyClick(window, Qt::Key_V);
        QVERIFY(reader->property("browsing").toBool());
        QTest::keyClick(window, Qt::Key_V);
        QVERIFY(!reader->property("browsing").toBool());

        QTest::keyClick(window, Qt::Key_V);
        QTest::keyClick(window, Qt::Key_J);
        QCOMPARE(backend.entryIndex(), 1);
        QVERIFY(!reader->property("browsing").toBool());

        // A link opened from the article shows here; Esc blanks it, and V on
        // the next article shows that article's original, not the link.
        QTest::keyClick(window, Qt::Key_V);
        const QUrl link(server.url() + "/page/999");
        reader->setProperty("page", link.toString());
        QTRY_COMPARE(view->property("url").toUrl(), link);
        // A link followed there, even one meant for a new window: Alt+Left
        // and Alt+Right move between the two, C copies the one shown, and back from the first goes to the
        // article. Pages from before (the original, and the last article's)
        // are not in its history.
        const QUrl followed(server.url() + "/page/998");
        QTRY_COMPARE(view->property("title").toString(), QString("Original 999"));
        auto *viewItem = qobject_cast<QQuickItem *>(view);
        QTest::mouseClick(window, Qt::LeftButton, {}, viewItem->mapToScene(QPointF(viewItem->width() / 2, viewItem->height() / 2)).toPoint());
        QTRY_COMPARE(view->property("url").toUrl(), followed);
        QTRY_VERIFY(view->property("canGoBack").toBool());
        QTest::keyClick(window, Qt::Key_C);
        QCOMPARE(QGuiApplication::clipboard()->text(), followed.toString());
        QTest::keyClick(window, Qt::Key_Left, Qt::AltModifier);
        QTRY_COMPARE(view->property("url").toUrl(), link);
        QTest::keyClick(window, Qt::Key_Right, Qt::AltModifier);
        QTRY_COMPARE(view->property("url").toUrl(), followed);
        QTest::keyClick(window, Qt::Key_Left, Qt::AltModifier);
        QTRY_COMPARE(view->property("url").toUrl(), link);
        QTest::keyClick(window, Qt::Key_Left, Qt::AltModifier);
        QTRY_VERIFY(!reader->property("browsing").toBool());
        QTRY_COMPARE(view->property("url").toUrl(), QUrl("about:blank"));
        // Out of the page, C copies the article's link again.
        QTest::keyClick(window, Qt::Key_C);
        QCOMPARE(QGuiApplication::clipboard()->text(), backend.article().value("url").toString());
        QTest::keyClick(window, Qt::Key_J);
        QTest::keyClick(window, Qt::Key_V);
        QTRY_COMPARE(view->property("url").toUrl(), QUrl(backend.article().value("url").toString()));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!reader->property("browsing").toBool());

        // Open Links: a link post opens its page, Esc comes back to the
        // post, and another feed's article is read as one.
        backend.setOpensLinks(10, true);
        int margin = -1, orbit = -1;
        for (int row = 0; row < backend.entries()->rowCount(); ++row) {
            const qint64 feed = backend.entries()->at(row).feedId;
            if (feed == 10 && margin < 0 && row != backend.entryIndex())
                margin = row;
            if (feed == 20 && orbit < 0 && row != backend.entryIndex())
                orbit = row;
        }
        backend.selectEntry(margin);
        QTRY_VERIFY(reader->property("browsing").toBool());
        QCOMPARE(reader->property("page").toString(), backend.article().value("url").toString());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!reader->property("browsing").toBool());
        QCOMPARE(backend.entryIndex(), margin);
        backend.selectEntry(orbit);
        QTest::qWait(100);
        QVERIFY(!reader->property("browsing").toBool());

        QVERIFY2(w.warnings.isEmpty(), qPrintable(w.warnings.join('\n')));
    }

    // Two fingers swiped toward the page's edge hold it: it follows them,
    // goes on out when they lift moving, and comes back when they lift
    // short of halfway. Anywhere else, a sideways swipe closes or opens a
    // pane. Any other scroll is the page's.
    void windowSwipesAPageAway() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        Window w(dir, &server);
        QVERIFY(w.window);
        Backend &backend = *w.backend;
        QTRY_VERIFY(backend.entries()->rowCount() == 9 && !backend.loading());
        QQuickWindow *window = w.window;
        auto *reader = item(window->contentItem(), "reader");
        auto *sheet = item(window->contentItem(), "webSheet");
        const QPointF over = sheet->parentItem()->mapToScene(QPointF(sheet->width() / 2, sheet->height() / 2));

        // A swipe dragging the content right by `dx` each step, over `at`;
        // it pauses, then the fingers lift. The desktop's scroll direction
        // (`inverted`) makes no difference: the content's way is the swipe's.
        int clock = 0;
        QPointF at = over;
        auto wheel = [&](Qt::ScrollPhase phase, QPoint pixels, bool inverted = false) {
            QWheelEvent event(at, window->mapToGlobal(at), pixels, pixels * 12, Qt::NoButton, Qt::NoModifier,
                              phase, inverted, Qt::MouseEventSynthesizedBySystem);
            event.setTimestamp(clock += 16);
            QCoreApplication::sendEvent(window, &event);
        };
        auto swipe = [&](int dx, int steps, bool inverted, int restMs) {
            wheel(Qt::ScrollBegin, {});
            for (int i = 0; i < steps; ++i) {
                wheel(Qt::ScrollUpdate, {dx, 0}, inverted);
                QTest::qWait(16);
            }
            // The compositor's clock moves on through the rest too.
            if (restMs) {
                QTest::qWait(restMs);
                clock += restMs;
            }
        };
        auto open = [&] {
            QTest::keyClick(window, Qt::Key_V);
            QTRY_VERIFY(qFuzzyIsNull(sheet->x()));
        };

        QTest::keyClick(window, Qt::Key_J);
        open();

        // Held a little way out, the page stays there; lifted, it comes back.
        swipe(8, 6, false, 300);
        const qreal held = sheet->x();
        QVERIFY2(held > 40 && held < sheet->width() / 2, qPrintable(QString::number(held)));
        QTest::qWait(100);
        QCOMPARE(sheet->x(), held);
        wheel(Qt::ScrollEnd, {});
        QVERIFY(reader->property("browsing").toBool());
        QTRY_VERIFY(qFuzzyIsNull(sheet->x()));

        // Flicked, with the desktop scrolling the other way, it goes on out.
        swipe(12, 5, true, 0);
        wheel(Qt::ScrollEnd, {}, true);
        QVERIFY(!reader->property("browsing").toBool());
        QTRY_VERIFY(!sheet->isVisible());

        // Taken past halfway and held, it goes when the fingers lift.
        open();
        swipe(20, 12, false, 300);
        QVERIFY(sheet->x() > sheet->width() / 2);
        wheel(Qt::ScrollEnd, {});
        QVERIFY(!reader->property("browsing").toBool());

        // A swipe the other way, or up and down, leaves the page alone.
        open();
        swipe(-12, 6, false, 0);
        wheel(Qt::ScrollEnd, {});
        wheel(Qt::ScrollBegin, {});
        for (int i = 0; i < 6; ++i)
            wheel(Qt::ScrollUpdate, {2, -12});
        wheel(Qt::ScrollEnd, {});
        QVERIFY(reader->property("browsing").toBool());
        QVERIFY(qFuzzyIsNull(sheet->x()));

        // Over the lists, a swipe toward the reader closes a pane, one per
        // swipe however long, and the other way opens one again.
        auto *entries = item(window->contentItem(), "entryList");
        at = entries->mapToScene(QPointF(entries->width() / 2, entries->height() / 2));
        swipe(-12, 20, false, 0);
        wheel(Qt::ScrollEnd, {});
        QCOMPARE(window->property("panes").toInt(), 2);
        QVERIFY(reader->property("browsing").toBool());
        at = window->contentItem()->mapToScene(QPointF(30, 300));
        swipe(-12, 6, false, 0);
        wheel(Qt::ScrollEnd, {});
        QCOMPARE(window->property("panes").toInt(), 1);
        // Over the page, the same swipe is the page's, and the panes stay.
        at = over;
        swipe(12, 4, false, 0);
        wheel(Qt::ScrollEnd, {});
        QCOMPARE(window->property("panes").toInt(), 1);
        QVERIFY(!reader->property("browsing").toBool());
        QTRY_VERIFY(!sheet->isVisible());
        // From the reading column alone, the list opens out, by a swipe or
        // by 2, through widths between, not at once.
        auto *list = item(window->contentItem(), "entries");
        const qreal full = window->property("entriesWidth").toReal();
        QList<qreal> widths;
        connect(list, &QQuickItem::widthChanged, list, [&] { widths << list->width(); });
        const auto openedOut = [&] {
            return std::any_of(widths.begin(), widths.end(), [&](qreal w) { return w > full * 0.1 && w < full * 0.9; });
        };
        QVERIFY(!list->isVisible());
        swipe(12, 6, false, 0);
        wheel(Qt::ScrollEnd, {});
        QCOMPARE(window->property("panes").toInt(), 2);
        QTRY_COMPARE(list->width(), full);
        QVERIFY2(openedOut(), qPrintable(QString::number(widths.size())));
        QTest::keyClick(window, Qt::Key_1);
        QTRY_VERIFY(!list->isVisible());
        widths.clear();
        QTest::keyClick(window, Qt::Key_2);
        QTRY_COMPARE(list->width(), full);
        QVERIFY2(openedOut(), qPrintable(QString::number(widths.size())));

        // With room for two, the third pane opening brings the sources in
        // beside the articles, and closing it takes them away again.
        auto *sourcesPane = item(window->contentItem(), "sources");
        window->setWidth(window->property("entriesWidth").toInt() + reader->property("floorWidth").toInt()
                         + window->property("sourcesWidth").toInt() / 2);
        QTRY_COMPARE(window->property("fits").toInt(), 2);
        at = entries->mapToScene(QPointF(entries->width() / 2, entries->height() / 2));
        swipe(12, 6, false, 0);
        wheel(Qt::ScrollEnd, {});
        QCOMPARE(window->property("panes").toInt(), 3);
        QTRY_VERIFY(sourcesPane->isVisible() && !reader->isVisible());
        at = entries->mapToScene(QPointF(entries->width() / 2, entries->height() / 2));
        swipe(-12, 6, false, 0);
        wheel(Qt::ScrollEnd, {});
        QCOMPARE(window->property("panes").toInt(), 2);
        QTRY_VERIFY(!sourcesPane->isVisible() && reader->isVisible());

        QVERIFY2(w.warnings.isEmpty(), qPrintable(w.warnings.join('\n')));
    }

    // A web page under the fingers scrolls as Chromium would have it: twelve
    // times the touchpad, and carrying on after the fingers lift, slowing
    // to a stop before the scroll ends.
    void swipeGestureScrollsAPageAsChromium() {
        struct Page : QQuickItem {
            QList<QPair<Qt::ScrollPhase, int>> seen;
            Page() { setAcceptedMouseButtons(Qt::AllButtons); }
            void wheelEvent(QWheelEvent *event) override {
                seen.append({event->phase(), event->angleDelta().y()});
                event->accept();
            }
        };
        QQuickWindow window;
        window.resize(400, 300);
        Page page;
        page.setParentItem(window.contentItem());
        page.setSize(QSizeF(400, 300));
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        SwipeGesture gesture;
        gesture.setArea(&page);
        gesture.setProperty("enabled", true);
        gesture.setProperty("chromiumScroll", true);

        const QPointF at(200, 150);
        // 16 ms apart by the compositor's clock, all in one burst.
        ulong clock = 1000;
        auto wheel = [&](Qt::ScrollPhase phase, int pixels) {
            QWheelEvent event(at, window.mapToGlobal(at), QPoint(0, pixels), QPoint(0, pixels * 12), Qt::NoButton,
                              Qt::NoModifier, phase, false, Qt::MouseEventSynthesizedBySystem);
            event.setTimestamp(clock += 16);
            QCoreApplication::sendEvent(&window, &event);
        };
        wheel(Qt::ScrollBegin, 0);
        for (int i = 0; i < 6; ++i)
            wheel(Qt::ScrollUpdate, -5);
        // 5 px from the touchpad is 60 px of page, which Qt WebEngine scrolls
        // for an angle of 120 (three lines of 20 px for every 120); left
        // alone it would have been 60, half as far.
        QCOMPARE(page.seen.at(1), (QPair<Qt::ScrollPhase, int>{Qt::ScrollUpdate, -120}));
        const qsizetype moved = page.seen.size();
        wheel(Qt::ScrollEnd, 0);
        QCOMPARE(page.seen.size(), moved);
        QTRY_VERIFY_WITH_TIMEOUT(page.seen.last().first == Qt::ScrollEnd, 5000);
        const auto coast = page.seen.mid(moved, page.seen.size() - moved - 1);
        QVERIFY(coast.size() > 10);
        for (const auto &step : coast)
            QVERIFY(step.first == Qt::ScrollUpdate && step.second <= 0);
        // It slows: the last steps are smaller than the first.
        QVERIFY(std::abs(coast.last().second) < std::abs(coast.first().second));
        // From the fingers' 3750 px/s, Chromium's curve carries the page
        // about 870 px (an angle of 1740) in 0.85 s. Their speed comes from
        // the events' times: read in one burst, the time each is handled
        // would make it anything from nothing to a wild guess.
        int angle = 0;
        for (const auto &step : coast)
            angle += step.second;
        QVERIFY2(angle < -1500 && angle > -2100, qPrintable(QString::number(angle)));
        QCOMPARE(page.seen.count({Qt::ScrollEnd, 0}), 1);
    }

    // A feed dragged onto another category moves there, with a card of it
    // under the pointer and its new category lit on the way.
    void windowDragsAFeedIntoACategory() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        Window w(dir, &server);
        QVERIFY(w.window);
        Backend &backend = *w.backend;
        QTRY_VERIFY(backend.entries()->rowCount() == 9 && !backend.loading());
        QQuickWindow *window = w.window;
        auto *list = item(window->contentItem(), "sourceList");
        auto *ghost = item(window->contentItem(), "dragGhost");
        SourceModel &sources = *backend.sources();
        auto centre = [&](int row) {
            QQuickItem *delegate = nullptr;
            QMetaObject::invokeMethod(list, "itemAtIndex", Q_RETURN_ARG(QQuickItem *, delegate), Q_ARG(int, row));
            return delegate->mapToScene(QPointF(delegate->width() / 2, delegate->height() - 8)).toPoint();
        };
        const QPoint from = centre(sources.find(Source::Feed, 30));
        const QPoint to = centre(sources.find(Source::Category, 2));

        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, from);
        for (int i = 1; i <= 12; ++i) {
            QTest::mouseMove(window, from + (to - from) * i / 12);
            QTest::qWait(10);
        }
        QVERIFY(ghost->isVisible());
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, to);
        QVERIFY(!ghost->isVisible());
        QTRY_COMPARE(sources.at(sources.find(Source::Feed, 30)).categoryId, 2);
        QVERIFY(server.requests.contains("PUT /v1/feeds/30"));

        // Let go over its own category, it stays and nothing is asked.
        const int before = server.requests.size();
        const QPoint back = centre(sources.find(Source::Feed, 30));
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, back);
        for (int i = 1; i <= 6; ++i) {
            QTest::mouseMove(window, back + QPoint(0, 4 * i));
            QTest::qWait(10);
        }
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, back + QPoint(0, 24));
        QTest::qWait(200);
        QCOMPARE(server.requests.mid(before).filter("PUT /v1/feeds").size(), 0);

        // A right click opens the feed's menu and leaves the list shown.
        auto *feedMenu = window->contentItem()->findChild<QObject *>("feedMenu");
        QVERIFY(feedMenu);
        QTest::mouseClick(window, Qt::RightButton, Qt::NoModifier, centre(sources.find(Source::Feed, 10)));
        QTRY_VERIFY(feedMenu->property("visible").toBool());
        QCOMPARE(backend.sourceIndex(), 0);
        QMetaObject::invokeMethod(feedMenu, "close");
        QTRY_VERIFY(!feedMenu->property("visible").toBool());
        // The menu key opens it for the selected source.
        backend.selectSource(sources.find(Source::Feed, 10));
        QTest::keyClick(window, Qt::Key_H);
        QTest::keyClick(window, Qt::Key_H);
        QTest::keyClick(window, Qt::Key_F10, Qt::ShiftModifier);
        QTRY_VERIFY(feedMenu->property("visible").toBool());
        QCOMPARE(feedMenu->property("feedId").toLongLong(), 10);
        QMetaObject::invokeMethod(feedMenu, "close");

        QVERIFY2(w.warnings.isEmpty(), qPrintable(w.warnings.join('\n')));
    }

    // A long article is drawn whole, not only near the view, so scrolling
    // back up never waits for text or images to be drawn again.
    void windowDrawsALongArticleWhole() {
        FakeMiniflux server;
        server.seed();
        server.fullContent = QString("<p>A paragraph long enough to fill a line or two of the column.</p>").repeated(400);
        server.holdPictures = true;
        QTemporaryDir dir;
        Window w(dir, &server);
        QVERIFY(w.window);
        Backend &backend = *w.backend;
        QTRY_VERIFY(backend.entries()->rowCount() == 9 && !backend.loading());
        auto *body = qobject_cast<QQuickItem *>(item(w.window->contentItem(), "articleBody"));
        QVERIFY(body);

        // Every picture goes into the text with the article, a placeholder
        // while it is on its way, so the text never loads one itself and
        // shows a stretched file icon meanwhile. Checked straight away, before
        // a load the text started itself could finish.
        backend.selectEntry(0);
        const QString html = body->property("text").toString();
        QVERIFY(html.contains("image://article/placeholder/"));
        auto *document = body->property("textDocument").value<QQuickTextDocument *>()->textDocument();
        static const QRegularExpression sources(QStringLiteral("src=\"(image://article/[^\"]+)\""));
        int pictures = 0;
        for (auto it = sources.globalMatch(html); it.hasNext(); ++pictures)
            QVERIFY(!document->resource(QTextDocument::ImageResource, QUrl(it.next().captured(1))).value<QImage>().isNull());
        QVERIFY(pictures > 0);
        QTest::keyClick(w.window, Qt::Key_F);
        QTRY_VERIFY(backend.showingFullContent() && !backend.fetchingContent());
        QVERIFY(body->property("text").toString().size() > 20000);
        QVERIFY(!(body->flags() & QQuickItem::ItemObservesViewport));

        QVERIFY2(w.warnings.isEmpty(), qPrintable(w.warnings.join('\n')));
    }

    // A narrow tile shows one pane at a time, following the keyboard, and
    // Return opens the first article.
    // Cancelling a search or a picker puts the reader back where it was,
    // so Space goes on reading from the same line: in a narrow tile, at a
    // large size, and right to left too.
    void windowComesBackToTheLine_data() {
        QTest::addColumn<QString>("language");
        QTest::newRow("English") << "en";
        QTest::newRow("Arabic") << "ar";
    }
    void windowComesBackToTheLine() {
        QFETCH(QString, language);
        FakeMiniflux server;
        server.seed();
        QString body;
        for (int i = 0; i < 80; ++i)
            body += QStringLiteral("<p>Paragraph %1 says something worth reading slowly, at length, and "
                                   "then a little more, with <a href=\"https://margin.example/%1\">a link</a>.</p>").arg(i);
        QJsonObject long_ = server.entry(900, server.feeds[0], "A long one", QDateTime::currentDateTimeUtc().addSecs(60), true, false);
        long_.insert("content", body);
        server.entries.append(long_);
        QTemporaryDir dir;
        QVERIFY(write(dir.filePath("language"), (language + "\n").toUtf8()));
        Window w(dir, &server);
        QVERIFY(w.window);
        QQuickWindow *window = w.window;
        QTRY_VERIFY(w.backend->entries()->rowCount() == 10 && !w.backend->loading());
        auto *reader = item(window->contentItem(), "reader");
        auto *entries = item(window->contentItem(), "entries");
        auto *picker = window->findChild<QObject *>("picker");
        QQuickItem *flick = item(window->contentItem(), "articleBody");
        while (flick && !flick->inherits("QQuickFlickable"))
            flick = flick->parentItem();

        QTest::keyClick(window, Qt::Key_J);
        QCOMPARE(w.backend->entryIndex(), 0);
        window->setProperty("focusPane", 2);
        QTRY_VERIFY(flick->property("contentHeight").toReal() > 3000);

        const auto readOn = [&](const char *after) {
            const qreal y = flick->property("contentY").toReal();
            QTest::keyClick(window, Qt::Key_Space);
            QTRY_VERIFY2(flick->property("contentY").toReal() > y + 100, after);
            QTest::qWait(400);
            QCOMPARE(w.backend->entryIndex(), 0);
        };
        const auto check = [&](const char *after, int panes) {
            flick->setProperty("contentY", 1200);
            const qreal y = flick->property("contentY").toReal();
            // A search typed, then let go.
            QTest::keyClick(window, Qt::Key_Slash);
            QTRY_VERIFY(entries->isVisible());
            typeText(window, "para");
            QTest::keyClick(window, Qt::Key_Escape);
            QTRY_COMPARE(window->property("focusPane").toInt(), 2);
            QCOMPARE(window->property("panes").toInt(), panes);
            QTRY_VERIFY(reader->isVisible());
            QCOMPARE(flick->property("contentY").toReal(), y);
            readOn(after);
            // Each picker, opened and let go.
            for (const auto &open : {QKeySequence("Ctrl+P"), QKeySequence("G, L")}) {
                const qreal at = flick->property("contentY").toReal();
                for (int i = 0; i < open.count(); ++i)
                    QTest::keyClick(window, open[i].key(), open[i].keyboardModifiers());
                QTRY_VERIFY(picker->property("opened").toBool());
                QTest::keyClick(window, Qt::Key_Escape);
                QTRY_VERIFY(!picker->property("visible").toBool());
                QCOMPARE(window->property("focusPane").toInt(), 2);
                QCOMPARE(flick->property("contentY").toReal(), at);
                readOn(after);
            }
        };
        check("three panes", 3);
        for (int i = 0; i < 4; ++i)
            QTest::keyClick(window, Qt::Key_Equal, Qt::ControlModifier);
        QTRY_VERIFY(flick->property("contentHeight").toReal() > 4000);
        check("large type", 3);
        // One pane at a time, the search shows the list and gives back the reader.
        window->resize(640, 700);
        QTRY_VERIFY(reader->isVisible() && !entries->isVisible());
        check("a narrow tile", window->property("panes").toInt());

        QVERIFY2(w.warnings.isEmpty(), qPrintable(w.warnings.join('\n')));
        QGuiApplication::setLayoutDirection(Qt::LeftToRight);
        QLocale::setDefault(QLocale(QLocale::English));
    }

    void windowFitsANarrowTile() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        Window w(dir, &server);
        QVERIFY(w.window);
        Backend &backend = *w.backend;
        QTRY_VERIFY(backend.entries()->rowCount() == 9 && !backend.loading());
        QQuickWindow *window = w.window;
        auto *sources = item(window->contentItem(), "sources");
        auto *entries = item(window->contentItem(), "entries");
        auto *reader = item(window->contentItem(), "reader");

        window->resize(640, 600);
        QTRY_VERIFY(!sources->isVisible() && !reader->isVisible());
        QVERIFY(entries->width() > 600);

        QTest::keyClick(window, Qt::Key_Return);
        QCOMPARE(backend.entryIndex(), 0);
        QTRY_VERIFY(reader->isVisible() && !entries->isVisible());
        QTest::keyClick(window, Qt::Key_H);
        QTRY_VERIFY(entries->isVisible() && !reader->isVisible());
        QTest::keyClick(window, Qt::Key_H);
        QTRY_VERIFY(sources->isVisible() && !entries->isVisible());

        // A source clicked shows its articles.
        auto *list = item(window->contentItem(), "sourceList");
        QTRY_COMPARE(sources->width(), 640.0);
        QQuickItem *starred = nullptr;
        QMetaObject::invokeMethod(list, "itemAtIndex", Q_RETURN_ARG(QQuickItem *, starred), Q_ARG(int, 1));
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          starred->mapToScene(QPointF(starred->width() / 2, starred->height() / 2)).toPoint());
        QCOMPARE(backend.sourceIndex(), 1);
        QTRY_VERIFY(entries->isVisible() && !sources->isVisible());

        // Two fingers swiped sideways step one pane at a time: back to the
        // sources, on to the articles and the reader, and back again.
        ulong clock = 1000;
        const QPointF centre(320, 300);
        auto swipe = [&](int dx) {
            auto wheel = [&](Qt::ScrollPhase phase, QPoint pixels) {
                QWheelEvent event(centre, window->mapToGlobal(centre), pixels, pixels * 12, Qt::NoButton, Qt::NoModifier,
                                  phase, false, Qt::MouseEventSynthesizedBySystem);
                event.setTimestamp(clock += 16);
                QCoreApplication::sendEvent(window, &event);
            };
            wheel(Qt::ScrollBegin, {});
            for (int i = 0; i < 8; ++i)
                wheel(Qt::ScrollUpdate, {dx, 0});
            wheel(Qt::ScrollEnd, {});
        };
        swipe(10);
        QTRY_VERIFY(sources->isVisible() && !entries->isVisible());
        swipe(-10);
        QTRY_VERIFY(entries->isVisible() && !sources->isVisible());
        QTRY_VERIFY(backend.entries()->rowCount() > 0 && !backend.loading());
        // With no article open, the list is as far as a swipe goes.
        QCOMPARE(backend.entryIndex(), -1);
        swipe(-10);
        QTest::qWait(300);
        QVERIFY(entries->isVisible() && !reader->isVisible());
        QTest::keyClick(window, Qt::Key_V);
        QTest::qWait(100);
        QVERIFY(entries->isVisible() && !reader->isVisible());
        // Space opens the next unread and shows it.
        QTest::keyClick(window, Qt::Key_Space);
        QTRY_VERIFY(reader->isVisible() && !entries->isVisible());
        QVERIFY(backend.entryIndex() >= 0);
        // Another list chosen from the reader leaves nothing to read: its
        // articles show.
        QTest::keyClick(window, Qt::Key_G);
        QTest::keyClick(window, Qt::Key_U);
        QTRY_VERIFY(entries->isVisible() && !reader->isVisible());
        QTRY_VERIFY(backend.entries()->rowCount() > 0 && !backend.loading());
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(reader->isVisible() && !entries->isVisible());
        swipe(10);
        QTRY_VERIFY(entries->isVisible() && !reader->isVisible());
        QCOMPARE(window->property("panes").toInt(), 3);

        // Two or one chosen, every pane is still in reach: swipes and H go
        // back past the first to the sources.
        QTest::keyClick(window, Qt::Key_2);
        QTRY_VERIFY(entries->isVisible() && !reader->isVisible());
        swipe(10);
        QTRY_VERIFY(sources->isVisible() && !entries->isVisible());
        swipe(-10);
        QTRY_VERIFY(entries->isVisible() && !sources->isVisible());
        QTest::keyClick(window, Qt::Key_1);
        QTRY_VERIFY(reader->isVisible() && !entries->isVisible());
        QTest::keyClick(window, Qt::Key_H);
        QTRY_VERIFY(entries->isVisible() && !reader->isVisible());
        QTest::keyClick(window, Qt::Key_H);
        QTRY_VERIFY(sources->isVisible() && !entries->isVisible());
        swipe(-10);
        swipe(-10);
        QTRY_VERIFY(reader->isVisible() && !entries->isVisible());

        // Esc goes back a pane at a time, and from the sources nowhere.
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(entries->isVisible() && !reader->isVisible());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(sources->isVisible() && !entries->isVisible());
        QTest::keyClick(window, Qt::Key_Escape);
        QTest::qWait(300);
        QVERIFY(sources->isVisible() && !entries->isVisible());
        QCOMPARE(window->property("focusPane").toInt(), 0);

        // One pane at a time, the list clears as the sources come in, so a
        // source chosen there slides in at once without the last list's
        // rows, and they fade in as its own arrive.
        auto *rows = item(window->contentItem(), "entryList");
        QTRY_COMPARE(rows->opacity(), 0.0);
        server.delayMs = 600;
        w.backend->selectSource(1);
        QMetaObject::invokeMethod(sources, "chosen");
        QCOMPARE(window->property("focusPane").toInt(), 1);
        QVERIFY(w.backend->listPending());
        QTest::qWait(200);
        QCOMPARE(rows->opacity(), 0.0);
        QTRY_VERIFY(!w.backend->listPending());
        QTRY_COMPARE(rows->opacity(), 1.0);
        QCOMPARE(w.backend->listTitle(), QString("Starred"));
        server.delayMs = 0;
        // Back to the sources and on to the same list, its rows come back.
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(window->property("focusPane").toInt(), 0);
        QTRY_COMPARE(rows->opacity(), 0.0);
        QTest::keyClick(window, Qt::Key_L);
        QTRY_COMPARE(rows->opacity(), 1.0);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(window->property("focusPane").toInt(), 0);
        w.backend->selectEntry(0);
        swipe(-10);
        swipe(-10);
        QTRY_VERIFY(reader->isVisible() && !entries->isVisible());

        // Wide enough for two: the list and the reader.
        window->resize(1000, 600);
        QTest::keyClick(window, Qt::Key_L);
        QTest::keyClick(window, Qt::Key_L);
        QTRY_VERIFY(entries->isVisible() && reader->isVisible() && !sources->isVisible());
        QVERIFY2(w.warnings.isEmpty(), qPrintable(w.warnings.join('\n')));
    }

    // Arabic mirrors the window: the panes swap sides, every string comes
    // from the catalog, and reading an article reports no layout warnings.
    void windowReadsRightToLeft() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        QVERIFY(write(dir.filePath("language"), "ar\n"));
        Window w(dir, &server);
        QVERIFY(w.window);
        QTRY_VERIFY(w.backend->entries()->rowCount() == 9 && !w.backend->loading());
        QQuickWindow *window = w.window;
        QCOMPARE(w.backend->listTitle(), QString("الوارد"));
        auto *sources = item(window->contentItem(), "sources");
        auto *reader = item(window->contentItem(), "reader");
        QVERIFY(sources->mapToScene({0, 0}).x() > reader->mapToScene({0, 0}).x());
        QTest::keyClick(window, Qt::Key_J);
        QCOMPARE(w.backend->entryIndex(), 0);
        QTest::qWait(300);
        QVERIFY2(w.warnings.isEmpty(), qPrintable(w.warnings.join('\n')));
        QGuiApplication::setLayoutDirection(Qt::LeftToRight);
        QLocale::setDefault(QLocale(QLocale::English));
    }

    // Reeder's way: type a site, see its feeds, tick a second one with the
    // keyboard, and subscribe to both in the chosen category.
    void windowSavesThroughIntegrations() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        Window w(dir, &server);
        QVERIFY(w.window);
        for (const QString id : {"reader", "raindrop"})
            w.backend->setServiceServer(id, QUrl(server.url()));
        QTRY_VERIFY(w.backend->entries()->rowCount() == 9 && !w.backend->loading());
        QQuickWindow *window = w.window;

        // Without a service there is no button, and W does nothing.
        QTest::keyClick(window, Qt::Key_J);
        auto *button = item(window->contentItem(), "save-reader");
        auto *dropButton = item(window->contentItem(), "save-raindrop");
        QVERIFY(button && dropButton);
        QVERIFY(!button->isVisible() && !dropButton->isVisible());
        QTest::keyClick(window, Qt::Key_W);
        QTest::qWait(100);
        QVERIFY(server.saved.isEmpty());

        // The token goes into a masked field and is checked before the
        // dialog closes.
        QMetaObject::invokeMethod(window, "connectService", Q_ARG(QVariant, "reader"));
        auto *dialog = window->findChild<QObject *>("nameDialog");
        QTRY_VERIFY(dialog->property("opened").toBool());
        auto *field = item(window->contentItem(), "nameField");
        QCOMPARE(field->property("echoMode").toInt(), 2); // TextInput.Password
        typeText(window, "rw-token");
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QTRY_VERIFY(button->isVisible());

        QTest::keyClick(window, Qt::Key_W);
        QTRY_COMPARE(server.saved.size(), 1);
        QCOMPARE(server.saved[0].value("url").toString(), w.backend->entries()->at(0).url);

        // With Raindrop too, Shift+W picks a collection by name, once.
        QMetaObject::invokeMethod(window, "connectService", Q_ARG(QVariant, "raindrop"));
        QTRY_VERIFY(dialog->property("opened").toBool());
        typeText(window, "rd-token");
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!dialog->property("visible").toBool());
        auto *picker = window->findChild<QObject *>("picker");
        QTest::keyClick(window, Qt::Key_W, Qt::ShiftModifier);
        QTRY_VERIFY(picker->property("opened").toBool());
        // The list open takes the collections in as they arrive.
        QTRY_COMPARE(picker->property("items").toList().size(), 6); // and Copy as Markdown
        typeText(window, "notes");
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(server.raindrops.size(), 1);
        QCOMPARE(server.raindrops[0].value("collection").toObject().value("$id").toInteger(), 11);
        // W still saves to Reader, and says so; Raindrop has a button of
        // its own, beside it, that saves to its collection.
        QVERIFY(button->property("tip").toString().startsWith("Save to Readwise Reader"));
        QVERIFY(button->property("tip").toString().endsWith("  W"));
        QVERIFY(dropButton->isVisible());
        QCOMPARE(dropButton->property("tip").toString(), QString("Save to Raindrop"));
        QMetaObject::invokeMethod(dropButton, "clicked");
        QTRY_COMPARE(server.raindrops.size(), 2);
        QCOMPARE(server.saved.size(), 1);

        // A token refused offers Reconnect; Tab reaches it, and Space or
        // Return opens the token dialog without moving the article. An
        // older Undo running out doesn't take it away.
        server.readwiseToken = "revoked";
        const int at = w.backend->entryIndex();
        QMetaObject::invokeMethod(window->findChild<QObject *>("toast"), "show",
                                  Q_ARG(QVariant, "Marked"), Q_ARG(QVariant, false), Q_ARG(QVariant, "Undo"),
                                  Q_ARG(QVariant, QVariant()), Q_ARG(QVariant, 8000), Q_ARG(QVariant, "undo"));
        QTRY_VERIFY(!picker->property("visible").toBool());
        QTest::keyClick(window, Qt::Key_W);
        auto *action = item(window->contentItem(), "toastAction");
        QTRY_COMPARE(window->findChild<QObject *>("toast")->property("actionText").toString(), QString("Reconnect"));
        QVERIFY(action->isVisible());
        QMetaObject::invokeMethod(window->findChild<QObject *>("toast"), "dropAction", Q_ARG(QVariant, "undo"));
        QVERIFY(action->isVisible());
        for (const auto key : {Qt::Key_Space, Qt::Key_Return}) {
            for (int i = 0; i < 30 && !action->hasActiveFocus(); ++i)
                QTest::keyClick(window, Qt::Key_Tab);
            QVERIFY(action->property("visualFocus").toBool());
            QTest::keyClick(window, key);
            QTRY_VERIFY(dialog->property("opened").toBool());
            QCOMPARE(w.backend->entryIndex(), at);
            QTest::keyClick(window, Qt::Key_Escape);
            QTRY_VERIFY(!dialog->property("visible").toBool());
            QTest::keyClick(window, Qt::Key_W);
            QTRY_VERIFY(action->isVisible());
        }
        server.readwiseToken = "rw-token";

        // The Integrations sheet lists both, from the menu.
        auto *integrations = window->findChild<QObject *>("integrations");
        QMetaObject::invokeMethod(integrations, "open");
        QTRY_VERIFY(integrations->property("opened").toBool());
        // Connecting from it, the sheet steps aside, and comes back after.
        QMetaObject::invokeMethod(window, "connectService", Q_ARG(QVariant, "raindrop"));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QTRY_VERIFY(!integrations->property("visible").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(integrations->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!integrations->property("visible").toBool());

        // The sheet changes the keys that save. One Paper uses, or the
        // other save key, or a standard one, is refused with the reason,
        // in view beside Done even in a short tile.
        window->resize(640, 460);
        QMetaObject::invokeMethod(integrations, "open");
        QTRY_VERIFY(integrations->property("opened").toBool());
        auto *keyField = item(window->contentItem(), "saveShortcutField");
        auto *message = item(window->contentItem(), "shortcutMessage");
        QVERIFY(keyField && message);
        keyField->forceActiveFocus(Qt::TabFocusReason);
        QTest::keyClick(window, Qt::Key_Space);
        QCOMPARE(integrations->property("capturing").toString(), QString("save"));
        QTest::keyClick(window, Qt::Key_G); // starts G U, G S…
        QCOMPARE(message->property("text").toString(), QString("G is already taken."));
        const QRectF shown = message->mapRectToItem(window->contentItem(), QRectF(0, 0, message->width(), message->height()));
        QVERIFY(message->isVisible() && shown.height() > 0);
        QVERIFY2(window->contentItem()->boundingRect().contains(shown), qPrintable(QString("message at %1,%2").arg(shown.x()).arg(shown.y())));
        QTest::keyClick(window, Qt::Key_Question, Qt::ShiftModifier); // ? shows the shortcuts
        QCOMPARE(message->property("text").toString(), QString("? is already taken."));
        QTest::keyClick(window, Qt::Key_W, Qt::ShiftModifier);
        QCOMPARE(message->property("text").toString(), QString("Shift+W is already taken."));
        QTest::keyClick(window, Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(message->property("text").toString(), QString("Ctrl+C is already taken."));
        // Arabic ت sits on J: Qt reads it as J too, so it's refused.
        QTest::keyClick(window, Qt::Key(0x062A));
        QVERIFY(message->property("text").toString().contains("Latin"));
        QCOMPARE(w.backend->saveShortcut(), QString("W"));
        // Esc keeps the old one and leaves the sheet open; then B it is.
        QTest::keyClick(window, Qt::Key_Escape);
        QVERIFY(integrations->property("visible").toBool());
        QCOMPARE(integrations->property("capturing").toString(), QString());
        QTest::keyClick(window, Qt::Key_Space);
        QTest::keyClick(window, Qt::Key_B);
        QCOMPARE(w.backend->saveShortcut(), QString("B"));
        QCOMPARE(integrations->property("capturing").toString(), QString());
        QCOMPARE(readJson(dir.filePath("config.json")).value("shortcuts").toObject().value("save").toString(), QString("B"));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!integrations->property("visible").toBool());
        window->resize(1280, 800);
        // B saves now, and W doesn't (an article not saved yet). Held
        // down, it asks once.
        QTest::keyClick(window, Qt::Key_J);
        const int before = server.saveRequests;
        QTest::keyClick(window, Qt::Key_W);
        QTest::qWait(100);
        QCOMPARE(server.saveRequests, before);
        QTest::simulateEvent(window, true, Qt::Key_B, Qt::NoModifier, "b", false);
        for (int i = 0; i < 3; ++i)
            QTest::simulateEvent(window, true, Qt::Key_B, Qt::NoModifier, "b", true);
        QTest::simulateEvent(window, false, Qt::Key_B, Qt::NoModifier, "b", false);
        QTRY_COMPARE(server.saveRequests, before + 1);
        QTest::qWait(200);
        QCOMPARE(server.saveRequests, before + 1);
        QVERIFY(button->property("tip").toString().endsWith("  B"));
        // W and Shift+W can trade places, and one Reset brings both back.
        QCOMPARE(w.backend->setShortcut("pick", "W"), QString());
        QCOMPARE(w.backend->setShortcut("save", "Shift+W"), QString());
        QMetaObject::invokeMethod(integrations, "open");
        QTRY_VERIFY(integrations->property("opened").toBool());
        auto *reset = item(window->contentItem(), "shortcutsReset");
        QVERIFY(reset && reset->isVisible());
        QMetaObject::invokeMethod(reset, "clicked");
        QCOMPARE(w.backend->saveShortcut(), QString("W"));
        QCOMPARE(w.backend->pickShortcut(), QString("Shift+W"));
        QVERIFY(!reset->isVisible());
        QVERIFY(!readJson(dir.filePath("config.json")).contains("shortcuts"));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!integrations->property("visible").toBool());

        // The same dialog names a category afterwards, with a plain field.
        QMetaObject::invokeMethod(window, "newCategory");
        QTRY_VERIFY(dialog->property("opened").toBool());
        QCOMPARE(field->property("echoMode").toInt(), 0); // TextInput.Normal
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QVERIFY2(w.warnings.isEmpty(), qPrintable(w.warnings.join('\n')));
    }

    // A config edited by hand gets the panel's rules: a standard key, or
    // one of Paper's own, leaves W and Shift+W for the run, file untouched.
    void windowRefusesSavedShortcutsItUses() {
        FakeMiniflux server;
        server.seed();
        for (const QJsonObject &keys : {QJsonObject{{"save", "Ctrl+C"}}, QJsonObject{{"save", "B"}, {"pick", "J"}}}) {
            QTemporaryDir dir;
            Window w(dir, &server, {{"shortcuts", keys}});
            QVERIFY(w.window);
            QCOMPARE(w.backend->saveShortcut(), QString("W"));
            QCOMPARE(w.backend->pickShortcut(), QString("Shift+W"));
            QCOMPARE(readJson(dir.filePath("config.json")).value("shortcuts").toObject(), keys);
            QVERIFY2(w.warnings.isEmpty(), qPrintable(w.warnings.join('\n')));
        }
        // One that breaks nothing is kept.
        QTemporaryDir dir;
        Window w(dir, &server, {{"shortcuts", QJsonObject{{"save", "B"}, {"pick", "Ctrl+B"}}}});
        QVERIFY(w.window);
        QCOMPARE(w.backend->saveShortcut(), QString("B"));
        QCOMPARE(w.backend->pickShortcut(), QString("Ctrl+B"));
    }

    // N takes an address copied before it, chosen so Enter looks it up;
    // Shift+W copies as Markdown with no service; G G lists what was read.
    void windowSubscribesAndCopiesWithoutTheMouse() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        Window w(dir, &server);
        QVERIFY(w.window);
        QTRY_VERIFY(w.backend->entries()->rowCount() == 9 && !w.backend->loading());
        QQuickWindow *window = w.window;

        QGuiApplication::clipboard()->setText("https://blog.example/");
        auto *dialog = window->findChild<QObject *>("subscribeDialog");
        QTest::keyClick(window, Qt::Key_N);
        QTRY_VERIFY(dialog->property("opened").toBool());
        auto *field = item(window->contentItem(), "subscribeField");
        QCOMPARE(field->property("text").toString(), QString("https://blog.example/"));
        QCOMPARE(field->property("selectedText").toString(), QString("https://blog.example/"));
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(item(window->contentItem(), "feedChoices")->property("count").toInt(), 2);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!dialog->property("visible").toBool());
        // Something that isn't an address leaves the field empty.
        QGuiApplication::clipboard()->setText("not an address");
        QTest::keyClick(window, Qt::Key_N);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QCOMPARE(field->property("text").toString(), QString());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!dialog->property("visible").toBool());

        QTest::keyClick(window, Qt::Key_J);
        const QString title = w.backend->article().value("title").toString();
        auto *picker = window->findChild<QObject *>("picker");
        QTest::keyClick(window, Qt::Key_W, Qt::ShiftModifier);
        QTRY_VERIFY(picker->property("opened").toBool());
        const QVariantList items = picker->property("items").toList();
        QCOMPARE(items.size(), 1);
        QCOMPARE(items[0].toMap().value("title").toString(), QString("Copy as Markdown"));
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(QGuiApplication::clipboard()->text().startsWith("[" + title + "]("));
        QTRY_VERIFY(!picker->property("visible").toBool());

        // G G: the smart lists, then the article just read, then the rest.
        QTest::keyClick(window, Qt::Key_G);
        QTest::keyClick(window, Qt::Key_G);
        QTRY_VERIFY(picker->property("opened").toBool());
        const QVariantList jumps = picker->property("items").toList();
        QCOMPARE(jumps[2].toMap().value("title").toString(), QString("Today"));
        QCOMPARE(jumps[3].toMap().value("title").toString(), title);
        QVERIFY(jumps.size() > 5);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!picker->property("visible").toBool());
        QVERIFY2(w.warnings.isEmpty(), qPrintable(w.warnings.join('\n')));
    }

    void windowPicksFeedsToSubscribe() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        Window w(dir, &server);
        QVERIFY(w.window);
        QTRY_VERIFY(w.backend->entries()->rowCount() == 9 && !w.backend->loading());
        QQuickWindow *window = w.window;

        auto *dialog = window->findChild<QObject *>("subscribeDialog");
        QTest::keyClick(window, Qt::Key_N);
        QTRY_VERIFY(dialog->property("opened").toBool());
        typeText(window, "blog.example");
        QTest::keyClick(window, Qt::Key_Return);
        auto *choices = item(window->contentItem(), "feedChoices");
        QVERIFY(choices);
        QTRY_COMPARE(choices->property("count").toInt(), 2);
        QTRY_VERIFY(choices->hasActiveFocus());
        // The first starts ticked; Down and Space tick the second.
        QCOMPARE(dialog->property("chosenUrls").toStringList(), QStringList{"https://blog.example/feed"});
        QTest::keyClick(window, Qt::Key_Down);
        QTest::keyClick(window, Qt::Key_Space);
        QCOMPARE(dialog->property("chosenUrls").toStringList().size(), 2);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QCOMPARE(server.feeds.size(), 5);
        QCOMPARE(server.feeds.last().category, qint64(11)); // Design, the first category

        // "New category…", last in the list, makes the category first and
        // subscribes into it.
        QTest::keyClick(window, Qt::Key_N);
        QTRY_VERIFY(dialog->property("opened").toBool());
        typeText(window, "other.example");
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(choices->property("count").toInt(), 2);
        auto *box = item(window->contentItem(), "categoryBox");
        box->setProperty("currentIndex", box->property("count").toInt() - 1);
        QVERIFY(dialog->property("newCategory").toBool());
        auto *name = item(window->contentItem(), "newCategoryField");
        QTRY_VERIFY(name->isVisible());
        name->forceActiveFocus();
        typeText(window, "Reading");
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QCOMPARE(server.categories.last().second, QString("Reading"));
        QCOMPARE(server.feeds.last().category, server.categories.last().first);

        // A site with nothing to follow says so, and the dialog stays open.
        QTest::keyClick(window, Qt::Key_N);
        QTRY_VERIFY(dialog->property("opened").toBool());
        typeText(window, "nothing.example");
        QTest::keyClick(window, Qt::Key_Return);
        auto *status = item(window->contentItem(), "subscribeStatus");
        QTRY_COMPARE(status->property("text").toString(), QString("No feeds found at nothing.example."));
        QVERIFY(dialog->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!dialog->property("visible").toBool());

        // A feed: link or a second launch opens the dialog on its address,
        // already looking; --starred shows Starred.
        QMetaObject::invokeMethod(window, "handleRequest", QVariant(QVariantMap{{"subscribe", "https://other.example"}}));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QTRY_COMPARE(choices->property("count").toInt(), 2);
        QCOMPARE(item(window->contentItem(), "subscribeField")->property("text").toString(), QString("https://other.example"));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QMetaObject::invokeMethod(window, "handleRequest", QVariant(QVariantMap{{"starred", true}}));
        QTRY_COMPARE(w.backend->sourceIndex(), 1);
        // A second link while the first is being looked at: the first's
        // feeds go, and only the second's show, checked.
        QMetaObject::invokeMethod(window, "handleRequest", QVariant(QVariantMap{{"subscribe", "https://blog.example"}}));
        QMetaObject::invokeMethod(window, "handleRequest", QVariant(QVariantMap{{"subscribe", "https://other.example"}}));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QTRY_VERIFY(!dialog->property("busy").toBool() && choices->property("count").toInt() == 2);
        QCOMPARE(item(window->contentItem(), "subscribeField")->property("text").toString(), QString("https://other.example"));
        for (const QString &url : dialog->property("chosenUrls").toStringList())
            QVERIFY2(url.contains("other.example"), qPrintable(url));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!dialog->property("visible").toBool());

        QVERIFY2(w.warnings.isEmpty(), qPrintable(w.warnings.join('\n')));
    }

    void secondLaunchHandsOverAndLeaves() {
        QTemporaryDir dir;
        const QString path = dir.filePath("paper.socket");
        // A socket left by a Paper that crashed doesn't stop the next.
        { QLocalServer stale; QVERIFY(stale.listen(path)); }
        Instance first(path);
        QCOMPARE(first.claim({}), Instance::Primary);
        QSignalSpy requested(&first, &Instance::requested);
        // A second launch is another process; here, another thread. It
        // hands over and leaves, and never becomes a second Paper.
        std::atomic<int> role = -1;
        std::thread launch([&] {
            Instance second(path);
            role = second.claim({{"subscribe", "https://blog.example/feed"}, {"starred", true}});
        });
        QTRY_COMPARE(requested.size(), 1);
        launch.join();
        QCOMPARE(role.load(), int(Instance::Forwarded));
        QCOMPARE(requested[0][0].toMap().value("subscribe").toString(), QString("https://blog.example/feed"));
        QVERIFY(requested[0][0].toMap().value("starred").toBool());

        // A Paper that holds the lock but is too busy to answer: the next
        // launch doesn't take its socket, and doesn't run as well.
        std::thread busy([&] {
            Instance third(path);
            role = third.claim({});
        });
        busy.join(); // this thread's loop isn't running: nobody answers
        QCOMPARE(role.load(), int(Instance::Uncertain));
        QTRY_COMPARE(requested.size(), 2); // it still gets there
        std::thread again([&] {
            Instance fourth(path);
            role = fourth.claim({});
        });
        QTRY_COMPARE(requested.size(), 3);
        again.join();
        QCOMPARE(role.load(), int(Instance::Forwarded));

        QCOMPARE(Instance::feedAddress("feed://blog.example/rss"), QString("http://blog.example/rss"));
        QCOMPARE(Instance::feedAddress("feed:https://blog.example/rss"), QString("https://blog.example/rss"));
        QCOMPARE(Instance::feedAddress("FEED:blog.example/rss"), QString("http://blog.example/rss"));
        QCOMPARE(Instance::feedAddress(" https://blog.example "), QString("https://blog.example"));
    }

    // --starred on a cold start, before the sources have come: Starred, once they do.
    void windowShowsStarredFromTheStart() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        Window w(dir, &server);
        QVERIFY(w.window);
        QMetaObject::invokeMethod(w.window, "handleRequest", QVariant(QVariantMap{{"starred", true}}));
        QTRY_COMPARE(w.backend->sourceIndex(), 1);
        QTRY_VERIFY(!w.backend->loading());
        QCOMPARE(w.backend->sourceIndex(), 1);
        QCOMPARE(w.window->property("focusPane").toInt(), 1);
        QVERIFY2(w.warnings.isEmpty(), qPrintable(w.warnings.join('\n')));
    }

    // A new account, with no feeds, offers the two ways to get some.
    void windowWelcomesAnEmptyAccount() {
        FakeMiniflux server;
        QTemporaryDir dir;
        Window w(dir, &server);
        QVERIFY(w.window);
        QTRY_VERIFY(!w.backend->loading());
        auto *subscribe = item(w.window->contentItem(), "emptySubscribe");
        QTRY_VERIFY(subscribe && subscribe->isVisible());
        QVERIFY(item(w.window->contentItem(), "emptyImport")->isVisible());
        QTest::mouseClick(w.window, Qt::LeftButton, {}, subscribe->mapToScene(QPointF(subscribe->width() / 2, subscribe->height() / 2)).toPoint());
        QTRY_VERIFY(w.window->findChild<QObject *>("subscribeDialog")->property("opened").toBool());
        QVERIFY2(w.warnings.isEmpty(), qPrintable(w.warnings.join('\n')));
    }

    void windowAsksForTheServerFirst() {
        FakeMiniflux server;
        server.seed();
        QTemporaryDir dir;
        Window w(dir, nullptr);
        QVERIFY(w.window);
        QQuickWindow *window = w.window;
        auto *address = item(window->contentItem(), "serverField");
        QVERIFY(address && address->isVisible());
        QTRY_VERIFY(address->hasActiveFocus());
        typeText(window, server.url());
        QTest::keyClick(window, Qt::Key_Return);
        typeText(window, "wrong");
        QTest::keyClick(window, Qt::Key_Return);
        auto *error = item(window->contentItem(), "setupError");
        QTRY_COMPARE(error->property("text").toString(), QString("The server didn't accept the API key."));

        auto *key = item(window->contentItem(), "keyField");
        key->setProperty("text", "test-key");
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(w.backend->configured());
        QTRY_VERIFY(!address->isVisible());
        QTRY_COMPARE(w.backend->entries()->rowCount(), 9);
        QVERIFY2(w.warnings.isEmpty(), qPrintable(w.warnings.join('\n')));
    }
};

// QTEST_MAIN, with Qt WebEngine set up before the application, as Paper does.
int main(int argc, char *argv[]) {
    // The pages the tests open are the fake server's own, and a container
    // may not allow Chromium's sandbox.
    qputenv("QTWEBENGINE_DISABLE_SANDBOX", "1");
    QtWebEngineQuick::initialize();
    QGuiApplication app(argc, argv);
    app.setAttribute(Qt::AA_Use96Dpi, true);
    PaperTests tests;
    QTEST_SET_MAIN_SOURCE_PATH
    return QTest::qExec(&tests, argc, argv);
}
#include "paper_tests.moc"
