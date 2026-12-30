#include "backend.h"
#include "cachednetwork.h"
#include "keyring.h"
#include <QNetworkRequest>
#include <QNetworkReply>

#include <QAbstractTextDocumentLayout>
#include <QTextBlock>
#include <QTextTable>
#include <QBuffer>
#include <QClipboard>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonObject>
#include <QKeySequence>
#include <QSaveFile>
#include <QStandardPaths>
#include <QQuickTextDocument>
#include <QRegularExpression>
#include <QTextCursor>
#include <QTextDocument>
#include <QThreadPool>
#include <QNetworkInformation>
#include <QDirIterator>
#include <QPointer>
#include <QTimer>

namespace {

constexpr int PageSize = 50;
// Marks sent in one request, so a long offline queue goes in a few.
constexpr int WriteBatch = 100;
// Set on code blocks by the reader's style (-qt-user-state).
constexpr int CodeBlockState = 7;
// Pictures fetched ahead: the first few of each article near the one open,
// a few at a time, so they never crowd out the article being read.
constexpr int PrefetchPerArticle = 6;
constexpr int PrefetchAhead = 8;
// Pictures are kept no wider than this, sharp in the widest reading column
// on a high-density screen.
constexpr int DecodedWidth = 2400;
// Pictures fetched and held for one article: a long photo essay's worth.
constexpr int ArticlePictures = 80;
// And the memory they may take, decoded, together.
constexpr qsizetype ArticlePictureBytes = 384LL * 1024 * 1024;
constexpr int PrefetchParallel = 3;
// Feeds refreshed at once: enough to be quick, few enough to be polite.
constexpr int RefreshParallel = 4;
// A TL;DR of a long article can take a model a while to write.
constexpr int SummaryTimeout = 120000;
// Ids asked for, and marked, at a time by Mark All in a filtered list.
constexpr int IdsPage = 10000;
// How long a Mark as Read can be taken back, in ms.
constexpr int UndoTime = 8000;
// The sync intervals offered, in minutes; 0 is only when Paper opens.
bool syncChoice(int minutes) {
    return minutes == 0 || minutes == 5 || minutes == 15 || minutes == 30 || minutes == 60;
}

QString imageKey(const QUrl &url) {
    return QString::fromLatin1(QCryptographicHash::hash(url.toEncoded(), QCryptographicHash::Sha1).toHex());
}

QByteArray json(const QJsonObject &object) {
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

// A reply that answered, but not in the shape Miniflux gives: a proxy's
// sign-in page, say. It counts as a failure, so nothing is changed by it.
Miniflux::Reply expect(Miniflux::Reply reply, bool shaped) {
    if (reply.ok() && !shaped)
        reply.error = Backend::tr("The server's answer didn't come from Miniflux.");
    return reply;
}

// What the startup cache keeps of a feed and an article: what the window
// shows, never what Miniflux keeps for fetching them (passwords, cookies,
// the feed's own address, which can carry a private token).
QJsonObject cachedFeed(const QJsonObject &feed) {
    QJsonObject kept;
    for (const char *key : {"id", "title", "site_url", "crawler", "disabled", "hide_globally", "parsing_error_count",
                            "parsing_error_message"})
        if (feed.contains(key))
            kept.insert(key, feed.value(key));
    kept.insert("category", QJsonObject{{"id", feed.value("category").toObject().value("id")}});
    return kept;
}

QJsonObject cachedEntry(const QJsonObject &entry) {
    QJsonObject kept;
    for (const char *key : {"id", "feed_id", "title", "url", "author", "content", "published_at", "reading_time", "status",
                            "starred", "comments_url"})
        if (entry.contains(key))
            kept.insert(key, entry.value(key));
    QJsonArray pictures;
    for (const QJsonValue &value : entry.value("enclosures").toArray())
        if (value.toObject().value("mime_type").toString().startsWith("image/"))
            pictures.append(QJsonObject{{"url", value.toObject().value("url")}, {"mime_type", value.toObject().value("mime_type")}});
    kept.insert("enclosures", pictures);
    const QJsonObject feed = entry.value("feed").toObject();
    kept.insert("feed", QJsonObject{{"id", feed.value("id")}, {"title", feed.value("title")}, {"site_url", feed.value("site_url")},
                                    {"category", QJsonObject{{"id", feed.value("category").toObject().value("id")}}}});
    return kept;
}

// The startup cache's shape: an older one, or one written before only the
// shown fields were kept, is never read.
constexpr int StartVersion = 2;
// Rows of the list kept for the next start: the first page and those read
// on to, within a bound on their text in bytes as written.
constexpr int StartRowsKept = 150;
constexpr qsizetype StartBytes = 8 * 1024 * 1024;
// An article longer than this keeps its title and flags, not its text.
constexpr qsizetype ArticleBytes = 1024 * 1024;

qsizetype textBytes(const QString &text) {
    return text.toUtf8().size();
}

// One row more for the next start, while there is room.
void keepStartRow(QJsonArray &kept, qsizetype &bytes, const QJsonObject &entry) {
    if (kept.size() >= StartRowsKept)
        return;
    QJsonObject row = cachedEntry(entry);
    qsizetype size = textBytes(row.value("content").toString());
    if (size > ArticleBytes || bytes + size > StartBytes) {
        row.remove("content");
        size = 0;
    }
    bytes += size;
    kept.append(row);
}

// Waits for several calls and runs `done` once the last has answered.
struct Join {
    int pending = 0;
    std::function<void()> done;
    void finishOne() {
        if (--pending == 0 && done)
            done();
    }
};

} // namespace

Backend::Backend(const QString &configFile, FilePicker *picker, QObject *parent)
    : QObject(parent),
      m_configFile(configFile.isEmpty() ? defaultConfigFile() : configFile),
      m_picker(picker),
      m_ownedImages(new ArticleImages),
      m_images(m_ownedImages) {
    // Tests keep their cache beside their config.
    m_cacheDir = configFile.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
                                      : QFileInfo(configFile).absolutePath() + "/cache";
    m_stateDir = configFile.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::StateLocation)
                                      : QFileInfo(configFile).absolutePath() + "/state";
    m_client.setImageCache(m_cacheDir + "/images");
    if (QDir().mkpath(m_cacheDir))
        QFile::setPermissions(m_cacheDir, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    // The list's header shows its source's count.
    connect(&m_sources, &SourceModel::dataChanged, this, &Backend::listChanged);
    // Whether the article open is being fetched in full changes with it,
    // and so does its summary.
    connect(this, &Backend::articleChanged, this, &Backend::fetchingContentChanged);
    connect(this, &Backend::articleChanged, this, &Backend::summaryChanged);
    connect(&m_sources, &SourceModel::modelReset, this, &Backend::listChanged);
    if (m_picker) {
        connect(m_picker, &FilePicker::failed, this, [this](const QString &message) { emit notice(message, true); });
        connect(m_picker, &FilePicker::openSelected, this, [this](const QUrl &url) {
            // Chosen for another server: never send it to this one.
            if (m_pickerSession != m_sessionNumber)
                return;
            QFile file(url.toLocalFile());
            if (!file.open(QIODevice::ReadOnly)) {
                emit notice(tr("Couldn't read %1: %2").arg(url.fileName(), file.errorString()), true);
                return;
            }
            m_client.importOpml(file.readAll(), m_session, [this, busy = hold()](const Miniflux::Reply &reply) {
                if (!check(reply, tr("Couldn't import the subscriptions")))
                    return;
                emit notice(tr("Subscriptions imported."), false);
                loadSources();
            });
        });
        connect(m_picker, &FilePicker::saveSelected, this, [this](const QUrl &target) {
            if (m_pickerSession == m_sessionNumber)
                writeExport(target);
        });
    }

    // Only the real config's secrets go to the keyring; tests keep theirs.
    m_useKeyring = configFile.isEmpty();
    QFile file(m_configFile);
    if (file.open(QIODevice::ReadOnly)) {
        const QJsonObject config = QJsonDocument::fromJson(file.readAll()).object();
        for (const QJsonValue &key : config.value("keyring").toArray())
            m_keyringKeys.insert(key.toString());
        m_configUser = config.value("user_id").toInteger();
        const QString server = Miniflux::normalizeServer(config.value("server").toString()).toString();
        // The key is kept for its account; a key from before accounts
        // were known, under the server alone.
        m_apiKeyAccount = m_configUser ? server + '#' + QString::number(m_configUser) : server;
        QString apiKey = loadSecret(config, "api_key", m_apiKeyAccount);
        if (apiKey.isEmpty() && m_useKeyring && m_keyringKeys.contains("api_key") && m_apiKeyAccount != server) {
            apiKey = Keyring::read(server, "api_key");
            if (!apiKey.isEmpty())
                m_apiKeyAccount = server;
        }
        m_client.setServer(config.value("server").toString(), apiKey);
        m_configured = m_client.hasServer();
        if (!m_configured && m_keyringKeys.contains("api_key"))
            m_setupError = tr("Your Miniflux key is in the desktop's keyring, which isn't open. Unlock it and open Paper "
                              "again, or connect once more to keep the key in Paper's own file.");
        const QString account = server + '#' + QString::number(m_configUser);
        for (const QString &id : {QStringLiteral("reader"), QStringLiteral("raindrop")}) {
            const QString key = tokenKey(id);
            const QString token = loadSecret(config, key, account);
            if (!token.isEmpty())
                m_tokens.insert(id, token);
            else if (m_keyringKeys.contains(key))
                m_unavailable.insert(id); // in a keyring that isn't open
        }
        // AI providers' keys, kept as the services' tokens are.
        for (const QString &id : Ai::providers()) {
            const QString key = "ai_" + id + "_key";
            const QString secret = loadSecret(config, key, account);
            if (!secret.isEmpty())
                m_aiKeys.insert(id, secret);
            else if (m_keyringKeys.contains(key))
                m_aiUnavailable.insert(id);
        }
        const QJsonObject ai = config.value("ai").toObject();
        m_aiProvider = ai.value("provider").toString();
        const QJsonObject models = ai.value("models").toObject();
        for (auto it = models.begin(); it != models.end(); ++it)
            if (Ai::isProvider(it.key()) && !it.value().toString().isEmpty())
                m_aiModels.insert(it.key(), it.value().toString());
        m_saveTarget = config.value("save_target").toString();
        // Paper 0.3 knew only Reader: a token kept then stays where W saves.
        if (m_saveTarget.isEmpty() && !m_tokens.isEmpty())
            m_saveTarget = m_tokens.contains("reader") ? QStringLiteral("reader") : m_tokens.begin().key();
        // Shortcuts are the reader's, whichever account: one that reads
        // wrong, or the same as the other's, stays the default.
        const QJsonObject shortcuts = config.value("shortcuts").toObject();
        // The panel's rules hold for a file edited by hand too; a pair that
        // breaks them is W and Shift+W for this run, and the file stays.
        const QString save = normalShortcut(shortcuts.value("save").toString("W"));
        const QString pick = normalShortcut(shortcuts.value("pick").toString("Shift+W"));
        if (save != pick && shortcutRefusal(save).isEmpty() && shortcutRefusal(pick).isEmpty()) {
            m_saveShortcut = save;
            m_pickShortcut = pick;
        }
        const QJsonObject collection = config.value("raindrop_collection").toObject();
        m_raindropCollection = collection.value("id").toInteger(-1);
        m_raindropCollectionTitle = collection.value("title").toString();
        m_summaryParagraph = config.value("summary_style").toString() == "paragraph";
        m_readingScale = std::clamp(config.value("reading_scale").toDouble(1.0), 0.8, 1.6);
        m_panes = std::clamp(config.value("panes").toInt(3), 1, 3);
        if (const int minutes = config.value("sync_minutes").toInt(15); syncChoice(minutes))
            m_syncMinutes = minutes;
        for (const QJsonValue &id : config.value("folded_categories").toArray())
            m_folded.insert(id.toInteger());
        m_showAll = m_listAll = config.value("show_all").toBool();
        // Hiding read articles was once each list's own choice; Unread
        // and All decide it now, and the old choice leaves the file.
        bool retired = false;
        for (const QString &key : config.value("list_options").toObject().keys()) {
            QJsonObject options = config.value("list_options").toObject().value(key).toObject();
            retired |= options.contains("hide_read");
            options.remove("hide_read");
            if (!options.isEmpty())
                m_listOptions.insert(key, options);
        }
        if (retired)
            saveConfig({{"list_options", m_listOptions.isEmpty() ? QJsonValue() : QJsonValue(m_listOptions)}});
        for (const QJsonValue &id : config.value("open_links").toArray())
            m_openLinks.insert(id.toInteger());
        m_mcpEnabled = config.value("mcp").toBool();
        m_mcpGeneration = config.value("mcp_generation").toInt();
        m_retiring = config.value("keyring_retire").toArray();
        // Old keys the keyring wouldn't let go before: tried again.
        retryRetired();
    }
    m_undoTimer = new QTimer(this);
    m_undoTimer->setSingleShot(true);
    m_undoTimer->setInterval(UndoTime);
    connect(m_undoTimer, &QTimer::timeout, this, &Backend::clearUndo);
    m_placesTimer = new QTimer(this);
    m_placesTimer->setSingleShot(true);
    m_placesTimer->setInterval(1500);
    connect(m_placesTimer, &QTimer::timeout, this, &Backend::savePlaces);
    m_startTimer = new QTimer(this);
    m_startTimer->setSingleShot(true);
    m_startTimer->setInterval(2000);
    connect(m_startTimer, &QTimer::timeout, this, &Backend::saveStart);
    m_keptTimer = new QTimer(this);
    m_keptTimer->setSingleShot(true);
    m_keptTimer->setInterval(2500);
    connect(m_keptTimer, &QTimer::timeout, this, &Backend::saveKept);
    m_syncTimer = new QTimer(this);
    m_syncTimer->setSingleShot(true);
    m_syncTimer->setObjectName("syncTimer");
    if (const auto *network = QNetworkInformation::instance())
        connect(network, &QNetworkInformation::reachabilityChanged, this, [this](QNetworkInformation::Reachability reach) {
            if (reach == QNetworkInformation::Reachability::Online)
                networkReturned();
        });
    connect(m_syncTimer, &QTimer::timeout, this, [this] {
        if (!m_configured || m_syncMinutes == 0)
            return;
        // Busy, Paper tries again shortly; early, it waits out the rest.
        if (m_refreshing || m_viewPending) {
            m_syncTimer->start(10000);
            return;
        }
        if (m_lastLoad.isValid()) {
            const qint64 left = qint64(m_syncMinutes) * 60000 - m_lastLoad.msecsTo(QDateTime::currentDateTimeUtc());
            if (left > 0) {
                m_syncTimer->start(left);
                return;
            }
        }
        syncNow();
    });
    loadPlaces();
    if (m_configured) {
        loadKept();
        loadPending();
        noteWaiting();
        loadStart();
        QTimer::singleShot(0, this, &Backend::reload);
    }
}

Backend::~Backend() {
    if (m_placesDirty)
        savePlaces();
    if (m_keptTimer->isActive())
        saveKept();
    saveStart();
    delete m_ownedImages;
}

ArticleImages *Backend::takeImageProvider() {
    return std::exchange(m_ownedImages, nullptr);
}

QString Backend::defaultConfigFile() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/paper-reader/config.json";
}

// The key is a password: the directory and the file are the user's alone. An
// empty file made 0600 first means QSaveFile, which keeps the permissions of
// the file it replaces, never writes the key anywhere more open.
QString Backend::saveConfig(const QJsonObject &changes) const {
    const QFileInfo info(m_configFile);
    if (!QDir().mkpath(info.absolutePath()))
        return tr("Couldn't create %1.").arg(info.absolutePath());
    const QString unprotected = tr("Couldn't keep %1 private, so the key wasn't saved.");
    if (!QFile::setPermissions(info.absolutePath(), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner))
        return unprotected.arg(info.absolutePath());
    if (!info.exists()) {
        QFile placeholder(m_configFile);
        if (!placeholder.open(QIODevice::WriteOnly))
            return tr("Couldn't save %1: %2").arg(m_configFile, placeholder.errorString());
    }
    if (!QFile::setPermissions(m_configFile, QFile::ReadOwner | QFile::WriteOwner))
        return unprotected.arg(m_configFile);

    QJsonObject config;
    if (QFile saved(m_configFile); saved.open(QIODevice::ReadOnly))
        config = QJsonDocument::fromJson(saved.readAll()).object();
    for (auto it = changes.begin(); it != changes.end(); ++it) {
        if (it.value().isNull())
            config.remove(it.key());
        else
            config.insert(it.key(), it.value());
    }
    QSaveFile file(m_configFile);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(config).toJson()) < 0 || !file.commit())
        return tr("Couldn't save %1: %2").arg(m_configFile, file.errorString());
    if (!QFile::setPermissions(m_configFile, QFile::ReadOwner | QFile::WriteOwner))
        return unprotected.arg(m_configFile);
    return {};
}

// Everything Paper keeps in its cache is the reader's own: the directory
// is theirs alone, and so is each file, whatever the umask.
bool Backend::writePrivate(const QString &path, const QByteArray &data) const {
    const QString dir = QFileInfo(path).absolutePath();
    if (!QDir().mkpath(dir))
        return false;
    for (const QString &own : {path.startsWith(m_stateDir + '/') ? m_stateDir : m_cacheDir, dir})
        QFile::setPermissions(own, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) < 0 || !file.commit())
        return false;
    return QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner);
}

// Another account's feeds, categories and articles have other ids: the
// choices made for them, what was kept of them, and its integrations go.
// The settings to clear, and in keys and retire the integration tokens to
// take out of the keyring once they are written. Nothing changes yet.
QJsonObject Backend::accountChanges(QSet<QString> &keys, QList<Retired> &retire) const {
    QJsonObject changes{{"folded_categories", QJsonValue::Null}, {"list_options", QJsonValue::Null},
                        {"open_links", QJsonValue::Null}, {"save_target", QJsonValue::Null},
                        {"raindrop_collection", QJsonValue::Null}};
    // Integrations belong to the account that connected them: another one's
    // private feeds never go to its library.
    QStringList secrets{tokenKey("reader"), tokenKey("raindrop")};
    for (const QString &id : Ai::providers())
        secrets << "ai_" + id + "_key";
    for (const QString &key : std::as_const(secrets)) {
        changes.insert(key, QJsonValue::Null);
        const bool known = keys.remove(key);
        if (known || m_useKeyring)
            retire.append({keyringAccount(key), key, known});
    }
    changes.insert("ai", QJsonValue::Null);
    changes.insert("mcp_generation", m_mcpGeneration + 1);
    return changes;
}

// Once the settings say so: what was kept for the last account goes.
void Backend::forgetAccount() {
    m_places = {};
    m_placesDirty = true;
    m_placesTimer->start();
    m_folded.clear();
    m_listOptions = {};
    m_openLinks.clear();
    emit foldedChanged();
    QFile::remove(m_cacheDir + "/start.json");
    QDir(m_cacheDir + "/icons").removeRecursively();
    // The last account's kept articles and waiting changes stay in its own
    // files, for when it comes back, and leave this session.
    if (m_keptTimer->isActive())
        saveKept();
    m_kept.clear();
    for (qint64 id : std::as_const(m_keptFull)) {
        m_fullContent.remove(id);
        m_contentFeed.remove(id);
        if (m_fullShown.remove(id))
            m_feedContent.remove(id);
    }
    m_keptFull.clear();
    m_history.clear();
    m_historyAt = -1;
    for (auto &writes : m_writes)
        writes.removeIf([](QHash<qint64, Write>::iterator it) { return it->waiting; });
    m_pendingOnDisk = false;
    // A token check still on its way was for that account.
    ++m_serviceRequest;
    const bool hadServices = !m_tokens.isEmpty() || !m_saveTarget.isEmpty() || !m_unavailable.isEmpty();
    if (!m_aiKeys.isEmpty() || !m_aiUnavailable.isEmpty() || !m_aiModels.isEmpty()) {
        m_aiKeys.clear();
        m_aiUnavailable.clear();
        m_aiModels.clear();
        m_aiModelLists.clear();
        m_aiProvider.clear();
        emit aiChanged();
    }
    m_summaries.clear();
    m_summarySource.clear();
    m_summaryHidden.clear();
    m_summaryErrors.clear();
    m_summaryErrorSource.clear();
    dropSummaryRequests([](qint64, const SummaryRequest &) { return true; });
    m_tokens.clear();
    m_unavailable.clear();
    m_saveTarget.clear();
    m_raindropCollection = -1;
    m_raindropCollectionTitle.clear();
    m_raindropCollections.clear();
    if (hadServices) {
        emit servicesChanged();
        emit raindropCollectionsChanged();
    }
}

// The account the server says the key belongs to, kept with the settings so
// what is cached for one account is never shown for another.
void Backend::adoptUser(qint64 id) {
    m_userId = id;
    if (id == 0 || id == m_configUser)
        return;
    // A setup from before accounts were kept: this is its account, and
    // places kept for it count.
    const bool first = m_configUser == 0;
    QSet<QString> keys = m_keyringKeys;
    QList<Retired> retire;
    QJsonObject changes = first ? QJsonObject() : accountChanges(keys, retire);
    changes.insert("user_id", id);
    // A key in the keyring is kept under its account's name, which the
    // next start looks for: under the new one before the settings say so.
    const QString apiAccount = m_client.server().toString() + '#' + QString::number(id);
    bool staged = false;
    QString previous;
    if (keys.contains("api_key") && m_apiKeyAccount != apiAccount) {
        staged = stageSecret("api_key", m_client.apiKey(), apiAccount, keys, changes, &previous);
        retire.append({m_apiKeyAccount, QStringLiteral("api_key"), true});
    }
    if (!first || keys != m_keyringKeys)
        changes.insert("keyring", keyringList(keys));
    // Written first: on failure the settings still name what they had,
    // keys included, and this session still leaves the other account.
    const QString error = saveConfig(changes);
    if (error.isEmpty()) {
        m_keyringKeys = keys;
        if (staged)
            m_apiKeyAccount = apiAccount;
        if (changes.contains("mcp_generation"))
            m_mcpGeneration = changes.value("mcp_generation").toInt();
    } else if (staged) {
        unstageSecret("api_key", apiAccount, previous);
    }
    if (!first) {
        // Nothing of the other account's stays on screen, and the answers
        // that raced this one, read against its cache, are never heard.
        forgetAccount();
        resetSession();
        m_userId = id;
    }
    m_configUser = id;
    // Once the other account's requests are let go: the keyring may be slow.
    if (error.isEmpty())
        retireSecrets(retire);
    if (first && m_places.isEmpty())
        loadPlaces();
    // This account's articles and changes, kept from when it was last here.
    loadKept();
    loadPending();
    if (!first)
        reload();
    replayPending();
    // The settings still name the account before: the window answers the
    // MCP server only for the account it has (McpListener checks).
    if (!error.isEmpty())
        emit notice(error, true);
}

void Backend::connectToServer(const QString &url, const QString &apiKey) {
    const QUrl server = Miniflux::normalizeServer(url);
    if (!server.isValid()) {
        setSetupError(tr("That doesn't look like a server address."));
        return;
    }
    if (apiKey.trimmed().isEmpty()) {
        setSetupError(tr("Paste an API key from Miniflux."));
        return;
    }
    // Switching would drop changes still on their way to this server.
    if (m_held > 0) {
        setSetupError(tr("Paper is still saving changes to the current server. Try again in a moment."));
        return;
    }
    // Nor changes kept only in memory, because the disk refused them.
    if (m_pendingUnsaved && pendingChanges() > 0) {
        setSetupError(tr("Paper couldn't keep your offline changes on disk. Try again once it's back online."));
        return;
    }
    setSetupError({});
    setConnecting(true);

    // The key is tried on a client of its own, so a typo never replaces a
    // server that works. The probe is its own context: cancelling deletes
    // it, and its answer with it.
    delete m_probe;
    auto *probe = new Miniflux(this);
    m_probe = probe;
    probe->setServer(server.toString(), apiKey);
    probe->me(probe, [this, probe, server, apiKey](const Miniflux::Reply &reply) {
        probe->deleteLater();
        setConnecting(false);
        if (!reply.ok()) {
            setSetupError(reply.error);
            return;
        }
        if (!reply.json.object().contains("username")) {
            setSetupError(tr("That address answers, but not like a Miniflux server."));
            return;
        }
        // Another server, or another account on this one: folds, list
        // options, Open Links, places and the cache name its feeds,
        // categories and articles.
        const qint64 user = reply.json.object().value("id").toInteger();
        const bool otherAccount = server != m_client.server() || (m_configUser != 0 && m_configUser != user);
        QJsonObject changes{{"server", server.toString()}, {"user_id", user}};
        // The new key is kept under its own account's name before the
        // settings point to it, and the old ones go only once they do, so
        // a failure leaves the settings naming keys that are still there.
        QSet<QString> keys = m_keyringKeys;
        QList<Retired> retire;
        if (otherAccount) {
            const QJsonObject forgotten = accountChanges(keys, retire);
            for (auto it = forgotten.begin(); it != forgotten.end(); ++it)
                changes.insert(it.key(), it.value());
        }
        const QString apiAccount = server.toString() + '#' + QString::number(user);
        const bool hadKey = keys.contains("api_key");
        QString previous;
        const bool staged = stageSecret("api_key", apiKey.trimmed(), apiAccount, keys, changes, &previous);
        if ((hadKey || m_useKeyring) && !m_apiKeyAccount.isEmpty() && m_apiKeyAccount != apiAccount)
            retire.append({m_apiKeyAccount, QStringLiteral("api_key"), hadKey});
        // The same account's key gone to the file, the keyring locked: the
        // one in the keyring is the old one.
        else if (hadKey && !staged && m_apiKeyAccount == apiAccount)
            retire.append({apiAccount, QStringLiteral("api_key"), true});
        changes.insert("keyring", keyringList(keys));
        if (const QString error = saveConfig(changes); !error.isEmpty()) {
            // The same account's key too: the one before comes back.
            if (staged)
                unstageSecret("api_key", apiAccount, previous);
            setSetupError(error);
            return;
        }
        m_keyringKeys = keys;
        m_apiKeyAccount = apiAccount;
        if (changes.contains("mcp_generation"))
            m_mcpGeneration = changes.value("mcp_generation").toInt();
        if (otherAccount)
            forgetAccount();
        resetSession();
        // Once the other account's requests are let go: the keyring may be slow.
        retireSecrets(retire);
        m_configUser = user;
        m_client.setServer(server.toString(), apiKey);
        m_userId = user;
        loadKept();
        loadPending();
        replayPending();
        m_configured = true;
        emit configuredChanged();
        reload();
    });
}

