#pragma once

#include <QNetworkAccessManager>

#include <QDateTime>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QNetworkReply>
#include <QPointer>
#include <QQuickItem>
#include <QSet>
#include <QTimer>
#include <QVariantMap>

#include "articlehtml.h"
#include "ai.h"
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
    // Marks and stars waiting to reach the server, offline or while it fails.
    Q_PROPERTY(int waiting READ waiting NOTIFY waitingChanged)
    // A sync found the counts moved while the list was held still, under an
    // article or scrolled down: newer articles wait for loadNewArticles.
    Q_PROPERTY(bool listStale READ listStale NOTIFY listStaleChanged)
    // What is kept to read offline: {articles, bytes, measured}.
    Q_PROPERTY(QVariantMap storage READ storage NOTIFY storageChanged)
    // The places an article can be saved to (Integrations): each as {id,
    // name, connected, isDefault}; Raindrop also with its collection.
    Q_PROPERTY(QVariantList services READ services NOTIFY servicesChanged)
    // Where W saves, by id, or empty when none is connected; and its name.
    Q_PROPERTY(QString saveTarget READ saveTarget NOTIFY servicesChanged)
    Q_PROPERTY(QString saveTargetName READ saveTargetName NOTIFY servicesChanged)
    // At least one is connected, so W and the rail's Save show.
    Q_PROPERTY(bool canSave READ canSave NOTIFY servicesChanged)
    // The keys that save (W) and save somewhere else (Shift+W), as the
    // reader set them on the Integrations sheet, in portable text.
    Q_PROPERTY(QString saveShortcut READ saveShortcut NOTIFY shortcutsChanged)
    Q_PROPERTY(QString pickShortcut READ pickShortcut NOTIFY shortcutsChanged)
    // Raindrop's collections, as last fetched: {id, title}.
    Q_PROPERTY(QVariantList raindropCollections READ raindropCollections NOTIFY raindropCollectionsChanged)
    // The AI providers a TL;DR can come from, each {id, name, connected,
    // active, model, models, unavailable}; and whether T can summarize.
    Q_PROPERTY(QVariantList aiProviders READ aiProviders NOTIFY aiChanged)
    Q_PROPERTY(bool canSummarize READ canSummarize NOTIFY aiChanged)
    // How a TL;DR reads: "points" (a sentence and key points) or "paragraph".
    Q_PROPERTY(QString summaryStyle READ summaryStyle NOTIFY aiChanged)
    // The open article's TL;DR: {text, loading, error}, empty when there is
    // none to show.
    Q_PROPERTY(QVariantMap summary READ summary NOTIFY summaryChanged)

    Q_PROPERTY(SourceModel *sources READ sources CONSTANT)
    Q_PROPERTY(int sourceIndex READ sourceIndex NOTIFY listChanged)
    Q_PROPERTY(QString listTitle READ listTitle NOTIFY listChanged)
    Q_PROPERTY(QString searchText READ searchText NOTIFY listChanged)
    // Names the list shown: a confirmation asked about one list acts only
    // if it is still the one shown.
    Q_PROPERTY(QString listKey READ listKey NOTIFY listChanged)
    Q_PROPERTY(qint64 listFeedId READ listFeedId NOTIFY listChanged)
    // Another source is chosen but its articles haven't arrived: what is
    // listed is still the old one's, so actions on "this list" wait.
    Q_PROPERTY(bool listPending READ listPending NOTIFY listChanged)
    Q_PROPERTY(bool listSwitching READ listSwitching NOTIFY listChanged)
    Q_PROPERTY(bool listIsFeed READ listIsFeed NOTIFY listChanged)
    // Every list but Starred and a search shows only unread articles,
    // unless All is chosen: one choice for them all, kept across restarts.
    Q_PROPERTY(bool showAll READ showAll WRITE setShowAll NOTIFY showAllChanged)
    Q_PROPERTY(bool listFiltersRead READ listFiltersRead NOTIFY listChanged)
    // The category for feeds given none, shown as Uncategorized, or 0: the
    // server's own, not to be renamed or deleted.
    Q_PROPERTY(qint64 uncategorizedId READ uncategorizedId NOTIFY categoriesChanged)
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
    // The article shows the full text fetched from its site, not the feed's.
    Q_PROPERTY(bool showingFullContent READ showingFullContent NOTIFY articleChanged)
    Q_PROPERTY(int imageWidth READ imageWidth WRITE setImageWidth NOTIFY imageWidthChanged)
    // How a picture on its way is drawn, from the theme: {fill, ink, radius}.
    Q_PROPERTY(QVariantMap placeholder READ placeholder WRITE setPlaceholder NOTIFY placeholderChanged)
    // The reading type's size, a share of the desktop's (Ctrl +, - and 0).
    Q_PROPERTY(double readingScale READ readingScale WRITE setReadingScale NOTIFY readingScaleChanged)
    // How often, in minutes, the lists come up to date from Miniflux while
    // Paper is open: 5, 15, 30 or 60, or 0 for only when it opens.
    // How many panes 1, 2 and 3 last chose, kept across restarts.
    Q_PROPERTY(int panes READ panes WRITE setPanes NOTIFY panesChanged)
    Q_PROPERTY(int syncMinutes READ syncMinutes WRITE setSyncMinutes NOTIFY syncMinutesChanged)
    // The article list sits still at its top, so a sync may replace it;
    // the window says so.
    Q_PROPERTY(bool listResting READ listResting WRITE setListResting NOTIFY listRestingChanged)
    // The categories folded in the sources, by id.
    Q_PROPERTY(QVariantList folded READ folded NOTIFY foldedChanged)
    // The last Mark as Read can still be taken back (Z).
    Q_PROPERTY(bool undoable READ undoable NOTIFY undoableChanged)
    // AI assistants may ask what is open and open articles, through
    // `paper-reader --mcp`. Off until the reader turns it on.
    Q_PROPERTY(bool mcpEnabled READ mcpEnabled WRITE setMcpEnabled NOTIFY mcpEnabledChanged)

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
    // The source chosen, which shows at once; the list beside it changes
    // only when that source's articles have arrived.
    int sourceIndex() const { return m_viewPending ? m_pending.index : m_sourceIndex; }
    QString listTitle() const;
    QString searchText() const { return m_viewPending ? m_pending.search : m_search; }
    bool listIsFeed() const;
    bool showAll() const { return m_showAll; }
    void setShowAll(bool all);
    bool listFiltersRead() const;
    qint64 uncategorizedId() const { return m_uncategorized; }
    QString listKey() const;
    bool listPending() const { return m_viewPending; }
    // On its way to another source or search: the rows shown are another
    // list's. The same list asked for again, another way, is not.
    bool listSwitching() const {
        return m_viewPending && (m_pending.kind != m_kind || m_pending.id != m_kindId || m_pending.search != m_search);
    }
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
    // The article open is being fetched in full; others may be too.
    bool fetchingContent() const { return m_entryIndex >= 0 && m_fetching.contains(m_entryId); }
    bool showingFullContent() const { return m_entryIndex >= 0 && m_fullShown.contains(m_entryId); }
    int imageWidth() const { return m_imageWidth; }
    QVariantMap placeholder() const { return m_placeholder; }
    void setPlaceholder(const QVariantMap &placeholder);
    void setImageWidth(int width);
    double readingScale() const { return m_readingScale; }
    void setReadingScale(double scale);
    int panes() const { return m_panes; }
    void setPanes(int panes);
    int syncMinutes() const { return m_syncMinutes; }
    void setSyncMinutes(int minutes);
    bool listResting() const { return m_listResting; }
    void setListResting(bool resting);
    QVariantList folded() const;
    bool undoable() const { return !m_undoIds.isEmpty(); }
    bool mcpEnabled() const { return m_mcpEnabled; }
    void setMcpEnabled(bool on);
    // The article open, for an assistant: its details, its text as shown
    // (the full text when that is shown), whether that is the full text,
    // and the words where the reader is in it. Empty with none open.
    QJsonObject readingNow() const;

    // Where the server address and key are kept, readable by the user only.
    static QString defaultConfigFile();
    // A file of one account's, in dir: named for its server and user, so
    // another account's is never read as this one's.
    static QString accountFile(const QString &name, const QString &dir, const QUrl &server, qint64 user);

    Q_INVOKABLE void connectToServer(const QString &url, const QString &apiKey);
    // Drops a connection attempt still waiting on the server.
    Q_INVOKABLE void cancelSetup();
    Q_INVOKABLE void reload();
    Q_INVOKABLE void selectSource(int row);
    Q_INVOKABLE void search(const QString &text);
    // Back to the list searched from; with an article, that article open
    // again, at its line, even if it has left the list meanwhile.
    Q_INVOKABLE void clearSearch(qint64 returnTo = 0);
    Q_INVOKABLE void loadMore();
    Q_INVOKABLE void selectEntry(int row);
    Q_INVOKABLE bool nextUnread();
    Q_INVOKABLE void toggleRead();
    Q_INVOKABLE void toggleStar();
    // The same for a row in the list, without opening it (its menu).
    Q_INVOKABLE void toggleReadAt(int row);
    Q_INVOKABLE void toggleStarAt(int row);
    // A row's web page, or empty when it has none.
    Q_INVOKABLE QString entryUrl(int row) const;
    // A row's {unread, starred}, or nothing past the list.
    Q_INVOKABLE QVariantMap entryFlags(int row) const;
    // Marks the list named by `listKey` read, if it is still the one shown.
    Q_INVOKABLE void markAllRead(const QString &listKey);
    Q_INVOKABLE void refresh();
    // The article's web page, for the reader to show (V); empty, and said
    // so, when it has none.
    // Puts an article into the reader's text, drawn whole. Qt draws a long
    // text (over 10,000 characters) only near the view and redraws it in
    // pieces as it scrolls, which shows as text and images arriving late.
    Q_INVOKABLE void showWhole(QQuickItem *text, const QString &html) const;
    Q_INVOKABLE QString originalUrl();
    // Opens the article's web page in the desktop's browser (Shift+V).
    Q_INVOKABLE void openOriginal();
    // The article's link, or the address given, such as the page shown.
    Q_INVOKABLE void copyLink(const QString &url = {});
    // The full text, fetched through Miniflux the first time; again, back
    // to the feed's own (F).
    Q_INVOKABLE void fetchFullContent();
    // Asks Miniflux which feeds an address offers: a feed itself, or the
    // feeds a website links to. Answers with discoverFinished.
    // Both return the request's number, which their answers carry, so a
    // dialog hears only the answers to what it asked.
    Q_INVOKABLE int discover(const QString &url);
    Q_INVOKABLE void cancelDiscover() { ++m_discoverGeneration; }
    Q_INVOKABLE int subscribe(const QStringList &urls, qint64 categoryId);
    Q_INVOKABLE void unsubscribe(qint64 feedId);
    // Categories. A new one is answered by categoryCreated with the same
    // request. Miniflux deletes a category's feeds with it, so only an empty
    // one is deleted.
    Q_INVOKABLE int createCategory(const QString &title);
    // Answered by categoryRenamed with the same request number.
    Q_INVOKABLE int renameCategory(qint64 id, const QString &title);
    Q_INVOKABLE void deleteCategory(qint64 id);
    Q_INVOKABLE bool categoryEmpty(qint64 id) const;
    Q_INVOKABLE void moveFeed(qint64 feedId, qint64 categoryId);
    // Everything in a feed or category marked read, shown or not.
    Q_INVOKABLE void markSourceRead(int kind, qint64 id);
    // Every article in the list published before the one open.
    // Older than the article open, or than the row given.
    Q_INVOKABLE void markOlderRead(int row = -1);
    // Puts back as unread what the last Mark as Read changed.
    Q_INVOKABLE void undoMarkRead();
    // The list again, without asking Miniflux to fetch the feeds, every
    // syncMinutes and when the window comes back after as long: the
    // counts, and the articles when none is open.
    Q_INVOKABLE void refreshQuietly();
    Q_INVOKABLE void setFolded(qint64 categoryId, bool folded);
    // A source's own way of listing: {oldestFirst}.
    Q_INVOKABLE QVariantMap listOptions(int kind, qint64 id) const;
    Q_INVOKABLE void setListOption(int kind, qint64 id, const QString &name, bool on);
    // A feed's settings as Miniflux has them: title, feedUrl, siteUrl,
    // scraperRules, disabled, hideGlobally (kept out of Inbox and Today),
    // and error, why it last couldn't be fetched.
    Q_INVOKABLE QVariantMap feedInfo(qint64 feedId) const;
    // Writes a feed's title, feedUrl, scraperRules, disabled and
    // hideGlobally; answered
    // by feedUpdated with the same request number.
    Q_INVOKABLE int updateFeed(qint64 feedId, const QVariantMap &changes);
    // One feed fetched by Miniflux now, then the sources again.
    Q_INVOKABLE void refreshFeed(qint64 feedId);
    // Where the reader was in an article, kept across restarts: {words, pos,
    // offset}, or empty for its top. An empty place forgets it.
    Q_INVOKABLE QVariantMap place(qint64 entryId) const;
    Q_INVOKABLE void setPlace(qint64 entryId, const QVariantMap &place);
    // The open article's links: {text, url, host}.
    Q_INVOKABLE QVariantList articleLinks() const;
    // Back (-1) or forward (1) through the articles opened this session,
    // leaving each one's read mark as it is; false at either end.
    Q_INVOKABLE bool retrace(int step);
    // The articles opened lately, newest first, kept offline: {id, title,
    // feed, feedIcon}.
    // The articles kept, newest first, at most `limit` of them.
    Q_INVOKABLE QVariantList recentArticles(int limit = 60) const;
    // One of them opened again, in the list shown.
    Q_INVOKABLE void openRecent(qint64 id);
    // Any article opened by its id, as one of them is: from the kept
    // ones, or else from the server, and left read or unread as it was.
    Q_INVOKABLE void openArticle(qint64 id);
    // The server and account signed in, as "server#user".
    QString account() const { return m_client.server().toString() + '#' + QString::number(m_configUser); }
    int mcpGeneration() const { return m_mcpGeneration; }
    // MCP is on for this account and the session an assistant asked in.
    Q_INVOKABLE bool mcpAllows(const QString &account, int generation) const {
        return m_mcpEnabled && account == this->account() && generation == m_mcpGeneration;
    }
    // The open article's feed listed, with the article still open (G F).
    Q_INVOKABLE void showArticleFeed();
    // The article as a Markdown link, after the selection as a quote.
    Q_INVOKABLE void copyMarkdown(const QString &selection, const QString &pageUrl = {}, const QString &pageTitle = {});
    // A web address on the clipboard, alone, or empty.
    Q_INVOKABLE QString clipboardAddress() const;
    // Read and star changes waiting for the server to be reachable.
    Q_INVOKABLE int pendingChanges() const;
    int waiting() const { return m_waitingShown; }
    bool listStale() const { return m_listStale; }
    QVariantMap storage() const;
    // Measured away from the window, so asking never holds it up.
    Q_INVOKABLE void measureStorage();
    // The kept articles and pictures go; the article open, places in
    // articles, unsent changes and the start's list stay.
    Q_INVOKABLE void clearStorage();
    // The list again, keeping the article open, then on to the next unread.
    Q_INVOKABLE void loadNewArticles();
    // The open article's pictures that have arrived: {source, caption,
    // width, height}, source drawn at full size.
    Q_INVOKABLE QVariantList figures() const;
    // Where the words are in the reader's text, case aside, as [start, end]
    // pairs in its own positions, first to last.
    Q_INVOKABLE QVariantList findText(QQuickItem *text, const QString &words) const;
    // The article's headings in the drawn text: {title, position}.
    Q_INVOKABLE QVariantList headings(QQuickItem *text) const;
    // The paragraph holding a text position, as [start, end].
    Q_INVOKABLE QVariantList paragraphAt(QQuickItem *text, int position) const;
    // Where a link within the article lands (section:N), or -1.
    Q_INVOKABLE int anchorPosition(QQuickItem *text, const QString &link) const;
    // Which of figures() the reader's text shows at x, y; -1 for none.
    Q_INVOKABLE int figureAt(QQuickItem *text, qreal x, qreal y) const;
    // Where the article drawn by text has code blocks and table rows, as
    // rects under "code", "rules" and "heads", for the reader to draw.
    Q_INVOKABLE QVariantMap decorations(QQuickItem *text) const;
    // The text of the footnote a note:key link opens.
    Q_INVOKABLE QString footnote(const QString &key) const { return m_sanitized.notes.value(key); }
    // Every note the article cites: {key, number, text}, in order.
    Q_INVOKABLE QVariantList footnotes() const {
        QVariantList list;
        for (int i = 0; i < m_sanitized.notes.size(); ++i) {
            const QString key = QString::number(i);
            list.append(QVariantMap{{"key", key}, {"number", i + 1}, {"text", m_sanitized.notes.value(key)}});
        }
        return list;
    }
    // Every article of the feed in its full text, fetched by Miniflux from
    // its site, or back to the feed's own; the ones stored already too.
    Q_INVOKABLE void setFullText(qint64 feedId, bool on);
    // A link blog's articles open the page they point to (Open Links),
    // kept with the settings: this computer's choice, not the server's.
    Q_INVOKABLE bool opensLinks(qint64 feedId) const { return m_openLinks.contains(feedId); }
    Q_INVOKABLE void setOpensLinks(qint64 feedId, bool on);
    // The page the open article points to, when its feed opens links and
    // it points away from the feed's own site; empty otherwise, so the
    // blog's own posts are read as articles.
    Q_INVOKABLE QString linkedPage() const;
    // Integrations: Readwise Reader ("reader") and Raindrop.io
    // ("raindrop"). A token is checked with the service before it's kept,
    // answered by serviceConnectFinished with the same request number, and
    // kept in the desktop's keyring when there is one.
    QVariantList services() const;
    QString saveTarget() const;
    QString saveTargetName() const;
    bool canSave() const { return !m_tokens.isEmpty(); }
    QVariantList raindropCollections() const { return m_raindropCollections; }
    Q_INVOKABLE int connectService(const QString &id, const QString &token);
    Q_INVOKABLE void disconnectService(const QString &id);
    // A token check let go: its answer, when it comes, is dropped.
    Q_INVOKABLE void cancelServiceConnect();
    // Which service W saves to.
    Q_INVOKABLE void setSaveTarget(const QString &id);
    // AI providers, connected with connectService and an API key like a
    // service; the one T uses, and each one's model.
    QVariantList aiProviders() const;
    bool canSummarize() const { return !activeAi().isEmpty(); }
    Q_INVOKABLE void setAiProvider(const QString &id);
    Q_INVOKABLE void setAiModel(const QString &id, const QString &model);
    // The reader's, whichever account; a TL;DR in the other style no
    // longer shows, and T asks for one in this.
    QString summaryStyle() const { return m_summaryParagraph ? QStringLiteral("paragraph") : QStringLiteral("points"); }
    Q_INVOKABLE void setSummaryStyle(const QString &style);
    // Asks a connected provider for its models again, for the choice.
    Q_INVOKABLE void loadAiModels(const QString &id);
    // T: the open article's TL;DR shown, hidden again, or asked for.
    QVariantMap summary() const;
    Q_INVOKABLE void toggleSummary();
    // The language code TL;DRs are written in ("da"), as Omarchy has it.
    void setLanguage(const QString &code) { m_language = code; }
    QString saveShortcut() const { return m_saveShortcut; }
    QString pickShortcut() const { return m_pickShortcut; }
    // A key press as a shortcut, or empty when it can't be one: a letter,
    // number, symbol or function key, with any modifiers.
    Q_INVOKABLE QString shortcutText(int key, int modifiers) const;
    // A shortcut written another way (Shift+? for ?) as shortcutText has it.
    Q_INVOKABLE QString normalShortcut(const QString &sequence) const;
    // Sets "save" or "pick" to the shortcut. Empty when done, otherwise
    // why not: the other one's key, or a standard one such as Ctrl+C.
    Q_INVOKABLE QString setShortcut(const QString &action, const QString &sequence);
    // Both back to W and Shift+W; written to the config unless only for
    // this run (a saved pair the window finds taken).
    Q_INVOKABLE QString resetShortcuts(bool write = true);
    // Where Raindrop files what W saves: -1 for Unsorted.
    Q_INVOKABLE void setRaindropCollection(qint64 id, const QString &title);
    Q_INVOKABLE void loadRaindropCollections();
    // The open article saved by its link: to a service, and for Raindrop
    // to a collection (-2 for the one chosen, -1 for Unsorted). The answer
    // names that article, whatever is open by then.
    // With a page, the page the reader's browser shows instead of the article.
    Q_INVOKABLE void save(const QString &id, qint64 collection = -2, const QString &collectionTitle = {},
                          const QString &pageUrl = {}, const QString &pageTitle = {});
    // Where a service answers; tests point it at a fake.
    void setServiceServer(const QString &id, const QUrl &server) { m_serviceServers.insert(id, server); }
    // The feed's recent articles fetched from their sites again.
    Q_INVOKABLE void refetchFullText(qint64 feedId);
    // Quits once writes and exports in flight have finished, or after a
    // few seconds; reads still loading are dropped.
    Q_INVOKABLE void quitWhenIdle();
    // Names the smart lists and redraws the article in the new language.
    void retranslate();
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
    void categoryCreated(int request, qint64 id, const QString &error);
    void categoryRenamed(int request, const QString &error);
    void servicesChanged();
    void aiChanged();
    void summaryChanged();
    void shortcutsChanged();
    void raindropCollectionsChanged();
    void serviceConnectFinished(int request, const QString &error);
    // A save the service refused for its token: Reconnect fixes it.
    void serviceNeedsReconnect(const QString &id, const QString &text);
    void fetchingContentChanged();
    void imageWidthChanged();
    void placeholderChanged();
    void readingScaleChanged();
    // Space waited on a page that brought nothing unread.
    void endReached();
    void showAllChanged();
    void syncMinutesChanged();
    void mcpEnabledChanged();
    void panesChanged();
    void waitingChanged();
    void listStaleChanged();
    void storageChanged();
    void listRestingChanged();
    void foldedChanged();
    void undoableChanged();
    // Articles marked read that Z can put back, said in a line.
    void undoOffered(const QString &text);
    void feedUpdated(int request, const QString &error);
    // Something the user should know: an action done, or one that failed.
    void notice(const QString &text, bool error);
    // Each feed as {title, url, type, subscribed}; or why none were found.
    void discoverFinished(int request, const QVariantList &feeds, const QString &error);
    // Empty when every feed was added; otherwise why some weren't. `added`
    // lists the ones that were.
    void subscribeFinished(int request, const QString &error, const QStringList &added);

