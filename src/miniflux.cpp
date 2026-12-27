#include <QCoreApplication>
#include "miniflux.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>

#include "articlehtml.h"

Entry Entry::fromJson(const QJsonObject &object) {
    Entry entry;
    entry.id = object.value("id").toInteger();
    entry.feedId = object.value("feed_id").toInteger();
    const QJsonObject feed = object.value("feed").toObject();
    entry.feedTitle = feed.value("title").toString();
    entry.categoryId = feed.value("category").toObject().value("id").toInteger();
    entry.siteUrl = feed.value("site_url").toString();
    entry.commentsUrl = object.value("comments_url").toString();
    entry.title = ArticleHtml::decodeEntities(object.value("title").toString()).simplified();
    entry.url = object.value("url").toString();
    entry.author = object.value("author").toString();
    entry.content = object.value("content").toString();
    // A row kept without its text (too long for a cache) says so by
    // leaving the field out; Miniflux always sends it.
    entry.textMissing = !object.contains("content");
    entry.published = QDateTime::fromString(object.value("published_at").toString(), Qt::ISODateWithMs);
    entry.readingTime = object.value("reading_time").toInt();
    entry.unread = object.value("status").toString() == "unread";
    entry.starred = object.value("starred").toBool();
    entry.excerpt = ArticleHtml::excerpt(entry.content);
    // An image enclosure is the entry's own picture; failing that, its first.
    for (const QJsonValue &value : object.value("enclosures").toArray()) {
        const QJsonObject enclosure = value.toObject();
        const QUrl url(enclosure.value("url").toString());
        if (enclosure.value("mime_type").toString().startsWith("image/")
            && (url.scheme() == "https" || url.scheme() == "http")) {
            entry.thumbnail = url.toString(QUrl::FullyEncoded);
            break;
        }
    }
    if (entry.thumbnail.isEmpty())
        entry.thumbnail = ArticleHtml::firstImage(entry.content, QUrl(entry.url));
    return entry;
}

QJsonObject Entry::toJson() const {
    QJsonObject object{{"id", id}, {"feed_id", feedId}, {"title", title}, {"url", url}, {"author", author},
                       {"published_at", published.toString(Qt::ISODateWithMs)},
                       {"reading_time", readingTime}, {"status", unread ? "unread" : "read"}, {"starred", starred},
                       {"feed", QJsonObject{{"id", feedId}, {"title", feedTitle}, {"site_url", siteUrl},
                                            {"category", QJsonObject{{"id", categoryId}}}}}};
    if (!textMissing)
        object.insert("content", content);
    if (!commentsUrl.isEmpty())
        object.insert("comments_url", commentsUrl);
    // The picture the list showed, so it shows again.
    if (!thumbnail.isEmpty())
        object.insert("enclosures", QJsonArray{QJsonObject{{"url", thumbnail}, {"mime_type", "image/*"}}});
    return object;
}

Miniflux::Miniflux(QObject *parent) : QObject(parent) {}

QUrl Miniflux::normalizeServer(const QString &input) {
    QString text = input.trimmed();
    if (text.isEmpty())
        return {};
    if (!text.contains("://"))
        text.prepend("https://");
    QUrl url(text, QUrl::StrictMode);
    if (!url.isValid() || url.host().isEmpty() || (url.scheme() != "https" && url.scheme() != "http"))
        return {};
    QString path = url.path();
    while (path.endsWith('/'))
        path.chop(1);
    if (path.endsWith("/v1"))
        path.chop(3);
    url.setPath(path);
    url.setQuery(QString());
    url.setFragment(QString());
    return url;
}

void Miniflux::setServer(const QString &url, const QString &apiKey) {
    m_server = normalizeServer(url);
    m_apiKey = apiKey.trimmed();
}

void Miniflux::get(const QString &path, const QUrlQuery &query, QObject *context, Callback done) {
    QUrl url = m_server;
    url.setPath(m_server.path() + "/v1" + path);
    url.setQuery(query);
    send("GET", url, {}, {}, true, context, std::move(done));
}

void Miniflux::put(const QString &path, const QByteArray &json, QObject *context, Callback done, const QUrlQuery &query) {
    QUrl url = m_server;
    url.setPath(m_server.path() + "/v1" + path);
    url.setQuery(query);
    send("PUT", url, json, "application/json", true, context, std::move(done));
}

void Miniflux::post(const QString &path, const QByteArray &body, QObject *context, Callback done,
                    const QByteArray &contentType) {
    QUrl url = m_server;
    url.setPath(m_server.path() + "/v1" + path);
    send("POST", url, body, contentType, true, context, std::move(done));
}

void Miniflux::remove(const QString &path, QObject *context, Callback done) {
    QUrl url = m_server;
    url.setPath(m_server.path() + "/v1" + path);
    send("DELETE", url, {}, {}, true, context, std::move(done));
}

namespace {
QByteArray compact(const QJsonObject &object) {
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}
} // namespace