void Backend::cancelSetup() {
    delete m_probe;
    setConnecting(false);
    setSetupError({});
}

void Backend::resetSession() {
    delete m_session;
    m_session = new QObject(this);
    ++m_sessionNumber;
    ++m_listGeneration;
    ++m_sourceGeneration;
    ++m_discoverGeneration;
    ++m_serviceRequest;

    m_userId = 0;
    m_verifying = false;
    m_afterVerify.clear();
    m_listsWaitAccount = false;
    m_retryWrites = false;
    m_retryDelay = MinRetryDelay;
    m_kind = Source::Unread;
    m_kindId = 0;
    m_sourceIndex = 0;
    m_search.clear();
    m_total = 0;
    m_refreshQueue.clear();
    m_refreshFailures.clear();
    m_refreshRunning = 0;
    m_structure.clear();
    m_sourceWaiters.clear();
    m_structureBusy = false;
    m_refreshDone = {};
    m_feedRevision.clear();
    m_contentFeed.clear();
    m_departed = 0;
    m_insertedRows.clear();
    m_keepOpen = false;
    m_writes[Read].clear();
    m_writes[Star].clear();
    noteWaiting();
    m_sending = 0;
    m_moreWanted = false;
    m_advanceWanted = false;
    m_viewPending = false;
    m_pending = {};
    if (std::exchange(m_showAll, m_listAll) != m_listAll)
        emit showAllChanged();
    ++m_shownGeneration;
    m_flags.clear();
    m_bulk = false;
    m_afterWrites.clear();
    clearUndo();
    m_feedJson.clear();
    m_startTimer->stop();
    m_startReady = false;
    m_startFeeds = {};
    m_startList = {};
    m_lastLoad = {};
    m_syncTimer->stop();
    setListStale(false);
    m_nextAfterReload = false;
    m_beforeReload.clear();
    // Measured for the account before; one on its way is for it too.
    m_storageBytes = -1;
    m_pictureBytes = 0;
    ++m_storageRequest;
    m_imageRequests.clear();
    // The old session's fetches will never answer.
    m_prefetchQueue.clear();
    m_fullContent.clear();
    m_feedContent.clear();
    m_fullShown.clear();
    m_feedMissing.clear();
    m_prefetched.clear();
    m_prefetching = 0;
    m_imageSizes.clear();
    m_icons.clear();
    m_iconRequests.clear();
    m_sharpIcons.clear();
    m_iconBytes.clear();
    m_siteUrls.clear();
    m_feedUrls.clear();
    m_categories.clear();
    m_uncategorized = 0;
    if (!m_fetching.isEmpty()) {
        m_fetching.clear();
        emit fetchingContentChanged();
    }
    // Their answers are dropped with the session: none stays loading.
    dropSummaryRequests([](qint64, const SummaryRequest &) { return true; });
    setLoading(false);
    setRefreshing(false);
    clearArticle();
    m_entries.reset({});
    m_sources.setRows({});
    if (m_offline) {
        m_offline = false;
        emit offlineChanged();
    }
    emit categoriesChanged();
    emit listChanged();
    emit articleChanged();
}

void Backend::reload() {
    if (!m_configured)
        return;
    markLoaded();
    // Whose the key is comes first: the lists are read for that account,
    // and meanwhile the cached ones show.
    if (m_userId == 0) {
        verify([this] {
            loadSources();
            loadEntries(true);
        });
        return;
    }
    loadSources();
    loadEntries(true);
}

// Once per start, or again after it couldn't be asked: nothing is sent
// for the account until the server says the key is still its.
void Backend::verify(std::function<void()> then) {
    if (m_userId != 0 || !m_configured) {
        if (then)
            then();
        return;
    }
    if (then)
        m_afterVerify.append(std::move(then));
    if (m_verifying)
        return;
    m_verifying = true;
    m_client.me(m_session, [this, session = m_sessionNumber](const Miniflux::Reply &reply) {
        if (session != m_sessionNumber)
            return;
        m_verifying = false;
        const auto waiting = std::exchange(m_afterVerify, {});
        const qint64 id = reply.json.object().value("id").toInteger();
        // Only a positive answer names the account: without one, nothing
        // live is shown or sent, and the cached lists stay readable until
        // the server can be asked again.
        if (!check(expect(reply, id > 0), tr("Couldn't reach the server"))) {
            m_listsWaitAccount = true;
            // A list asked for meanwhile isn't coming: the one shown stays.
            dropPendingList();
            setRefreshing(false);
            return;
        }
        adoptUser(id);
        // Another account: its session has loaded its own lists.
        if (session != m_sessionNumber)
            return;
        // The key is this account's still: what waited can go.
        replayPending();
        for (const auto &next : waiting)
            next();
        if (std::exchange(m_listsWaitAccount, false)) {
            loadSources();
            loadEntries(true);
        }
    });
}

bool Backend::check(const Miniflux::Reply &reply, const QString &action) {
    const bool offline = reply.unreachable;
    if (offline != m_offline) {
        m_offline = offline;
        emit offlineChanged();
        // Unreachable, whose the key is may change before it's back (the
        // server moved, the key was reissued): asked again first.
        if (offline)
            m_userId = 0;
        // Back: what waited goes now, after this answer is handled, once
        // the account is known.
        if (!offline) {
            m_pendingNoticed = false;
            QMetaObject::invokeMethod(this, [this] {
                verify();
                replayPending();
            }, Qt::QueuedConnection);
        }
    }
    if (reply.ok())
        return true;
    // A failure while quitting keeps the window, so it can be read.
    m_quitting = false;
    if (!action.isEmpty())
        emit notice(tr("%1: %2").arg(action, reply.error), true);
    return false;
}

void Backend::setConnecting(bool connecting) {
    if (m_connecting != connecting) {
        m_connecting = connecting;
        emit connectingChanged();
    }
}

void Backend::setSetupError(const QString &error) {
    if (m_setupError != error) {
        m_setupError = error;
        emit setupErrorChanged();
    }
}

void Backend::setLoading(bool loading) {
    if (m_loading != loading) {
        m_loading = loading;
        emit loadingChanged();
    }
}

void Backend::setRefreshing(bool refreshing) {
    if (m_refreshing != refreshing) {
        m_refreshing = refreshing;
        emit refreshingChanged();
    }
}

qint64 Backend::todayStart() const {
    return QDate::currentDate().startOfDay().toSecsSinceEpoch();
}

// Sources: the three smart lists, then each category with its feeds, both in
// the user's alphabetical order, and every count from the same moment.
// Live lists and account changes wait for the server to say whose the
// key is; until then the account is asked, and the lists load after.
bool Backend::accountReady() {
    if (verified())
        return true;
    m_listsWaitAccount = true;
    verify();
    return false;
}

void Backend::loadSources(std::function<void()> then) {
    if (!accountReady()) {
        if (then)
            then();
        return;
    }
    const int generation = ++m_sourceGeneration;
    const int epoch = m_writeEpoch;
    auto join = std::make_shared<Join>();
    auto categories = std::make_shared<QJsonArray>();
    auto feeds = std::make_shared<QJsonArray>();
    auto counters = std::make_shared<QJsonObject>();
    auto starred = std::make_shared<int>(0);
    auto today = std::make_shared<int>(0);
    auto failed = std::make_shared<bool>(false);

    auto collect = [this, join, failed](auto apply, auto shaped) {
        return [this, join, failed, apply, shaped](const Miniflux::Reply &reply) {
            if (check(expect(reply, shaped(reply.json)), *failed ? QString() : tr("Couldn't load the subscriptions")))
                apply(reply);
            else
                *failed = true;
            join->finishOne();
        };
    };
    const auto isArray = [](const QJsonDocument &json) { return json.isArray(); };
    const auto hasTotal = [](const QJsonDocument &json) { return json.object().value("total").isDouble(); };
    join->pending = 5;
    // A caller waiting on the load hears once the latest load is in, or
    // has failed: one superseded hands its waiters on to the newer one.
    if (then)
        m_sourceWaiters.append(std::move(then));
    const auto flush = [this] {
        for (const auto &waiter : std::exchange(m_sourceWaiters, {}))
            waiter();
    };
    join->done = [=, this] {
        if (generation != m_sourceGeneration)
            return;
        if (*failed) {
            flush();
            return;
        }
        // Counts read across a write may be from before it: read them again
        // once writes have settled, rather than undo what the user did.
        if (epoch != m_writeEpoch || m_sending > 0 || m_bulk) {
            const int session = m_sessionNumber;
            whenWritesSettle([this, session, generation] {
                if (session == m_sessionNumber && generation == m_sourceGeneration)
                    loadSources();
            });
            return;
        }
        const QJsonObject unreads = counters->value("unreads").toObject();
        QList<Source> rows;
        // Miniflux counts a feed kept out of Inbox anyway, and one in a
        // category kept out; its lists leave out both.
        QSet<qint64> hiddenCategories;
        for (const QJsonValue &value : *categories)
            if (value.toObject().value("hide_globally").toBool())
                hiddenCategories.insert(value.toObject().value("id").toInteger());
        const auto hiddenFeed = [&](const QJsonObject &feed) {
            return feed.value("hide_globally").toBool()
                   || hiddenCategories.contains(feed.value("category").toObject().value("id").toInteger());
        };
        QSet<QString> hidden;
        for (const QJsonValue &value : *feeds)
            if (hiddenFeed(value.toObject()))
                hidden.insert(QString::number(value.toObject().value("id").toInteger()));
        int total = 0;
        for (auto it = unreads.begin(); it != unreads.end(); ++it)
            if (!hidden.contains(it.key()))
                total += it.value().toInt();
        rows.append({Source::Unread, 0, 0, tr("Inbox"), total, {}});
        rows.append({Source::Starred, 0, 0, tr("Starred"), *starred, {}});
        rows.append({Source::Today, 0, 0, tr("Today"), *today, {}});

        QList<QJsonObject> sortedCategories;
        for (const QJsonValue &value : *categories)
            sortedCategories.append(value.toObject());
        QList<QJsonObject> sortedFeeds;
        m_feedUrls.clear();
        m_feedJson.clear();
        for (const QJsonValue &value : *feeds) {
            sortedFeeds.append(value.toObject());
            m_feedJson.insert(sortedFeeds.last().value("id").toInteger(), sortedFeeds.last());
            m_feedUrls.insert(sortedFeeds.last().value("feed_url").toString());
            m_siteUrls.insert(sortedFeeds.last().value("id").toInteger(), QUrl(sortedFeeds.last().value("site_url").toString()));
        }
        const auto byTitle = [](const QJsonObject &a, const QJsonObject &b) {
            return QString::localeAwareCompare(a.value("title").toString(), b.value("title").toString()) < 0;
        };
        // The server's own category, where feeds go that were given none,
        // is Uncategorized here, after the others, unless one of the
        // user's has that name already.
        m_uncategorized = Miniflux::uncategorizedId(*categories);
        for (const QJsonObject &category : std::as_const(sortedCategories))
            if (category.value("title").toString() == tr("Uncategorized"))
                m_uncategorized = 0;
        for (QJsonObject &category : sortedCategories)
            if (m_uncategorized != 0 && category.value("id").toInteger() == m_uncategorized) {
                category.insert("title", tr("Uncategorized"));
                category.insert("uncategorized", true);
            }
        std::sort(sortedCategories.begin(), sortedCategories.end(), [&](const QJsonObject &a, const QJsonObject &b) {
            const bool aLast = a.value("uncategorized").toBool(), bLast = b.value("uncategorized").toBool();
            return aLast != bLast ? bLast : byTitle(a, b);
        });
        std::sort(sortedFeeds.begin(), sortedFeeds.end(), byTitle);

        m_categories.clear();
        for (const QJsonObject &category : sortedCategories) {
            const qint64 id = category.value("id").toInteger();
            m_categories.append(QVariantMap{{"id", id}, {"title", category.value("title").toString()}});
            QList<Source> children;
            int unread = 0;
            for (const QJsonObject &feed : sortedFeeds) {
                if (feed.value("category").toObject().value("id").toInteger() != id)
                    continue;
                const qint64 feedId = feed.value("id").toInteger();
                const int count = unreads.value(QString::number(feedId)).toInt();
                unread += count;
                // Miniflux keeps the last error until a fetch works again.
                const QString error = feed.value("parsing_error_count").toInt() > 0
                                          ? feed.value("parsing_error_message").toString().simplified()
                                          : QString();
                children.append({Source::Feed, feedId, id, feed.value("title").toString(), count,
                                 m_icons.value(feedId), feed.value("crawler").toBool(), error,
                                 feed.value("disabled").toBool(), hiddenFeed(feed)});
            }
            // An empty one is listed too, for feeds to be moved into; but
            // Uncategorized only while it has some.
            if (children.isEmpty() && category.value("uncategorized").toBool())
                continue;
            rows.append({Source::Category, id, id, category.value("title").toString(), unread, {}, false, {}, false,
                         hiddenCategories.contains(id)});
            rows.append(children);
        }
        emit categoriesChanged();
        m_sources.setRows(rows);
        loadIcons(rows);
        m_startFeeds = {};
        QSet<qint64> feedIds;
        for (const QJsonValue &value : *feeds) {
            m_startFeeds.append(cachedFeed(value.toObject()));
            feedIds.insert(value.toObject().value("id").toInteger());
        }
        m_startReady = true;
        m_startTimer->start();
        // Icons of feeds that have gone are let go.
        const QString prefix = QFileInfo(iconFile(0, false)).fileName().section('-', 0, 0) + '-';
        for (const QFileInfo &kept : QDir(m_cacheDir + "/icons").entryInfoList({prefix + "*"}, QDir::Files))
            if (!feedIds.contains(kept.fileName().section('-', 1, 1).toLongLong()))
                QFile::remove(kept.filePath());

        if (m_viewPending) {
            const int pending = m_sources.find(m_pending.kind, m_pending.id);
            if (pending >= 0)
                m_pending.index = pending;
        }
        // The selected source may have gone (unsubscribed elsewhere).
        int index = m_sources.find(m_kind, m_kindId);
        if (index < 0) {
            showList(Source::Unread, 0, 0, {});
            index = 0;
        }
        if (index != m_sourceIndex) {
            m_sourceIndex = index;
            emit listChanged();
        }
        flush();
    };

    m_client.categories(m_session, collect([categories](const Miniflux::Reply &reply) {
        *categories = reply.json.array();
    }, isArray));
    m_client.feeds(m_session, collect([feeds](const Miniflux::Reply &reply) { *feeds = reply.json.array(); }, isArray));
    m_client.counters(m_session, collect([counters](const Miniflux::Reply &reply) {
        *counters = reply.json.object();
    }, [](const QJsonDocument &json) { return json.isObject(); }));
    Miniflux::EntryFilter starredUnread;
    starredUnread.starredOnly = true;
    starredUnread.unreadOnly = true;
    starredUnread.unordered = true;
    starredUnread.limit = 1;
    Miniflux::EntryFilter todayUnread;
    todayUnread.unreadOnly = true;
    todayUnread.publishedAfter = todayStart();
    todayUnread.globallyVisible = true;
    todayUnread.unordered = true;
    todayUnread.limit = 1;
    m_client.entries(starredUnread, m_session,
                 collect([starred](const Miniflux::Reply &reply) {
                     *starred = reply.json.object().value("total").toInt();
                 }, hasTotal));
    m_client.entries(todayUnread, m_session, collect([today](const Miniflux::Reply &reply) {
                     *today = reply.json.object().value("total").toInt();
                 }, hasTotal));
}

const Source *Backend::currentSource() const {
    const int index = m_sources.find(m_kind, m_kindId);
    return index >= 0 ? &m_sources.at(index) : nullptr;
}

// The list asked for, named at once, as the sidebar shows it chosen.
QString Backend::listTitle() const {
    const View view = m_viewPending ? m_pending : shownView();
    if (!view.search.isEmpty())
        return tr("“%1”").arg(view.search);
    if (const int index = m_sources.find(view.kind, view.id); index >= 0)
        return m_sources.at(index).title;
    switch (view.kind) {
    case Source::Starred: return tr("Starred");
    case Source::Today: return tr("Today");
    default: return tr("Inbox");
    }
}

int Backend::listUnread() const {
    const View view = m_viewPending ? m_pending : shownView();
    const int index = view.search.isEmpty() ? m_sources.find(view.kind, view.id) : -1;
    return index >= 0 ? m_sources.at(index).unread : 0;
}

QString Backend::listKey() const {
    return QStringLiteral("%1:%2:%3:%4:%5").arg(m_sessionNumber).arg(int(m_kind)).arg(m_kindId).arg(m_listAll).arg(m_search);
}

bool Backend::listIsFeed() const {
    return m_search.isEmpty() && m_kind == Source::Feed;
}

// For the list asked for, when one is on its way.
bool Backend::listFiltersRead() const {
    const View view = m_viewPending ? m_pending : shownView();
    return view.search.isEmpty() && view.kind != Source::Starred;
}

// The list shown again, from its top article, in its new way.
void Backend::setShowAll(bool all) {
    if (all == m_showAll)
        return;
    m_showAll = all;
    emit showAllChanged();
    const View shown = m_viewPending ? m_pending : shownView();
    if (shown.search.isEmpty() && shown.kind != Source::Starred) {
        // Saved once the list has come in that way; the article read stays.
        const bool keep = !m_viewPending && m_entryIndex >= 0;
        showList(shown.kind, shown.id, shown.index, {});
        m_keepOpen = keep;
    } else if (m_viewPending) {
        m_pending.all = all;
    } else {
        m_listAll = all;
        saveShowAll();
    }
}

void Backend::saveShowAll() {
    if (const QString error = saveConfig({{"show_all", m_listAll ? QJsonValue(true) : QJsonValue()}}); !error.isEmpty())
        emit notice(error, true);
}

// A list that couldn't come in leaves the one shown, as it was loaded.
void Backend::dropPendingList() {
    if (!std::exchange(m_viewPending, false))
        return;
    if (m_showAll != m_listAll) {
        m_showAll = m_listAll;
        emit showAllChanged();
    }
    emit listChanged();
}

QVariantList Backend::categories() const {
    return m_categories;
}

Miniflux::EntryFilter Backend::entryFilter(const View &view) const {
    Miniflux::EntryFilter filter;
    // A search looks through everything, whichever source is selected,
    // newest first.
    if (!view.search.isEmpty()) {
        filter.search = view.search;
        return filter;
    }
    const QJsonObject options = m_listOptions.value(optionsKey(view.kind, view.id)).toObject();
    filter.oldestFirst = options.value("oldest_first").toBool();
    filter.unreadOnly = unreadOnly(view);
    switch (view.kind) {
    case Source::Unread: filter.globallyVisible = true; break;
    case Source::Starred: filter.starredOnly = true; break;
    case Source::Today:
        filter.publishedAfter = todayStart();
        filter.globallyVisible = true;
        break;
    case Source::Category: filter.categoryId = view.id; break;
    case Source::Feed: filter.feedId = view.id; break;
    }
    return filter;
}

void Backend::loadEntries(bool reset) {
    if (!m_configured || !accountReady())
        return;
    if (!reset && !canLoadMore())
        return;
    // A page asked for while marks are on their way would count them wrong.
    if (!reset && (m_sending > 0 || m_bulk)) {
        m_moreWanted = true;
        return;
    }
    const View view = reset && m_viewPending ? m_pending : shownView();
    if (reset)
        setListStale(false);
    const int generation = reset ? ++m_listGeneration : m_listGeneration;
    const int epoch = m_writeEpoch;
    const int departed = m_departed;
    Miniflux::EntryFilter filter = entryFilter(view);
    filter.limit = PageSize;
    filter.offset = reset ? 0 : m_entries.rowCount() - m_departed - int(m_insertedRows.size());
    setLoading(true);
    m_client.entries(filter, m_session, [this, generation, reset, epoch, departed, search = view.search](const Miniflux::Reply &reply) {
        if (generation != m_listGeneration)
            return;
        setLoading(false);
        const QJsonObject object = reply.json.object();
        const QJsonValue rows = object.value("entries");
        const bool shaped = object.value("total").isDouble()
                            && (rows.isArray() || (rows.isNull() && object.value("total").toInt() == 0));
        if (!check(expect(reply, shaped), tr("Couldn't load the articles"))) {
            // The list asked for couldn't load: the one shown stays.
            if (reset)
                dropPendingList();
            m_advanceWanted = false;
            if (reset)
                cancelNextAfterReload();
            return;
        }
        // A write went out or came back while this was on its way, or is
        // still on its way, so the page may show the server from before it:
        // ask again once writes have settled.
        if (epoch != m_writeEpoch || departed != m_departed || m_sending > 0 || m_bulk) {
            setLoading(true);
            whenWritesSettle([this, generation, reset] {
                if (generation != m_listGeneration)
                    return;
                setLoading(false);
                loadEntries(reset);
            });
            return;
        }
        QList<Entry> page;
        for (const QJsonValue &value : rows.toArray()) {
            Entry entry = Entry::fromJson(value.toObject());
            // Paging by offset can repeat a row when the list moved. A row
            // put in from history that the server lists counts as its own.
            if (!reset && m_entries.find(entry.id) >= 0) {
                m_insertedRows.remove(entry.id);
                continue;
            }
            // What the user asked for wins over what the server had. Writes
            // are only ever this account's: another one's go with its session.
            if (auto it = m_writes[Read].constFind(entry.id); it != m_writes[Read].cend())
                entry.unread = it->wanted;
            if (auto it = m_writes[Star].constFind(entry.id); it != m_writes[Star].cend())
                entry.starred = it->wanted;
            entry.feedIcon = m_icons.value(entry.feedId);
            if (!search.isEmpty())
                entry.matched = ArticleHtml::matchExcerpt(entry.content, search);
            // An article switched to its full text stays so when reloaded.
            if (m_fullShown.contains(entry.id)) {
                m_feedContent.insert(entry.id, entry.content);
                entry.content = m_fullContent.value(entry.id);
            }
            page.append(entry);
        }
        const bool newView = reset && m_viewPending;
        if (newView) {
            m_kind = m_pending.kind;
            m_kindId = m_pending.id;
            // The sidebar may have changed order since it was asked for.
            const int found = m_sources.find(m_pending.kind, m_pending.id);
            m_sourceIndex = found >= 0 ? found : m_pending.index;
            m_search = m_pending.search;
            m_viewPending = false;
            if (std::exchange(m_listAll, m_pending.all) != m_pending.all)
                saveShowAll();
        }
        refreshKept(rows.toArray());
        // The first page of a list, for the next start.
        if (reset && m_search.isEmpty()) {
            QJsonArray kept;
            qsizetype bytes = 0;
            for (const QJsonValue &value : rows.toArray())
                keepStartRow(kept, bytes, value.toObject());
            m_startList = {{"kind", int(m_kind)}, {"id", m_kindId}, {"all", m_listAll}, {"entries", kept}, {"bytes", double(bytes)}};
            m_startTimer->start();
        }
        if (reset) {
            m_departed = 0;
            m_insertedRows.clear();
            m_moreWanted = false;
            m_advanceWanted = false;
            ++m_shownGeneration;
        }
        m_total = object.value("total").toInt() + m_departed + int(m_insertedRows.size());
        // Prefetched once the rows are in, around the article open.
        if (reset) {
            // A reload keeps the article that is open, when it is still
            // listed; another list starts with none.
            const qint64 open = newView && !std::exchange(m_keepOpen, false) ? 0 : m_entryId;
            const QString shown = m_entryIndex >= 0 ? m_entries.at(m_entryIndex).content : QString();
            // The article being read stays, where it was, even when the
            // server's list no longer has it (read in Unread meanwhile, or
            // pushed down by new arrivals): it counts as one that left.
            if (open != 0 && m_entryIndex >= 0
                && std::none_of(page.begin(), page.end(), [open](const Entry &e) { return e.id == open; })) {
                page.insert(std::min<qsizetype>(m_entryIndex, page.size()), m_entries.at(m_entryIndex));
                m_insertedRows.insert(open);
                ++m_total;
            }
            m_entries.reset(page);
            m_entryIndex = m_entries.find(open);
            if (m_entryIndex < 0)
                clearArticle();
            // Its text changed on the server, as a feed set to full text does.
            else if (m_entries.at(m_entryIndex).content != shown)
                showArticle();
            // Asked for by Space at the end: on to what came.
            if (std::exchange(m_nextAfterReload, false))
                QMetaObject::invokeMethod(this, [this, session = m_sessionNumber, generation = m_shownGeneration] {
                    // Only for the list it reloaded, as it came, and still
                    // shown: not one being left.
                    if (session != m_sessionNumber || generation != m_shownGeneration || listSwitching()) {
                        m_beforeReload.clear();
                        return;
                    }
                    // The first that came, wherever the list puts it; else
                    // the next unread after this one.
                    for (int row = 0; row < m_entries.rowCount(); ++row) {
                        const Entry &entry = m_entries.at(row);
                        if (entry.unread && !m_beforeReload.contains(entry.id)) {
                            m_beforeReload.clear();
                            selectEntry(row);
                            return;
                        }
                    }
                    m_beforeReload.clear();
                    if (!nextUnread())
                        emit notice(tr("No more unread articles here."), false);
                }, Qt::QueuedConnection);
            // The text the reader opened without has come: now it's read.
            if (m_entryIndex >= 0 && m_readWhenText == m_entryId && !m_entries.at(m_entryIndex).textMissing) {
                m_readWhenText = 0;
                if (m_entries.at(m_entryIndex).unread)
                    change(m_entryIndex, Read, false);
            }
            emit listChanged();
            emit articleChanged();
        } else if (page.isEmpty()) {
            // Nothing new where more was expected (the list moved under the
            // offset): stop here rather than ask for the same page again.
            m_total = m_entries.rowCount();
        } else {
            m_entries.append(page);
            // The pages read on through stay with the first, for offline.
            if (m_search.isEmpty() && m_startList.value("kind").toInt() == int(m_kind)
                && m_startList.value("id").toInteger() == m_kindId) {
                // Only the rows listed: one repeated by the offset is there.
                QSet<qint64> listed;
                for (const Entry &entry : std::as_const(page))
                    listed.insert(entry.id);
                QJsonArray kept = m_startList.value("entries").toArray();
                qsizetype bytes = qsizetype(m_startList.value("bytes").toDouble());
                for (const QJsonValue &value : rows.toArray())
                    if (listed.contains(value.toObject().value("id").toInteger()))
                        keepStartRow(kept, bytes, value.toObject());
                m_startList.insert("entries", kept);
                m_startList.insert("bytes", double(bytes));
                m_startTimer->start();
            }
        }
        prefetchImages();
        emit loadingChanged();
        // Space asked for the next unread before this page was here.
        if (!reset && std::exchange(m_advanceWanted, false) && !nextUnread())
            emit endReached();
    });
}

