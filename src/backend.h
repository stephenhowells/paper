#pragma once

#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QVariantMap>

#include "articlehtml.h"
#include "articleimages.h"
#include "filepicker.h"
#include "miniflux.h"
#include "models.h"

// The reader's state and every action, exposed to QML as `backend`. It owns
// the Miniflux connection: what is loaded stays readable when the server
// can't be reached, and every action that fails is undone and reported
// through notice() rather than dropped.
class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool configured READ configured NOTIFY configuredChanged)
    Q_PROPERTY(QString serverUrl READ serverUrl NOTIFY configuredChanged)
    Q_PROPERTY(bool connecting READ connecting NOTIFY connectingChanged)
    Q_PROPERTY(QString setupError READ setupError NOTIFY setupErrorChanged)
    Q_PROPERTY(bool offline READ offline NOTIFY offlineChanged)

    Q_PROPERTY(SourceModel *sources READ sources CONSTANT)
    Q_PROPERTY(int sourceIndex READ sourceIndex NOTIFY listChanged)
    Q_PROPERTY(QString listTitle READ listTitle NOTIFY listChanged)
    Q_PROPERTY(QString searchText READ searchText NOTIFY listChanged)
    // Names the list shown: a confirmation asked about one list acts only
    // if it is still the one shown.
    Q_PROPERTY(QString listKey READ listKey NOTIFY listChanged)
    Q_PROPERTY(qint64 listFeedId READ listFeedId NOTIFY listChanged)
    Q_PROPERTY(bool listIsFeed READ listIsFeed NOTIFY listChanged)
    Q_PROPERTY(int listUnread READ listUnread NOTIFY listChanged)
    Q_PROPERTY(QVariantList categories READ categories NOTIFY categoriesChanged)

    Q_PROPERTY(EntryModel *entries READ entries CONSTANT)
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    Q_PROPERTY(bool canLoadMore READ canLoadMore NOTIFY loadingChanged)
    Q_PROPERTY(bool refreshing READ refreshing NOTIFY refreshingChanged)

    Q_PROPERTY(int entryIndex READ entryIndex NOTIFY articleChanged)
    Q_PROPERTY(QVariantMap article READ article NOTIFY articleChanged)
    Q_PROPERTY(QString articleHtml READ articleHtml NOTIFY articleHtmlChanged)
    Q_PROPERTY(bool fetchingContent READ fetchingContent NOTIFY fetchingContentChanged)
    Q_PROPERTY(int imageWidth READ imageWidth WRITE setImageWidth NOTIFY imageWidthChanged)

public:
    // Tests pass a temp config file and a fake file picker.
    explicit Backend(const QString &configFile = {}, FilePicker *picker = nullptr, QObject *parent = nullptr);
    ~Backend() override;

    // Handed to the QML engine, which owns it, as image://article.
    ArticleImages *takeImageProvider();

    bool configured() const { return m_configured; }
    QString serverUrl() const { return m_client.server().toString(); }
    bool connecting() const { return m_connecting; }
    QString setupError() const { return m_setupError; }
    bool offline() const { return m_offline; }

    SourceModel *sources() { return &m_sources; }
    int sourceIndex() const { return m_sourceIndex; }
    QString listTitle() const;
    QString searchText() const { return m_search; }
    bool listIsFeed() const;
    QString listKey() const;
    qint64 listFeedId() const { return listIsFeed() ? m_kindId : 0; }
    int listUnread() const;
    QVariantList categories() const;

    EntryModel *entries() { return &m_entries; }
    bool loading() const { return m_loading; }
    bool canLoadMore() const { return !m_loading && m_entries.rowCount() < m_total; }
    bool refreshing() const { return m_refreshing; }

    int entryIndex() const { return m_entryIndex; }
    QVariantMap article() const;
    QString articleHtml() const { return m_articleHtml; }
    bool fetchingContent() const { return m_fetchingContent; }
    int imageWidth() const { return m_imageWidth; }
    void setImageWidth(int width);

    // Where the server address and key are kept, readable by the user only.
    static QString defaultConfigFile();

    Q_INVOKABLE void connectToServer(const QString &url, const QString &apiKey);
    // Drops a connection attempt still waiting on the server.
    Q_INVOKABLE void cancelSetup();
    Q_INVOKABLE void reload();
    Q_INVOKABLE void selectSource(int row);
    Q_INVOKABLE void search(const QString &text);
    Q_INVOKABLE void clearSearch();
    Q_INVOKABLE void loadMore();
    Q_INVOKABLE void selectEntry(int row);
    Q_INVOKABLE bool nextUnread();
    Q_INVOKABLE void toggleRead();
    Q_INVOKABLE void toggleStar();
    // Marks the list named by `listKey` read, if it is still the one shown.
    Q_INVOKABLE void markAllRead(const QString &listKey);
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void openOriginal();
    Q_INVOKABLE void copyLink();
    Q_INVOKABLE void fetchFullContent();
    // Asks Miniflux which feeds an address offers: a feed itself, or the
    // feeds a website links to. Answers with discoverFinished.
    Q_INVOKABLE void discover(const QString &url);
    Q_INVOKABLE void subscribe(const QStringList &urls, qint64 categoryId);
    Q_INVOKABLE void unsubscribe(qint64 feedId);
    Q_INVOKABLE void importOpml();
    Q_INVOKABLE void exportOpml();

