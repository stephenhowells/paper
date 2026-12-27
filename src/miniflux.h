#pragma once

#include <QAbstractNetworkCache>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QVariantMap>
#include <QNetworkAccessManager>
#include <QObject>
#include <QUrl>
#include <QUrlQuery>
#include <functional>

#include "cachednetwork.h"

// One entry as the app shows it, parsed from Miniflux's JSON.
struct Entry {
    qint64 id = 0;
    qint64 feedId = 0;
    qint64 categoryId = 0;
    QString title;
    QString feedTitle;
    // The feed's icon as an image URL for QML, once it has loaded.
    QString feedIcon;
    QString url;
    // The publisher's site, as the feed names it.
    QString siteUrl;
    // Where the story is discussed (Hacker News, a forum), when the feed says.
    QString commentsUrl;
    QString author;
    QString content;
    QString excerpt;
    // In a search, the passage with the words searched for, as styled
    // text with them in bold; empty when the words aren't in the text.
    QString matched;
    QString thumbnail;
    QDateTime published;
    int readingTime = 0;
    bool unread = false;
    bool starred = false;
    // Kept for the next start without its text, too long for that cache:
    // a headline to show, not an article to read, until the server sends it.
    bool textMissing = false;

    static Entry fromJson(const QJsonObject &object);
    // Back to Miniflux's shape, with what fromJson reads, for keeping.
    QJsonObject toJson() const;
};

// Talks to a Miniflux server's REST API (https://miniflux.app/docs/api.html).
// Every call is asynchronous: QNetworkAccessManager does the transfer off the
// GUI thread and the callback runs on the caller's thread once it is done, or
// never, when the context object has gone by then.
class Miniflux : public QObject {
    Q_OBJECT

public:
    struct Reply {
        int status = 0;
        QByteArray body;
        QJsonDocument json;
        // Empty on success; otherwise what went wrong, ready to show.
        QString error;
        // The server couldn't be reached at all, rather than refusing.
        bool unreachable = false;
        bool ok() const { return error.isEmpty(); }
    };
    using Callback = std::function<void(const Reply &)>;
    // Long enough for a slow full-content fetch, short enough that a dead
    // connection is reported rather than left spinning.
    static constexpr int TransferTimeout = 30000;
    // The most a fetch from a feed's site may bring: a large photo, with
    // room to spare.
    static constexpr qint64 FetchBytes = 32LL * 1024 * 1024;

    explicit Miniflux(QObject *parent = nullptr);

    // The server's address as the user typed it: with or without a scheme,
    // a trailing slash, or the /v1 of the API.
    void setServer(const QString &url, const QString &apiKey);
    QUrl server() const { return m_server; }
    bool hasServer() const { return m_server.isValid() && !m_apiKey.isEmpty(); }
    QString apiKey() const { return m_apiKey; }
    static QUrl normalizeServer(const QString &url);

    // Which articles to list, in Paper's terms; the client turns it into the
    // server's own query.
    struct EntryFilter {
        bool unreadOnly = false;
        bool starredOnly = false;
        // Leaves out feeds kept out of Unread and Today.
        bool globallyVisible = false;
        qint64 feedId = 0;
        qint64 categoryId = 0;
        // Published after or before these times, in seconds since 1970; 0
        // for no bound.
        qint64 publishedAfter = 0;
        qint64 publishedBefore = 0;
        QString search;
        // Newest first unless oldestFirst; unordered skips sorting at all.
        bool oldestFirst = false;
        bool unordered = false;
        int limit = 0;
        int offset = 0;
    };
    // A feed's settings, in Paper's terms: title, feedUrl, siteUrl,
    // scraperRules, disabled, hideGlobally, crawler, and error when its
    // last fetch failed.
    static QVariantMap feedSettings(const QJsonObject &feed);
    // The category feeds given none go to, or 0: the one Miniflux made
    // with the account, its first, while it still has the name it made it
    // with. Renamed, it is the user's own, and so is a later "All".
    static qint64 uncategorizedId(const QJsonArray &categories);

    // Each answers through done with the server's reply as it came.
    void me(QObject *context, Callback done);
    void categories(QObject *context, Callback done);
    void feeds(QObject *context, Callback done);
    // Unread counts by feed.
    void counters(QObject *context, Callback done);
    // A page of articles: {total, entries}.
    void entries(const EntryFilter &filter, QObject *context, Callback done);
    void entry(qint64 id, QObject *context, Callback done);
    // A page of the matching articles' ids: {total, entry_ids}.
    void entryIds(const EntryFilter &filter, QObject *context, Callback done);
    void setRead(const QJsonArray &ids, bool read, QObject *context, Callback done);
    void setStarred(const QJsonArray &ids, bool starred, QObject *context, Callback done);
    // The article's whole text, fetched from its site: {content}.
    void fetchContent(qint64 id, QObject *context, Callback done);
    // Fetches the feed now; forced, its latest articles are read again.
    void refreshFeed(qint64 id, bool force, QObject *context, Callback done);
    void feedIcon(qint64 feedId, QObject *context, Callback done);
    // The feeds a page links to: [{url, title}].
    void discover(const QString &url, QObject *context, Callback done);
    // Subscribes to a feed, in a category when one is given: {feed_id}.
    void subscribe(const QString &feedUrl, qint64 categoryId, QObject *context, Callback done);
    void unsubscribe(qint64 feedId, QObject *context, Callback done);
    // Changes a feed by Paper's names, as feedSettings gives them, plus
    // categoryId.
    void updateFeed(qint64 feedId, const QVariantMap &changes, QObject *context, Callback done);
    void createCategory(const QString &title, QObject *context, Callback done);
    void renameCategory(qint64 id, const QString &title, QObject *context, Callback done);
    void categoryFeeds(qint64 id, QObject *context, Callback done);
    void deleteCategory(qint64 id, QObject *context, Callback done);
    void importOpml(const QByteArray &opml, QObject *context, Callback done);
    void exportOpml(QObject *context, Callback done);

    // A plain GET of any URL, for images: never carries the API key, since
    // feed images live on other hosts.
    void fetch(const QUrl &url, QObject *context, Callback done);
    // Where fetched images are kept between runs.
    void setImageCache(const QString &directory) { m_images.setCacheDirectory(directory, 512LL * 1024 * 1024); }
    void clearImageCache() {
        if (m_images.cache())
            m_images.cache()->clear();
    }

private:
    static QUrlQuery entryQuery(const EntryFilter &filter, bool ids);
    void get(const QString &path, const QUrlQuery &query, QObject *context, Callback done);
    void put(const QString &path, const QByteArray &json, QObject *context, Callback done, const QUrlQuery &query = {});
    void post(const QString &path, const QByteArray &body, QObject *context, Callback done,
              const QByteArray &contentType = "application/json");
    void remove(const QString &path, QObject *context, Callback done);
    void send(const QByteArray &verb, const QUrl &url, const QByteArray &body, const QByteArray &contentType,
              bool authenticated, QObject *context, Callback done);

    QNetworkAccessManager m_network;
    // Images only: the API's answers are never cached.
    CachedNetwork m_images;
    QUrl m_server;
    QString m_apiKey;
};