void Backend::selectSource(int row) {
    if (row < 0 || row >= m_sources.rowCount())
        return;
    const Source &source = m_sources.at(row);
    if (source.kind == m_kind && source.id == m_kindId && m_search.isEmpty() && row == m_sourceIndex && !m_viewPending)
        return;
    showList(source.kind, source.id, row, {});
}

// The new list is named at once; its articles replace the old ones when
// they arrive, and the old list comes back if they can't.
void Backend::showList(Source::Kind kind, qint64 id, int index, const QString &search) {
    m_keepOpen = false;
    m_pending = {kind, id, index, search, m_showAll};
    m_viewPending = true;
    m_advanceWanted = false;
    cancelNextAfterReload();
    emit listChanged();
    loadEntries(true);
}

void Backend::search(const QString &text) {
    const QString query = text.simplified();
    if (query.isEmpty()) {
        clearSearch();
        return;
    }
    const View base = m_viewPending ? m_pending : shownView();
    showList(base.kind, base.id, base.index, query);
}

void Backend::clearSearch(qint64 returnTo) {
    const View base = m_viewPending ? m_pending : shownView();
    if (base.search.isEmpty())
        return;
    if (returnTo != 0 && !(m_entryIndex >= 0 && m_entryId == returnTo))
        openRecent(returnTo);
    const bool keep = returnTo != 0 && m_entryIndex >= 0 && m_entryId == returnTo;
    showList(base.kind, base.id, base.index, {});
    m_keepOpen = keep;
}

void Backend::loadMore() {
    loadEntries(false);
}

void Backend::selectEntry(int row) {
    if (row < 0 || row >= m_entries.rowCount() || row == m_entryIndex)
        return;
    // A new way forward from here: what was retraced past is dropped.
    const qint64 id = m_entries.at(row).id;
    m_history.erase(m_history.begin() + (m_historyAt + 1), m_history.end());
    if (m_history.isEmpty() || m_history.last() != id)
        m_history.append(id);
    m_historyAt = m_history.size() - 1;
    openRow(row, true);
}

void Backend::openRow(int row, bool markRead) {
    if (row < 0 || row >= m_entries.rowCount() || row == m_entryIndex)
        return;
    // Space waiting on a page, or on new articles, is for the article it
    // left from.
    m_advanceWanted = false;
    cancelNextAfterReload();
    m_entryIndex = row;
    m_entryId = m_entries.at(row).id;
    m_readWhenText = 0;
    // A headline kept without its text takes the article's own copy, when
    // it was kept too.
    if (m_entries.at(row).textMissing) {
        for (const QJsonObject &article : std::as_const(m_kept)) {
            const QJsonObject entry = article.value("entry").toObject();
            if (entry.value("id").toInteger() == m_entryId && entry.contains("content")) {
                m_entries.setContent(row, entry.value("content").toString());
                break;
            }
        }
    }
    showArticle();
    emit articleChanged();
    prefetchImages();
    keepArticle(m_entryId);
    m_startTimer->start();
    // Opening an article reads it; retracing leaves it as it was. One whose
    // text hasn't come isn't read yet: it is once the text arrives.
    if (markRead && m_entries.at(row).unread) {
        if (m_entries.at(row).textMissing)
            m_readWhenText = m_entryId;
        else
            change(row, Read, false);
    }
    // The next page arrives before the reader reaches the end of this one.
    if (row >= m_entries.rowCount() - 5)
        loadMore();
}

bool Backend::nextUnread() {
    // The rows are the list being left: nothing there to go on to, and no
    // end of it to report.
    if (listSwitching())
        return true;
    for (int row = m_entryIndex + 1; row < m_entries.rowCount(); ++row) {
        if (m_entries.at(row).unread) {
            selectEntry(row);
            return true;
        }
    }
    // More may be on the server: the next page carries on from here,
    // unless the source has none unread (All, with nothing new).
    const Source *source = m_search.isEmpty() ? currentSource() : nullptr;
    if (source && source->unread == 0 && !m_viewPending)
        return false;
    if (canLoadMore() || (m_loading && !m_viewPending)) {
        m_advanceWanted = true;
        loadMore();
        return true;
    }
    return false;
}

namespace {
// A story's discussion, when it is a web page of its own.
QString discussion(const Entry &entry) {
    const QUrl url(entry.commentsUrl);
    if ((url.scheme() != "https" && url.scheme() != "http") || url.host().isEmpty())
        return {};
    return url.adjusted(QUrl::StripTrailingSlash) == QUrl(entry.url).adjusted(QUrl::StripTrailingSlash)
               ? QString() : url.toString(QUrl::FullyEncoded);
}
} // namespace

QVariantMap Backend::article() const {
    if (m_entryIndex < 0 || m_entryIndex >= m_entries.rowCount())
        return {};
    const Entry &entry = m_entries.at(m_entryIndex);
    return {{"id", entry.id},           {"title", entry.title},     {"feed", entry.feedTitle},
            {"feedIcon", entry.feedIcon},
            {"author", entry.author},   {"published", entry.published}, {"url", entry.url},
            {"unread", entry.unread},   {"starred", entry.starred}, {"readingTime", entry.readingTime},
            {"feedId", entry.feedId},   {"comments", discussion(entry)},
            {"textMissing", entry.textMissing}};
}

void Backend::clearArticle() {
    m_entryIndex = -1;
    m_entryId = 0;
    m_readWhenText = 0;
    m_sanitized = {};
    if (!m_articleHtml.isEmpty()) {
        m_articleHtml.clear();
        emit articleHtmlChanged();
    }
}

// Counts change the moment the user acts, so the sources pane never lags;
// a failed action puts them back. Starred counts the starred articles still
// unread, so it moves with both flags together.
void Backend::adjustCounts(const Entry &entry, QPair<bool, bool> before, QPair<bool, bool> after) {
    const int unreadDelta = int(after.first) - int(before.first);
    const int starredDelta = int(after.first && after.second) - int(before.first && before.second);
    QList<Source> rows = m_sources.rows();
    const bool today = entry.published.toSecsSinceEpoch() >= todayStart();
    // The feed's category now: it may have moved since the entry loaded.
    const int feedRow = m_sources.find(Source::Feed, entry.feedId);
    const qint64 categoryId = feedRow >= 0 ? m_sources.at(feedRow).categoryId : entry.categoryId;
    const bool global = feedRow < 0 || !m_sources.at(feedRow).hidden;
    for (Source &source : rows) {
        int delta = 0;
        if ((source.kind == Source::Unread && global) || (source.kind == Source::Feed && source.id == entry.feedId)
            || (source.kind == Source::Category && source.id == categoryId)
            || (source.kind == Source::Today && today && global))
            delta = unreadDelta;
        else if (source.kind == Source::Starred)
            delta = starredDelta;
        source.unread = std::max(0, source.unread + delta);
    }
    m_sources.setCounts(rows);
}

// Puts one flag of one entry on screen and in the counts. The counts follow
// m_flags while the entry has writes in flight, since its row may have been
// reloaded or be gone.
void Backend::setFlag(Field field, const Entry &meta, bool value) {
    const int row = m_entries.find(meta.id);
    QPair<bool, bool> before = m_flags.contains(meta.id) ? m_flags.value(meta.id)
                             : row >= 0 ? qMakePair(m_entries.at(row).unread, m_entries.at(row).starred)
                                        : qMakePair(meta.unread, meta.starred);
    QPair<bool, bool> after = before;
    (field == Read ? after.first : after.second) = value;
    if (row >= 0 && (field == Read ? m_entries.at(row).unread : m_entries.at(row).starred) != value) {
        field == Read ? m_entries.setUnread(row, value) : m_entries.setStarred(row, value);
        if (row == m_entryIndex)
            emit articleChanged();
    }
    if (after != before)
        adjustCounts(meta, before, after);
    m_flags.insert(meta.id, after);
}

void Backend::change(int row, Field field, bool value) {
    const Entry entry = m_entries.at(row);
    auto it = m_writes[field].find(entry.id);
    if (it == m_writes[field].end()) {
        const bool now = field == Read ? entry.unread : entry.starred;
        it = m_writes[field].insert(entry.id, {entry, now, now, false});
    }
    it->wanted = value;
    // Changed again while waiting: tried now, and kept as the latest wish.
    const bool waited = std::exchange(it->waiting, false);
    setFlag(field, entry, value);
    if (waited || m_pendingOnDisk)
        storePending();
    send(field, {entry.id});
}

void Backend::whenWritesSettle(std::function<void()> then) {
    if (m_sending == 0 && !m_bulk)
        then();
    else
        m_afterWrites.append(std::move(then));
}

void Backend::writesSettled() {
    noteWaiting();
    if (m_sending > 0 || m_bulk)
        return;
    // Changes made offline have reached the server: its counts now have them.
    if (std::exchange(m_synced, false))
        loadSources();
    if (std::exchange(m_moreWanted, false))
        loadEntries(false);
    // One at a time: a bulk mark, or a write, started by one keeps the
    // rest waiting for it, in the order they were asked for.
    auto waiting = std::exchange(m_afterWrites, {});
    while (!waiting.isEmpty()) {
        waiting.takeFirst()();
        if (m_sending > 0 || m_bulk) {
            m_afterWrites = waiting + m_afterWrites;
            return;
        }
    }
}

void Backend::send(Field field, const QList<qint64> &ids) {
    // Mark All goes first; these follow it.
    if (m_bulk)
        return;
    bool stale = false;
    QList<qint64> batches[2];
    for (qint64 id : ids) {
        auto it = m_writes[field].find(id);
        if (it == m_writes[field].end() || it->sending)
            continue;
        // Back to what the server is known to have: nothing to send.
        if (it->wanted == it->confirmed && !it->uncertain) {
            m_writes[field].erase(it);
            if (!m_writes[Read].contains(id) && !m_writes[Star].contains(id))
                m_flags.remove(id);
            stale = true;
            continue;
        }
        if (it->waiting)
            continue;
        // The key may be another account's now: kept for this one, and sent
        // once the server says it isn't.
        if (!verified()) {
            it->waiting = true;
            it->uncertain = true;
            stale = true;
            verify();
            continue;
        }
        batches[it->wanted].append(id);
    }
    if (stale && (m_pendingOnDisk || pendingChanges() > 0))
        storePending();
    for (const bool value : {false, true}) {
        const QList<qint64> &batch = batches[value];
        for (qsizetype from = 0; from < batch.size(); from += WriteBatch) {
            const QList<qint64> chunk = batch.mid(from, WriteBatch);
            QJsonArray entryIds;
            for (qint64 id : chunk) {
                m_writes[field][id].sending = true;
                entryIds.append(id);
            }
            ++m_sending;
            ++m_writeEpoch;
            const int shown = m_shownGeneration;
            const auto answered = [this, field, chunk, value, shown, busy = hold()](const Miniflux::Reply &reply) {
                --m_sending;
                ++m_writeEpoch;
                QList<qint64> live;
                for (qint64 id : chunk) {
                    if (auto it = m_writes[field].find(id); it != m_writes[field].end()) {
                        it->sending = false;
                        live.append(id);
                    }
                }
                if (live.isEmpty()) {
                    writesSettled();
                    return;
                }
                // The server can't be reached, or failed for a while (a proxy
                // while Miniflux restarts): the changes wait on disk, as made,
                // and go once it answers. Nothing is put back.
                const bool failing = !reply.unreachable
                                  && (reply.status >= 500 || reply.status == 408 || reply.status == 429);
                if (reply.unreachable || failing) {
                    for (qint64 id : std::as_const(live)) {
                        Write &write = m_writes[field][id];
                        write.waiting = true;
                        write.uncertain = true;
                        write.replay = false;
                    }
                    if (failing) {
                        // Tried again after a while, longer each time, and
                        // not on every answer that happens to come.
                        if (!std::exchange(m_retryWrites, true)) {
                            QTimer::singleShot(m_retryDelay, this, [this, session = m_sessionNumber] {
                                if (session == m_sessionNumber && std::exchange(m_retryWrites, false))
                                    replayPending();
                            });
                            m_retryDelay = std::min(m_retryDelay * 2, MaxRetryDelay);
                        }
                        if (storePending())
                            emit notice(tr("The server couldn't take your changes just now. Paper will send them again."), true);
                    } else {
                        if (!m_offline) {
                            m_offline = true;
                            emit offlineChanged();
                        }
                        // Whoever answers next is asked who the key is first.
                        m_userId = 0;
                        if (storePending() && !std::exchange(m_pendingNoticed, true))
                            emit notice(tr("You're offline. Paper will send your changes when it's back."), false);
                    }
                    writesSettled();
                    return;
                }
                const QString action = field == Read ? (value ? tr("Couldn't mark as unread") : tr("Couldn't mark as read"))
                                                     : (value ? tr("Couldn't star the article") : tr("Couldn't unstar the article"));
                // Miniflux answers an update with 204 and nothing else.
                if (!check(expect(reply, reply.status == 204), action)) {
                    // Back to what the server has, here and on disk alike.
                    for (qint64 id : std::as_const(live)) {
                        const Write write = m_writes[field].take(id);
                        setFlag(field, write.entry, write.confirmed);
                        if (!m_writes[Read].contains(id) && !m_writes[Star].contains(id))
                            m_flags.remove(id);
                    }
                    if (m_pendingOnDisk)
                        storePending();
                    writesSettled();
                    return;
                }
                // An article read in a list of unread ones, or unstarred in
                // Starred, has left the server's list, so the next page of
                // the rows shown starts sooner; marked back, it returned. A
                // row put in from history was never in that list.
                const bool decides = m_search.isEmpty()
                                     && (field == Read ? unreadOnly(shownView()) : m_kind == Source::Starred);
                m_retryDelay = MinRetryDelay;
                QSet<qint64> done;
                for (qint64 id : std::as_const(live)) {
                    Write &write = m_writes[field][id];
                    if (decides && shown == m_shownGeneration && write.confirmed != value && !m_insertedRows.contains(id))
                        m_departed += value ? -1 : 1;
                    write.confirmed = value;
                    write.uncertain = false;
                    if (std::exchange(write.replay, false))
                        m_synced = true;
                    done.insert(id);
                }
                cacheFlags(done, field, value);
                send(field, live);
            };
            if (field == Read)
                m_client.setRead(entryIds, !value, m_session, answered);
            else
                m_client.setStarred(entryIds, value, m_session, answered);
        }
    }
    writesSettled();
}

void Backend::toggleRead() {
    if (m_entryIndex >= 0)
        change(m_entryIndex, Read, !m_entries.at(m_entryIndex).unread);
}

void Backend::toggleStar() {
    if (m_entryIndex >= 0)
        change(m_entryIndex, Star, !m_entries.at(m_entryIndex).starred);
}

void Backend::toggleReadAt(int row) {
    if (row >= 0 && row < m_entries.rowCount())
        change(row, Read, !m_entries.at(row).unread);
}

void Backend::toggleStarAt(int row) {
    if (row >= 0 && row < m_entries.rowCount())
        change(row, Star, !m_entries.at(row).starred);
}

QVariantMap Backend::entryFlags(int row) const {
    if (row < 0 || row >= m_entries.rowCount())
        return {};
    return {{"unread", m_entries.at(row).unread}, {"starred", m_entries.at(row).starred}};
}

QString Backend::entryUrl(int row) const {
    if (row < 0 || row >= m_entries.rowCount())
        return {};
    const QUrl url(m_entries.at(row).url, QUrl::TolerantMode);
    if (!url.isValid() || url.host().isEmpty() || (url.scheme() != "https" && url.scheme() != "http"))
        return {};
    return url.toString(QUrl::FullyEncoded);
}

std::shared_ptr<void> Backend::hold() {
    ++m_held;
    return std::shared_ptr<void>(nullptr, [this](void *) {
        if (--m_held == 0 && m_quitting)
            QCoreApplication::quit();
    });
}

// The window stays while writes finish, so a failure can still be seen; a
// failure stops the quit, and asking again quits at once.
void Backend::quitWhenIdle() {
    // Changes that couldn't be kept on disk go with the window: said once.
    // The disk is tried once more first; a stale file left behind counts
    // too, as it would send old changes at the next start.
    if (m_pendingUnsaved)
        storePending();
    if (m_pendingUnsaved && (pendingChanges() > 0 || m_pendingOnDisk) && !std::exchange(m_quitWarned, true)) {
        emit notice(tr("Your offline changes couldn't be saved and will be lost. Press Q again to quit anyway."), true);
        return;
    }
    if (m_held == 0 || m_quitting) {
        QCoreApplication::quit();
        return;
    }
    m_quitting = true;
    emit notice(tr("Saving your changes… Press Q again to quit now."), false);
    // As long as a transfer may take, and no longer: this attempt's own
    // limit, which a failure meanwhile cancels.
    QTimer::singleShot(Miniflux::TransferTimeout + 1000, this, [this, attempt = ++m_quitAttempt] {
        if (m_quitting && attempt == m_quitAttempt)
            QCoreApplication::quit();
    });
}

// Every Mark as Read goes by the ids of the unread articles it names, read
// first, so it marks only what was there to see and Z can put back exactly
// that. Single marks waiting go before it, and those made since go after.
void Backend::markAllRead(const QString &key) {
    if (key != listKey() || m_viewPending) {
        emit notice(tr("The list changed, so nothing was marked."), true);
        return;
    }
    markFilteredRead(entryFilter(shownView()), key);
}

void Backend::markOlderRead(int row) {
    if (row < 0)
        row = m_entryIndex;
    if (row < 0 || row >= m_entries.rowCount() || m_viewPending)
        return;
    Miniflux::EntryFilter filter = entryFilter(shownView());
    filter.publishedBefore = m_entries.at(row).published.toSecsSinceEpoch();
    markFilteredRead(filter, listKey());
}

// A source marked from its menu, whatever list is shown: everything in
// it, whichever way it lists them.
void Backend::markSourceRead(int kind, qint64 id) {
    if (kind < Source::Unread || kind > Source::Feed)
        return;
    Miniflux::EntryFilter filter = entryFilter({Source::Kind(kind), id, -1, {}});
    filter.unordered = true;
    markFilteredRead(filter, {});
}

bool Backend::unreadOnly(const View &view) const {
    return view.search.isEmpty() && view.kind != Source::Starred && !view.all;
}

void Backend::markFilteredRead(Miniflux::EntryFilter filter, const QString &key) {
    filter.unreadOnly = true;
    if (bulkBlocked(true))
        return;
    whenWritesSettle([this, filter, key] {
        if (!key.isEmpty() && (key != listKey() || m_viewPending)) {
            emit notice(tr("The list changed, so nothing was marked."), true);
            return;
        }
        if (bulkBlocked(false))
            return;
        clearUndo();
        m_bulk = true;
        ++m_writeEpoch;
        markAllByIds(filter, {}, [this, key, busy = hold()](const Miniflux::Reply &reply, const QJsonArray &ids) {
            m_bulk = false;
            ++m_writeEpoch;
            if (check(reply, tr("Couldn't mark everything as read"))) {
                const bool sameList = !key.isEmpty() && key == listKey() && !m_viewPending;
                applyRead(ids, false, sameList);
                if (!ids.isEmpty()) {
                    m_undoIds = ids;
                    m_undoKey = sameList ? key : QString();
                    m_undoTimer->start();
                    emit undoableChanged();
                    emit undoOffered(tr("%Ln articles marked as read.", "", ids.size()));
                }
                loadSources();
            }
            for (Field field : {Read, Star})
                send(field, m_writes[field].keys());
            writesSettled();
        });
    });
}

void Backend::undoMarkRead() {
    if (m_undoIds.isEmpty() || bulkBlocked(true))
        return;
    const QJsonArray ids = std::exchange(m_undoIds, {});
    const QString key = m_undoKey;
    m_undoTimer->stop();
    emit undoableChanged();
    whenWritesSettle([this, ids, key, session = m_sessionNumber] {
        if (session != m_sessionNumber)
            return;
        if (bulkBlocked(false)) {
            // Still offered: it can be asked again once they've gone.
            m_undoIds = ids;
            m_undoKey = key;
            m_undoTimer->start();
            emit undoableChanged();
            return;
        }
        m_bulk = true;
        ++m_writeEpoch;
        markBatch(ids, 0, true, [this, ids, key, busy = hold()](const Miniflux::Reply &reply) {
            m_bulk = false;
            ++m_writeEpoch;
            if (check(reply, tr("Couldn't mark them as unread again"))) {
                const bool sameList = !key.isEmpty() && key == listKey() && !m_viewPending;
                applyRead(ids, true, sameList);
                emit notice(tr("Marked as unread again."), false);
                loadSources();
                // Another list of unread ones now, shown without them: they
                // come back on its first page.
                if (!sameList && !m_viewPending && unreadOnly(shownView()))
                    loadEntries(true);
            }
            for (Field field : {Read, Star})
                send(field, m_writes[field].keys());
            writesSettled();
        });
    });
}

// Marks made offline, or before the account was known, go first: a bulk
// mark asked for meanwhile would run ahead of them, so it waits for them,
// and is refused while they can't go.
bool Backend::bulkBlocked(bool replay) {
    // Sent first, when they can go: the bulk mark then waits for them.
    if (replay && !m_offline)
        replayPending();
    if (pendingChanges() == 0 && verified())
        return false;
    verify();
    emit notice(m_offline ? tr("Paper is offline, so nothing was marked. Try again once it's back.")
                : !verified() ? tr("Paper is still checking your account, so nothing was marked. Try again in a moment.")
                              : tr("Paper is still sending earlier changes. Try again in a moment."),
                true);
    return true;
}

void Backend::clearUndo() {
    if (m_undoTimer)
        m_undoTimer->stop();
    if (m_undoIds.isEmpty())
        return;
    m_undoIds = {};
    m_undoKey.clear();
    emit undoableChanged();
}