signals:
    void configuredChanged();
    void connectingChanged();
    void setupErrorChanged();
    void offlineChanged();
    void listChanged();
    void categoriesChanged();
    void loadingChanged();
    void refreshingChanged();
    void articleChanged();
    void articleHtmlChanged();
    void fetchingContentChanged();
    void imageWidthChanged();
    // Something the user should know: an action done, or one that failed.
    void notice(const QString &text, bool error);
    // Each feed as {title, url, type, subscribed}; or why none were found.
    void discoverFinished(const QVariantList &feeds, const QString &error);
    // Empty when every feed was added; otherwise why some weren't. `added`
    // lists the ones that were.
    void subscribeFinished(const QString &error, const QStringList &added);

private:
    struct Loaded {
        QList<Source> rows;
        QVariantList categories;
    };

    void setConnecting(bool connecting);
    void setSetupError(const QString &error);
    void setLoading(bool loading);
    void setRefreshing(bool refreshing);
    // Every reply passes through here: a reachable server clears offline.
    bool check(const Miniflux::Reply &reply, const QString &action);
    QString saveConfig(const QString &url, const QString &apiKey) const;

    void loadSources(std::function<void()> then = {});
    void loadEntries(bool reset);
    QUrlQuery entryQuery() const;
    const Source *currentSource() const;
    qint64 todayStart() const;

    void setUnread(int row, bool unread);
    void adjustCounts(const Entry &entry, int unreadDelta, int starredDelta);
    void showArticle();
    void renderArticle();
    void clearArticle();
    void refreshNext();
    void writeExport(const QUrl &target);
    void loadIcons(const QList<Source> &rows);
    // Forgets everything from the previous account, and every answer still
    // on its way from it.
    void resetSession();

    Miniflux m_client;
    // The context of every call to the server: replaced with the account,
    // so a late answer from the old one is never heard.
    QObject *m_session = new QObject(this);
    int m_sessionNumber = 0;
    QPointer<Miniflux> m_probe;
    QString m_configFile;
    QPointer<FilePicker> m_picker;
    ArticleImages *m_ownedImages = nullptr;
    QPointer<ArticleImages> m_images;

    bool m_configured = false;
    bool m_connecting = false;
    QString m_setupError;
    bool m_offline = false;
    qint64 m_userId = 0;

    SourceModel m_sources;
    QVariantList m_categories;
    Source::Kind m_kind = Source::Unread;
    qint64 m_kindId = 0;
    int m_sourceIndex = 0;
    QString m_search;

    EntryModel m_entries;
    int m_total = 0;
    bool m_loading = false;
    // Bumped by every new list, so a page that arrives late is dropped.
    int m_listGeneration = 0;
    int m_sourceGeneration = 0;

    bool m_refreshing = false;
    QList<qint64> m_refreshQueue;
    int m_refreshRunning = 0;
    QStringList m_refreshFailures;

    int m_entryIndex = -1;
    qint64 m_entryId = 0;
    ArticleHtml::Sanitized m_sanitized;
    QString m_articleHtml;
    bool m_fetchingContent = false;
    int m_imageWidth = 680;
    QHash<QUrl, QSize> m_imageSizes;
    QSet<QUrl> m_imageRequests;
    // Feed id to image://article/icon-<id>, and the feeds already asked for.
    QHash<qint64, QString> m_icons;
    // Feed URLs already subscribed to, so discovery can say so.
    QSet<QString> m_feedUrls;
    int m_discoverGeneration = 0;
    QSet<qint64> m_iconRequests;
};
