#pragma once

// An in-process stand-in for a Miniflux server, so bin/test needs neither a
// network nor Docker. It answers the calls Paper makes the way Miniflux
// 2.3.6 does (checked against a real one), keeps its state in memory, and
// records every request so tests can see what the app asked for.

#include <QBuffer>
#include <QDateTime>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

class FakeMiniflux : public QObject {
public:
    struct Feed {
        qint64 id;
        QString title;
        qint64 category;
        QString url;
        bool crawler = false;
        // Why the last fetch failed, as Miniflux keeps it; paused; and the
        // selector for full text.
        QString error = {};
        bool disabled = false;
        QString scraper = {};
        // Kept out of the global lists (hide_globally).
        bool hidden = false;
        // What Miniflux keeps to fetch it: never to be cached by Paper.
        QString secret = {};
    };
    // Categories kept out of the global lists.
    QSet<qint64> hiddenCategories;
    // Who the key belongs to.
    qint64 userId = 7;

    QString apiKey = "test-key";
    QList<QPair<qint64, QString>> categories;
    QList<Feed> feeds;
    QList<QJsonObject> entries;
    QStringList requests;
    QByteArray imported;
    // A page from /v1/entries/{id}/fetch-content.
    QString fullContent = "<p>The whole article, fetched from its site.</p>";
    // Answers nothing and drops the connection, as an unreachable server.
    bool down = false;
    // Refuses writes with a server error, to test that actions are undone.
    bool failWrites = false;
    // The status those refusals carry: a 5xx is the server failing for a
    // while, a 4xx a refusal.
    int failStatus = 500;
    // Answers /v1/me with this status instead, as a proxy in trouble.
    int meStatus = 0;
    QHash<QString, QByteArray> files;
    // Sends every API call on to another server, as a moved or hijacked one.
    QString redirectTo;
    // Answers every API call with a sign-in page, as a proxy in front would.
    bool signIn = false;
    // Holds every answer back this long, to test what arrives late.
    int delayMs = 0;
    // Holds the answer to /v1/me this long: who the key is, still unknown.
    int meDelayMs = 0;
    // Never answers for a picture, as one still on its way.
    bool holdPictures = false;
    // Holds entry updates this long before applying them, as a busy server
    // might: reads meanwhile still see the old state.
    int holdWritesMs = 0;
    // The key each request carried, empty when none.
    QList<QByteArray> tokens;
    // Readwise, on the same port: its token, and what was saved to Reader.
    QString readwiseToken = "rw-token";
    QList<QJsonObject> saved;
    // Raindrop, on the same port: its token, collections and bookmarks.
    QString raindropToken = "rd-token";
    QList<QJsonObject> raindrops;
    // What Raindrop's answer to a save says in "result".
    bool raindropResult = true;
    // Holds every answer to a save this long, as a slow service.
    int saveDelayMs = 0;
    // Every save Reader was asked for, the ones it had already included.
    int saveRequests = 0;
    // Holds Raindrop's answer to a token check this long.
    int checkDelayMs = 0;
    // AI providers, each under /ai/<id> on the same port: the key they
    // take, what each summary request carried, the summary they write,
    // and a status to answer with instead.
    QString aiKey = "ai-key";
    struct AiCall {
        QString path;
        QHash<QByteArray, QByteArray> headers;
        QJsonObject body;
    };
    QList<AiCall> aiCalls;
    QString aiSummary = "**TL;DR:** The main point.\n\n- First detail\n* Second detail";
    int aiStatus = 0;
    // Holds every summary this long, as a slow model.
    int aiDelayMs = 0;