// A mark made since the bulk one was asked for stays as the user left it.
// In a list of unread articles only, the rows marked read have left the
// server's list, and the ones not loaded yet will never come: the list's
// length counts both, so the next page starts in the right place.
void Backend::applyRead(const QJsonArray &ids, bool unread, bool sameList) {
    QSet<qint64> marked;
    for (const QJsonValue &id : ids)
        marked.insert(id.toInteger());
    cacheFlags(marked, Read, unread);
    int changed = 0;
    for (int row = 0; row < m_entries.rowCount(); ++row) {
        const qint64 id = m_entries.at(row).id;
        if (!marked.contains(id))
            continue;
        if (auto it = m_writes[Read].find(id); it != m_writes[Read].end()) {
            it->confirmed = unread;
            continue;
        }
        if (m_entries.at(row).unread != unread) {
            m_entries.setUnread(row, unread);
            changed += !m_insertedRows.contains(id);
        }
    }
    if (unreadOnly(shownView())) {
        m_departed += unread ? -changed : changed;
        // Elsewhere, an article not listed may belong to another list: a
        // page that finds nothing more settles the length.
        if (sameList)
            m_total += unread ? int(marked.size()) - changed : changed - int(marked.size());
        m_total = std::max<int>(m_total, m_entries.rowCount());
        emit loadingChanged();
    }
    emit articleChanged();
}

// Every page of ids first, so marking doesn't move the pages still to come;
// then the marks, a batch at a time.
void Backend::markAllByIds(const Miniflux::EntryFilter &filter, QJsonArray ids, const IdsCallback &done) {
    Miniflux::EntryFilter page = filter;
    page.limit = IdsPage;
    page.offset = int(ids.size());
    m_client.entryIds(page, m_session, [this, filter, ids, done](const Miniflux::Reply &reply) mutable {
        const QJsonObject object = reply.json.object();
        const QJsonValue page = object.value("entry_ids");
        const bool shaped = object.value("total").isDouble()
                            && (page.isArray() || (page.isNull() && object.value("total").toInt() == 0));
        if (!shaped || !reply.ok()) {
            done(expect(reply, shaped), {});
            return;
        }
        for (const QJsonValue &id : page.toArray())
            ids.append(id);
        if (!page.toArray().isEmpty() && ids.size() < object.value("total").toInt()) {
            markAllByIds(filter, ids, done);
            return;
        }
        markBatch(ids, 0, false, [done, ids](const Miniflux::Reply &marked) { done(marked, ids); });
    });
}

void Backend::markBatch(const QJsonArray &ids, int from, bool unread, const Miniflux::Callback &done) {
    if (from >= ids.size()) {
        Miniflux::Reply finished;
        finished.status = 204;
        done(finished);
        return;
    }
    QJsonArray batch;
    for (int i = from; i < std::min<int>(ids.size(), from + IdsPage); ++i)
        batch.append(ids[i]);
    m_client.setRead(batch, !unread, m_session,
                 [this, ids, from, unread, done](const Miniflux::Reply &reply) {
                     Miniflux::Reply result = expect(reply, reply.status == 204);
                     if (result.ok()) {
                         markBatch(ids, from + IdsPage, unread, done);
                         return;
                     }
                     // Some were marked: one message says how many, and the
                     // lists show what the server has now.
                     if (from > 0) {
                         result.error = tr("Only %1 of %2 articles were changed.").arg(from).arg(ids.size());
                         loadSources();
                         loadEntries(true);
                     }
                     done(result);
                 });
}

// Each feed is refreshed with its own call, which Miniflux answers once the
// feed has been fetched, so the reload after them shows what arrived.
void Backend::refresh() {
    if (m_refreshing || !m_configured)
        return;
    // Started offline: the account is asked for again, and the lists load
    // once it answers.
    if (!accountReady())
        return;
    m_refreshQueue.clear();
    m_refreshFailures.clear();
    for (const Source &source : m_sources.rows()) {
        if (source.kind != Source::Feed)
            continue;
        if (m_search.isEmpty() && m_kind == Source::Feed && source.id != m_kindId)
            continue;
        if (m_search.isEmpty() && m_kind == Source::Category && source.categoryId != m_kindId)
            continue;
        m_refreshQueue.append(source.id);
    }
    if (m_refreshQueue.isEmpty()) {
        // Nothing listed yet (offline at start): try loading everything.
        reload();
        return;
    }
    setRefreshing(true);
    // After any change to a feed still on its way, never beside it.
    const QList<qint64> feeds = std::exchange(m_refreshQueue, {});
    structural([this, feeds](std::function<void()> next) {
        m_refreshQueue = feeds;
        m_refreshDone = std::move(next);
        for (int i = 0; i < RefreshParallel; ++i)
            refreshNext();
    });
}

void Backend::structural(Step step) {
    m_structure.append(std::move(step));
    runStructure();
}

void Backend::runStructure() {
    if (m_structureBusy || m_structure.isEmpty())
        return;
    m_structureBusy = true;
    const Step step = m_structure.takeFirst();
    step([this, session = m_sessionNumber, called = std::make_shared<bool>(false)] {
        // An answer from another account's queue, or a step done twice.
        if (session != m_sessionNumber || std::exchange(*called, true))
            return;
        m_structureBusy = false;
        runStructure();
    });
}

void Backend::refreshNext() {
    if (m_refreshQueue.isEmpty()) {
        if (m_refreshRunning > 0)
            return;
        if (!m_refreshFailures.isEmpty())
            emit notice(tr("Couldn't refresh %1.").arg(m_refreshFailures.join(", ")), true);
        markLoaded();
        loadSources([this] {
            setRefreshing(false);
        });
        loadEntries(true);
        if (auto done = std::exchange(m_refreshDone, {}))
            done();
        return;
    }
    const qint64 id = m_refreshQueue.takeFirst();
    ++m_refreshRunning;
    m_client.refreshFeed(id, false, m_session, [this, id](const Miniflux::Reply &reply) {
        --m_refreshRunning;
        if (!check(expect(reply, reply.status == 204), {})) {
            const int row = m_sources.find(Source::Feed, id);
            m_refreshFailures.append(row >= 0 ? m_sources.at(row).title : QString::number(id));
            // An unreachable server fails every feed the same way.
            if (reply.unreachable)
                m_refreshQueue.clear();
        }
        refreshNext();
    });
}

void Backend::showWhole(QQuickItem *text, const QString &html) const {
    if (!text)
        return;
    text->setProperty("text", html);
    // Set by the text itself as it takes a long text, so cleared after.
    text->setFlag(QQuickItem::ItemObservesViewport, false);
    // Every picture goes into the text with it, ready to draw. Left for the
    // text to load, a picture shows as Qt's file icon, stretched, until it
    // has been decoded.
    auto *document = text->property("textDocument").value<QQuickTextDocument *>();
    if (!document || !m_images)
        return;
    static const QRegularExpression sources(QStringLiteral("src=\"(image://article/([^\"]+))\""));
    for (auto it = sources.globalMatch(html); it.hasNext();) {
        const QRegularExpressionMatch match = it.next();
        document->textDocument()->addResource(QTextDocument::ImageResource, QUrl(match.captured(1)),
                                              m_images->requestImage(match.captured(2), nullptr, {}));
    }
}

QString Backend::originalUrl() {
    const QVariantMap entry = article();
    if (entry.isEmpty())
        return {};
    // Only a web page: a feed can name any URL, and the desktop opens any.
    const QUrl url(entry.value("url").toString(), QUrl::TolerantMode);
    if (!url.isValid() || url.host().isEmpty() || (url.scheme() != "https" && url.scheme() != "http")) {
        emit notice(tr("This article has no web page to open."), true);
        return {};
    }
    return url.toString(QUrl::FullyEncoded);
}

void Backend::openOriginal() {
    if (const QString url = originalUrl(); !url.isEmpty())
        QDesktopServices::openUrl(QUrl(url, QUrl::TolerantMode));
}

void Backend::copyLink(const QString &url) {
    const QString link = url.isEmpty() ? article().value("url").toString() : url;
    if (link.isEmpty())
        return;
    QGuiApplication::clipboard()->setText(link);
    emit notice(tr("Link copied."), false);
}

void Backend::fetchFullContent() {
    if (m_entryIndex < 0 || fetchingContent())
        return;
    const qint64 id = m_entries.at(m_entryIndex).id;
    if (m_fullShown.contains(id) || m_fullContent.contains(id)) {
        showContent(id, !m_fullShown.contains(id));
        return;
    }
    m_fetching.insert(id);
    emit fetchingContentChanged();
    const qint64 feedId = m_entries.at(m_entryIndex).feedId;
    const int revision = m_feedRevision.value(feedId);
    m_client.fetchContent(id, m_session, [this, id, feedId, revision](const Miniflux::Reply &reply) {
        m_fetching.remove(id);
        emit fetchingContentChanged();
        if (!check(reply, tr("Couldn't fetch the full article")))
            return;
        // The feed's articles changed on the server since: this is older.
        if (revision != m_feedRevision.value(feedId))
            return;
        const QString content = reply.json.object().value("content").toString();
        if (content.trimmed().isEmpty())
            return;
        m_fullContent.insert(id, content);
        m_contentFeed.insert(id, feedId);
        showContent(id, true);
    });
}

void Backend::showContent(qint64 id, bool full) {
    const int row = m_entries.find(id);
    // Fetched for an article no longer listed: kept, to read offline.
    if (row < 0) {
        if (full)
            m_fullShown.insert(id);
        keepArticle(id);
        return;
    }
    if (full) {
        if (!m_fullShown.contains(id)) {
            m_feedContent.insert(id, m_entries.at(row).content);
            if (m_entries.at(row).textMissing)
                m_feedMissing.insert(id);
        }
        m_fullShown.insert(id);
        m_entries.setContent(row, m_fullContent.value(id));
    } else {
        m_fullShown.remove(id);
        m_entries.setContent(row, m_feedContent.take(id));
        // The feed's version never came: back to saying so.
        if (m_feedMissing.remove(id))
            m_entries.setTextMissing(row, true);
    }
    if (row == m_entryIndex) {
        showArticle();
        // The text the reader opened without has come, from the site.
        if (m_readWhenText == id && !m_entries.at(row).textMissing) {
            m_readWhenText = 0;
            if (m_entries.at(row).unread)
                change(row, Read, false);
        }
        emit articleChanged();
    }
    keepArticle(id);
}

int Backend::discover(const QString &url) {
    const QString address = url.trimmed();
    const int generation = ++m_discoverGeneration;
    if (address.isEmpty()) {
        QMetaObject::invokeMethod(this, [this, generation] {
            emit discoverFinished(generation, {}, tr("Type the address of a feed or a website."));
        }, Qt::QueuedConnection);
        return generation;
    }
    const QString target = address.contains("://") ? address : "https://" + address;
    m_client.discover(target, m_session, [this, generation, target](const Miniflux::Reply &reply) {
        // A newer search, or the dialog closing, made this one moot.
        if (generation != m_discoverGeneration)
            return;
        check(reply, {});
        QVariantList feeds;
        for (const QJsonValue &value : reply.json.array()) {
            const QJsonObject feed = value.toObject();
            const QString feedUrl = feed.value("url").toString();
            if (feedUrl.isEmpty())
                continue;
            const QString title = feed.value("title").toString();
            feeds.append(QVariantMap{{"url", feedUrl},
                                     {"title", title.isEmpty() || title == feedUrl ? QUrl(feedUrl).host() : title},
                                     {"type", feed.value("type").toString().toUpper()},
                                     {"subscribed", m_feedUrls.contains(feedUrl)}});
        }
        // Miniflux answers 404 for a page with no feeds; anything else (a
        // site it can't fetch, a refused key) it explains itself.
        QString error;
        if (feeds.isEmpty())
            error = reply.ok() || reply.status == 404 ? tr("No feeds found at %1.").arg(QUrl(target).host())
                                                      : reply.error;
        emit discoverFinished(generation, feeds, error);
    });
    return generation;
}

int Backend::subscribe(const QStringList &urls, qint64 categoryId) {
    const int request = ++m_subscribeRequest;
    if (urls.isEmpty()) {
        QMetaObject::invokeMethod(this, [this, request] {
            emit subscribeFinished(request, tr("Choose a feed to subscribe to."), {});
        }, Qt::QueuedConnection);
        return request;
    }
    // Every feed is asked for at once; the answer comes when the last is in.
    auto join = std::make_shared<Join>();
    auto added = std::make_shared<QStringList>();
    auto failures = std::make_shared<QStringList>();
    auto lastId = std::make_shared<qint64>(0);
    join->pending = urls.size();
    const QString startedOn = listKey();
    join->done = [this, request, added, failures, lastId, startedOn] {
        // One outcome per subscription: its failures, if any, or success.
        emit subscribeFinished(request, failures->join('\n'), *added);
        if (added->isEmpty())
            return;
        if (failures->isEmpty())
            emit notice(tr("Subscribed."), false);
        // Show the newest feed once it is listed, unless another list has
        // been chosen since.
        const qint64 id = *lastId;
        loadSources([this, id, startedOn] {
            const int row = m_sources.find(Source::Feed, id);
            if (row >= 0 && startedOn == listKey() && !m_viewPending)
                selectSource(row);
        });
    };
    for (const QString &url : urls) {
        m_client.subscribe(url, categoryId, m_session, [this, url, join, added, failures, lastId, busy = hold()](const Miniflux::Reply &reply) {
            const Miniflux::Reply result = expect(reply, reply.json.object().value("feed_id").toInteger() > 0);
            check(result, {});
            if (result.ok()) {
                added->append(url);
                m_feedUrls.insert(url);
                *lastId = reply.json.object().value("feed_id").toInteger();
            } else {
                failures->append(tr("Couldn't subscribe to %1: %2").arg(url, result.error));
            }
            join->finishOne();
        });
    }
    return request;
}

void Backend::unsubscribe(qint64 feedId) {
    if (!accountReady()) {
        emit notice(tr("Paper is still checking your account. Try again in a moment."), true);
        return;
    }
    const int row = m_sources.find(Source::Feed, feedId);
    if (row < 0) {
        emit notice(tr("That feed is no longer listed."), true);
        return;
    }
    const Source source = m_sources.at(row);
    m_client.unsubscribe(source.id, m_session, [this, source, busy = hold()](const Miniflux::Reply &reply) {
        if (!check(expect(reply, reply.status == 204), tr("Couldn't unsubscribe from %1").arg(source.title)))
            return;
        emit notice(tr("Unsubscribed from %1.").arg(source.title), false);
        loadSources();
        // The list may have held its articles.
        if (m_kind != Source::Feed || m_kindId != source.id)
            loadEntries(true);
    });
}

int Backend::createCategory(const QString &title) {
    const int request = ++m_categoryRequest;
    const QString name = title.trimmed();
    if (name.isEmpty()) {
        QMetaObject::invokeMethod(this, [this, request] {
            emit categoryCreated(request, 0, tr("Name the category."));
        }, Qt::QueuedConnection);
        return request;
    }
    m_client.createCategory(name, m_session,
                  [this, request, name, busy = hold()](const Miniflux::Reply &reply) {
        const Miniflux::Reply result = expect(reply, reply.json.object().value("id").toInteger() > 0);
        check(result, {});
        if (!result.ok()) {
            emit categoryCreated(request, 0, tr("Couldn't create %1: %2").arg(name, result.error));
            return;
        }
        const qint64 id = reply.json.object().value("id").toInteger();
        loadSources([this, request, id] { emit categoryCreated(request, id, {}); });
    });
    return request;
}

int Backend::renameCategory(qint64 id, const QString &title) {
    const int request = ++m_categoryRequest;
    const QString name = title.trimmed();
    const int row = m_sources.find(Source::Category, id);
    // Nothing to ask the server: answered at once, after the caller has
    // the request number.
    const auto answer = [this, request](const QString &error) {
        QMetaObject::invokeMethod(this, [this, request, error] { emit categoryRenamed(request, error); },
                                  Qt::QueuedConnection);
    };
    if (name.isEmpty()) {
        answer(tr("Name the category."));
        return request;
    }
    if (row < 0 || m_sources.at(row).title == name || (id == m_uncategorized && m_uncategorized != 0)) {
        answer({});
        return request;
    }
    m_client.renameCategory(id, name, m_session,
                 [this, request, name, busy = hold()](const Miniflux::Reply &reply) {
        const Miniflux::Reply result = expect(reply, reply.json.object().value("id").toInteger() > 0);
        check(result, {});
        if (!result.ok()) {
            emit categoryRenamed(request, tr("Couldn't rename the category to %1: %2").arg(name, result.error));
            return;
        }
        loadSources([this, request] { emit categoryRenamed(request, {}); });
    });
    return request;
}

void Backend::deleteCategory(qint64 id) {
    const int row = m_sources.find(Source::Category, id);
    if (row < 0 || (id == m_uncategorized && m_uncategorized != 0))
        return;
    const Source category = m_sources.at(row);
    // Miniflux would unsubscribe from every feed in it.
    if (!categoryEmpty(id)) {
        emit notice(tr("Move the feeds out of %1 before deleting it.").arg(category.title), true);
        return;
    }
    // The sidebar may be out of date: a feed moved in a moment ago, or from
    // another client. Asked again just before, any feed, or no answer,
    // and it stays.
    structural([this, category, busy = hold()](std::function<void()> next) {
        const QString failure = tr("Couldn't delete %1").arg(category.title);
        m_client.categoryFeeds(category.id, m_session,
                     [this, category, failure, next, busy](const Miniflux::Reply &reply) {
            if (!check(expect(reply, reply.json.isArray()), failure)) {
                next();
                return;
            }
            if (!reply.json.array().isEmpty()) {
                emit notice(tr("Move the feeds out of %1 before deleting it.").arg(category.title), true);
                loadSources(next);
                return;
            }
            m_client.deleteCategory(category.id, m_session,
                            [this, category, failure, next, busy](const Miniflux::Reply &reply) {
                if (check(expect(reply, reply.status == 204), failure)) {
                    // Shown, it goes back to Unread.
                    if (m_kind == Source::Category && m_kindId == category.id)
                        selectSource(0);
                }
                loadSources(next);
            });
        });
    });
}

bool Backend::categoryEmpty(qint64 id) const {
    const int row = m_sources.find(Source::Category, id);
    return row >= 0 && (row + 1 >= m_sources.rowCount() || m_sources.at(row + 1).kind != Source::Feed);
}

void Backend::moveFeed(qint64 feedId, qint64 categoryId) {
    const int row = m_sources.find(Source::Feed, feedId);
    // Into any of the server's categories, Uncategorized too while it's
    // left out of the sidebar.
    const bool known = std::any_of(m_categories.cbegin(), m_categories.cend(), [categoryId](const QVariant &category) {
        return category.toMap().value("id").toLongLong() == categoryId;
    });
    if (row < 0 || m_sources.at(row).categoryId == categoryId || !known)
        return;
    const QString title = m_sources.at(row).title;
    structural([this, feedId, categoryId, title, busy = hold()](std::function<void()> next) {
        m_client.updateFeed(feedId, {{"categoryId", categoryId}}, m_session,
                     [this, title, next, busy](const Miniflux::Reply &reply) {
            if (!check(expect(reply, reply.json.object().value("id").toInteger() > 0), tr("Couldn't move %1").arg(title))) {
                next();
                return;
            }
            loadSources(next);
            // A category shown may have gained or lost its articles.
            if (m_kind == Source::Category)
                loadEntries(true);
        });
    });
}

void Backend::setFullText(qint64 feedId, bool on) {
    const int row = m_sources.find(Source::Feed, feedId);
    if (row < 0)
        return;
    const QString title = m_sources.at(row).title;
    // The setting is the feed's on the server, for every client. Turned
    // on, the recent articles are fetched in full straight away; turned
    // off, the full texts already fetched stay, and new ones come as the
    // feed sends them.
    structural([this, feedId, on, title, busy = hold()](std::function<void()> next) {
        m_client.updateFeed(feedId, {{"crawler", on}}, m_session,
                     [this, feedId, on, title, next, busy](const Miniflux::Reply &reply) {
            if (!check(expect(reply, reply.json.object().value("id").toInteger() > 0), tr("Couldn't change %1").arg(title))) {
                next();
                return;
            }
            loadSources();
            if (on)
                fetchRecentInFull(feedId, title, next);
            else
                next();
        });
    });
}

void Backend::refetchFullText(qint64 feedId) {
    const int row = m_sources.find(Source::Feed, feedId);
    if (row < 0)
        return;
    const QString title = m_sources.at(row).title;
    structural([this, feedId, title, busy = hold()](std::function<void()> next) {
        fetchRecentInFull(feedId, title, next);
    });
}

// A forced refresh has Miniflux run the articles in the feed's latest
// response through again, from their sites now; older ones keep their text.
void Backend::fetchRecentInFull(qint64 feedId, const QString &title, std::function<void()> next) {
    m_client.refreshFeed(feedId, true, m_session,
                 [this, feedId, title, next, busy = hold()](const Miniflux::Reply &reply) {
        const Miniflux::Reply result = expect(reply, reply.status == 204);
        if (!check(result, {})) {
            emit notice(tr("Always Full Text is on for %1, but its recent articles couldn't be fetched: %2")
                            .arg(title, result.error), true);
            next();
            return;
        }
        reloadFeedTexts(feedId, [this, next] { loadSources(next); });
    });
}

// The feed's articles fetched again, and the ones loaded take their new
// text in place: the list, its pages and the article open stay as they are.
void Backend::reloadFeedTexts(qint64 feedId, std::function<void()> then) {
    ++m_feedRevision[feedId];
    // Full texts fetched by hand before are out of date, listed or not.
    for (auto it = m_contentFeed.begin(); it != m_contentFeed.end();) {
        if (it.value() == feedId) {
            m_fullContent.remove(it.key());
            m_feedContent.remove(it.key());
            m_fullShown.remove(it.key());
            it = m_contentFeed.erase(it);
        } else {
            ++it;
        }
    }
    int loaded = 0;
    for (const Entry &entry : m_entries.entries())
        loaded += entry.feedId == feedId;
    Miniflux::EntryFilter filter;
    filter.feedId = feedId;
    filter.limit = std::max(loaded, 50);
    // The kept copies lose the full text fetched before, and take the new.
    for (QJsonObject &article : m_kept) {
        if (article.value("entry").toObject().value("feed_id").toInteger() == feedId && article.contains("full")) {
            article.remove("full");
            article.remove("fullShown");
            m_keptTimer->start();
        }
    }
    m_client.entries(filter, m_session, [this, then](const Miniflux::Reply &reply) {
        if (check(reply, {})) {
            QHash<qint64, QString> texts;
            for (const QJsonValue &value : reply.json.object().value("entries").toArray())
                texts.insert(value.toObject().value("id").toInteger(), value.toObject().value("content").toString());
            for (QJsonObject &article : m_kept) {
                QJsonObject entry = article.value("entry").toObject();
                const auto text = texts.constFind(entry.value("id").toInteger());
                if (text == texts.cend() || entry.value("content").toString() == *text || textBytes(*text) > ArticleBytes)
                    continue;
                entry.insert("content", *text);
                article.insert("entry", entry);
                article.insert("bytes", double(textBytes(*text)));
                m_keptTimer->start();
            }
            for (const QJsonValue &value : reply.json.object().value("entries").toArray()) {
                const Entry fresh = Entry::fromJson(value.toObject());
                const int row = m_entries.find(fresh.id);
                if (row < 0 || m_entries.at(row).content == fresh.content)
                    continue;
                m_entries.setContent(row, fresh.content);
                if (row == m_entryIndex) {
                    showArticle();
                    emit articleChanged();
                }
            }
        }
        then();
    });
}

QString Backend::serviceName(const QString &id) {
    return id == "reader" ? tr("Readwise Reader") : id == "raindrop" ? tr("Raindrop") : QString();
}

void Backend::askService(const QString &id, const QByteArray &verb, const QString &path, const QByteArray &body,
                         const QString &token, std::function<void(const ServiceReply &)> done) {
    const QUrl server = m_serviceServers.value(id);
    QUrl url = server;
    url.setPath(server.path() + path);
    QNetworkRequest request(url);
    request.setTransferTimeout(Miniflux::TransferTimeout);
    request.setRawHeader("Authorization", (id == "reader" ? "Token " : "Bearer ") + token.toUtf8());
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    // The token is the service's alone: never carried to another host.
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
    QNetworkReply *reply = m_serviceNetwork.sendCustomRequest(request, verb, body);
    connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
    connect(reply, &QNetworkReply::finished, this, [reply, id, done = std::move(done)] {
        ServiceReply result;
        result.status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        result.json = QJsonDocument::fromJson(reply->readAll());
        const QString name = serviceName(id);
        result.timedOut = reply->error() == QNetworkReply::OperationCanceledError;
        if (result.status == 401 || result.status == 403)
            result.error = tr("%1 didn't accept the token.").arg(name);
        else if (result.status == 429)
            result.error = tr("%1 asked for a moment's rest. Try again shortly.").arg(name);
        else if (result.timedOut)
            result.error = tr("%1 took too long to answer.").arg(name);
        else if (result.status == 0 || reply->error() != QNetworkReply::NoError) {
            const QString message = result.json.object().value("errorMessage").toString();
            result.error = !message.isEmpty() ? message
                           : result.status ? tr("%1 answered %2.").arg(name).arg(result.status)
                                           : tr("Couldn't reach %1.").arg(name);
        }
        done(result);
    });
}

