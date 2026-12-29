// Paper, a reader for a Miniflux server.

#include <QCommandLineParser>
#include <QGuiApplication>
#include <QNetworkInformation>
#include <QIcon>
#include <QKeyEvent>
#include <QKeySequence>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QStyleHints>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <QtWebEngineQuick/qtwebenginequickglobal.h>
#include <csignal>

#include "backend.h"
#include "cachednetwork.h"
#include "instance.h"
#include "mcp.h"
#include "portalfilepicker.h"
#include "swipegesture.h"
#include "wheelclock.h"
#include "theme.h"
#include "translator.h"

int main(int argc, char *argv[]) {
    // An MCP server for an assistant, on standard input and output: no
    // window, no web engine and no claim on the session's one Paper. Text
    // is laid out to become Markdown, which needs a platform, so it gets
    // one that draws nowhere: as an argument, so a Paper it starts doesn't
    // inherit it.
    for (int i = 1; i < argc; ++i) {
        if (qstrcmp(argv[i], "--mcp") != 0)
            continue;
        char platform[] = "-platform", offscreen[] = "offscreen";
        char *arguments[] = {argv[0], platform, offscreen, nullptr};
        int count = 3;
        QGuiApplication app(count, arguments);
        app.setApplicationName("paper-reader");
        app.setApplicationVersion(PAPER_VERSION);
        // An assistant that hangs up mid-answer ends the server quietly.
        std::signal(SIGPIPE, SIG_IGN);
        McpServer server;
        server.run();
        return app.exec();
    }

    // Before the application: web pages share the window's graphics context.
    QtWebEngineQuick::initialize();
    QGuiApplication app(argc, argv);
    app.setApplicationName("paper-reader");
    app.setApplicationVersion(PAPER_VERSION);

    // Matches the window to paper-reader.desktop, so the compositor (Wayland app_id)
    // and the launcher pick up the installed icon. The compiled-in copy covers
    // a run from build/, and needs qt6-svg's icon engine.
    app.setDesktopFileName("paper-reader");
    app.setWindowIcon(QIcon::fromTheme("paper-reader", QIcon(":/paper-reader.svg")));

    QQuickStyle::setStyle("Material");
    // Menus and buttons light up under the pointer. Qt Quick Controls follow
    // the platform theme here, and some, such as qt6ct's by default, turn
    // hover off for every control.
    QGuiApplication::styleHints()->setUseHoverEffects(true);

    // Installed before anything is translated, and every qsTr() binding is
    // re-evaluated when the Omarchy language changes.
    Translator translator;
    app.installTranslator(&translator);

    QCommandLineParser parser;
    parser.setApplicationDescription(QObject::tr("Paper reads the feeds on your Miniflux server."));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption subscribe("subscribe", QObject::tr("Subscribe to the feed at <address>."),
                                       QObject::tr("address"));
    const QCommandLineOption starred("starred", QObject::tr("Show the starred articles."));
    const QCommandLineOption open("open", QObject::tr("Open the article with this <id>, leaving it read or unread as it was."),
                                  QObject::tr("id"));
    // Handled before this, and listed here for --help.
    const QCommandLineOption mcp("mcp", QObject::tr("Answer an AI assistant as an MCP server, on standard input and output."));
    // From `paper-reader --mcp`, with --open: the account and MCP session
    // it was asked in, for Paper to check before opening.
    QCommandLineOption mcpAccount("mcp-account", {}, "account");
    QCommandLineOption mcpGeneration("mcp-generation", {}, "number");
    mcpAccount.setFlags(QCommandLineOption::HiddenFromHelp);
    mcpGeneration.setFlags(QCommandLineOption::HiddenFromHelp);
    parser.addOptions({subscribe, starred, open, mcp, mcpAccount, mcpGeneration});
    parser.addPositionalArgument("link", QObject::tr("A feed: link or a site's address to subscribe to."),
                                 "[link]");
    parser.process(app);
    QVariantMap request;
    if (parser.isSet(starred))
        request.insert("starred", true);
    if (const qint64 id = parser.value(open).toLongLong(); id > 0) {
        request.insert("open", id);
        if (parser.isSet(mcpAccount)) {
            request.insert("mcpAccount", parser.value(mcpAccount));
            request.insert("mcpGeneration", parser.value(mcpGeneration).toInt());
        }
    }
    if (const QString link = parser.isSet(subscribe) ? parser.value(subscribe) : parser.positionalArguments().value(0); !link.isEmpty())
        request.insert("subscribe", Instance::feedAddress(link));

    // A Paper already open comes forward instead, and takes the request.
    // Offscreen looks run beside it, each on their own.
    const bool look = qEnvironmentVariableIsSet("OMARCHY_LOOK_SCREENSHOT");
    Instance instance;
    if (!look) {
        QVariantMap forwarded = request;
        // Lets the compositor bring that window forward for this launch.
        if (const QString token = qEnvironmentVariable("XDG_ACTIVATION_TOKEN"); !token.isEmpty())
            forwarded.insert("activation", token);
        switch (instance.claim(forwarded)) {
        case Instance::Forwarded:
            return 0;
        case Instance::Uncertain:
            // Another Paper runs but didn't answer: never two writing at once.
            qWarning("paper-reader: another Paper is running but didn't answer.");
            return 1;
        case Instance::Primary:
            break;
        }
    }

    // Tells the image cache whether the network is up (NetworkManager).
    QNetworkInformation::loadDefaultBackend();

    Theme theme;
    // Web pages in the reader see Paper's light or dark (prefers-color-scheme).
    // Qt WebEngine follows the application's color scheme, which a desktop
    // may let Paper choose; where it doesn't, as on Hyprland, Chromium is
    // told at start instead, before any page.
    const auto scheme = [&theme] { return theme.light() ? Qt::ColorScheme::Light : Qt::ColorScheme::Dark; };
    QGuiApplication::styleHints()->setColorScheme(scheme());
    if (QGuiApplication::styleHints()->colorScheme() == scheme()) {
        QObject::connect(&theme, &Theme::changed, &app, [scheme] { QGuiApplication::styleHints()->setColorScheme(scheme()); });
    } else {
        QByteArray flags = qgetenv("QTWEBENGINE_CHROMIUM_FLAGS");
        if (!flags.contains("preferredColorScheme"))
            qputenv("QTWEBENGINE_CHROMIUM_FLAGS",
                    flags + (flags.isEmpty() ? "" : " ") + "--blink-settings=preferredColorScheme=" + (theme.light() ? "1" : "0"));
    }
    PortalFilePicker picker;
    Backend backend({}, &picker);

    // Thumbnails load through the engine's network; kept on disk, they show
    // at once the next time, and offline.
    CachedNetworkFactory thumbnails(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/thumbnails");
    // A page in the reader swiped away, and the panes swiped shut and open.
    // Made before the engine, so they outlive the bindings that read them.
    SwipeGesture swipe, paneSwipe;
    swipe.setObjectName("sheet");
    paneSwipe.setObjectName("panes");
    WheelClock wheelClock;
    QQmlApplicationEngine engine;
    engine.setNetworkAccessManagerFactory(&thumbnails);
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    QObject::connect(&translator, &Translator::changed, &backend, &Backend::retranslate);
    backend.setLanguage(translator.language());
    QObject::connect(&translator, &Translator::changed, &backend, [&] { backend.setLanguage(translator.language()); });
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.rootContext()->setContextProperty("wheelClock", &wheelClock);
    engine.rootContext()->setContextProperty("swipe", &swipe);
    engine.rootContext()->setContextProperty("paneSwipe", &paneSwipe);
    engine.addImageProvider("article", backend.takeImageProvider());
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;
    QObject *window = engine.rootObjects().constFirst();
    QObject::connect(&instance, &Instance::requested, window, [window](const QVariantMap &request) {
        if (const QString token = request.value("activation").toString(); !token.isEmpty())
            qputenv("XDG_ACTIVATION_TOKEN", token.toUtf8());
        QMetaObject::invokeMethod(window, "handleRequest", QVariant(request));
    });
    if (!request.isEmpty())
        QMetaObject::invokeMethod(window, "handleRequest", QVariant(request));
    // Answers `paper-reader --mcp` while Enable MCP is on; only the
    // session's one Paper listens.
    std::unique_ptr<McpListener> assistants;
    if (!look)
        assistants = std::make_unique<McpListener>(&backend, window);

    // `omarchy agent look app` runs the app offscreen with these set, to see
    // the window without a display: size it to OMARCHY_LOOK_SIZE when given,
    // press the keys in OMARCHY_LOOK_KEYS through the window's Shortcuts,
    // save it once it has settled, and quit.
    if (const QString shot = qEnvironmentVariable("OMARCHY_LOOK_SCREENSHOT"); !shot.isEmpty()) {
        const QStringList size = qEnvironmentVariable("OMARCHY_LOOK_SIZE").split('x');
        if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()); window && size.size() == 2)
            window->resize(size[0].toInt(), size[1].toInt());
        const QStringList keys = qEnvironmentVariable("OMARCHY_LOOK_KEYS").split(' ', Qt::SkipEmptyParts);
        for (int i = 0; i < keys.size(); ++i) {
            QTimer::singleShot(800 + i * 300, &app, [&engine, token = keys[i], key = QKeySequence(keys[i])] {
                QObject *root = engine.rootObjects().constFirst();
                for (QObject *shortcut : root->findChildren<QObject *>()) {
                    if (qstrcmp(shortcut->metaObject()->className(), "QQuickShortcut") == 0
                        && shortcut->property("enabled").toBool()
                        && QKeySequence(shortcut->property("sequence").toString()) == key) {
                        QMetaObject::invokeMethod(shortcut, "activated");
                        return;
                    }
                }
                // No shortcut takes it: typed, into whatever has the keyboard.
                auto *window = qobject_cast<QQuickWindow *>(root);
                if (!window || key.isEmpty())
                    return;
                const QKeyCombination combination = key[0];
                const QString text = token == "Space" ? QStringLiteral(" ") : token.size() == 1 ? token : QString();
                QKeyEvent press(QEvent::KeyPress, combination.key(), combination.keyboardModifiers(), text);
                QKeyEvent release(QEvent::KeyRelease, combination.key(), combination.keyboardModifiers(), text);
                QCoreApplication::sendEvent(window, &press);
                QCoreApplication::sendEvent(window, &release);
            });
        }
        const int delay = qEnvironmentVariableIsSet("OMARCHY_LOOK_DELAY_MS") ? qEnvironmentVariableIntValue("OMARCHY_LOOK_DELAY_MS") : 1500;
        QTimer::singleShot(800 + keys.size() * 300 + delay, &app, [&engine, shot] {
            if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()))
                window->grabWindow().save(shot);
            QCoreApplication::quit();
        });
    }

    return app.exec();
}