qint64 Miniflux::uncategorizedId(const QJsonArray &categories) {
    qint64 first = 0;
    QString title;
    for (const QJsonValue &value : categories) {
        const qint64 id = value.toObject().value("id").toInteger();
        if (id > 0 && (first == 0 || id < first)) {
            first = id;
            title = value.toObject().value("title").toString();
        }
    }
    return title == QLatin1String("All") ? first : 0;
}

QVariantMap Miniflux::feedSettings(const QJsonObject &feed) {
    return {{"title", feed.value("title").toString()},
            {"feedUrl", feed.value("feed_url").toString()},
            {"siteUrl", feed.value("site_url").toString()},
            {"scraperRules", feed.value("scraper_rules").toString()},
            {"disabled", feed.value("disabled").toBool()},
            {"hideGlobally", feed.value("hide_globally").toBool()},
            {"crawler", feed.value("crawler").toBool()},
            {"error", feed.value("parsing_error_count").toInt() > 0 ? feed.value("parsing_error_message").toString().simplified()
                                                                    : QString()}};
}

QUrlQuery Miniflux::entryQuery(const EntryFilter &filter, bool ids) {
    QUrlQuery query;
    if (!filter.unordered) {
        query.addQueryItem("order", "published_at");
        query.addQueryItem("direction", filter.oldestFirst ? "asc" : "desc");
    }
    // Its words go encoded, every one: Miniflux reads the query as Go does,
    // and takes a bare + for a space.
    if (!filter.search.isEmpty())
        query.addQueryItem("search", QString::fromLatin1(QUrl::toPercentEncoding(filter.search)));
    if (filter.unreadOnly)
        query.addQueryItem("status", "unread");
    if (filter.starredOnly)
        query.addQueryItem("starred", "true");
    if (filter.globallyVisible)
        query.addQueryItem("globally_visible", "true");
    if (filter.feedId != 0)
        query.addQueryItem("feed_id", QString::number(filter.feedId));
    if (filter.categoryId != 0)
        query.addQueryItem("category_id", QString::number(filter.categoryId));
    // The ids endpoint names published_after "after".
    if (filter.publishedAfter != 0)
        query.addQueryItem(ids ? "after" : "published_after", QString::number(filter.publishedAfter));
    if (filter.publishedBefore != 0)
        query.addQueryItem("before", QString::number(filter.publishedBefore));
    if (filter.limit > 0)
        query.addQueryItem("limit", QString::number(filter.limit));
    if (filter.offset > 0)
        query.addQueryItem("offset", QString::number(filter.offset));
    return query;
}

void Miniflux::me(QObject *context, Callback done) { get("/me", {}, context, std::move(done)); }
void Miniflux::categories(QObject *context, Callback done) { get("/categories", {}, context, std::move(done)); }
void Miniflux::feeds(QObject *context, Callback done) { get("/feeds", {}, context, std::move(done)); }
void Miniflux::counters(QObject *context, Callback done) { get("/feeds/counters", {}, context, std::move(done)); }

void Miniflux::entries(const EntryFilter &filter, QObject *context, Callback done) {
    get("/entries", entryQuery(filter, false), context, std::move(done));
}

void Miniflux::entry(qint64 id, QObject *context, Callback done) {
    get(QStringLiteral("/entries/%1").arg(id), {}, context, std::move(done));
}

void Miniflux::entryIds(const EntryFilter &filter, QObject *context, Callback done) {
    get("/entries/ids", entryQuery(filter, true), context, std::move(done));
}

void Miniflux::setRead(const QJsonArray &ids, bool read, QObject *context, Callback done) {
    put("/entries", compact({{"entry_ids", ids}, {"status", read ? "read" : "unread"}}), context, std::move(done));
}

void Miniflux::setStarred(const QJsonArray &ids, bool starred, QObject *context, Callback done) {
    put("/entries", compact({{"entry_ids", ids}, {"starred", starred}}), context, std::move(done));
}

void Miniflux::fetchContent(qint64 id, QObject *context, Callback done) {
    get(QStringLiteral("/entries/%1/fetch-content").arg(id), {}, context, std::move(done));
}

void Miniflux::refreshFeed(qint64 id, bool force, QObject *context, Callback done) {
    put(QStringLiteral("/feeds/%1/refresh").arg(id), {}, context, std::move(done),
        force ? QUrlQuery{{"force", "true"}} : QUrlQuery());
}

void Miniflux::feedIcon(qint64 feedId, QObject *context, Callback done) {
    get(QStringLiteral("/feeds/%1/icon").arg(feedId), {}, context, std::move(done));
}

void Miniflux::discover(const QString &url, QObject *context, Callback done) {
    post("/discover", compact({{"url", url}}), context, std::move(done));
}

void Miniflux::subscribe(const QString &feedUrl, qint64 categoryId, QObject *context, Callback done) {
    QJsonObject body{{"feed_url", feedUrl}};
    if (categoryId > 0)
        body.insert("category_id", categoryId);
    post("/feeds", compact(body), context, std::move(done));
}

void Miniflux::unsubscribe(qint64 feedId, QObject *context, Callback done) {
    remove(QStringLiteral("/feeds/%1").arg(feedId), context, std::move(done));
}