QVariantList Backend::services() const {
    QVariantList list;
    const QString target = saveTarget();
    for (const QString &id : {QStringLiteral("reader"), QStringLiteral("raindrop")}) {
        QVariantMap row{{"id", id}, {"name", serviceName(id)}, {"connected", m_tokens.contains(id)}, {"isDefault", id == target}};
        if (id == "raindrop") {
            const bool unsorted = m_raindropCollection == -1 || m_raindropCollectionTitle.isEmpty();
            row.insert("collection", unsorted ? tr("Unsorted") : m_raindropCollectionTitle);
            row.insert("collectionId", unsorted ? -1 : m_raindropCollection);
        }
        list.append(row);
    }
    return list;
}

// The one chosen; with none chosen, the only one connected. Readwise users
// from before keep saving there, as their only service.
QString Backend::saveTarget() const {
    if (m_tokens.contains(m_saveTarget))
        return m_saveTarget;
    // One chosen but out of reach (its keyring is locked) goes nowhere
    // else on its own: W asks.
    return m_saveTarget.isEmpty() && m_tokens.size() == 1 ? m_tokens.begin().key() : QString();
}

QString Backend::saveTargetName() const {
    const QString target = saveTarget();
    if (target == "raindrop" && m_raindropCollection != -1 && !m_raindropCollectionTitle.isEmpty())
        return tr("%1 in Raindrop").arg(m_raindropCollectionTitle);
    return serviceName(target);
}

int Backend::connectService(const QString &id, const QString &token) {
    if (Ai::isProvider(id))
        return connectAi(id, token.trimmed());
    const int request = ++m_serviceRequest;
    const QString key = token.trimmed();
    if (id != "reader" && id != "raindrop")
        return request;
    // Each service's own check: Readwise's auth answers 204, Raindrop's
    // user answers with the account. The answer counts only for the
    // account and the request it was asked for: one cancelled, replaced,
    // or from before another account signed in is dropped.
    const QString path = id == "reader" ? "/api/v2/auth/" : "/rest/v1/user";
    askService(id, "GET", path, {}, key,
               [this, id, request, key, session = m_sessionNumber, user = m_configUser](const ServiceReply &reply) {
        if (request != m_serviceRequest || session != m_sessionNumber || user != m_configUser)
            return;
        const bool ok = id == "reader" ? reply.status == 204
                                       : reply.status == 200 && reply.json.object().value("result").toBool()
                                             && reply.json.object().value("user").isObject();
        if (!reply.error.isEmpty() || !ok) {
            emit serviceConnectFinished(request, !reply.error.isEmpty() ? reply.error
                                                 : tr("%1 answered %2.").arg(serviceName(id)).arg(reply.status));
            return;
        }
        const QString config = tokenKey(id);
        QSet<QString> keys = m_keyringKeys;
        QJsonObject changes;
        QString previous;
        // One in a keyring that wouldn't take the new key stays there:
        // retired once the file has the new one.
        const bool wasInKeyring = keys.contains(config);
        const bool staged = stageSecret(config, key, keyringAccount(config), keys, changes, &previous);
        changes.insert("keyring", keyringList(keys));
        // With nothing chosen, the first one connected is where W saves.
        const bool first = !m_tokens.contains(m_saveTarget) && !m_unavailable.contains(m_saveTarget);
        if (first)
            changes.insert("save_target", id);
        if (const QString saved = saveConfig(changes); !saved.isEmpty()) {
            if (staged)
                unstageSecret(config, keyringAccount(config), previous);
            emit serviceConnectFinished(request, saved);
            return;
        }
        m_keyringKeys = keys;
        m_unavailable.remove(id);
        if (first)
            m_saveTarget = id;
        m_tokens.insert(id, key);
        emit servicesChanged();
        emit serviceConnectFinished(request, {});
        emit notice(tr("%1 is connected.").arg(serviceName(id)), false);
        // The old key a locked keyring keeps: said after, so it's seen.
        if (wasInKeyring && !staged)
            retireSecrets({{keyringAccount(config), config, true}});
        if (id == "raindrop")
            loadRaindropCollections();
    });
    return request;
}

void Backend::cancelServiceConnect() {
    ++m_serviceRequest;
}

// Written first, then out of the keyring. Saving goes on to the other
// one, if it's connected, and stays there.
void Backend::disconnectService(const QString &id) {
    if (Ai::isProvider(id)) {
        disconnectAi(id);
        return;
    }
    if (!m_tokens.contains(id) && !m_unavailable.contains(id))
        return;
    ++m_serviceRequest;
    const QString config = tokenKey(id);
    QSet<QString> keys = m_keyringKeys;
    const bool inKeyring = keys.remove(config);
    QJsonObject changes{{config, QJsonValue::Null}, {"keyring", keyringList(keys)}};
    if (id == "raindrop")
        changes.insert("raindrop_collection", QJsonValue::Null);
    const QString other = id == "reader" ? QStringLiteral("raindrop") : QStringLiteral("reader");
    const QString target = m_saveTarget == id || m_saveTarget.isEmpty() ? (m_tokens.contains(other) ? other : QString()) : m_saveTarget;
    changes.insert("save_target", target.isEmpty() ? QJsonValue() : QJsonValue(target));
    if (const QString error = saveConfig(changes); !error.isEmpty()) {
        emit notice(error, true);
        return;
    }
    m_keyringKeys = keys;
    if (inKeyring || m_useKeyring)
        retireSecrets({{keyringAccount(config), config, inKeyring}});
    m_saveTarget = target;
    if (id == "raindrop") {
        m_raindropCollection = -1;
        m_raindropCollectionTitle.clear();
        m_raindropCollections.clear();
        emit raindropCollectionsChanged();
    }
    m_tokens.remove(id);
    m_unavailable.remove(id);
    emit servicesChanged();
}

void Backend::setSaveTarget(const QString &id) {
    if (!m_tokens.contains(id) || id == m_saveTarget)
        return;
    if (const QString error = saveConfig({{"save_target", id}}); !error.isEmpty()) {
        emit notice(error, true);
        return;
    }
    m_saveTarget = id;
    emit servicesChanged();
}

// AI providers: keys kept like the services' tokens, the one T uses, and
// each one's model, chosen from what the key offers.

QString Backend::activeAi() const {
    if (m_aiKeys.contains(m_aiProvider))
        return m_aiProvider;
    // One chosen but locked in the keyring isn't swapped for another.
    return m_aiProvider.isEmpty() && m_aiKeys.size() == 1 ? m_aiKeys.begin().key() : QString();
}

QVariantList Backend::aiProviders() const {
    QVariantList list;
    const QString active = activeAi();
    for (const QString &id : Ai::providers()) {
        const QString model = m_aiModels.value(id);
        QStringList models = m_aiModelLists.value(id);
        if (!model.isEmpty() && !models.contains(model))
            models.prepend(model);
        list.append(QVariantMap{{"id", id},
                                {"name", Ai::name(id)},
                                {"connected", m_aiKeys.contains(id)},
                                {"unavailable", m_aiUnavailable.contains(id)},
                                {"active", id == active},
                                {"model", model},
                                {"models", models},
                                {"keysPage", Ai::keysPage(id).toString()}});
    }
    return list;
}

QJsonValue Backend::aiConfig(const QString &provider, const QHash<QString, QString> &models) const {
    QJsonObject chosen;
    for (auto it = models.begin(); it != models.end(); ++it)
        chosen.insert(it.key(), it.value());
    if (provider.isEmpty() && chosen.isEmpty())
        return QJsonValue();
    QJsonObject ai{{"models", chosen}};
    if (!provider.isEmpty())
        ai.insert("provider", provider);
    return ai;
}

QNetworkReply *Backend::askAi(const QString &id, const Ai::Request &call, int timeout, std::function<void(const ServiceReply &)> done) {
    const QUrl server = m_serviceServers.value(id, Ai::server(id));
    QUrl url = server;
    const qsizetype query = call.path.indexOf('?');
    url.setPath(server.path() + call.path.left(query));
    if (query >= 0)
        url.setQuery(call.path.mid(query + 1));
    QNetworkRequest request(url);
    request.setTransferTimeout(timeout);
    for (const auto &[name, value] : call.headers)
        request.setRawHeader(name, value);
    // The key is the provider's alone: never carried to another host.
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
    QNetworkReply *reply = m_serviceNetwork.sendCustomRequest(request, call.verb, call.body);
    connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
    connect(reply, &QNetworkReply::finished, this, [reply, id, done = std::move(done)] {
        ServiceReply result;
        result.status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        result.json = QJsonDocument::fromJson(reply->readAll());
        const QString name = Ai::name(id);
        result.timedOut = reply->error() == QNetworkReply::OperationCanceledError;
        if (result.status == 401 || result.status == 403)
            result.error = tr("%1 didn't accept the key.").arg(name);
        else if (result.status == 429)
            result.error = tr("%1 asked for a moment's rest. Try again shortly.").arg(name);
        else if (result.timedOut)
            result.error = tr("%1 took too long to answer.").arg(name);
        else if (result.status == 0 || reply->error() != QNetworkReply::NoError) {
            const QString message = Ai::errorMessage(result.json);
            result.error = !message.isEmpty() ? tr("%1: %2").arg(name, message)
                           : result.status ? tr("%1 answered %2.").arg(name).arg(result.status)
                                           : tr("Couldn't reach %1.").arg(name);
        }
        done(result);
    });
    return reply;
}

// The key is checked before it's kept; for all but OpenRouter the check
// brings the models too, and a quick one is chosen from them.
int Backend::connectAi(const QString &id, const QString &key) {
    const int request = ++m_serviceRequest;
    askAi(id, Ai::check(id, key), Miniflux::TransferTimeout,
          [this, id, request, key, session = m_sessionNumber, user = m_configUser](const ServiceReply &reply) {
        if (request != m_serviceRequest || session != m_sessionNumber || user != m_configUser)
            return;
        if (!reply.error.isEmpty() || reply.status != 200) {
            emit serviceConnectFinished(request, !reply.error.isEmpty() ? reply.error
                                                 : tr("%1 answered %2.").arg(Ai::name(id)).arg(reply.status));
            return;
        }
        const QStringList models = id == "openrouter" ? QStringList() : Ai::parseModels(id, reply.json);
        QHash<QString, QString> chosen = m_aiModels;
        if (!models.isEmpty() && !models.contains(chosen.value(id)))
            chosen.insert(id, Ai::pickModel(id, models));
        // With none chosen, the first one connected is the one T uses.
        const QString provider = m_aiKeys.contains(m_aiProvider) || m_aiUnavailable.contains(m_aiProvider) ? m_aiProvider : id;
        const QString config = "ai_" + id + "_key";
        QSet<QString> keys = m_keyringKeys;
        QJsonObject changes;
        QString previous;
        // One in a keyring that wouldn't take the new key stays there:
        // retired once the file has the new one.
        const bool wasInKeyring = keys.contains(config);
        const bool staged = stageSecret(config, key, keyringAccount(config), keys, changes, &previous);
        changes.insert("keyring", keyringList(keys));
        changes.insert("ai", aiConfig(provider, chosen));
        if (const QString saved = saveConfig(changes); !saved.isEmpty()) {
            if (staged)
                unstageSecret(config, keyringAccount(config), previous);
            emit serviceConnectFinished(request, saved);
            return;
        }
        m_keyringKeys = keys;
        m_aiUnavailable.remove(id);
        m_aiKeys.insert(id, key);
        m_aiProvider = provider;
        m_aiModels = chosen;
        if (!models.isEmpty())
            m_aiModelLists.insert(id, models);
        emit aiChanged();
        emit serviceConnectFinished(request, {});
        emit notice(tr("%1 is connected.").arg(Ai::name(id)), false);
        if (wasInKeyring && !staged)
            retireSecrets({{keyringAccount(config), config, true}});
        if (id == "openrouter")
            loadAiModels(id);
    });
    return request;
}

// T goes on to another one connected, if there is one.
void Backend::disconnectAi(const QString &id) {
    if (!m_aiKeys.contains(id) && !m_aiUnavailable.contains(id))
        return;
    ++m_serviceRequest;
    const QString config = "ai_" + id + "_key";
    QSet<QString> keys = m_keyringKeys;
    const bool inKeyring = keys.remove(config);
    QHash<QString, QString> chosen = m_aiModels;
    chosen.remove(id);
    QString provider = m_aiProvider;
    if (provider == id || provider.isEmpty()) {
        provider.clear();
        for (const QString &other : Ai::providers())
            if (other != id && m_aiKeys.contains(other)) {
                provider = other;
                break;
            }
    }
    QJsonObject changes{{config, QJsonValue::Null}, {"keyring", keyringList(keys)}, {"ai", aiConfig(provider, chosen)}};
    if (const QString error = saveConfig(changes); !error.isEmpty()) {
        emit notice(error, true);
        return;
    }
    m_keyringKeys = keys;
    // A summary on its way to it goes no further, before the keyring,
    // which may be slow to answer.
    dropSummaryRequests([&id](qint64, const SummaryRequest &request) { return request.provider == id; });
    if (inKeyring || m_useKeyring)
        retireSecrets({{keyringAccount(config), config, inKeyring}});
    m_aiKeys.remove(id);
    m_aiUnavailable.remove(id);
    m_aiModelLists.remove(id);
    m_aiModels = chosen;
    m_aiProvider = provider;
    emit aiChanged();
}

void Backend::setAiProvider(const QString &id) {
    if (!m_aiKeys.contains(id) || id == activeAi())
        return;
    if (const QString error = saveConfig({{"ai", aiConfig(id, m_aiModels)}}); !error.isEmpty()) {
        emit notice(error, true);
        return;
    }
    m_aiProvider = id;
    emit aiChanged();
}

void Backend::setSummaryStyle(const QString &style) {
    const bool paragraph = style == "paragraph";
    if ((style != "points" && !paragraph) || paragraph == m_summaryParagraph)
        return;
    if (const QString error = saveConfig({{"summary_style", style}}); !error.isEmpty()) {
        emit notice(error, true);
        emit aiChanged();
        return;
    }
    m_summaryParagraph = paragraph;
    emit aiChanged();
    emit summaryChanged();
}

void Backend::setAiModel(const QString &id, const QString &model) {
    if (!m_aiKeys.contains(id) || model.isEmpty() || m_aiModels.value(id) == model)
        return;
    QHash<QString, QString> chosen = m_aiModels;
    chosen.insert(id, model);
    if (const QString error = saveConfig({{"ai", aiConfig(m_aiProvider, chosen)}}); !error.isEmpty()) {
        emit notice(error, true);
        return;
    }
    m_aiModels = chosen;
    emit aiChanged();
}

// A list that fails keeps the last one; with no model chosen yet, a
// quick one from the new list is.
void Backend::loadAiModels(const QString &id) {
    const QString key = m_aiKeys.value(id);
    if (key.isEmpty())
        return;
    askAi(id, Ai::models(id, key), Miniflux::TransferTimeout,
          [this, id, key, session = m_sessionNumber, user = m_configUser](const ServiceReply &reply) {
        if (session != m_sessionNumber || user != m_configUser || m_aiKeys.value(id) != key)
            return;
        const QStringList models = reply.error.isEmpty() ? Ai::parseModels(id, reply.json) : QStringList();
        // The same list again changes nothing, so the sheet isn't redrawn
        // under the reader.
        if (models.isEmpty() || models == m_aiModelLists.value(id))
            return;
        m_aiModelLists.insert(id, models);
        if (m_aiModels.value(id).isEmpty())
            setAiModel(id, Ai::pickModel(id, models));
        emit aiChanged();
    });
}

// The text shown for the article, as a fingerprint: the same text, the
// same one, from one run to the next.
static QString textDigest(const QString &content) {
    // Named, so it is never taken for 1.4.0's number.
    return "sha256:" + QString::fromLatin1(QCryptographicHash::hash(content.toUtf8(), QCryptographicHash::Sha256).toHex().left(16));
}

static const QString ParagraphMark = QStringLiteral(":paragraph");

// With the style it is written in: a paragraph's is marked, so key points,
// 1.4's only style, keep the fingerprint they had.
QString Backend::summarySource(qint64 id) const {
    const int row = m_entries.find(id);
    return row < 0 ? QString() : textDigest(m_entries.at(row).content) + (m_summaryParagraph ? ParagraphMark : QString());
}

// A kept article whose text didn't come with it still shows its TL;DR,
// until the text arrives.
bool Backend::hasSummary(qint64 id) const {
    if (!m_summaries.contains(id))
        return false;
    const QString source = m_summarySource.value(id);
    if (source.endsWith(ParagraphMark) != m_summaryParagraph)
        return false;
    const int row = m_entries.find(id);
    if (row >= 0 && m_entries.at(row).textMissing && m_entries.at(row).content.isEmpty())
        return true;
    // Still 1.4.0's number, for a text too long to keep: matched now.
    if (row >= 0 && !source.isEmpty() && !source.startsWith(QStringLiteral("sha256:")))
        return source == QString::number(qHash(m_entries.at(row).content, 0));
    return source == summarySource(id);
}

void Backend::dropSummaryRequests(const std::function<bool(qint64, const SummaryRequest &)> &which) {
    QList<QPointer<QNetworkReply>> replies;
    for (auto it = m_summarizing.begin(); it != m_summarizing.end();) {
        if (which(it.key(), it.value())) {
            replies.append(it.value().reply);
            it = m_summarizing.erase(it);
        } else {
            ++it;
        }
    }
    if (replies.isEmpty())
        return;
    // Let go first, so an answer the abort brings at once is dropped.
    for (const QPointer<QNetworkReply> &reply : std::as_const(replies))
        if (reply)
            reply->abort();
    emit summaryChanged();
}

QVariantMap Backend::summary() const {
    if (m_entryIndex < 0 || m_summaryHidden.contains(m_entryId))
        return {};
    if (m_summarizing.contains(m_entryId) && m_summarizing.value(m_entryId).source == summarySource(m_entryId))
        return {{"loading", true}};
    if (m_summaryErrors.contains(m_entryId) && m_summaryErrorSource.value(m_entryId) == summarySource(m_entryId))
        return {{"error", m_summaryErrors.value(m_entryId)}};
    if (hasSummary(m_entryId))
        return {{"text", m_summaries.value(m_entryId)}};
    return {};
}

// Hides the TL;DR showing; shows one kept, or one on its way, again;
// and only otherwise asks for one.
void Backend::toggleSummary() {
    if (m_entryIndex < 0)
        return;
    const qint64 id = m_entryId;
    if (!summary().isEmpty()) {
        m_summaryHidden.insert(id);
        m_summaryErrors.remove(id);
        emit summaryChanged();
        return;
    }
    m_summaryHidden.remove(id);
    if (hasSummary(id) || (m_summarizing.contains(id) && m_summarizing.value(id).source == summarySource(id))) {
        emit summaryChanged();
        return;
    }
    // One on its way for the text before (F since): let go.
    dropSummaryRequests([id](qint64 other, const SummaryRequest &) { return other == id; });
    if (!canSummarize()) {
        emit notice(m_aiUnavailable.isEmpty() ? tr("Connect an AI provider under Integrations for a TL;DR.")
                                              : tr("Unlock the keyring for a TL;DR."),
                    true);
        return;
    }
    summarize(id);
}

// The article as it shows, the full text when fetched, sent to the chosen
// provider; the answer is kept with the article, whatever is open by then,
// unless the request was let go meanwhile.
void Backend::summarize(qint64 id) {
    const int row = m_entries.find(id);
    if (row < 0)
        return;
    const Entry &entry = m_entries.at(row);
    const QString text = ArticleHtml::markdown(entry.content, QUrl(entry.url)).trimmed();
    if (text.isEmpty()) {
        m_summaryErrors.insert(id, tr("This article has no text to summarize."));
        m_summaryErrorSource.insert(id, summarySource(id));
        emit summaryChanged();
        return;
    }
    const QString provider = activeAi();
    const QString key = m_aiKeys.value(provider);
    const QString language = QLocale::languageToString(QLocale(m_language.isEmpty() ? QStringLiteral("en") : m_language).language());
    const QString article = Ai::article(entry.title, entry.feedTitle, entry.author, text);
    const QString source = summarySource(id);
    const int number = ++m_summaryRequest;
    m_summarizing.insert(id, {number, provider, source, {}});
    m_summaryErrors.remove(id);
    emit summaryChanged();
    // Still the request asked for, and the provider still has this key.
    const auto current = [this, id, number, provider, key] {
        return m_summarizing.value(id).number == number && m_aiKeys.value(provider) == key;
    };
    const auto failed = [this, id, source, current](const QString &error) {
        if (!current())
            return;
        m_summarizing.remove(id);
        m_summaryErrors.insert(id, error);
        m_summaryErrorSource.insert(id, source);
        emit summaryChanged();
    };
    // The style as T was pressed, which the source names too.
    const bool paragraph = m_summaryParagraph;
    const auto ask = [this, id, provider, key, language, paragraph, article, source, current, failed](const QString &model) {
        if (!current())
            return;
        QNetworkReply *sent = askAi(provider, Ai::summarize(provider, key, model, Ai::instructions(language, paragraph), article),
              SummaryTimeout, [this, id, provider, paragraph, source, current, failed](const ServiceReply &reply) {
            if (!current())
                return;
            const QString summary = reply.error.isEmpty() ? Ai::parseSummary(provider, reply.json, paragraph) : QString();
            if (!reply.error.isEmpty() || summary.isEmpty()) {
                failed(!reply.error.isEmpty() ? reply.error : tr("%1 sent back no summary.").arg(Ai::name(provider)));
                return;
            }
            m_summarizing.remove(id);
            m_summaries.insert(id, summary);
            m_summarySource.insert(id, source);
            keepArticle(id);
            emit summaryChanged();
        });
        m_summarizing[id].reply = sent;
    };
    if (const QString model = m_aiModels.value(provider); !model.isEmpty()) {
        ask(model);
        return;
    }
    // No model chosen yet (its list never came): a quick one, first.
    m_summarizing[id].reply = askAi(provider, Ai::models(provider, key), Miniflux::TransferTimeout,
          [this, provider, ask, failed, current](const ServiceReply &reply) {
        if (!current())
            return;
        const QStringList models = reply.error.isEmpty() ? Ai::parseModels(provider, reply.json) : QStringList();
        if (models.isEmpty()) {
            failed(!reply.error.isEmpty() ? reply.error : tr("%1 offered no model to write with.").arg(Ai::name(provider)));
            return;
        }
        m_aiModelLists.insert(provider, models);
        setAiModel(provider, Ai::pickModel(provider, models));
        ask(m_aiModels.value(provider, Ai::pickModel(provider, models)));
    });
}

// Shift with a symbol is the symbol itself (Shift+/ types ?), so either
// way of writing it is the same shortcut; with a letter, Shift counts.
static QKeyCombination plainCombination(QKeyCombination combination) {
    const int key = combination.key();
    Qt::KeyboardModifiers modifiers = combination.keyboardModifiers()
        & (Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier | Qt::MetaModifier);
    const bool function = key >= Qt::Key_F1 && key <= Qt::Key_F35;
    if (!function && key < 0x01000000 && !QChar(char32_t(key)).isLetter())
        modifiers &= ~Qt::ShiftModifier;
    return QKeyCombination(modifiers, Qt::Key(key));
}

QString Backend::shortcutText(int key, int modifiers) const {
    const bool function = key >= Qt::Key_F1 && key <= Qt::Key_F35;
    // Space, Escape, Tab, the arrows and the modifiers on their own move
    // around and close things; they aren't anyone's to take.
    if (!function && (key <= Qt::Key_Space || key >= 0x01000000))
        return {};
    // Only Latin keys: with a second layout, Qt also reads an Arabic or
    // Cyrillic letter as the Latin one on its key, so ت would be J too.
    if (!function && key > 0x7e)
        return {};
    const QKeyCombination combination = plainCombination(QKeyCombination(Qt::KeyboardModifiers(modifiers), Qt::Key(key)));
    return QKeySequence(combination).toString(QKeySequence::PortableText);
}

QString Backend::normalShortcut(const QString &sequence) const {
    const QKeySequence keys = QKeySequence::fromString(sequence, QKeySequence::PortableText);
    if (keys.isEmpty())
        return {};
    QList<QKeyCombination> combinations;
    for (int i = 0; i < keys.count(); ++i)
        combinations.append(plainCombination(keys[i]));
    while (combinations.size() < 4)
        combinations.append(QKeyCombination::fromCombined(0));
    return QKeySequence(combinations[0], combinations[1], combinations[2], combinations[3]).toString(QKeySequence::PortableText);
}

// Why the shortcut can't be one, or empty when it can: a single key a
// press can make (Latin, not Space or the arrows), and none of the ones
// every field and page expects (copy, paste, undo, select all…).
QString Backend::shortcutRefusal(const QString &text) const {
    const QKeySequence keys = QKeySequence::fromString(text, QKeySequence::PortableText);
    if (keys.count() != 1 || shortcutText(keys[0].key(), keys[0].keyboardModifiers()) != text)
        return tr("%1 can't be a shortcut.").arg(text);
    for (const auto standard : {QKeySequence::Copy, QKeySequence::Cut, QKeySequence::Paste, QKeySequence::SelectAll,
                                QKeySequence::Undo, QKeySequence::Redo, QKeySequence::Find, QKeySequence::Print,
                                QKeySequence::Close, QKeySequence::Quit, QKeySequence::HelpContents}) {
        for (const QKeySequence &binding : QKeySequence::keyBindings(standard))
            if (binding.count() == 1 && normalShortcut(binding.toString(QKeySequence::PortableText)) == text)
                return tr("%1 is already taken.").arg(text);
    }
    return {};
}

