#pragma once

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QUrl>
#include <functional>

#include "miniflux.h"

class Backend;
class QLocalServer;
class QSocketNotifier;

// Paper as an MCP server (the Model Context Protocol AI assistants speak),
// so an assistant can see the article open in Paper, find and read
// articles, and open one in Paper. `paper-reader --mcp` runs it over
// standard input and output, for the assistant to start. It only reads:
// the server is asked for articles, never told to change one, and an
// article is opened by starting `paper-reader --open`, which leaves it as
// read or unread as it was. Nothing is answered while Enable MCP is off
// in Paper's menu.
class McpServer : public QObject {
    Q_OBJECT

public:
    // Tests pass their own config file and the directory where the
    // running Paper's sockets are.
    explicit McpServer(const QString &configFile = {}, const QString &socketDir = {}, QObject *parent = nullptr);

    // Reads requests from standard input until it closes, then quits.
    void run();
    // One JSON-RPC message; reply gets the answer, and isn't called for a
    // notification.
    // Returns whether reply will be called.
    bool handle(const QJsonObject &message, const std::function<void(const QJsonObject &)> &reply);

    // Starts Paper with these arguments, on its own; tests watch instead.
    std::function<bool(const QStringList &)> launch;

    // Where the running Paper answers, in the session's runtime directory.
    static QString socketPath(const QString &socketDir = {});

private:
    struct Settings {
        bool enabled = false;
        QUrl server;
        QString apiKey;
        qint64 user = 0;
        // The key is in the keyring, for withKey to read.
        bool keyring = false;
        // Bumped by Paper each time MCP is turned off or another account
        // signs in.
        int generation = 0;
        // Still the access a call began with.
        bool same(const Settings &other) const {
            return server == other.server && user == other.user && generation == other.generation;
        }
    };
    using Done = std::function<void(const QJsonObject &)>;

    // The settings, without the key: reading it may wait on the keyring,
    // so withKey reads it only for a call that goes to the server.
    Settings settings() const;
    Settings withKey(Settings settings) const;
    void call(const QString &tool, const QJsonObject &arguments, const Done &done);
    // One request to the running Paper on its MCP socket: its answer, or
    // unreachable when no Paper listens there.
    void askPaper(const QJsonObject &request, const std::function<void(const QJsonObject &)> &answered,
                  const std::function<void()> &unreachable, const Done &timedOut);
    void readingNow(const Settings &asked, const Done &done);
    void openArticle(qint64 id, const QString &title, const Settings &asked, const Done &done);
    void readingClosed(const Done &done);
    void findArticles(const QJsonObject &arguments, const Settings &settings, const Done &done);
    // The article by id: the copy Paper keeps, or the server's.
    void article(qint64 id, const Settings &settings, const std::function<void(const QJsonObject &, const QString &)> &found);
    QList<QJsonObject> kept(const Settings &settings) const;
    // Goes on once Miniflux says the key is the account the settings name,
    // and MCP is still on for it: a key Paper couldn't yet save as another
    // account's never answers for this one. Otherwise refused says why.
    void verified(const Settings &keyed, const std::function<void()> &go, const std::function<void(const QString &)> &refused);
    bool paperRunning() const;
    void write(const QJsonValue &message);
    void read();
    // A line from the assistant: one message, or a batch of them.
    void receive(QByteArray line);

    QString m_configFile;
    QString m_cacheDir;
    QString m_socketDir;
    bool m_useKeyring = true;
    Miniflux m_client;
    // Whose each key is, by server and key, as Miniflux said: a key is one
    // account's for good. Checks on their way, each with those waiting.
    QHash<QString, qint64> m_keyUsers;
    QHash<QString, QList<std::function<void(qint64, const QString &)>>> m_checking;
    QSocketNotifier *m_input = nullptr;
    QByteArray m_buffer;
    // The end of a line too long to take is still to come.
    bool m_skipping = false;
    // Output failed mid-line: nothing more is written.
    bool m_broken = false;
    int m_busy = 0;
    bool m_closed = false;
};

// The running Paper's end: while Enable MCP is on, it answers the
// MCP server on a socket of its own, readable by this user alone, with
// the article open, the passage selected and the page shown over it.
class McpListener : public QObject {
    Q_OBJECT

public:
    McpListener(Backend *backend, QObject *window, const QString &path = {}, QObject *parent = nullptr);
    ~McpListener() override;

    // What Paper has open, as the MCP server asks for it.
    QJsonObject reading() const;
    // A request from the MCP server: what is open, or an article to open.
    QJsonObject answer(const QJsonObject &request);

private:
    void update();

    Backend *m_backend;
    QObject *m_window;
    QString m_path;
    QLocalServer *m_server = nullptr;
};