void Miniflux::updateFeed(qint64 feedId, const QVariantMap &changes, QObject *context, Callback done) {
    static const QList<QPair<QString, QString>> names{{"title", "title"}, {"feedUrl", "feed_url"},
                                                      {"scraperRules", "scraper_rules"}, {"disabled", "disabled"},
                                                      {"hideGlobally", "hide_globally"}, {"crawler", "crawler"},
                                                      {"categoryId", "category_id"}};
    QJsonObject body;
    for (const auto &[ours, theirs] : names)
        if (changes.contains(ours))
            body.insert(theirs, QJsonValue::fromVariant(changes.value(ours)));
    put(QStringLiteral("/feeds/%1").arg(feedId), compact(body), context, std::move(done));
}

void Miniflux::createCategory(const QString &title, QObject *context, Callback done) {
    post("/categories", compact({{"title", title}}), context, std::move(done));
}

void Miniflux::renameCategory(qint64 id, const QString &title, QObject *context, Callback done) {
    put(QStringLiteral("/categories/%1").arg(id), compact({{"title", title}}), context, std::move(done));
}

void Miniflux::categoryFeeds(qint64 id, QObject *context, Callback done) {
    get(QStringLiteral("/categories/%1/feeds").arg(id), {}, context, std::move(done));
}

void Miniflux::deleteCategory(qint64 id, QObject *context, Callback done) {
    remove(QStringLiteral("/categories/%1").arg(id), context, std::move(done));
}

void Miniflux::importOpml(const QByteArray &opml, QObject *context, Callback done) {
    post("/import", opml, context, std::move(done), "application/xml");
}

void Miniflux::exportOpml(QObject *context, Callback done) { get("/export", {}, context, std::move(done)); }

void Miniflux::fetch(const QUrl &url, QObject *context, Callback done) {
    send("GET", url, {}, {}, false, context, std::move(done));
}

void Miniflux::send(const QByteArray &verb, const QUrl &url, const QByteArray &body, const QByteArray &contentType,
                    bool authenticated, QObject *context, Callback done) {
    QNetworkRequest request(url);
    request.setTransferTimeout(TransferTimeout);
    // Qt carries every header across a redirect, so a request with the key
    // only follows one on the same server. Images may move between hosts.
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         authenticated ? QNetworkRequest::SameOriginRedirectPolicy
                                       : QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("Paper/%1 (+https://paper.stephen.im)").arg(QCoreApplication::applicationVersion()));
    if (authenticated) {
        if (!hasServer()) {
            Reply reply;
            reply.error = tr("No server is set up yet.");
            QMetaObject::invokeMethod(context, [done, reply] { done(reply); }, Qt::QueuedConnection);
            return;
        }
        request.setRawHeader("X-Auth-Token", m_apiKey.toUtf8());
        request.setRawHeader("Accept", "application/json");
    }
    if (!contentType.isEmpty())
        request.setHeader(QNetworkRequest::ContentTypeHeader, contentType);

    QNetworkAccessManager &network = authenticated ? m_network : m_images;
    QNetworkReply *reply = verb == "GET" ? network.get(request)
                         : verb == "DELETE" ? network.deleteResource(request)
                                            : network.sendCustomRequest(request, verb, body);
    // A picture or a page from a feed's site has a bound: one larger is
    // dropped as it arrives, never held whole.
    if (!authenticated)
        connect(reply, &QNetworkReply::downloadProgress, reply, [reply](qint64 received, qint64 total) {
            if (received > FetchBytes || total > FetchBytes) {
                reply->setProperty("tooLarge", true);
                reply->abort();
            }
        });
    // A reply whose context is gone still finishes, and is still freed.
    connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
    connect(reply, &QNetworkReply::finished, context, [reply, authenticated, done = std::move(done)] {
        Reply result;
        result.status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (reply->property("tooLarge").toBool()) {
            result.error = tr("The file is too large.");
            done(result);
            return;
        }
        result.body = reply->readAll();
        // Only the API answers in JSON; a picture or a page isn't parsed.
        if (authenticated)
            result.json = QJsonDocument::fromJson(result.body);
        if (result.status == 0 || (reply->error() != QNetworkReply::NoError && result.status < 400)) {
            result.unreachable = true;
            result.error = reply->error() == QNetworkReply::OperationCanceledError
                               ? tr("The server took too long to answer.")
                               : reply->error() == QNetworkReply::HostNotFoundError
                               ? tr("Couldn't find %1.").arg(reply->url().host())
                               : reply->errorString();
        } else if (result.status == 401) {
            result.error = tr("The server didn't accept the API key.");
        } else if (result.status >= 400) {
            // Miniflux explains its refusals in error_message.
            const QString message = result.json.object().value("error_message").toString();
            result.error = !message.isEmpty() ? message : tr("The server answered with error %1.").arg(result.status);
        } else if (authenticated && !result.body.isEmpty() && result.json.isNull()
                   && !reply->header(QNetworkRequest::ContentTypeHeader).toString().contains("xml")) {
            // Miniflux answers in JSON, or XML for an export. Anything else,
            // such as a proxy's sign-in page, is not an answer to trust.
            result.error = tr("The server's answer didn't come from Miniflux.");
        }
        done(result);
    });
}