QString Backend::setShortcut(const QString &action, const QString &sequence) {
    if (action != "save" && action != "pick")
        return {};
    const bool save = action == "save";
    const QString text = normalShortcut(sequence);
    if (const QString refusal = shortcutRefusal(text); !refusal.isEmpty())
        return text.isEmpty() ? tr("%1 can't be a shortcut.").arg(sequence) : refusal;
    if (text == (save ? m_pickShortcut : m_saveShortcut))
        return tr("%1 is already taken.").arg(text);
    if (text == (save ? m_saveShortcut : m_pickShortcut))
        return {};
    return storeShortcuts(save ? text : m_saveShortcut, save ? m_pickShortcut : text, true);
}

QString Backend::resetShortcuts(bool write) {
    if (m_saveShortcut == "W" && m_pickShortcut == "Shift+W")
        return {};
    return storeShortcuts(QStringLiteral("W"), QStringLiteral("Shift+W"), write);
}

// Both at once, so W and Shift+W can trade places; written first unless
// only for this run.
QString Backend::storeShortcuts(const QString &save, const QString &pick, bool write) {
    if (write) {
        QJsonObject shortcuts;
        if (save != "W")
            shortcuts.insert("save", save);
        if (pick != "Shift+W")
            shortcuts.insert("pick", pick);
        if (const QString error = saveConfig({{"shortcuts", shortcuts.isEmpty() ? QJsonValue() : QJsonValue(shortcuts)}});
            !error.isEmpty())
            return error;
    }
    m_saveShortcut = save;
    m_pickShortcut = pick;
    emit shortcutsChanged();
    return {};
}

void Backend::setRaindropCollection(qint64 id, const QString &title) {
    if (id == m_raindropCollection && title == m_raindropCollectionTitle)
        return;
    const QJsonValue value = id == -1 ? QJsonValue() : QJsonValue(QJsonObject{{"id", id}, {"title", title}});
    if (const QString error = saveConfig({{"raindrop_collection", value}}); !error.isEmpty()) {
        emit notice(error, true);
        return;
    }
    m_raindropCollection = id;
    m_raindropCollectionTitle = id == -1 ? QString() : title;
    emit servicesChanged();
}

// The top collections and the ones inside them, by name.
// Both lists, top level and nested, or nothing: a failed or older
// answer keeps the last complete list. A nested collection named like
// another shows the one it's in.
void Backend::loadRaindropCollections() {
    const QString token = m_tokens.value("raindrop");
    if (token.isEmpty())
        return;
    const int generation = ++m_collectionsGeneration;
    auto found = std::make_shared<QList<QJsonObject>>();
    auto pending = std::make_shared<int>(2);
    auto failed = std::make_shared<bool>(false);
    const auto collect = [this, found, pending, failed, token, generation](const ServiceReply &reply) {
        if (!reply.error.isEmpty() || !reply.json.object().value("result").toBool())
            *failed = true;
        // Both lists can name the same collection: it counts once.
        for (const QJsonValue &value : reply.json.object().value("items").toArray()) {
            const qint64 id = value.toObject().value("_id").toInteger();
            if (std::none_of(found->cbegin(), found->cend(), [id](const QJsonObject &item) { return item.value("_id").toInteger() == id; }))
                found->append(value.toObject());
        }
        if (--*pending > 0 || *failed || generation != m_collectionsGeneration || token != m_tokens.value("raindrop"))
            return;
        QHash<qint64, QString> titles;
        QHash<QString, int> uses;
        for (const QJsonObject &item : std::as_const(*found)) {
            titles.insert(item.value("_id").toInteger(), item.value("title").toString());
            ++uses[item.value("title").toString().toCaseFolded()];
        }
        QVariantList list;
        for (const QJsonObject &item : std::as_const(*found)) {
            QString title = item.value("title").toString();
            const qint64 parent = item.value("parent").toObject().value("$id").toInteger(0);
            if (uses.value(title.toCaseFolded()) > 1 && titles.contains(parent))
                title = titles.value(parent) + QStringLiteral(" / ") + title;
            list.append(QVariantMap{{"id", item.value("_id").toInteger()}, {"title", title}});
        }
        std::sort(list.begin(), list.end(), [](const QVariant &a, const QVariant &b) {
            return QString::localeAwareCompare(a.toMap().value("title").toString(), b.toMap().value("title").toString()) < 0;
        });
        m_raindropCollections = list;
        emit raindropCollectionsChanged();
    };
    askService("raindrop", "GET", "/rest/v1/collections", {}, token, collect);
    askService("raindrop", "GET", "/rest/v1/collections/childrens", {}, token, collect);
}

namespace {
// A page the browser shows, when it is a web page: its address, or none.
QString webPage(const QString &address) {
    const QUrl url(address);
    return (url.scheme() == "https" || url.scheme() == "http") && !url.host().isEmpty() ? url.toString(QUrl::FullyEncoded)
                                                                                         : QString();
}
} // namespace

void Backend::save(const QString &id, qint64 collection, const QString &collectionTitle, const QString &pageUrl,
                   const QString &pageTitle) {
    const QString token = m_tokens.value(id);
    if (token.isEmpty() || m_entryIndex < 0)
        return;
    const QString page = webPage(pageUrl);
    if (!pageUrl.isEmpty() && page.isEmpty())
        return;
    const QString url = page.isEmpty() ? originalUrl() : page;
    if (url.isEmpty())
        return;
    // The article, or the page, as it is now: the answer names it even after J.
    const QString fullTitle = page.isEmpty() ? m_entries.at(m_entryIndex).title
                            : pageTitle.trimmed().isEmpty() ? QUrl(page).host() : pageTitle.simplified();
    QString title = fullTitle;
    if (title.size() > 60)
        title = title.left(58).trimmed() + QChar(0x2026);
    QString where = serviceName(id);
    QByteArray body;
    QString path;
    if (id == "reader") {
        path = "/api/v3/save/";
        body = json(QJsonObject{{"url", url}, {"title", fullTitle}, {"saved_using", "Paper"}});
    } else {
        if (collection == -2) {
            collection = m_raindropCollection;
            if (collection != -1)
                where = tr("%1 in Raindrop").arg(m_raindropCollectionTitle);
        } else if (collection != -1) {
            where = tr("%1 in Raindrop").arg(collectionTitle);
        }
        path = "/rest/v1/raindrop";
        body = json(QJsonObject{{"link", url}, {"title", fullTitle},
                                {"collection", QJsonObject{{"$id", collection}}}, {"pleaseParse", QJsonObject()}});
    }
    askService(id, "POST", path, body, token, [this, id, title, where, collection, token, session = m_sessionNumber,
                                               busy = hold()](const ServiceReply &reply) {
        const QJsonObject answer = reply.json.object();
        // Saved only when the service says so in its own words: a sign-in
        // page or a refusal in a 200 is not a saved article.
        const QJsonObject item = answer.value("item").toObject();
        const bool confirmed = reply.error.isEmpty()
            && (id == "reader" ? (reply.status == 200 || reply.status == 201) && answer.contains("url")
                               : answer.value("result").toBool() && item.contains("_id"));
        if (!confirmed)
            m_quitting = false; // the window stays, so this can be read
        // Asked to sign in again only while it is still the same account
        // and token: one disconnected or replaced since needs nothing.
        const bool current = session == m_sessionNumber && m_tokens.value(id) == token;
        if ((reply.status == 401 || reply.status == 403) && current) {
            emit serviceNeedsReconnect(id, tr("Couldn't save “%1”: %2").arg(title, reply.error));
        } else if (reply.timedOut || (reply.error.isEmpty() && !confirmed)) {
            emit notice(tr("Couldn't confirm that “%1” reached %2. Check there before saving it again.").arg(title, where), true);
        } else if (!reply.error.isEmpty()) {
            emit notice(tr("Couldn't save “%1” to %2: %3").arg(title, where, reply.error), true);
        } else if (id == "reader" && reply.status == 200) {
            emit notice(tr("“%1” is already in Reader.").arg(title), false);
        } else if (id == "raindrop" && collection != -1 && item.value("collection").toObject().value("$id").toInteger(-1) == -1) {
            // Raindrop put it in Unsorted, whatever was asked.
            emit notice(tr("Saved “%1” to %2.").arg(title, tr("%1 in Raindrop").arg(tr("Unsorted"))), false);
        } else {
            emit notice(tr("Saved “%1” to %2.").arg(title, where), false);
        }
    });
}

QString Backend::keyringAccount(const QString &key) const {
    return key == "api_key" ? m_apiKeyAccount : m_client.server().toString() + '#' + QString::number(m_configUser);
}

QString Backend::tokenKey(const QString &id) {
    return id == "reader" ? QStringLiteral("readwise_token") : QStringLiteral("raindrop_token");
}

QJsonValue Backend::keyringList(const QSet<QString> &keys) {
    return keys.isEmpty() ? QJsonValue() : QJsonValue(QJsonArray::fromStringList(QStringList(keys.begin(), keys.end())));
}

// A secret from the config, moved into the keyring once the keyring has
// it safely; or from the keyring, where an earlier run put it.
QString Backend::loadSecret(const QJsonObject &config, const QString &key, const QString &account) {
    const QString plain = config.value(key).toString();
    if (!plain.isEmpty()) {
        // An account not yet known (a setup from before 0.3) waits.
        // Moved only once the settings stop naming it: otherwise the
        // keyring's copy goes again and the file keeps it.
        if (m_useKeyring && !account.endsWith("#0") && Keyring::write(account, key, plain)) {
            QSet<QString> keys = m_keyringKeys;
            keys.insert(key);
            if (saveConfig({{key, QJsonValue::Null}, {"keyring", keyringList(keys)}}).isEmpty())
                m_keyringKeys = keys;
            else
                Keyring::remove(account, key);
        }
        return plain;
    }
    return m_useKeyring && m_keyringKeys.contains(key) ? Keyring::read(account, key) : QString();
}

// Puts a secret in the keyring when there is one, adding it to keys, or
// in changes for the file; true when the keyring took it.
bool Backend::stageSecret(const QString &key, const QString &value, const QString &account, QSet<QString> &keys,
                          QJsonObject &changes, QString *previous) const {
    // What it replaces, to put back should the settings not be saved.
    if (previous)
        *previous = m_useKeyring && !account.endsWith("#0") ? Keyring::read(account, key) : QString();
    if (m_useKeyring && !account.endsWith("#0") && Keyring::write(account, key, value)) {
        keys.insert(key);
        changes.insert(key, QJsonValue::Null);
        return true;
    }
    keys.remove(key);
    changes.insert(key, value);
    return false;
}

// A secret staged for settings that couldn't be saved: the one it
// replaced comes back, or it goes.
void Backend::unstageSecret(const QString &key, const QString &account, const QString &previous) {
    if (previous.isEmpty())
        Keyring::remove(account, key);
    else if (!Keyring::write(account, key, previous))
        emit notice(tr("Couldn't put the earlier key back in the keyring."), true);
}

void Backend::retireSecrets(const QList<Retired> &secrets) {
    retryRetired();
    QJsonArray pending = m_retiring;
    bool kept = false;
    for (const Retired &secret : secrets) {
        if ((m_useKeyring && Keyring::remove(secret.account, secret.key)) || !secret.known)
            continue;
        const QJsonObject entry{{"account", secret.account}, {"key", secret.key}};
        if (!pending.contains(entry))
            pending.append(entry);
        kept = true;
    }
    if (!kept)
        return;
    // Kept here even if the settings can't be written, to try again this run.
    m_retiring = pending;
    if (const QString error = saveConfig({{"keyring_retire", pending}}); !error.isEmpty())
        emit notice(error, true);
    else
        emit notice(tr("The keyring is locked, so an old key is still in it. Paper removes it once the keyring is open."), true);
}

void Backend::retryRetired() {
    if (m_retiring.isEmpty())
        return;
    QJsonArray pending;
    for (const QJsonValue &value : std::as_const(m_retiring)) {
        const QString account = value.toObject().value("account").toString();
        const QString key = value.toObject().value("key").toString();
        // The same key is back in the keyring for that account: it stays.
        const bool live = m_keyringKeys.contains(key) && account == keyringAccount(key);
        if (!live && !account.isEmpty() && !(m_useKeyring && Keyring::remove(account, key)))
            pending.append(value);
    }
    if (pending == m_retiring)
        return;
    m_retiring = pending;
    saveConfig({{"keyring_retire", pending.isEmpty() ? QJsonValue() : QJsonValue(pending)}});
}

void Backend::importOpml() {
    if (!m_picker)
        return;
    m_pickerSession = m_sessionNumber;
    m_picker->openOpml();
}

void Backend::exportOpml() {
    if (!m_picker)
        return;
    const QString documents = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    const QString folder = QDir(documents).exists() ? documents : QDir::homePath();
    m_pickerSession = m_sessionNumber;
    m_picker->saveOpml(QUrl::fromLocalFile(folder + "/subscriptions.opml"));
}

void Backend::writeExport(const QUrl &target) {
    m_client.exportOpml(m_session, [this, target, busy = hold()](const Miniflux::Reply &reply) {
        if (!check(expect(reply, reply.body.trimmed().startsWith("<?xml") ? reply.body.contains("<opml") : reply.body.trimmed().startsWith("<opml")), tr("Couldn't export the subscriptions")))
            return;
        QSaveFile file(target.toLocalFile());
        file.setDirectWriteFallback(false);
        if (!file.open(QIODevice::WriteOnly) || file.write(reply.body) < 0 || !file.commit()) {
            emit notice(tr("Couldn't save %1: %2").arg(target.fileName(), file.errorString()), true);
            return;
        }
        emit notice(tr("Subscriptions exported to %1.").arg(target.fileName()), false);
    });
}

void Backend::showIcon(qint64 id, const QByteArray &bytes, bool sharp, bool keep) {
    if (!m_images)
        return;
    if (sharp)
        m_sharpIcons.insert(id);
    // The same picture as shown already, from the cache: nothing to do.
    if (m_iconBytes.value(id) == bytes)
        return;
    m_iconBytes.insert(id, bytes);
    // Kept, so the next start shows it before the server answers.
    if (keep)
        writePrivate(iconFile(id, sharp), bytes);
    // Feed ids repeat between servers, so the key names the session; each
    // new picture has a key of its own, so what shows the old one reloads.
    const QString key = QStringLiteral("%1-%2-%3-%4").arg(sharp ? "touch" : "icon").arg(m_sessionNumber).arg(id).arg(++m_iconRevision);
    m_images->insertIcon(key, bytes);
    const QString url = "image://article/" + key;
    m_icons.insert(id, url);
    m_sources.setIcon(id, url);
    m_entries.setFeedIcon(id, url);
    if (m_entryIndex >= 0 && m_entries.at(m_entryIndex).feedId == id)
        emit articleChanged();
}

QString Backend::iconFile(qint64 id, bool sharp) const {
    // Feed ids repeat between servers and accounts, so the file names both.
    const QByteArray server = QCryptographicHash::hash((m_client.server().toString() + '#' + QString::number(m_configUser)).toUtf8(),
                                                       QCryptographicHash::Sha1).toHex().left(12);
    return QStringLiteral("%1/icons/%2-%3-%4").arg(m_cacheDir, QString::fromLatin1(server)).arg(id).arg(sharp ? "touch" : "icon");
}

// A favicon is 16 or 32 px, blurred at the size Paper draws icons on a
// high-density screen, and it is all Miniflux keeps. So the site's page is
// read for its touch icon, then its /apple-touch-icon.png is tried; the
// first that is at least 64 px replaces Miniflux's. Both come through the
// pictures' disk cache, so they are fetched once, and show offline.
void Backend::loadTouchIcon(qint64 id, QList<QUrl> candidates, int session, QSet<QUrl> tried) {
    if (session != m_sessionNumber)
        return;
    // Each address once: a site that answers every path with its page
    // never sends Paper round in a circle.
    while (!candidates.isEmpty() && tried.contains(candidates.first()))
        candidates.removeFirst();
    if (candidates.isEmpty())
        return;
    const QUrl url = candidates.takeFirst();
    // Only the site's own page is read for an icon's name.
    const bool page = tried.isEmpty();
    tried.insert(url);
    m_client.fetch(url, m_session, [this, id, url, candidates, session, page, tried](const Miniflux::Reply &reply) {
        if (session != m_sessionNumber)
            return;
        QList<QUrl> next = candidates;
        if (reply.ok()) {
            const QImage image = QImage::fromData(reply.body);
            if (!image.isNull()) {
                if (std::min(image.width(), image.height()) >= 64) {
                    showIcon(id, reply.body, true);
                    return;
                }
            } else if (page) {
                // The page named one: it goes before the usual place.
                if (const QUrl found = ArticleHtml::touchIcon(QString::fromUtf8(reply.body), url);
                    found.isValid() && !tried.contains(found))
                    next.prepend(found);
            }
        }
        loadTouchIcon(id, next, session, tried);
    });
}

// Each feed's icon is asked for once a session; one that has none (404) is
// drawn as its initial instead, and an icon is never worth an error.
void Backend::loadIcons(const QList<Source> &rows) {
    for (const Source &source : rows) {
        if (source.kind != Source::Feed || m_iconRequests.contains(source.id))
            continue;
        const qint64 id = source.id;
        m_iconRequests.insert(id);
        if (const QUrl site = m_siteUrls.value(id); site.isValid() && (site.scheme() == "http" || site.scheme() == "https"))
            loadTouchIcon(id, {site, site.resolved(QUrl("/apple-touch-icon.png"))}, m_sessionNumber);
        m_client.feedIcon(id, m_session, [this, id](const Miniflux::Reply &reply) {
            if (!reply.ok()) {
                // Unreachable: try again with the next load.
                if (reply.unreachable)
                    m_iconRequests.remove(id);
                return;
            }
            // "data": "image/png;base64,iVBOR…"
            const QString data = reply.json.object().value("data").toString();
            const qsizetype comma = data.indexOf(QLatin1String("base64,"));
            const QByteArray bytes = comma < 0 ? QByteArray() : QByteArray::fromBase64(data.mid(comma + 7).toLatin1());
            if (!bytes.isEmpty() && !QImage::fromData(bytes).isNull() && !m_sharpIcons.contains(id))
                showIcon(id, bytes, false);
        });
    }
}

void Backend::retranslate() {
    QList<Source> rows = m_sources.rows();
    for (Source &row : rows) {
        if (row.kind == Source::Unread)
            row.title = tr("Inbox");
        else if (row.kind == Source::Starred)
            row.title = tr("Starred");
        else if (row.kind == Source::Today)
            row.title = tr("Today");
        else if (row.kind == Source::Category && row.id == m_uncategorized && m_uncategorized != 0)
            row.title = tr("Uncategorized");
    }
    for (QVariant &category : m_categories)
        if (m_uncategorized != 0 && category.toMap().value("id").toLongLong() == m_uncategorized) {
            QVariantMap renamed = category.toMap();
            renamed.insert("title", tr("Uncategorized"));
            category = renamed;
            emit categoriesChanged();
        }
    m_sources.setRows(rows);
    emit listChanged();
    // Video and audio links are labelled when the article is drawn.
    if (m_entryIndex >= 0)
        showArticle();
}

void Backend::setImageWidth(int width) {
    width = std::max(160, width);
    if (width == m_imageWidth)
        return;
    m_imageWidth = width;
    emit imageWidthChanged();
    renderArticle();
}

// Images are fetched here rather than by the rich text, so each is drawn at
// a size that fits the column, and decoded off the GUI thread.
void Backend::showArticle() {
    const Entry &entry = m_entries.at(m_entryIndex);
    m_sanitized = ArticleHtml::sanitize(entry.content, QUrl(entry.url));
    m_sanitized.html = ArticleHtml::dropRepeatedHeader(m_sanitized.html, entry.title, entry.published);
    // So many pictures and no more are fetched and held for one article;
    // past them, each shows as a picture that couldn't load.
    const QList<QUrl> shown = m_sanitized.images.mid(0, ArticlePictures);
    m_articlePictureBytes = 0;
    for (const QUrl &url : m_sanitized.images.mid(ArticlePictures))
        m_imageFailed.insert(url);
    if (m_images) {
        QSet<QString> keys;
        for (const QUrl &url : shown)
            keys.insert(imageKey(url));
        m_images->pin(keys);
    }
    for (const QUrl &url : shown)
        fetchImage(url);
    renderArticle();
}

// Fetches a picture of the article open, unless it is ready to draw or on
// its way; from the disk cache, mostly.
void Backend::fetchImage(const QUrl &url) {
    if (m_imageSizes.contains(url) && m_images && m_images->contains(imageKey(url)))
        return;
    m_imageSizes.remove(url);
    if (m_imageRequests.contains(url))
        return;
    m_imageRequests.insert(url);
    m_imageFailed.remove(url);
    m_client.fetch(url, m_session, [this, url](const Miniflux::Reply &reply) {
        if (!reply.ok()) {
            imageDecoded(url, {});
            return;
        }
        // Decoded on another thread, so a large photo never stalls the
        // window, and handed over ready to draw.
        QPointer<Backend> self(this);
        QThreadPool::globalInstance()->start([self, url, data = reply.body, session = m_sessionNumber] {
            const QImage image = ArticleImages::decode(data, DecodedWidth);
            QMetaObject::invokeMethod(QCoreApplication::instance(), [self, url, image, session] {
                // Another account's picture, decoded too late.
                if (self && self->m_sessionNumber == session)
                    self->imageDecoded(url, image);
            }, Qt::QueuedConnection);
        });
    });
}

void Backend::imageDecoded(const QUrl &url, const QImage &image) {
    m_imageRequests.remove(url);
    const bool open = m_sanitized.images.contains(url);
    const bool room = !open || m_articlePictureBytes + image.sizeInBytes() <= ArticlePictureBytes;
    if (open && room)
        m_articlePictureBytes += image.sizeInBytes();
    if (image.isNull() || !m_images || !room)
        m_imageFailed.insert(url);
    else {
        m_images->insert(imageKey(url), image);
        m_imageSizes.insert(url, image.size());
    }
    if (m_sanitized.images.contains(url))
        renderArticle();
}

void Backend::setPlaceholder(const QVariantMap &placeholder) {
    if (placeholder == m_placeholder)
        return;
    m_placeholder = placeholder;
    emit placeholderChanged();
    renderArticle();
}

// Only the articles about to be read: the one open, the one before, and
// the next few. What was queued for another part of the list, or another
// list, is dropped; what is already on its way carries on.
void Backend::prefetchImages() {
    m_prefetchQueue.clear();
    const int from = std::max(0, m_entryIndex - 1);
    const int to = std::min<int>(m_entries.rowCount(), std::max(m_entryIndex, 0) + PrefetchAhead);
    for (int row = from; row < to; ++row) {
        const Entry &entry = m_entries.at(row);
        const QList<QUrl> images = ArticleHtml::sanitize(entry.content, QUrl(entry.url)).images;
        for (const QUrl &url : images.mid(0, PrefetchPerArticle))
            if (!m_prefetched.contains(url) && !m_imageRequests.contains(url) && !m_imageSizes.contains(url))
                m_prefetchQueue.append(url);
    }
    prefetchNext();
}

// Whatever the answer, the next one goes: a picture that failed is fetched
// again when its article is opened.
void Backend::prefetchNext() {
    while (m_prefetching < PrefetchParallel && !m_prefetchQueue.isEmpty()) {
        const QUrl url = m_prefetchQueue.takeFirst();
        m_prefetched.insert(url);
        ++m_prefetching;
        m_client.fetch(url, m_session, [this](const Miniflux::Reply &) {
            --m_prefetching;
            prefetchNext();
        });
    }
}

void Backend::renderArticle() {
    if (m_entryIndex < 0)
        return;
    const auto hex = [this](const char *key) {
        return m_placeholder.value(key).value<QColor>().name(QColor::HexArgb).mid(1);
    };
    const QString html = ArticleHtml::render(m_sanitized, m_imageWidth, [&](int index) -> ArticleHtml::Picture {
        const QUrl &url = m_sanitized.images.at(index);
        // Drawn with the corners of its placeholder, at the size it shows.
        if (m_imageSizes.contains(url) && m_images && m_images->contains(imageKey(url))) {
            const QSize size = m_imageSizes.value(url);
            return {QStringLiteral("image://article/%1/%2/%3")
                        .arg(imageKey(url))
                        .arg(ArticleHtml::fit(size, m_imageWidth).width())
                        .arg(m_placeholder.value("radius").toInt()),
                    size};
        }
        // Let go to make room for another article's: fetched again, it
        // holds its place meanwhile.
        if (m_imageSizes.contains(url))
            fetchImage(url);
        if (m_imageFailed.contains(url))
            return {{}, {}, true};
        if (!m_imageRequests.contains(url))
            return {};
        // A picture on its way holds its place, at the size the feed gives
        // it, or at a common photo's shape across the column.
        QSize size = m_sanitized.hints.value(index);
        if (size.isEmpty())
            size = QSize(1600, 1000);
        const QSize shown = ArticleHtml::fit(size, m_imageWidth);
        return {QStringLiteral("image://article/placeholder/%1x%2/%3/%4/%5")
                    .arg(shown.width())
                    .arg(shown.height())
                    .arg(hex("fill"), hex("ink"))
                    .arg(m_placeholder.value("radius").toInt()),
                shown};
    });
    if (html != m_articleHtml) {
        m_articleHtml = html;
        emit articleHtmlChanged();
    }
}