    explicit FakeMiniflux(QObject *parent = nullptr) : QObject(parent) {
        connect(&m_server, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket *socket = m_server.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, this, [this, socket] { read(socket); });
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            }
        });
        m_server.listen(QHostAddress::LocalHost);
    }

    QString url() const { return QStringLiteral("http://127.0.0.1:%1").arg(m_server.serverPort()); }

    // Made-up content, recent enough that some of it is Today's.
    void seed() {
        // Miniflux makes "All" with the account, so it has the lowest id.
        categories = {{1, "All"}, {11, "Design"}, {2, "Science"}, {3, "Empty"}};
        feeds = {{10, "The Margin", 11, "https://margin.example/feed"},
                 {20, "Low Orbit", 2, "https://orbit.example/feed"},
                 {30, "Field Notes", 11, "https://notes.example/feed"}};
        const QDateTime now = QDateTime::currentDateTimeUtc();
        int id = 100;
        for (const Feed &feed : feeds) {
            for (int i = 0; i < 4; ++i) {
                ++id;
                entries.append(entry(id, feed, QStringLiteral("%1 article %2").arg(feed.title).arg(i + 1),
                                     now.addSecs(-3600 * (id % 7) - 86400 * i), i < 3, i == 1));
            }
        }
    }

    QJsonObject entry(qint64 id, const Feed &feed, const QString &title, const QDateTime &published, bool unread,
                      bool starred) const {
        return QJsonObject{
            {"id", id},
            {"feed_id", feed.id},
            {"title", title},
            {"url", QStringLiteral("%1/page/%2").arg(url()).arg(id)},
            {"author", "A. Writer"},
            {"content", QStringLiteral("<p>First paragraph of %1.</p><script>alert(1)</script>"
                                       "<p><img src=\"%2/img/%3.png\" alt=\"\"></p><p>Second paragraph.</p>")
                            .arg(title, url())
                            .arg(id)},
            {"published_at", published.toString(Qt::ISODate)},
            {"status", unread ? "unread" : "read"},
            {"starred", starred},
            {"reading_time", 2},
            {"enclosures", QJsonValue::Null},
            {"feed", QJsonObject{{"id", feed.id},
                                 {"title", feed.title},
                                 {"category", QJsonObject{{"id", feed.category}}}}},
        };
    }

    // Each provider's model list, in its own shape, with models no summary
    // should use among them.
    static QByteArray aiModels(const QString &provider, const QString &path) {
        if (provider == "claude" && path == "/v1/models")
            return R"({"data":[{"id":"claude-opus-9","created_at":"2026-10-01T00:00:00Z"},)"
                   R"({"id":"claude-haiku-9","created_at":"2026-09-01T00:00:00Z"},)"
                   R"({"id":"claude-haiku-8","created_at":"2025-09-01T00:00:00Z"}]})";
        if (provider == "openai" && path == "/v1/models")
            return R"({"data":[{"id":"gpt-9","created":300},{"id":"gpt-9-mini","created":200},)"
                   R"({"id":"gpt-9-pro","created":400},{"id":"whisper-2","created":500},{"id":"gpt-9-realtime","created":450}]})";
        if (provider == "gemini" && path == "/v1beta/models")
            return R"({"models":[{"name":"models/gemini-9-pro","supportedGenerationMethods":["generateContent"]},)"
                   R"({"name":"models/gemini-9-flash","supportedGenerationMethods":["generateContent","countTokens"]},)"
                   R"({"name":"models/gemini-9-flash-preview","supportedGenerationMethods":["generateContent"]},)"
                   R"({"name":"models/text-embedding-9","supportedGenerationMethods":["embedContent"]}]})";
        if (provider == "openrouter" && path == "/api/v1/key")
            return R"({"data":{"label":"sk-or-…","usage":0}})";
        if (provider == "openrouter" && path == "/api/v1/models/user")
            return R"({"data":[{"id":"openai/gpt-9","created":3},{"id":"google/gemini-9-flash","created":2},)"
                   R"({"id":"black-forest/flux","created":4,"architecture":{"output_modalities":["image"]}},)"
                   R"({"id":"google/gemini-9-flash:batch","created":5,"endpoints":["/api/v1/batches"]},)"
                   R"({"id":"google/gemini-9-flash-image","created":6,"architecture":{"output_modalities":["image","text"]}}]})";
        return {};
    }

    QByteArray aiAnswer(const QString &provider) const {
        QJsonObject answer;
        if (provider == "claude")
            answer = {{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", aiSummary}}}}};
        else if (provider == "gemini")
            answer = {{"candidates", QJsonArray{QJsonObject{{"content", QJsonObject{{"parts", QJsonArray{
                          QJsonObject{{"text", "Thinking it over."}, {"thought", true}}, QJsonObject{{"text", aiSummary}}}}}}}}}};
        else
            answer = {{"choices", QJsonArray{QJsonObject{{"message", QJsonObject{{"role", "assistant"}, {"content", aiSummary}}}}}}};
        return QJsonDocument(answer).toJson(QJsonDocument::Compact);
    }

    QJsonObject *find(qint64 id) {
        for (QJsonObject &entry : entries)
            if (entry.value("id").toInteger() == id)
                return &entry;
        return nullptr;
    }

private:
    void read(QTcpSocket *socket) {
        QByteArray &buffer = m_buffers[socket];
        buffer += socket->readAll();
        const qsizetype headerEnd = buffer.indexOf("\r\n\r\n");
        if (headerEnd < 0)
            return;
        const QList<QByteArray> lines = buffer.left(headerEnd).split('\n');
        qsizetype length = 0;
        QByteArray token, authorization;
        QHash<QByteArray, QByteArray> headers;
        for (const QByteArray &line : lines.mid(1)) {
            const qsizetype colon = line.indexOf(':');
            const QByteArray name = line.left(colon).trimmed().toLower();
            const QByteArray value = line.mid(colon + 1).trimmed();
            headers.insert(name, value);
            if (name == "content-length")
                length = value.toLongLong();
            else if (name == "x-auth-token")
                token = value;
            else if (name == "authorization")
                authorization = value;
        }
        if (buffer.size() < headerEnd + 4 + length)
            return;
        const QList<QByteArray> requestLine = lines.first().trimmed().split(' ');
        const QByteArray body = buffer.mid(headerEnd + 4, length);
        m_buffers.remove(socket);
        if (down) {
            socket->abort();
            return;
        }
        const QUrl url(QString::fromUtf8(requestLine.value(1)));
        const QString method = QString::fromUtf8(requestLine.value(0));
        requests << method + " " + url.toString();
        tokens << token;
        int status = 200;
        QByteArray response;
        QByteArray type = "application/json";
        QByteArray extra;
        if (holdWritesMs > 0 && method == "PUT" && url.path() == "/v1/entries") {
            QTimer::singleShot(holdWritesMs, socket, [this, socket, method, url, body] {
                int status = 200;
                QByteArray response, type = "application/json";
                answer(method, url, body, &status, &response, &type);
                socket->write("HTTP/1.1 " + QByteArray::number(status) + " OK\r\nContent-Type: " + type
                              + "\r\nContent-Length: " + QByteArray::number(response.size())
                              + "\r\nConnection: close\r\n\r\n" + response);
                socket->disconnectFromHost();
            });
            return;
        }
        if (!redirectTo.isEmpty() && url.path().startsWith("/v1/")) {
            status = 302;
            extra = "Location: " + redirectTo.toUtf8() + url.toEncoded() + "\r\n";
        } else if (signIn && url.path().startsWith("/v1/")) {
            response = "<!doctype html><title>Sign in</title><form>…</form>";
            type = "text/html";
        } else if (url.path().startsWith("/page/")) {
            // Each article's original, for the reader's browser.
            // A link over the whole page, for a click to follow.
            response = "<!doctype html><title>Original " + url.path().mid(6).toUtf8() + "</title><p>The original.</p>"
                       "<a href=\"/page/998\" target=\"_blank\" style=\"position:fixed;inset:0\"></a>";
            type = "text/html";
        } else if (url.path().startsWith("/site/") || url.path() == "/apple-touch-icon.png" || url.path().startsWith("/icons/")) {
            // A feed's site and its icons, when the test sets them.
            response = files.value(url.path());
            type = url.path().startsWith("/site/") ? "text/html" : "image/png";
            status = response.isEmpty() ? 404 : 200;
        } else if (url.path().startsWith("/ai/")) {
            const QString provider = url.path().section('/', 2, 2);
            const QString path = "/" + url.path().section('/', 3);
            const QByteArray key = provider == "claude" ? headers.value("x-api-key")
                                 : provider == "gemini" ? headers.value("x-goog-api-key")
                                                        : headers.value("authorization").mid(7);
            if (key != aiKey.toUtf8()) {
                status = 401;
                response = R"({"error":{"message":"Invalid API key."}})";
            } else if (method == "GET") {
                response = aiModels(provider, path);
                status = response.isEmpty() ? 404 : 200;
            } else {
                aiCalls << AiCall{path, headers, QJsonDocument::fromJson(body).object()};
                if (aiStatus) {
                    status = aiStatus;
                    response = R"({"error":{"message":"The model is busy."}})";
                } else {
                    response = aiAnswer(provider);
                }
                if (aiDelayMs > 0) {
                    const QByteArray answer = "HTTP/1.1 " + QByteArray::number(status) + " OK\r\nContent-Type: application/json\r\n"
                                              "Content-Length: " + QByteArray::number(response.size()) + "\r\nConnection: close\r\n\r\n" + response;
                    QTimer::singleShot(aiDelayMs, socket, [socket, answer] {
                        socket->write(answer);
                        socket->disconnectFromHost();
                    });
                    return;
                }
            }
        } else if (url.path().startsWith("/rest/v1/")) {
            if (authorization != "Bearer " + raindropToken.toUtf8()) {
                status = 401;
                response = R"({"result":false,"errorMessage":"Invalid token"})";
            } else if (url.path() == "/rest/v1/user") {
                response = R"({"result":true,"user":{"_id":1,"fullName":"Reader"}})";
                if (checkDelayMs > 0) {
                    const QByteArray answer = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: "
                                              + QByteArray::number(response.size()) + "\r\nConnection: close\r\n\r\n" + response;
                    QTimer::singleShot(checkDelayMs, socket, [socket, answer] {
                        socket->write(answer);
                        socket->disconnectFromHost();
                    });
                    return;
                }
            } else if (url.path() == "/rest/v1/collections") {
                response = R"({"result":true,"items":[{"_id":10,"title":"Reading"}]})";
            } else if (url.path() == "/rest/v1/collections/childrens") {
                // As some accounts answer: a top collection again among the nested.
                response = R"({"result":true,"items":[{"_id":10,"title":"Reading"},{"_id":11,"title":"Design notes"},{"_id":12,"title":"Reading","parent":{"$id":11}}]})";
            } else if (method == "POST" && url.path() == "/rest/v1/raindrop") {
                const QJsonObject drop = QJsonDocument::fromJson(body).object();
                raindrops << drop;
                // As Raindrop answers: the bookmark, in the collection it went to.
                response = QJsonDocument(QJsonObject{{"result", raindropResult},
                                                     {"item", QJsonObject{{"_id", 99}, {"link", drop.value("link")},
                                                                         {"collection", drop.value("collection")}}}}).toJson();
            } else {
                status = 404;
            }
        } else if (url.path().startsWith("/api/")) {
            // Readwise: 204 for a good token, and a saved article is 201
            // when new and 200 when Reader had it already.
            if (authorization != "Token " + readwiseToken.toUtf8()) {
                status = 401;
                response = R"({"detail":"Invalid token."})";
            } else if (url.path() == "/api/v2/auth/") {
                status = 204;
            } else if (method == "POST" && url.path() == "/api/v3/save/") {
                ++saveRequests;
                const QJsonObject article = QJsonDocument::fromJson(body).object();
                const bool known = std::any_of(saved.begin(), saved.end(), [&](const QJsonObject &s) {
                    return s.value("url") == article.value("url");
                });
                status = known ? 200 : 201;
                if (saveDelayMs > 0) {
                    const QByteArray reply = QJsonDocument(QJsonObject{{"id", "rw1"}, {"url", article.value("url")}}).toJson(QJsonDocument::Compact);
                    const QByteArray answer = "HTTP/1.1 " + QByteArray::number(status) + " OK\r\nContent-Type: application/json\r\n"
                                              "Content-Length: " + QByteArray::number(reply.size()) + "\r\nConnection: close\r\n\r\n" + reply;
                    if (!known)
                        saved << article;
                    QTimer::singleShot(saveDelayMs, socket, [socket, answer] {
                        socket->write(answer);
                        socket->disconnectFromHost();
                    });
                    return;
                }
                if (!known)
                    saved << article;
                response = QJsonDocument(QJsonObject{{"id", "rw1"}, {"url", article.value("url")}}).toJson();
            } else {
                status = 404;
            }
        } else if (holdPictures && url.path().startsWith("/img/")) {
            return;
        } else if (url.path().startsWith("/img/")) {
            // Any picture not set by the test is a small grey square.
            response = files.value(url.path(), placeholder());
            type = "image/png";
            status = response.isEmpty() ? 404 : 200;
        } else if (token != apiKey.toUtf8()) {
            status = 401;
            response = R"({"error_message":"Access Unauthorized"})";
        } else {
            answer(method, url, body, &status, &response, &type);
        }
        const QByteArray message = "HTTP/1.1 " + QByteArray::number(status) + " OK\r\nContent-Type: " + type
                                   + "\r\nContent-Length: " + QByteArray::number(response.size()) + "\r\n" + extra
                                   + "Connection: close\r\n\r\n" + response;
        QTimer::singleShot(url.path() == "/v1/me" ? delayMs + meDelayMs : delayMs, socket, [socket, message] {
            socket->write(message);
            socket->disconnectFromHost();
        });
    }

    static QByteArray placeholder() {
        static const QByteArray png = [] {
            QImage image(8, 8, QImage::Format_RGB32);
            image.fill(Qt::gray);
            QByteArray data;
            QBuffer buffer(&data);
            buffer.open(QIODevice::WriteOnly);
            image.save(&buffer, "PNG");
            return data;
        }();
        return png;
    }

    static QByteArray json(const QJsonValue &value) {
        return value.isArray() ? QJsonDocument(value.toArray()).toJson(QJsonDocument::Compact)
                               : QJsonDocument(value.toObject()).toJson(QJsonDocument::Compact);
    }

    QList<QJsonObject> filtered(const QUrlQuery &query, qint64 feed, qint64 category) const {
        QList<QJsonObject> found;
        const QString search = query.queryItemValue("search", QUrl::FullyDecoded);
        const qint64 after = query.queryItemValue(query.hasQueryItem("after") ? "after" : "published_after").toLongLong();
        if (query.hasQueryItem("feed_id"))
            feed = query.queryItemValue("feed_id").toLongLong();
        if (query.hasQueryItem("category_id"))
            category = query.queryItemValue("category_id").toLongLong();
        for (const QJsonObject &entry : entries) {
            if (query.hasQueryItem("status") && entry.value("status").toString() != query.queryItemValue("status"))
                continue;
            if (query.queryItemValue("starred") == "true" && !entry.value("starred").toBool())
                continue;
            if (feed && entry.value("feed_id").toInteger() != feed)
                continue;
            if (category && entry.value("feed").toObject().value("category").toObject().value("id").toInteger() != category)
                continue;
            // As Miniflux does: a hidden feed's articles are left out.
            if (query.queryItemValue("globally_visible") == "true"
                && (std::any_of(feeds.begin(), feeds.end(), [&](const Feed &f) {
                        return f.hidden && f.id == entry.value("feed_id").toInteger();
                    })
                    || hiddenCategories.contains(entry.value("feed").toObject().value("category").toObject().value("id").toInteger())))
                continue;
            if (!search.isEmpty() && !entry.value("title").toString().contains(search, Qt::CaseInsensitive)
                && !entry.value("content").toString().contains(search, Qt::CaseInsensitive))
                continue;
            const qint64 published = QDateTime::fromString(entry.value("published_at").toString(), Qt::ISODate).toSecsSinceEpoch();
            if (after && published <= after)
                continue;
            if (query.hasQueryItem("before") && published >= query.queryItemValue("before").toLongLong())
                continue;
            found.append(entry);
        }
        const bool oldestFirst = query.queryItemValue("direction") == "asc";
        std::sort(found.begin(), found.end(), [oldestFirst](const QJsonObject &a, const QJsonObject &b) {
            return oldestFirst ? a.value("published_at").toString() < b.value("published_at").toString()
                               : a.value("published_at").toString() > b.value("published_at").toString();
        });
        return found;
    }

    void answer(const QString &method, const QUrl &url, const QByteArray &body, int *status, QByteArray *response,
                QByteArray *type) {
        const QString path = url.path();
        // Read as Miniflux reads it, in Go: a bare + is a space.
        const QUrlQuery query(url.query(QUrl::FullyEncoded).replace('+', QStringLiteral("%20")));
        const QJsonObject request = QJsonDocument::fromJson(body).object();
        static const QRegularExpression number("/([0-9]+)");
        const qint64 id = number.match(path).captured(1).toLongLong();
        if (meStatus != 0 && path == "/v1/me") {
            *status = meStatus;
            *response = R"({"error_message":"bad gateway"})";
            return;
        }
        if (failWrites && method != "GET") {
            *status = failStatus;
            *response = R"({"error_message":"store: unable to update"})";
            return;
        }
        if (method == "GET" && path == "/v1/me") {
            *response = QJsonDocument(QJsonObject{{"id", userId}, {"username", "reader"}}).toJson(QJsonDocument::Compact);
        } else if (method == "GET" && path == "/v1/categories") {
            QJsonArray array;
            for (const auto &[categoryId, title] : categories)
                array.append(QJsonObject{{"id", categoryId}, {"title", title}, {"hide_globally", hiddenCategories.contains(categoryId)}});
            *response = json(array);
        } else if (method == "GET" && path == "/v1/feeds") {
            QJsonArray array;
            for (const Feed &feed : feeds)
                array.append(QJsonObject{{"id", feed.id},
                                         {"title", feed.title},
                                         {"feed_url", feed.url},
                                         {"site_url", this->url() + "/site/" + QString::number(feed.id)},
                                         {"crawler", feed.crawler},
                                         {"parsing_error_count", feed.error.isEmpty() ? 0 : 3},
                                         {"parsing_error_message", feed.error},
                                         {"disabled", feed.disabled},
                                         {"scraper_rules", feed.scraper},
                                         {"hide_globally", feed.hidden},
                                         {"password", feed.secret},
                                         {"cookie", feed.secret},
                                         {"category", QJsonObject{{"id", feed.category}}}});
            *response = json(array);
        } else if (method == "GET" && path.startsWith("/v1/categories/") && path.endsWith("/feeds")) {
            QJsonArray array;
            for (const Feed &feed : feeds)
                if (feed.category == id)
                    array.append(QJsonObject{{"id", feed.id}, {"title", feed.title}});
            *response = json(array);
        } else if (method == "GET" && path == "/v1/feeds/counters") {
            QJsonObject unreads, reads;
            for (const QJsonObject &entry : entries) {
                const QString key = QString::number(entry.value("feed_id").toInteger());
                QJsonObject &counts = entry.value("status").toString() == "unread" ? unreads : reads;
                counts.insert(key, counts.value(key).toInt() + 1);
            }
            *response = json(QJsonObject{{"unreads", unreads}, {"reads", reads}});
        } else if (method == "GET" && (path == "/v1/entries" || path == "/v1/entries/ids")) {
            const QList<QJsonObject> found = filtered(query, 0, 0);
            const int offset = query.queryItemValue("offset").toInt();
            const int limit = query.hasQueryItem("limit") ? query.queryItemValue("limit").toInt() : 100;
            QJsonArray page, ids;
            for (int i = offset; i < std::min<int>(found.size(), offset + limit); ++i) {
                page.append(found[i]);
                ids.append(found[i].value("id"));
            }
            *response = json(path.endsWith("/ids") ? QJsonObject{{"total", found.size()}, {"entry_ids", ids}}
                                                   : QJsonObject{{"total", found.size()}, {"entries", page}});
        } else if (method == "GET" && path == QStringLiteral("/v1/entries/%1").arg(id)) {
            if (const QJsonObject *entry = find(id)) {
                *response = json(*entry);
            } else {
                *status = 404;
                *response = R"({"error_message":"resource not found"})";
            }
        } else if (method == "PUT" && path == "/v1/entries") {
            for (const QJsonValue &value : request.value("entry_ids").toArray()) {
                if (QJsonObject *entry = find(value.toInteger())) {
                    if (request.contains("status"))
                        entry->insert("status", request.value("status"));
                    if (request.contains("starred"))
                        entry->insert("starred", request.value("starred"));
                }
            }
            *status = 204;
        } else if (method == "GET" && path.endsWith("/icon")) {
            if (id != 10) {
                *status = 404;
                *response = R"({"error_message":"Not found"})";
                return;
            }
            *response = json(QJsonObject{{"id", 1}, {"mime_type", "image/png"},
                                         {"data", "image/png;base64," + QString::fromLatin1(placeholder().toBase64())}});
        } else if (method == "GET" && path.endsWith("/fetch-content")) {
            *response = json(QJsonObject{{"content", fullContent}});
        } else if (method == "PUT" && path.endsWith("/mark-all-as-read")) {
            for (QJsonObject &entry : entries) {
                const bool matches = path.startsWith("/v1/users/")
                    || (path.startsWith("/v1/feeds/") && entry.value("feed_id").toInteger() == id)
                    || (path.startsWith("/v1/categories/")
                        && entry.value("feed").toObject().value("category").toObject().value("id").toInteger() == id);
                if (matches)
                    entry.insert("status", "read");
            }
            *status = 204;
        } else if (method == "PUT" && path.endsWith("/refresh")) {
            // Forced, as Miniflux 2.3.5 does it: the articles stored go
            // through again, from the site with the crawler, or the feed.
            if (query.queryItemValue("force") == "true")
                for (const Feed &feed : feeds)
                    if (feed.id == id)
                        for (QJsonObject &entry : entries)
                            if (entry.value("feed_id").toInteger() == id)
                                entry.insert("content", (feed.crawler ? "<p>Full text of " : "<p>First paragraph of ")
                                                            + entry.value("title").toString() + ".</p>");
            *status = 204;
        } else if (method == "POST" && path == "/v1/categories") {
            const QString title = request.value("title").toString();
            for (const auto &category : categories)
                if (category.second == title) {
                    *status = 400;
                    *response = R"({"error_message":"This category already exists."})";
                    return;
                }
            const qint64 newId = 50 + categories.size();
            categories.append({newId, title});
            *status = 201;
            *response = json(QJsonObject{{"id", newId}, {"title", title}});
        } else if (method == "PUT" && path.startsWith("/v1/categories/")) {
            for (const auto &category : categories)
                if (category.first != id && category.second == request.value("title").toString()) {
                    *status = 400;
                    *response = R"({"error_message":"This category already exists."})";
                    return;
                }
            for (auto &category : categories)
                if (category.first == id)
                    category.second = request.value("title").toString();
            *status = 201;
            *response = json(QJsonObject{{"id", id}, {"title", request.value("title").toString()}});
        } else if (method == "DELETE" && path.startsWith("/v1/categories/")) {
            // As Miniflux does: the category's feeds go with it.
            categories.removeIf([id](const auto &category) { return category.first == id; });
            feeds.removeIf([id](const Feed &feed) { return feed.category == id; });
            *status = 204;
        } else if (method == "PUT" && path.startsWith("/v1/feeds/")) {
            for (Feed &feed : feeds)
                if (feed.id == id) {
                    feed.category = request.value("category_id").toInteger(feed.category);
                    feed.crawler = request.value("crawler").toBool(feed.crawler);
                    feed.title = request.value("title").toString(feed.title);
                    feed.url = request.value("feed_url").toString(feed.url);
                    feed.scraper = request.value("scraper_rules").toString(feed.scraper);
                    feed.hidden = request.value("hide_globally").toBool(feed.hidden);
                    feed.disabled = request.value("disabled").toBool(feed.disabled);
                }
            *status = 201;
            *response = json(QJsonObject{{"id", id}});
        } else if (method == "POST" && path == "/v1/feeds") {
            const QString feedUrl = request.value("feed_url").toString();
            if (!feedUrl.endsWith("/feed")) {
                *status = 500;
                *response = R"({"error_message":"parser: unable to detect feed format"})";
                return;
            }
            const qint64 newId = 100 + feeds.size();
            feeds.append({newId, "New Feed", request.value("category_id").toInteger(1), feedUrl});
            *status = 201;
            *response = json(QJsonObject{{"feed_id", newId}});
        } else if (method == "POST" && path == "/v1/discover") {
            // A site offers its feed and its comments, as Miniflux 2.3.6
            // reports them; a page without feeds is a 404.
            const QString site = request.value("url").toString();
            if (site.contains("nothing")) {
                *status = 404;
                *response = R"({"error_message":"resource not found"})";
                return;
            }
            *response = json(QJsonArray{
                QJsonObject{{"title", "Example Blog"}, {"url", site + "/feed"}, {"type", "rss"}},
                QJsonObject{{"title", "Example Blog: comments"}, {"url", site + "/comments/feed"}, {"type", "atom"}}});
        } else if (method == "DELETE" && path.startsWith("/v1/feeds/")) {
            feeds.removeIf([id](const Feed &feed) { return feed.id == id; });
            entries.removeIf([id](const QJsonObject &entry) { return entry.value("feed_id").toInteger() == id; });
            *status = 204;
        } else if (method == "GET" && path == "/v1/export") {
            *type = "text/xml";
            *response = "<?xml version=\"1.0\"?><opml version=\"2.0\"><body/></opml>";
        } else if (method == "POST" && path == "/v1/import") {
            imported = body;
            *status = 201;
            *response = R"({"message":"Feeds imported successfully"})";
        } else {
            *status = 404;
            *response = R"({"error_message":"Not found"})";
        }
    }

    QTcpServer m_server;
    QHash<QTcpSocket *, QByteArray> m_buffers;
};