private:
    struct View {
        Source::Kind kind = Source::Unread;
        qint64 id = 0;
        int index = 0;
        QString search;
        // All, rather than only unread, where the list has the choice.
        bool all = false;
    };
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
    // Writes these settings over the ones saved, keeping the rest.
    QString saveConfig(const QJsonObject &changes) const;

    void loadSources(std::function<void()> then = {});
    void loadEntries(bool reset);
    using IdsCallback = std::function<void(const Miniflux::Reply &reply, const QJsonArray &ids)>;
    // Every unread article the filter names marked read, by id, so the
    // marks can be taken back; `key`, when set, is the list they must
    // still be in.
    void markFilteredRead(Miniflux::EntryFilter filter, const QString &key);
    void markAllByIds(const Miniflux::EntryFilter &filter, QJsonArray ids, const IdsCallback &done);
    void markBatch(const QJsonArray &ids, int from, bool unread, const Miniflux::Callback &done);
    // The rows listed among `ids` shown read or unread, the list's length
    // kept right where reading takes rows out of its filter.
    void applyRead(const QJsonArray &ids, bool unread, bool sameList);
    void clearUndo();
    // Lists that show unread articles only: reading one takes it out.
    bool unreadOnly(const View &view) const;
    void saveShowAll();
    void dropPendingList();
    QString optionsKey(int kind, qint64 id) const { return QStringLiteral("%1:%2").arg(kind).arg(id); }
    void showList(Source::Kind kind, qint64 id, int index, const QString &search);
    Miniflux::EntryFilter entryFilter(const View &view) const;
    View shownView() const { return {m_kind, m_kindId, m_sourceIndex, m_search, m_listAll}; }
    const Source *currentSource() const;
    qint64 todayStart() const;

    // Unread and starred are each written one request at a time per entry;
    // the latest wish wins, and a failure puts back what the server has.
    enum Field { Read, Star };
    struct Write {
        Entry entry;
        bool confirmed = false;
        bool wanted = false;
        bool sending = false;
        // Couldn't reach the server: kept on disk, sent once it answers.
        bool waiting = false;
        // Sent again after waiting; its answer means the counts are stale.
        bool replay = false;
        // The server may have changed since `confirmed` was true of it (the
        // write never arrived, or waited for the account): the wish is sent
        // even when it matches.
        bool uncertain = false;
    };
    void change(int row, Field field, bool value);
    void openRow(int row, bool markRead);
    // Sends the writes named, together where they want the same value,
    // once the server has said the key is still the account's.
    void send(Field field, const QList<qint64> &ids);
    bool verified() const { return m_userId != 0 && m_userId == m_configUser; }
    // Asks the server whose the key is, when that isn't known yet.
    void verify(std::function<void()> then = {});
    bool m_verifying = false;
    // The lists wait for the account's answer, and load once it comes.
    bool m_listsWaitAccount = false;
    bool accountReady();
    QList<std::function<void()>> m_afterVerify;
    // A write the server failed for a while (5xx, 408, 429): tried again
    // with the next answer that works.
    bool m_retryWrites = false;
    static constexpr int MinRetryDelay = 15 * 1000;
    static constexpr int MaxRetryDelay = 5 * 60 * 1000;
    int m_retryDelay = MinRetryDelay;
    // Refuses a bulk mark while single ones wait: it would run ahead of them.
    bool bulkBlocked(bool replay);
    // Holds quitting until a write or export in flight has finished.
    std::shared_ptr<void> hold();
    void adjustCounts(const Entry &entry, QPair<bool, bool> before, QPair<bool, bool> after);
    void showArticle();
    void renderArticle();
    void clearArticle();
    void refreshNext();
    void writeExport(const QUrl &target);
    void loadIcons(const QList<Source> &rows);
    // The pictures in the articles listed, fetched into the disk cache
    // before they are opened, a few at a time.
    void prefetchImages();
    void prefetchNext();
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
    // The list's length in rows: the server's total, plus the rows that
    // have left its filter since (read in Unread, unstarred in Starred).
    int m_total = 0;
    int m_departed = 0;
    // Rows put in the list from history or kept open over a reload: not
    // the server's, so they never count toward where the next page starts.
    QSet<qint64> m_insertedRows;
    QHash<qint64, Write> m_writes[2];
    int m_sending = 0;
    bool m_moreWanted = false;
    bool m_advanceWanted = false;
    int m_held = 0;
    bool m_quitting = false;
    bool m_quitWarned = false;
    int m_quitAttempt = 0;
    // The list last loaded: a new one shows once its articles arrive, and
    // if they can't, this one comes back.
    // The list asked for, while the one shown (m_kind, m_kindId, m_search,
    // m_sourceIndex) stays with its rows until it arrives.
    View m_pending;
    bool m_viewPending = false;
    // Bumped when a list replaces the rows, so departures from the rows
    // shown are counted whatever else is loading.
    int m_shownGeneration = 0;
    // Bumped by every write sent or answered: a page or counts fetched
    // across one may predate it, and are fetched again.
    int m_writeEpoch = 0;
    // Mark All is in flight: single writes wait for it, and it for them.
    bool m_bulk = false;
    QList<std::function<void()>> m_afterWrites;
    void whenWritesSettle(std::function<void()> then);
    void writesSettled();
    // The flags the counts reflect for entries with writes in flight.
    QHash<qint64, QPair<bool, bool>> m_flags;
    void setFlag(Field field, const Entry &meta, bool value);
    // The session a file chooser was opened in.
    int m_pickerSession = 0;
    bool m_loading = false;
    // Bumped by every new list, so a page that arrives late is dropped.
    int m_listGeneration = 0;
    int m_sourceGeneration = 0;
    QList<std::function<void()>> m_sourceWaiters;
    // Each connected service's token, by id; where each answers.
    QHash<QString, QString> m_tokens;
    QHash<QString, QUrl> m_serviceServers{{QStringLiteral("reader"), QUrl(QStringLiteral("https://readwise.io"))},
                                          {QStringLiteral("raindrop"), QUrl(QStringLiteral("https://api.raindrop.io"))}};
    QString m_saveTarget;
    QString shortcutRefusal(const QString &text) const;
    QString storeShortcuts(const QString &save, const QString &pick, bool write);
    QString m_saveShortcut = QStringLiteral("W");
    QString m_pickShortcut = QStringLiteral("Shift+W");
    qint64 m_raindropCollection = -1;
    QString m_raindropCollectionTitle;
    QVariantList m_raindropCollections;
    int m_serviceRequest = 0;
    QNetworkAccessManager m_serviceNetwork;
    // A call to a service's API with this token: the answer's status, its
    // JSON, why it failed (ready to show, or empty), and whether it timed
    // out, so a save that may have landed isn't called failed.
    struct ServiceReply {
        int status = 0;
        QJsonDocument json;
        QString error;
        bool timedOut = false;
    };
    void askService(const QString &id, const QByteArray &verb, const QString &path, const QByteArray &body,
                    const QString &token, std::function<void(const ServiceReply &)> done);
    static QString serviceName(const QString &id);
    // Secrets: in the keyring when there is one (the real config only),
    // otherwise in the config file. Each is named by its config key.
    bool m_useKeyring = false;
    QSet<QString> m_keyringKeys;
    QString keyringAccount(const QString &key) const;
    static QString tokenKey(const QString &id);
    static QJsonValue keyringList(const QSet<QString> &keys);
    bool stageSecret(const QString &key, const QString &value, const QString &account, QSet<QString> &keys,
                     QJsonObject &changes, QString *previous = nullptr) const;
    void unstageSecret(const QString &key, const QString &account, const QString &previous);
    // A secret to take out of the keyring; known when the settings said it
    // was there, so one that can't be removed is tried again later.
    struct Retired {
        QString account;
        QString key;
        bool known = false;
    };
    QJsonObject accountChanges(QSet<QString> &keys, QList<Retired> &retire) const;
    // Removes them; the known ones the keyring wouldn't let go are kept in
    // the settings (names only, never the secrets) and tried again at each
    // start and each removal, until they go or the same key is back.
    void retireSecrets(const QList<Retired> &secrets);
    void retryRetired();
    QJsonArray m_retiring;
    // Where the Miniflux key is kept in the keyring.
    QString m_apiKeyAccount;
    // Services connected, but whose token is in a keyring that isn't open.
    QSet<QString> m_unavailable;
    int m_collectionsGeneration = 0;
    QString loadSecret(const QJsonObject &config, const QString &key, const QString &account);
    // The changes to save with the config: the secret itself, or a note
    // that the keyring has it.

    // Changes to feeds and categories, refreshes included, one at a time.
    // Miniflux writes a feed's whole row each time, so two at once can undo
    // each other, and a category is checked empty on the server only once
    // every move into it has landed.
    using Step = std::function<void(std::function<void()> next)>;
    QList<Step> m_structure;
    bool m_structureBusy = false;
    void structural(Step step);
    void runStructure();
    std::function<void()> m_refreshDone;
    // Each feed's articles as last fetched from the server, bumped when its
    // text changes there, so a full text fetched before is dropped.
    QHash<qint64, int> m_feedRevision;
    void reloadFeedTexts(qint64 feedId, std::function<void()> then);
    void fetchRecentInFull(qint64 feedId, const QString &title, std::function<void()> next);
    // The feed of each article whose full text was fetched by hand.
    QHash<qint64, qint64> m_contentFeed;

    bool m_refreshing = false;
    QList<qint64> m_refreshQueue;
    int m_refreshRunning = 0;
    QStringList m_refreshFailures;

    int m_entryIndex = -1;
    qint64 m_entryId = 0;
    ArticleHtml::Sanitized m_sanitized;
    QString m_articleHtml;
    QSet<qint64> m_fetching;
    // Each article's full text once fetched, and the feed's own, so F
    // switches between them without asking again; and those showing it.
    QHash<qint64, QString> m_fullContent;
    QHash<qint64, QString> m_feedContent;
    QSet<qint64> m_fullShown;
    void showContent(qint64 id, bool full);
    int m_imageWidth = 680;
    QHash<QUrl, QSize> m_imageSizes;
    // Pictures that couldn't be fetched or read, left out until tried again.
    QSet<QUrl> m_imageFailed;
    // What the open article's pictures take, decoded.
    qsizetype m_articlePictureBytes = 0;
    QVariantMap m_placeholder;
    double m_readingScale = 1.0;
    // Unread or All as chosen, and as the list shown was loaded: they
    // differ while the list asked for is on its way.
    bool m_showAll = false;
    bool m_listAll = false;
    // The server's category for feeds given none, shown as Uncategorized.
    qint64 m_uncategorized = 0;
    int m_syncMinutes = 15;
    bool m_mcpEnabled = false;
    // Bumped each time MCP is turned off or another account signs in, so an
    // answer begun before isn't sent after, even once MCP is on again.
    int m_mcpGeneration = 0;
    int m_panes = 3;
    // Fires syncMinutes after the lists last loaded.
    QTimer *m_syncTimer = nullptr;
    void markLoaded();
    void syncNow();
    bool m_listResting = true;
    int m_waitingShown = 0;
    // Opened without its text: marked read once the text comes.
    qint64 m_readWhenText = 0;
    // Shown in full though the feed's version never came: F back says so.
    QSet<qint64> m_feedMissing;
    void noteWaiting();
    // The desktop says the network is back: the account is checked and
    // what waited goes at once, without waiting for a sync.
    void networkReturned();
    // A sync came while the list was scrolled or loading: its articles
    // load again once it's back at the top.
    bool m_listStale = false;
    bool m_nextAfterReload = false;
    qint64 m_storageBytes = -1;
    qint64 m_pictureBytes = 0;
    int m_storageRequest = 0;
    // The rows before loadNewArticles, to tell what came.
    QSet<qint64> m_beforeReload;
    // Space's wait for new articles ends with the reload it asked for.
    void cancelNextAfterReload();
    void setListStale(bool stale);
    friend class PaperTests;
    QSet<qint64> m_folded;
    // Each source's listing options, by optionsKey.
    QJsonObject m_listOptions;
    // What the last Mark as Read changed, and the list it was in.
    QJsonArray m_undoIds;
    QString m_undoKey;
    QTimer *m_undoTimer = nullptr;
    // When the lists were last loaded, for refreshQuietly.
    QDateTime m_lastLoad;
    // Each feed as Miniflux last described it.
    QHash<qint64, QJsonObject> m_feedJson;
    int m_feedRequest = 0;
    // Places in articles, by entry id, with the server they belong to,
    // written to the cache a moment after they change and on quitting.
    QString m_cacheDir;
    // Where what must survive a cleared cache lives: changes not yet sent.
    QString m_stateDir;
    QJsonObject m_places;
    QTimer *m_placesTimer = nullptr;
    bool m_placesDirty = false;
    void loadPlaces();
    void savePlaces();
    // Feeds whose articles open the page they point to.
    QSet<qint64> m_openLinks;
    // What the window showed last, kept in the cache so the next start
    // shows it at once while the server is asked: the sources, the feeds as
    // Miniflux described them, the list and its first page.
    bool m_startReady = false;
    QJsonArray m_startFeeds;
    QJsonObject m_startList;
    QTimer *m_startTimer = nullptr;
    void loadStart();
    bool saveStart();
    // A file of this account's alone, in the cache or in app state, or
    // empty before the account is known.
    QString accountFile(const QString &name, const QString &dir) const;
    // Articles opened, newest first, with their full text when fetched:
    // what stays readable offline and what Recently opened lists.
    QList<QJsonObject> m_kept;
    // AI: each connected provider's key, the one chosen, each one's model
    // and the models it offers; providers whose key is in a locked keyring.
    QHash<QString, QString> m_aiKeys;
    QSet<QString> m_aiUnavailable;
    QString m_aiProvider;
    QHash<QString, QString> m_aiModels;
    QHash<QString, QStringList> m_aiModelLists;
    bool m_summaryParagraph = false;
    QString activeAi() const;
    int connectAi(const QString &id, const QString &key);
    void disconnectAi(const QString &id);
    QJsonValue aiConfig(const QString &provider, const QHash<QString, QString> &models) const;
    // The request on its way, to abort when its answer is no longer wanted.
    QNetworkReply *askAi(const QString &id, const Ai::Request &request, int timeout, std::function<void(const ServiceReply &)> done);
    // Each article's TL;DR, kept with the article; those hidden again with
    // T; the article being summarized; and what went wrong for each.
    // Each summary keeps a fingerprint of the text it summed up: after F,
    // or a feed's new text, it no longer shows, and T asks again.
    QHash<qint64, QString> m_summaries;
    QHash<qint64, QString> m_summarySource;
    QSet<qint64> m_summaryHidden;
    // A request on its way: its number, so an answer for one let go (a
    // provider disconnected, a new session) is dropped, and its provider.
    struct SummaryRequest {
        int number = 0;
        QString provider;
        // The text it sums up, as summarySource gives it.
        QString source;
        // Aborted when the request is let go, so one still queued never
        // leaves.
        QPointer<QNetworkReply> reply;
    };
    QHash<qint64, SummaryRequest> m_summarizing;
    int m_summaryRequest = 0;
    QHash<qint64, QString> m_summaryErrors;
    // The text each error was for: shown only over that text.
    QHash<qint64, QString> m_summaryErrorSource;
    void summarize(qint64 id);
    QString summarySource(qint64 id) const;
    bool hasSummary(qint64 id) const;
    void dropSummaryRequests(const std::function<bool(qint64, const SummaryRequest &)> &which);
    // Omarchy's language, which TL;DRs are written in.
    QString m_language;
    QSet<qint64> m_keptFull;
    QTimer *m_keptTimer = nullptr;
    void loadKept();
    bool saveKept();
    void keepArticle(qint64 id);
    // Fresh confirmed flags from the server, into the kept copies.
    void refreshKept(const QJsonArray &rows);
    // Writes the server couldn't be reached for, until it can.
    bool m_pendingOnDisk = false;
    // The last attempt to keep them on disk failed.
    bool m_pendingUnsaved = false;
    bool m_pendingNoticed = false;
    bool m_synced = false;
    void loadPending();
    bool storePending();
    void replayPending();
    // The articles opened this session, and where retracing is in them.
    QList<qint64> m_history;
    int m_historyAt = -1;
    bool showKept(qint64 id);
    // An article from elsewhere put in the list after the one open, with
    // the marks still waiting for the server and the version chosen.
    void insertShown(Entry entry);
    // The next list keeps the article open (G F).
    bool m_keepOpen = false;
    void cacheFlags(const QSet<qint64> &ids, Field field, bool value);
    // A file in the cache, readable by the user only.
    bool writePrivate(const QString &path, const QByteArray &data) const;
    // The account the key belongs to, as last verified, and what changes
    // when it is another: per-feed choices and the cache go.
    qint64 m_configUser = 0;
    void adoptUser(qint64 id);
    void forgetAccount();
    QHash<qint64, QByteArray> m_iconBytes;
    int m_iconRevision = 0;
    void imageDecoded(const QUrl &url, const QImage &image);
    void fetchImage(const QUrl &url);
    QSet<QUrl> m_imageRequests;
    QList<QUrl> m_prefetchQueue;
    QSet<QUrl> m_prefetched;
    int m_prefetching = 0;
    // Feed id to image://article/icon-<id>, and the feeds already asked for.
    QHash<qint64, QString> m_icons;
    // Feed URLs already subscribed to, so discovery can say so.
    QSet<QString> m_feedUrls;
    int m_discoverGeneration = 0;
    int m_subscribeRequest = 0;
    QSet<qint64> m_iconRequests;
    int m_categoryRequest = 0;
    // Each feed's site, where its touch icon is looked for.
    QHash<qint64, QUrl> m_siteUrls;
    // Feeds showing a touch icon, which Miniflux's small one never replaces.
    QSet<qint64> m_sharpIcons;
    void showIcon(qint64 feedId, const QByteArray &bytes, bool sharp, bool keep = true);
    // Where a feed's icon is kept between runs, for this server.
    QString iconFile(qint64 feedId, bool sharp) const;
    void loadTouchIcon(qint64 feedId, QList<QUrl> candidates, int session, QSet<QUrl> tried = {});
};