void Backend::setReadingScale(double scale) {
    // Steps of a tenth, so repeated presses land back on 100%.
    scale = std::clamp(std::round(scale * 10) / 10, 0.8, 1.6);
    if (qFuzzyCompare(scale, m_readingScale))
        return;
    m_readingScale = scale;
    emit readingScaleChanged();
    if (const QString error = saveConfig({{"reading_scale", qFuzzyCompare(scale, 1.0) ? QJsonValue() : QJsonValue(scale)}});
        !error.isEmpty())
        emit notice(error, true);
}

QVariantList Backend::folded() const {
    QVariantList ids;
    for (qint64 id : m_folded)
        ids.append(id);
    return ids;
}

void Backend::setFolded(qint64 categoryId, bool folded) {
    if (folded == m_folded.contains(categoryId))
        return;
    folded ? void(m_folded.insert(categoryId)) : void(m_folded.remove(categoryId));
    emit foldedChanged();
    QJsonArray ids;
    for (qint64 id : m_folded)
        ids.append(id);
    if (const QString error = saveConfig({{"folded_categories", ids.isEmpty() ? QJsonValue() : QJsonValue(ids)}}); !error.isEmpty())
        emit notice(error, true);
}

QVariantMap Backend::listOptions(int kind, qint64 id) const {
    const QJsonObject options = m_listOptions.value(optionsKey(kind, id)).toObject();
    return {{"oldestFirst", options.value("oldest_first").toBool()}};
}

// Saved with the settings, and the list shown again when it is this one.
void Backend::setListOption(int kind, qint64 id, const QString &name, bool on) {
    if (name != "oldestFirst")
        return;
    const QString field = QStringLiteral("oldest_first");
    const QString key = optionsKey(kind, id);
    QJsonObject options = m_listOptions.value(key).toObject();
    if (options.value(field).toBool() == on)
        return;
    on ? void(options.insert(field, true)) : void(options.remove(field));
    options.isEmpty() ? m_listOptions.remove(key) : void(m_listOptions.insert(key, options));
    if (const QString error = saveConfig({{"list_options", m_listOptions.isEmpty() ? QJsonValue() : QJsonValue(m_listOptions)}});
        !error.isEmpty())
        emit notice(error, true);
    const View shown = m_viewPending ? m_pending : shownView();
    if (shown.search.isEmpty() && shown.kind == kind && shown.id == id)
        showList(shown.kind, shown.id, shown.index, {});
}

QVariantMap Backend::feedInfo(qint64 feedId) const {
    const QJsonObject feed = m_feedJson.value(feedId);
    // From the startup cache only, which keeps no address: wait for the server.
    if (feed.isEmpty() || !feed.contains("feed_url"))
        return {};
    QVariantMap info = Miniflux::feedSettings(feed);
    info.remove("crawler");
    return info;
}

int Backend::updateFeed(qint64 feedId, const QVariantMap &changes) {
    const int request = ++m_feedRequest;
    // What the dialog may change, its text trimmed.
    QVariantMap body;
    for (const QString &key : {QStringLiteral("title"), QStringLiteral("feedUrl"), QStringLiteral("scraperRules")})
        if (changes.contains(key))
            body.insert(key, changes.value(key).toString().trimmed());
    for (const QString &key : {QStringLiteral("disabled"), QStringLiteral("hideGlobally")})
        if (changes.contains(key))
            body.insert(key, changes.value(key).toBool());
    structural([this, feedId, body, request](std::function<void()> next) {
        m_client.updateFeed(feedId, body, m_session,
                     [this, request, next, body, busy = hold()](const Miniflux::Reply &reply) {
                         const Miniflux::Reply result = expect(reply, reply.json.isObject());
                         // The dialog shows why; the window hears only that it's offline.
                         check(result, {});
                         emit feedUpdated(request, result.ok() ? QString() : result.error);
                         if (result.ok()) {
                             loadSources(next);
                             // Hidden or shown again, its articles leave Unread
                             // and Today, or come back.
                             if (body.contains("hideGlobally") && m_search.isEmpty()
                                 && (m_kind == Source::Unread || m_kind == Source::Today))
                                 loadEntries(true);
                         }
                         else
                             next();
                     });
    });
    return request;
}

void Backend::refreshFeed(qint64 feedId) {
    structural([this, feedId](std::function<void()> next) {
        m_client.refreshFeed(feedId, false, m_session,
                     [this, feedId, next](const Miniflux::Reply &reply) {
                         if (check(reply, tr("Couldn't refresh the feed"))) {
                             loadSources([this, feedId, next] {
                                 const QString error = feedInfo(feedId).value("error").toString();
                                 emit notice(error.isEmpty() ? tr("The feed was fetched.")
                                                             : tr("The feed still can't be fetched: %1").arg(error),
                                             !error.isEmpty());
                                 next();
                             });
                             if (m_search.isEmpty() && m_kind == Source::Feed && m_kindId == feedId)
                                 loadEntries(true);
                         } else {
                             next();
                         }
                     });
    });
}

void Backend::markLoaded() {
    m_lastLoad = QDateTime::currentDateTimeUtc();
    if (m_syncMinutes > 0)
        m_syncTimer->start(m_syncMinutes * 60000);
    else
        m_syncTimer->stop();
}

void Backend::setPanes(int panes) {
    panes = std::clamp(panes, 1, 3);
    if (panes == m_panes)
        return;
    m_panes = panes;
    emit panesChanged();
    if (const QString error = saveConfig({{"panes", panes == 3 ? QJsonValue() : QJsonValue(panes)}}); !error.isEmpty())
        emit notice(error, true);
}

void Backend::setSyncMinutes(int minutes) {
    if (!syncChoice(minutes) || minutes == m_syncMinutes)
        return;
    m_syncMinutes = minutes;
    emit syncMinutesChanged();
    // The new interval counts from the last load; past it already, the
    // lists come up to date now.
    if (minutes == 0)
        m_syncTimer->stop();
    else if (m_lastLoad.isValid())
        m_syncTimer->start(std::max<qint64>(1000, minutes * 60000 - m_lastLoad.msecsTo(QDateTime::currentDateTimeUtc())));
    if (const QString error = saveConfig({{"sync_minutes", minutes == 15 ? QJsonValue() : QJsonValue(minutes)}});
        !error.isEmpty())
        emit notice(error, true);
}

void Backend::refreshQuietly() {
    if (!m_configured || m_refreshing || m_viewPending || m_syncMinutes == 0)
        return;
    if (m_lastLoad.isValid() && m_lastLoad.msecsTo(QDateTime::currentDateTimeUtc()) < qint64(m_syncMinutes) * 60000)
        return;
    syncNow();
}

void Backend::syncNow() {
    markLoaded();
    loadSources();
    // An article open keeps its list as it is, under the reader's eyes;
    // so does a list scrolled down or loading more, until it's back at
    // the top.
    if (m_entryIndex < 0 && m_listResting && !m_loading)
        loadEntries(true);
    else
        setListStale(true);
}

namespace {
QString startFile(const QString &cacheDir) {
    return cacheDir + "/start.json";
}
} // namespace

QVariantMap Backend::storage() const {
    // Something Clear would remove: an article kept besides the one open,
    // a headline's text kept for the start, or pictures.
    const qint64 open = m_entryIndex >= 0 ? m_entryId : 0;
    const auto other = [open](qint64 id) { return id != open; };
    bool clearable = m_pictureBytes > 0;
    for (const QJsonObject &article : m_kept)
        clearable = clearable || other(article.value("entry").toObject().value("id").toInteger());
    for (const QJsonValue &value : m_startList.value("entries").toArray()) {
        const QJsonObject entry = value.toObject();
        clearable = clearable || (entry.contains("content") && other(entry.value("id").toInteger()));
    }
    return {{"articles", int(m_kept.size())}, {"bytes", double(std::max<qint64>(0, m_storageBytes))},
            {"measured", m_storageBytes >= 0}, {"clearable", clearable}};
}

void Backend::measureStorage() {
    const int request = ++m_storageRequest;
    const QStringList pictures{m_cacheDir + "/images", m_cacheDir + "/thumbnails"};
    const QStringList texts{accountFile("articles", m_cacheDir), startFile(m_cacheDir)};
    QPointer<Backend> self(this);
    QThreadPool::globalInstance()->start([self, request, pictures, texts] {
        const auto size = [](const QStringList &places) {
            qint64 bytes = 0;
            for (const QString &place : places) {
                const QFileInfo info(place);
                if (info.isFile())
                    bytes += info.size();
                else if (info.isDir())
                    for (QDirIterator it(place, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories); it.hasNext();)
                        bytes += it.nextFileInfo().size();
            }
            return bytes;
        };
        const qint64 pictureBytes = size(pictures);
        const qint64 bytes = pictureBytes + size(texts);
        QMetaObject::invokeMethod(qApp, [self, request, bytes, pictureBytes] {
            if (!self || request != self->m_storageRequest)
                return;
            self->m_storageBytes = bytes;
            self->m_pictureBytes = pictureBytes;
            emit self->storageChanged();
        }, Qt::QueuedConnection);
    });
}

void Backend::clearStorage() {
    // Pictures, the list's thumbnails among them, each cache on its own
    // thread.
    CachedNetwork::clearAll();
    const qint64 open = m_entryIndex >= 0 ? m_entryId : 0;
    // The article open stays readable where it is.
    m_kept.erase(std::remove_if(m_kept.begin(), m_kept.end(), [open](const QJsonObject &article) {
                     return article.value("entry").toObject().value("id").toInteger() != open;
                 }), m_kept.end());
    // Their TL;DRs go with them, and one on its way isn't kept again.
    for (auto it = m_summaries.begin(); it != m_summaries.end();) {
        if (it.key() == open) {
            ++it;
            continue;
        }
        m_summarySource.remove(it.key());
        it = m_summaries.erase(it);
    }
    dropSummaryRequests([open](qint64 id, const SummaryRequest &) { return id != open; });
    // The first page kept for the start keeps its headlines, without their
    // text: opened, they wait for it as any headline does.
    QJsonArray entries = m_startList.value("entries").toArray();
    qsizetype bytes = 0;
    for (int i = 0; i < entries.size(); ++i) {
        QJsonObject entry = entries.at(i).toObject();
        if (entry.value("id").toInteger() != open)
            entry.remove("content");
        bytes += entry.value("content").toString().size();
        entries.replace(i, entry);
    }
    bool cleared = true;
    if (!m_startList.isEmpty()) {
        m_startList.insert("entries", entries);
        m_startList.insert("bytes", double(bytes));
        cleared = saveStart() && cleared;
    }
    cleared = saveKept() && cleared;
    m_prefetched.clear();
    emit storageChanged();
    if (cleared)
        emit notice(tr("Offline copies cleared."), false);
    else
        emit notice(tr("Couldn't clear every offline copy."), true);
    // Once the caches on other threads have emptied.
    QTimer::singleShot(250, this, &Backend::measureStorage);
}

void Backend::setListStale(bool stale) {
    if (stale == m_listStale)
        return;
    m_listStale = stale;
    emit listStaleChanged();
}

void Backend::cancelNextAfterReload() {
    m_nextAfterReload = false;
    m_beforeReload.clear();
}

void Backend::loadNewArticles() {
    if (!m_configured || m_viewPending)
        return;
    m_nextAfterReload = true;
    m_beforeReload.clear();
    for (const Entry &entry : m_entries.entries())
        m_beforeReload.insert(entry.id);
    loadEntries(true);
}

void Backend::setListResting(bool resting) {
    if (resting == m_listResting)
        return;
    m_listResting = resting;
    emit listRestingChanged();
    if (resting && m_listStale && m_entryIndex < 0 && !m_loading && !m_viewPending && m_search.isEmpty())
        loadEntries(true);
}

QVariantList Backend::articleLinks() const {
    QVariantList links;
    for (const ArticleHtml::Link &link : ArticleHtml::links(m_sanitized.html))
        links.append(QVariantMap{{"text", link.text},
                                 {"url", link.url.toString(QUrl::FullyEncoded)},
                                 {"host", link.url.scheme() == "mailto" ? link.url.path() : link.url.host()}});
    return links;
}

QVariantList Backend::figures() const {
    QVariantList figures;
    for (int i = 0; i < m_sanitized.images.size(); ++i) {
        const QUrl &url = m_sanitized.images.at(i);
        if (!m_imageSizes.contains(url) || !m_images || !m_images->contains(imageKey(url)))
            continue;
        const QSize size = m_imageSizes.value(url);
        // Icons and symbols in the text aren't figures.
        if (size.width() < 64 && size.height() < 64)
            continue;
        figures.append(QVariantMap{{"source", "image://article/" + imageKey(url)},
                                   {"caption", m_sanitized.captions.value(i)},
                                   {"width", size.width()},
                                   {"height", size.height()}});
    }
    return figures;
}

QVariantList Backend::findText(QQuickItem *text, const QString &words) const {
    auto *document = text ? text->property("textDocument").value<QQuickTextDocument *>() : nullptr;
    QVariantList found;
    if (!document || words.isEmpty())
        return found;
    const QTextDocument *doc = document->textDocument();
    for (QTextCursor at = doc->find(words); !at.isNull(); at = doc->find(words, at))
        found.append(QVariant(QVariantList{at.selectionStart(), at.selectionEnd()}));
    return found;
}

QVariantList Backend::headings(QQuickItem *text) const {
    auto *document = text ? text->property("textDocument").value<QQuickTextDocument *>() : nullptr;
    QVariantList found;
    if (!document)
        return found;
    for (QTextBlock block = document->textDocument()->begin(); block.isValid(); block = block.next()) {
        // The image marker's object character and stray spaces say nothing.
        const QString title = block.text().remove(QChar::ObjectReplacementCharacter).simplified();
        if (block.blockFormat().headingLevel() > 0 && !title.isEmpty())
            found.append(QVariantMap{{"title", title}, {"position", block.position()}});
    }
    return found;
}

QVariantList Backend::paragraphAt(QQuickItem *text, int position) const {
    auto *document = text ? text->property("textDocument").value<QQuickTextDocument *>() : nullptr;
    if (!document)
        return {};
    const QTextBlock block = document->textDocument()->findBlock(position);
    if (!block.isValid())
        return {};
    // Without the spaces at either end, so a quote starts at its first word.
    const QString words = block.text();
    int start = 0, end = int(words.size());
    while (start < end && (words.at(start).isSpace() || words.at(start) == QChar::ObjectReplacementCharacter))
        ++start;
    while (end > start && words.at(end - 1).isSpace())
        --end;
    return {block.position() + start, block.position() + end};
}

int Backend::anchorPosition(QQuickItem *text, const QString &link) const {
    auto *document = text ? text->property("textDocument").value<QQuickTextDocument *>() : nullptr;
    if (!document || !link.startsWith(QLatin1String("section:")))
        return -1;
    const QString name = QStringLiteral("s:") + link.mid(8);
    for (QTextBlock block = document->textDocument()->begin(); block.isValid(); block = block.next()) {
        if (block.charFormat().anchorNames().contains(name))
            return block.position();
        for (auto it = block.begin(); !it.atEnd(); ++it)
            if (it.fragment().charFormat().anchorNames().contains(name))
                return it.fragment().position();
    }
    return -1;
}

int Backend::figureAt(QQuickItem *text, qreal x, qreal y) const {
    auto *document = text ? text->property("textDocument").value<QQuickTextDocument *>() : nullptr;
    if (!document)
        return -1;
    const QString name = document->textDocument()->documentLayout()->imageAt(QPointF(x, y));
    // image://article/<key>/<width>/<radius>
    const QString key = name.section('/', 3, 3);
    if (key.isEmpty())
        return -1;
    const QVariantList all = figures();
    for (int i = 0; i < all.size(); ++i)
        if (all.at(i).toMap().value("source").toString().endsWith('/' + key))
            return i;
    return -1;
}

// What Qt Quick's rich text leaves out, for the reader to draw: a ground
// under each code block (marked by the reader's style with a user state)
// and a hairline under each table row, the header's apart.
QVariantMap Backend::decorations(QQuickItem *text) const {
    auto *document = text ? text->property("textDocument").value<QQuickTextDocument *>() : nullptr;
    if (!document)
        return {};
    const QTextDocument *doc = document->textDocument();
    QAbstractTextDocumentLayout *layout = doc->documentLayout();
    QVariantList code, rules, heads;
    for (QTextBlock block = doc->begin(); block.isValid(); block = block.next())
        if (block.userState() == CodeBlockState)
            code.append(layout->blockBoundingRect(block));
    std::function<void(QTextFrame *)> visit = [&](QTextFrame *frame) {
        for (QTextFrame *child : frame->childFrames()) {
            if (auto *table = qobject_cast<QTextTable *>(child)) {
                const int headRows = std::max(table->format().headerRowCount(), 0);
                for (int r = 0; r < table->rows(); ++r) {
                    qreal left = std::numeric_limits<qreal>::max(), right = 0, bottom = 0;
                    bool bold = true;
                    for (int c = 0; c < table->columns(); ++c) {
                        const QTextTableCell cell = table->cellAt(r, c);
                        if (!cell.isValid())
                            continue;
                        const QRectF first = layout->blockBoundingRect(cell.firstCursorPosition().block());
                        const QRectF last = layout->blockBoundingRect(cell.lastCursorPosition().block());
                        const QTextTableCellFormat format = cell.format().toTableCellFormat();
                        left = std::min(left, first.left() - format.leftPadding());
                        right = std::max(right, last.right() + format.rightPadding());
                        bottom = std::max(bottom, last.bottom() + format.bottomPadding());
                        bold = bold && cell.format().fontWeight() >= QFont::DemiBold;
                    }
                    if (right <= left)
                        continue;
                    const QRectF rule(left, bottom, right - left, 1);
                    (r < headRows || (r == 0 && bold) ? heads : rules).append(rule);
                }
            }
            visit(child);
        }
    };
    visit(doc->rootFrame());
    return {{"code", code}, {"rules", rules}, {"heads", heads}};
}

namespace {
// Places kept, the most recently read first: enough for weeks of reading.
constexpr int PlacesKept = 400;

QString placesFile(const QString &cacheDir) {
    return cacheDir + "/places.json";
}
} // namespace

// Only the places from this server: another one's article ids differ.
void Backend::loadPlaces() {
    QFile file(placesFile(m_cacheDir));
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject saved = QJsonDocument::fromJson(file.readAll()).object();
    // Places from before accounts were kept count as this account's.
    if (saved.value("server").toString() == m_client.server().toString()
        && (!saved.contains("user") || saved.value("user").toInteger() == m_configUser))
        m_places = saved.value("places").toObject();
}

void Backend::savePlaces() {
    m_placesTimer->stop();
    m_placesDirty = false;
    if (m_places.size() > PlacesKept) {
        QList<QPair<double, QString>> byTime;
        for (auto it = m_places.begin(); it != m_places.end(); ++it)
            byTime.append({it.value().toObject().value("t").toDouble(), it.key()});
        std::sort(byTime.begin(), byTime.end());
        for (int i = 0; i < byTime.size() - PlacesKept; ++i)
            m_places.remove(byTime.at(i).second);
    }
    QJsonObject saved{{"server", m_client.server().toString()}, {"places", m_places}};
    if (m_configUser != 0)
        saved.insert("user", m_configUser);
    writePrivate(placesFile(m_cacheDir), json(saved));
}

QVariantMap Backend::place(qint64 entryId) const {
    const QJsonObject saved = m_places.value(QString::number(entryId)).toObject();
    if (saved.value("words").toString().isEmpty())
        return {};
    return {{"words", saved.value("words").toString()},
            {"pos", saved.value("pos").toInt()},
            {"offset", saved.value("offset").toDouble()}};
}

void Backend::setPlace(qint64 entryId, const QVariantMap &place) {
    const QString key = QString::number(entryId);
    const QString words = place.value("words").toString();
    if (words.isEmpty()) {
        if (!m_places.contains(key))
            return;
        m_places.remove(key);
    } else {
        m_places.insert(key, QJsonObject{{"words", words},
                                         {"pos", place.value("pos").toInt()},
                                         {"offset", place.value("offset").toDouble()},
                                         {"t", double(QDateTime::currentSecsSinceEpoch())}});
    }
    m_placesDirty = true;
    m_placesTimer->start();
}

void Backend::setOpensLinks(qint64 feedId, bool on) {
    if (on == m_openLinks.contains(feedId))
        return;
    on ? void(m_openLinks.insert(feedId)) : void(m_openLinks.remove(feedId));
    QJsonArray ids;
    for (qint64 id : std::as_const(m_openLinks))
        ids.append(id);
    if (const QString error = saveConfig({{"open_links", ids.isEmpty() ? QJsonValue() : QJsonValue(ids)}}); !error.isEmpty())
        emit notice(error, true);
}

QString Backend::linkedPage() const {
    if (m_entryIndex < 0)
        return {};
    const Entry &entry = m_entries.at(m_entryIndex);
    // Offline, the text it has beats a page that can't load.
    if (!m_openLinks.contains(entry.feedId) || m_offline)
        return {};
    const QUrl url(entry.url);
    if (url.scheme() != "https" && url.scheme() != "http")
        return {};
    const auto host = [](const QUrl &url) {
        QString host = url.host().toLower();
        if (host.endsWith('.'))
            host.chop(1);
        return host.startsWith("www.") ? host.mid(4) : host;
    };
    // The publisher's site, as the article or the feed names it; without
    // one, nothing says the post points away, so it stays a post.
    QUrl site(entry.siteUrl);
    if (host(site).isEmpty())
        site = m_siteUrls.value(entry.feedId);
    if (host(site).isEmpty() || host(url).isEmpty())
        return {};
    return host(url) == host(site) ? QString() : url.toString(QUrl::FullyEncoded);
}

// What the window showed when Paper last ran, if it was this account's, in
// place until the server answers; and what stays readable if it doesn't.
void Backend::loadStart() {
    QFile file(startFile(m_cacheDir));
    // Written within its bounds: a larger one isn't Paper's to read.
    if (m_configUser == 0 || file.size() > 4 * StartBytes || !file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject saved = QJsonDocument::fromJson(file.readAll()).object();
    if (saved.value("version").toInt() != StartVersion || saved.value("server").toString() != m_client.server().toString()
        || saved.value("user").toInteger() != m_configUser)
        return;
    QList<Source> rows;
    for (const QJsonValue &value : saved.value("sources").toArray()) {
        const QJsonObject row = value.toObject();
        const int kind = row.value("kind").toInt();
        if (kind < Source::Unread || kind > Source::Feed)
            continue;
        rows.append({Source::Kind(kind), row.value("id").toInteger(), row.value("category").toInteger(),
                     row.value("title").toString(), row.value("unread").toInt(), {}, row.value("fullText").toBool(),
                     row.value("error").toString(), row.value("disabled").toBool(), row.value("hidden").toBool()});
    }
    // Only a whole sidebar: the smart lists first, named in today's language.
    if (rows.size() < 3 || rows.at(0).kind != Source::Unread || rows.at(1).kind != Source::Starred
        || rows.at(2).kind != Source::Today)
        return;
    rows[0].title = tr("Inbox");
    rows[1].title = tr("Starred");
    rows[2].title = tr("Today");
    m_startReady = true;
    m_startFeeds = saved.value("feeds").toArray();
    for (const QJsonValue &value : std::as_const(m_startFeeds)) {
        const QJsonObject feed = value.toObject();
        const qint64 id = feed.value("id").toInteger();
        m_feedJson.insert(id, feed);
        m_siteUrls.insert(id, QUrl(feed.value("site_url").toString()));
    }
    // Every category, Uncategorized too while it's left out, named in
    // today's language. An older cache had only the sidebar's, by the
    // server's names.
    QJsonArray categories = saved.value("categories").toArray();
    if (!saved.contains("categories"))
        for (const Source &row : std::as_const(rows))
            if (row.kind == Source::Category)
                categories.append(QJsonObject{{"id", row.id}, {"title", row.title}});
    m_uncategorized = saved.contains("uncategorized") ? saved.value("uncategorized").toInteger()
                                                      : Miniflux::uncategorizedId(categories);
    for (const QJsonValue &value : std::as_const(categories)) {
        const qint64 id = value.toObject().value("id").toInteger();
        m_categories.append(QVariantMap{
            {"id", id}, {"title", id == m_uncategorized ? tr("Uncategorized") : value.toObject().value("title").toString()}});
    }
    for (int row = 0; row < rows.size(); ++row) {
        if (rows.at(row).kind != Source::Category || rows.at(row).id != m_uncategorized || m_uncategorized == 0)
            continue;
        rows[row].title = tr("Uncategorized");
        if (row + 1 >= rows.size() || rows.at(row + 1).kind != Source::Feed)
            rows.removeAt(row--);
    }
    // The icons as last shown, the sharp one first; decoded when drawn.
    // The server is asked for them once the sources are fresh.
    for (Source &row : rows) {
        if (row.kind != Source::Feed)
            continue;
        for (const bool sharp : {true, false}) {
            QFile kept(iconFile(row.id, sharp));
            if (kept.open(QIODevice::ReadOnly)) {
                showIcon(row.id, kept.readAll(), sharp, false);
                row.icon = m_icons.value(row.id);
                break;
            }
        }
    }
    m_sources.setRows(rows);

    const QJsonObject list = saved.value("list").toObject();
    const int index = m_sources.find(Source::Kind(list.value("kind").toInt()), list.value("id").toInteger());
    if (index >= 0) {
        m_startList = list;
        m_kind = m_sources.at(index).kind;
        m_kindId = m_sources.at(index).id;
        m_sourceIndex = index;
        // Kept as All, or by an older Paper, for a list now of unread ones:
        // those, and the article that was open.
        const qint64 open = list.value("open").toInteger();
        const bool narrow = unreadOnly(shownView()) && list.value("all").toBool(true);
        QList<Entry> entries;
        for (const QJsonValue &value : list.value("entries").toArray()) {
            Entry entry = Entry::fromJson(value.toObject());
            if (narrow && !entry.unread && entry.id != open)
                continue;
            entry.feedIcon = m_icons.value(entry.feedId);
            // Changes still waiting for the server, and the version chosen.
            if (auto it = m_writes[Read].constFind(entry.id); it != m_writes[Read].cend())
                entry.unread = it->wanted;
            if (auto it = m_writes[Star].constFind(entry.id); it != m_writes[Star].cend())
                entry.starred = it->wanted;
            if (m_fullShown.contains(entry.id)) {
                m_feedContent.insert(entry.id, entry.content);
                entry.content = m_fullContent.value(entry.id);
            }
            entries.append(entry);
        }
        m_entries.reset(entries);
        m_total = entries.size();
        // The article that was open opens again, kept even if the list
        // no longer has it; shown once the window is there.
        if (open != 0) {
            if (m_entries.find(open) < 0)
                showKept(open);
            if (const int row = m_entries.find(open); row >= 0) {
                m_entryIndex = row;
                m_entryId = open;
                m_history = {open};
                m_historyAt = 0;
                QTimer::singleShot(0, this, [this, open] {
                    if (m_entryId == open && m_entryIndex >= 0) {
                        showArticle();
                        emit articleChanged();
                    }
                });
            }
        }
    }
    // Still on its way from the server.
    m_loading = true;
}

// Read and starred marks the server has confirmed, in the first page kept.
void Backend::cacheFlags(const QSet<qint64> &ids, Field field, bool value) {
    QJsonArray entries = m_startList.value("entries").toArray();
    bool changed = false;
    for (int i = 0; i < entries.size(); ++i) {
        QJsonObject entry = entries.at(i).toObject();
        if (!ids.contains(entry.value("id").toInteger()))
            continue;
        field == Read ? entry.insert("status", value ? "unread" : "read") : entry.insert("starred", value);
        entries.replace(i, entry);
        changed = true;
    }
    for (QJsonObject &article : m_kept) {
        QJsonObject entry = article.value("entry").toObject();
        if (!ids.contains(entry.value("id").toInteger()))
            continue;
        field == Read ? entry.insert("status", value ? "unread" : "read") : entry.insert("starred", value);
        article.insert("entry", entry);
        m_keptTimer->start();
    }
    if (!changed)
        return;
    m_startList.insert("entries", entries);
    m_startTimer->start();
}

// Written a moment after the lists change, and on quitting: the sources
// with their counts now, and the first page with the marks the server has.
bool Backend::saveStart() {
    m_startTimer->stop();
    if (!m_configured || !m_startReady || m_configUser == 0)
        return true;
    QJsonArray sources;
    for (const Source &row : m_sources.rows())
        sources.append(QJsonObject{{"kind", row.kind}, {"id", row.id}, {"category", row.categoryId},
                                   {"title", row.title}, {"unread", row.unread}, {"fullText", row.fullText},
                                   {"error", row.error}, {"disabled", row.disabled}, {"hidden", row.hidden}});
    if (sources.size() < 3)
        return true;
    QJsonArray categories;
    for (const QVariant &category : std::as_const(m_categories))
        categories.append(QJsonObject::fromVariantMap(category.toMap()));
    // The article open, to open again.
    QJsonObject list = m_startList;
    if (m_entryIndex >= 0)
        list.insert("open", m_entryId);
    return writePrivate(startFile(m_cacheDir), json({{"version", StartVersion}, {"server", m_client.server().toString()},
                                              {"user", m_configUser}, {"sources", sources}, {"feeds", m_startFeeds},
                                              {"categories", categories}, {"uncategorized", m_uncategorized},
                                              {"list", list}}));
}

namespace {
// Articles kept for offline reading: enough for weeks, and a bound on the
// text, since a full article can be long.
constexpr int KeptArticles = 300;
constexpr qsizetype KeptText = 24 * 1024 * 1024;
constexpr int KeptVersion = 1;
constexpr int PendingVersion = 2;
constexpr qint64 PendingBytes = 16 * 1024 * 1024;
} // namespace

QString Backend::accountFile(const QString &name, const QString &dir) const {
    if (!m_client.hasServer())
        return {};
    return accountFile(name, dir, m_client.server(), m_configUser);
}

QString Backend::accountFile(const QString &name, const QString &dir, const QUrl &server, qint64 user) {
    if (user == 0 || !server.isValid())
        return {};
    const QByteArray account = (server.toString() + '#' + QString::number(user)).toUtf8();
    return dir + '/' + name + '-' + QCryptographicHash::hash(account, QCryptographicHash::Sha256).toHex().left(16) + ".json";
}

// This account's, and only for its server: the file name says whose, and
// what is inside says it again.
void Backend::loadKept() {
    m_kept.clear();
    QFile file(accountFile("articles", m_cacheDir));
    if (file.fileName().isEmpty() || file.size() > 4 * KeptText || !file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject saved = QJsonDocument::fromJson(file.readAll()).object();
    if (saved.value("version").toInt() != KeptVersion || saved.value("server").toString() != m_client.server().toString()
        || saved.value("user").toInteger() != m_configUser)
        return;
    bool migrated = false;
    for (const QJsonValue &value : saved.value("articles").toArray()) {
        const QJsonObject article = value.toObject();
        const QJsonObject entry = article.value("entry").toObject();
        const qint64 id = entry.value("id").toInteger();
        if (id == 0)
            continue;
        m_kept.append(article);
        if (const QString summary = article.value("summary").toString(); !summary.isEmpty()) {
            m_summaries.insert(id, summary);
            // 1.4.0 noted the text as Qt's hash of it, which another Qt may
            // compute differently: matched against the versions kept, now,
            // and noted again as a digest.
            QString source = article.value("summaryOf").toString();
            static const QRegularExpression legacy(QStringLiteral("^\\d+$"));
            QStringList versions{article.value("full").toString()};
            if (entry.contains("content"))
                versions << entry.value("content").toString();
            versions.removeAll(QString());
            // One that matches no version kept stays 1.4.0's number, for the
            // text when it comes (hasSummary, keepArticle).
            if (legacy.match(source).hasMatch()) {
                for (const QString &text : std::as_const(versions)) {
                    if (QString::number(qHash(text, 0)) != source)
                        continue;
                    source = textDigest(text);
                    // Written back now, before another Qt can change the hash.
                    m_kept.last().insert("summaryOf", source);
                    migrated = true;
                    break;
                }
            }
            m_summarySource.insert(id, source);
        }
        // The full text fetched with F reads offline too, as it was shown.
        const QString full = article.value("full").toString();
        if (full.isEmpty() || m_fullContent.contains(id))
            continue;
        m_fullContent.insert(id, full);
        m_contentFeed.insert(id, entry.value("feed_id").toInteger());
        m_keptFull.insert(id);
        if (article.value("fullShown").toBool())
            m_fullShown.insert(id);
    }
    if (migrated && m_keptTimer)
        m_keptTimer->start();
}

bool Backend::saveKept() {
    m_keptTimer->stop();
    const QString path = accountFile("articles", m_cacheDir);
    if (path.isEmpty())
        return true;
    QJsonArray articles;
    for (const QJsonObject &article : std::as_const(m_kept))
        articles.append(article);
    return writePrivate(path, json({{"version", KeptVersion}, {"server", m_client.server().toString()},
                             {"user", m_configUser}, {"articles", articles}}));
}

// The article as the reader has it: the feed's version, the full text
// when fetched, and which one shows. The newest comes first; an article no
// longer listed keeps its place and takes its new text.
void Backend::keepArticle(qint64 id) {
    if (m_configUser == 0)
        return;
    const int row = m_entries.find(id);
    const auto found = std::find_if(m_kept.begin(), m_kept.end(), [id](const QJsonObject &kept) {
        return kept.value("entry").toObject().value("id").toInteger() == id;
    });
    QJsonObject article;
    if (row >= 0) {
        Entry entry = m_entries.at(row);
        if (m_fullShown.contains(id))
            entry.content = m_feedContent.value(id);
        entry.matched.clear();
        article = {{"entry", entry.toJson()}, {"t", double(QDateTime::currentSecsSinceEpoch())}};
    } else if (found != m_kept.end()) {
        article = *found;
        article.remove("full");
        article.remove("fullShown");
    } else {
        return;
    }
    if (m_summaries.contains(id)) {
        // 1.4.0's number, now the text is here: noted as a digest.
        const QString source = m_summarySource.value(id);
        if (row >= 0 && !source.isEmpty() && !source.startsWith(QStringLiteral("sha256:"))
            && source == QString::number(qHash(m_entries.at(row).content, 0)))
            m_summarySource.insert(id, textDigest(m_entries.at(row).content));
        article.insert("summary", m_summaries.value(id));
        article.insert("summaryOf", m_summarySource.value(id));
    }
    if (m_fullContent.contains(id)) {
        article.insert("full", m_fullContent.value(id));
        article.insert("fullShown", m_fullShown.contains(id));
    }
    // Text as it is written to disk; too long, and only the title stays.
    QJsonObject entry = article.value("entry").toObject();
    qsizetype bytes = textBytes(entry.value("content").toString());
    if (bytes > ArticleBytes) {
        entry.remove("content");
        article.insert("entry", entry);
        bytes = 0;
    }
    const qsizetype full = textBytes(article.value("full").toString());
    if (full > ArticleBytes) {
        article.remove("full");
        article.remove("fullShown");
    } else {
        bytes += full;
    }
    article.insert("bytes", double(bytes));
    if (row < 0) {
        *found = article;
    } else {
        if (found != m_kept.end())
            m_kept.erase(found);
        m_kept.prepend(article);
    }
    qsizetype text = 0;
    for (int i = 0; i < m_kept.size(); ++i) {
        const QJsonObject &kept = m_kept.at(i);
        text += kept.contains("bytes") ? qsizetype(kept.value("bytes").toDouble())
                                       : textBytes(kept.value("entry").toObject().value("content").toString())
                                             + textBytes(kept.value("full").toString());
        if (i >= KeptArticles || text > KeptText) {
            m_kept.resize(i);
            break;
        }
    }
    m_keptTimer->start();
}

// The server's flags for articles it listed, which may have changed
// elsewhere, so Recently opened shows them; a change waiting here still
// wins when the article is shown.
void Backend::refreshKept(const QJsonArray &rows) {
    if (m_kept.isEmpty() || !verified())
        return;
    QHash<qint64, QJsonObject> fresh;
    for (const QJsonValue &value : rows)
        fresh.insert(value.toObject().value("id").toInteger(), value.toObject());
    for (QJsonObject &article : m_kept) {
        QJsonObject entry = article.value("entry").toObject();
        const auto it = fresh.constFind(entry.value("id").toInteger());
        if (it == fresh.cend())
            continue;
        if (entry.value("status") == it->value("status") && entry.value("starred") == it->value("starred"))
            continue;
        entry.insert("status", it->value("status"));
        entry.insert("starred", it->value("starred"));
        article.insert("entry", entry);
        m_keptTimer->start();
    }
}

// Each change as wished, by account, article and field: the value, never a
// toggle, so sending it twice does no harm and a star given elsewhere to
// another field stays.
bool Backend::storePending() {
    noteWaiting();
    const QString path = accountFile("pending", m_stateDir);
    if (path.isEmpty())
        return false;
    QJsonArray writes;
    for (const Field field : {Read, Star}) {
        for (auto it = m_writes[field].cbegin(); it != m_writes[field].cend(); ++it) {
            if (it->wanted == it->confirmed && !it->uncertain)
                continue;
            // What the counts need, and nothing of what the article says.
            const Entry &entry = it->entry;
            const QJsonObject meta{{"feed_id", entry.feedId}, {"category_id", entry.categoryId},
                                   {"published_at", entry.published.toString(Qt::ISODateWithMs)},
                                   {"unread", entry.unread}, {"starred", entry.starred}};
            writes.append(QJsonObject{{"id", it.key()}, {"field", field == Read ? "read" : "star"},
                                      {"value", it->wanted}, {"confirmed", it->confirmed}, {"entry", meta}});
        }
    }
    bool kept;
    if (writes.isEmpty()) {
        if (!m_pendingOnDisk && !m_pendingUnsaved)
            return true;
        kept = !QFile::exists(path) || QFile::remove(path);
    } else {
        kept = writePrivate(path, json({{"version", PendingVersion}, {"server", m_client.server().toString()},
                                        {"user", m_configUser}, {"writes", writes}}));
    }
    // What is on disk, whatever was meant to be: a file that couldn't be
    // removed is still there.
    m_pendingOnDisk = !writes.isEmpty() || (!kept && QFile::exists(path));
    if (kept)
        m_quitWarned = false;
    // A quit waiting on a held change stops: that change is only in
    // memory now, and the next Q says so.
    else if (m_quitting) {
        m_quitting = false;
        m_quitWarned = false;
    }
    if (kept != !m_pendingUnsaved) {
        m_pendingUnsaved = !kept;
        if (!kept)
            emit notice(tr("Couldn't keep your changes on disk. They'll be lost if Paper quits before it's back online."), true);
    }
    return kept;
}

void Backend::loadPending() {
    QFile file(accountFile("pending", m_stateDir));
    if (file.fileName().isEmpty() || file.size() > PendingBytes || !file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject saved = QJsonDocument::fromJson(file.readAll()).object();
    if (saved.value("version").toInt() != PendingVersion || saved.value("server").toString() != m_client.server().toString()
        || saved.value("user").toInteger() != m_configUser)
        return;
    for (const QJsonValue &value : saved.value("writes").toArray()) {
        const QJsonObject write = value.toObject();
        const qint64 id = write.value("id").toInteger();
        const QString name = write.value("field").toString();
        if (id == 0 || (name != "read" && name != "star"))
            continue;
        const Field field = name == "read" ? Read : Star;
        // A wish made since, in this session, is newer.
        if (m_writes[field].contains(id))
            continue;
        const QJsonObject meta = write.value("entry").toObject();
        Entry entry;
        entry.id = id;
        entry.feedId = meta.value("feed_id").toInteger();
        entry.categoryId = meta.value("category_id").toInteger();
        entry.published = QDateTime::fromString(meta.value("published_at").toString(), Qt::ISODateWithMs);
        entry.unread = meta.value("unread").toBool();
        entry.starred = meta.value("starred").toBool();
        // Whatever the server had then may have changed: the wish is sent.
        Write kept{entry, write.value("confirmed").toBool(), write.value("value").toBool(), false, true, false, true};
        m_writes[field].insert(id, kept);
        QPair<bool, bool> flags = m_flags.value(id, qMakePair(kept.entry.unread, kept.entry.starred));
        (field == Read ? flags.first : flags.second) = kept.wanted;
        m_flags.insert(id, flags);
        m_pendingOnDisk = true;
    }
}

// Only to the account the changes were made in, once the server has said
// the key is still that account's.
void Backend::replayPending() {
    if (m_userId == 0 || m_userId != m_configUser || m_bulk)
        return;
    for (const Field field : {Read, Star}) {
        QList<qint64> ids;
        for (auto it = m_writes[field].begin(); it != m_writes[field].end(); ++it) {
            if (it->waiting) {
                it->waiting = false;
                it->replay = true;
                ids.append(it.key());
                // On screen again, over a list the server sent meanwhile.
                if (const int row = m_entries.find(it.key()); row >= 0)
                    field == Read ? m_entries.setUnread(row, it->wanted) : m_entries.setStarred(row, it->wanted);
            }
        }
        send(field, ids);
    }
}

void Backend::noteWaiting() {
    if (const int count = pendingChanges(); count != m_waitingShown) {
        m_waitingShown = count;
        emit waitingChanged();
    }
}

void Backend::networkReturned() {
    if (!m_configured || (!m_offline && pendingChanges() == 0))
        return;
    verify();
    replayPending();
    // Offline with nothing to send, a look at the counts finds the server.
    if (m_offline)
        loadSources();
}

int Backend::pendingChanges() const {
    int count = 0;
    for (const auto &writes : m_writes)
        for (const Write &write : writes)
            count += write.waiting ? 1 : 0;
    return count;
}

// A kept article put in the list shown, beside the one open, when it isn't
// there: one row more than the server's list, so paging still counts right.
bool Backend::showKept(qint64 id) {
    if (m_entries.find(id) >= 0)
        return true;
    const auto kept = std::find_if(m_kept.cbegin(), m_kept.cend(), [id](const QJsonObject &article) {
        return article.value("entry").toObject().value("id").toInteger() == id;
    });
    if (kept == m_kept.cend())
        return false;
    insertShown(Entry::fromJson(kept->value("entry").toObject()));
    return true;
}

void Backend::insertShown(Entry entry) {
    const qint64 id = entry.id;
    entry.feedIcon = m_icons.value(entry.feedId);
    if (auto it = m_writes[Read].constFind(id); it != m_writes[Read].cend())
        entry.unread = it->wanted;
    if (auto it = m_writes[Star].constFind(id); it != m_writes[Star].cend())
        entry.starred = it->wanted;
    if (m_fullShown.contains(id)) {
        m_feedContent.insert(id, entry.content);
        entry.content = m_fullContent.value(id);
    }
    m_entries.insert(m_entryIndex + 1, entry);
    if (m_entryIndex >= 0 && m_entries.find(m_entryId) != m_entryIndex)
        m_entryIndex = m_entries.find(m_entryId);
    m_insertedRows.insert(id);
    ++m_total;
}

void Backend::openArticle(qint64 id) {
    if (id <= 0 || (id == m_entryId && m_entryIndex >= 0))
        return;
    if (showKept(id)) {
        openRecent(id);
        return;
    }
    m_client.entry(id, m_session, [this, id](const Miniflux::Reply &reply) {
        if (!check(reply, tr("Couldn't open the article")))
            return;
        const Entry entry = Entry::fromJson(reply.json.object());
        if (entry.id != id)
            return;
        if (m_entries.find(id) < 0)
            insertShown(entry);
        openRecent(id);
    });
}

QJsonObject Backend::readingNow() const {
    if (m_entryIndex < 0 || m_entryIndex >= m_entries.rowCount())
        return {};
    const Entry &entry = m_entries.at(m_entryIndex);
    return {{"id", entry.id},
            {"title", entry.title},
            {"feed", entry.feedTitle},
            {"author", entry.author},
            {"published", entry.published.toUTC().toString(Qt::ISODate)},
            {"url", entry.url},
            {"comments", entry.commentsUrl},
            {"starred", entry.starred},
            {"unread", entry.unread},
            {"fullText", m_fullShown.contains(entry.id)},
            {"textMissing", entry.textMissing},
            {"text", ArticleHtml::markdown(entry.content, QUrl(entry.url))},
            {"at", place(entry.id).value("words").toString()}};
}

// Saved first: the settings are what `paper-reader --mcp` asks, so a
// switch that couldn't be saved stays as it was.
void Backend::setMcpEnabled(bool on) {
    if (on == m_mcpEnabled)
        return;
    QJsonObject changes{{"mcp", on ? QJsonValue(true) : QJsonValue()}};
    if (!on)
        changes.insert("mcp_generation", m_mcpGeneration + 1);
    if (const QString error = saveConfig(changes); !error.isEmpty()) {
        emit mcpEnabledChanged();
        emit notice(error, true);
        return;
    }
    if (!on)
        ++m_mcpGeneration;
    m_mcpEnabled = on;
    emit mcpEnabledChanged();
    emit notice(on ? tr("MCP enabled.") : tr("MCP disabled."), false);
}

bool Backend::retrace(int step) {
    if (step == 0)
        return false;
    const int dir = step > 0 ? 1 : -1;
    int at = m_historyAt + dir;
    while (at >= 0 && at < m_history.size()) {
        const qint64 id = m_history.at(at);
        if (id == m_entryId) {
            at += dir;
            continue;
        }
        if (showKept(id)) {
            m_historyAt = at;
            openRow(m_entries.find(id), false);
            return true;
        }
        // Gone from the cache and the list: passed over, and forgotten.
        m_history.removeAt(at);
        if (dir < 0) {
            --at;
            --m_historyAt;
        }
    }
    return false;
}

QVariantList Backend::recentArticles(int limit) const {
    QVariantList list;
    for (const QJsonObject &article : m_kept) {
        const QJsonObject entry = article.value("entry").toObject();
        const qint64 feed = entry.value("feed_id").toInteger();
        list.append(QVariantMap{{"id", entry.value("id").toInteger()},
                                {"title", entry.value("title").toString()},
                                {"feed", entry.value("feed").toObject().value("title").toString()},
                                {"feedIcon", m_icons.value(feed)}});
        if (list.size() >= limit)
            break;
    }
    return list;
}

void Backend::openRecent(qint64 id) {
    if (id == m_entryId && m_entryIndex >= 0)
        return;
    if (!showKept(id))
        return;
    m_history.erase(m_history.begin() + (m_historyAt + 1), m_history.end());
    m_history.append(id);
    m_historyAt = m_history.size() - 1;
    openRow(m_entries.find(id), false);
}

void Backend::showArticleFeed() {
    if (m_entryIndex < 0)
        return;
    const qint64 feed = m_entries.at(m_entryIndex).feedId;
    const int row = m_sources.find(Source::Feed, feed);
    const View shown = m_viewPending ? m_pending : shownView();
    if (row < 0 || (shown.kind == Source::Feed && shown.id == feed && shown.search.isEmpty()))
        return;
    showList(Source::Feed, feed, row, {});
    m_keepOpen = true;
}

void Backend::copyMarkdown(const QString &selection, const QString &pageUrl, const QString &pageTitle) {
    if (m_entryIndex < 0)
        return;
    const Entry &entry = m_entries.at(m_entryIndex);
    // The page the browser shows is cited as a link alone: its passages
    // aren't Paper's to quote.
    const QString page = webPage(pageUrl);
    if (!pageUrl.isEmpty() && page.isEmpty())
        return;
    QString title = !page.isEmpty() ? (pageTitle.trimmed().isEmpty() ? page : pageTitle.simplified())
                  : entry.title.isEmpty() ? entry.url : entry.title;
    title.replace('\\', "\\\\").replace('[', "\\[").replace(']', "\\]");
    QString url = page.isEmpty() ? QUrl(entry.url).toString(QUrl::FullyEncoded) : page;
    url.replace('(', "%28").replace(')', "%29");
    const QString link = url.isEmpty() ? title : QStringLiteral("[%1](%2)").arg(title, url);
    QString text = link;
    // Blank lines around the passage go; the indentation inside it stays,
    // as code needs.
    static const QRegularExpression lineBreak(QStringLiteral("\\R"));
    QStringList passage = page.isEmpty() ? selection.split(lineBreak) : QStringList();
    while (!passage.isEmpty() && passage.first().trimmed().isEmpty())
        passage.removeFirst();
    while (!passage.isEmpty() && passage.last().trimmed().isEmpty())
        passage.removeLast();
    const bool quote = !passage.isEmpty();
    if (quote) {
        static const QRegularExpression trailing(QStringLiteral("\\s+$"));
        QStringList lines;
        for (QString line : std::as_const(passage)) {
            line.remove(trailing);
            lines.append(line.isEmpty() ? QStringLiteral(">") : "> " + line);
        }
        text = lines.join('\n') + "\n\n" + QChar(0x2014) + ' ' + link
               + (entry.feedTitle.isEmpty() ? QString() : ", " + entry.feedTitle);
    }
    QGuiApplication::clipboard()->setText(text);
    emit notice(!quote ? tr("Link copied as Markdown.") : tr("Passage copied as Markdown."), false);
}

QString Backend::clipboardAddress() const {
    const QString text = QGuiApplication::clipboard()->text().trimmed();
    if (text.isEmpty() || text.size() > 2048 || text.contains(QRegularExpression(QStringLiteral("\\s"))))
        return {};
    const QUrl url(text, QUrl::StrictMode);
    return (url.scheme() == "https" || url.scheme() == "http") && !url.host().isEmpty() ? text : QString();
}
