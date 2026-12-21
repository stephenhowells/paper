// Checks Gazette against a real Miniflux, which bin/test can't assume exists:
//
//   MINIFLUX_URL=… MINIFLUX_API_KEY=… build/gazette_live_tests
//
// Without GAZETTE_LIVE_WRITES=1 it only reads (lists feeds and entries, and
// fetches one entry), so it is safe against a server with real data. With it,
// it also marks, stars and subscribes: point it only at a throwaway server.

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include "backend.h"
#include "miniflux.h"

class LiveTests : public QObject {
    Q_OBJECT

    QString m_url = qEnvironmentVariable("MINIFLUX_URL");
    QString m_key = qEnvironmentVariable("MINIFLUX_API_KEY");
    bool m_writes = qEnvironmentVariable("GAZETTE_LIVE_WRITES") == "1";

    std::unique_ptr<Backend> connected(QTemporaryDir &dir) {
        const QString config = dir.filePath("config.json");
        QFile file(config);
        if (!file.open(QIODevice::WriteOnly))
            return nullptr;
        file.write(QJsonDocument(QJsonObject{{"server", m_url}, {"api_key", m_key}}).toJson());
        file.close();
        auto backend = std::make_unique<Backend>(config);
        const bool loaded = QTest::qWaitFor([&] {
            return backend->sources()->rowCount() > 0 && !backend->loading();
        }, 20000);
        return loaded ? std::move(backend) : nullptr;
    }

private slots:
    void initTestCase() {
        // A missing server fails rather than skips, or a green run proves nothing.
        QVERIFY2(!m_url.isEmpty() && !m_key.isEmpty(), "set MINIFLUX_URL and MINIFLUX_API_KEY");
    }

    void readsFeedsEntriesAndOneEntry() {
        Miniflux client;
        client.setServer(m_url, m_key);
        QJsonDocument feeds, entries, entry;
        client.get("/feeds", {}, this, [&](const Miniflux::Reply &reply) { QVERIFY2(reply.ok(), qPrintable(reply.error)); feeds = reply.json; });
        client.get("/entries", {{"limit", "5"}, {"direction", "desc"}}, this, [&](const Miniflux::Reply &reply) {
            QVERIFY2(reply.ok(), qPrintable(reply.error));
            entries = reply.json;
        });
        QTRY_VERIFY_WITH_TIMEOUT(!feeds.isNull() && !entries.isNull(), 20000);
        QVERIFY(!feeds.array().isEmpty());
        const QJsonArray list = entries.object().value("entries").toArray();
        QVERIFY(!list.isEmpty());
        const Entry first = Entry::fromJson(list.first().toObject());
        QVERIFY(first.id > 0 && !first.title.isEmpty());
        client.get(QStringLiteral("/entries/%1").arg(first.id), {}, this, [&](const Miniflux::Reply &reply) {
            QVERIFY2(reply.ok(), qPrintable(reply.error));
            entry = reply.json;
        });
        QTRY_VERIFY_WITH_TIMEOUT(!entry.isNull(), 20000);
        const auto article = ArticleHtml::sanitize(entry.object().value("content").toString(), QUrl(first.url));
        QVERIFY(!article.html.contains("<script", Qt::CaseInsensitive));
    }

    void backendLoadsTheSources() {
        QTemporaryDir dir;
        auto backend = connected(dir);
        QVERIFY(backend);
        QVERIFY(backend->sources()->rowCount() >= 4);
        QCOMPARE(backend->sources()->at(0).kind, Source::Unread);
    }

    void backendWritesToAThrowawayServer() {
        if (!m_writes)
            QSKIP("writes need GAZETTE_LIVE_WRITES=1 and a throwaway server");
        QTemporaryDir dir;
        auto backend = connected(dir);
        QVERIFY(backend);
        backend->selectSource(backend->sources()->find(Source::Today, 0));
        QTRY_VERIFY(!backend->loading());
        QVERIFY(backend->entries()->rowCount() > 0);
        QSignalSpy notices(backend.get(), &Backend::notice);

        backend->selectEntry(0);
        QVERIFY(!backend->article().value("unread").toBool());
        backend->toggleRead();
        backend->toggleStar();
        const bool starred = backend->article().value("starred").toBool();
        backend->toggleStar();
        QCOMPARE(backend->article().value("starred").toBool(), !starred);
        QTest::qWait(1500);
        QVERIFY2(notices.isEmpty(), notices.isEmpty() ? "" : qPrintable(notices.first().first().toString()));

        backend->search("the");
        QTRY_VERIFY(!backend->loading());
        backend->clearSearch();
        QTRY_VERIFY(!backend->loading());

        backend->refresh();
        QTRY_VERIFY_WITH_TIMEOUT(!backend->refreshing(), 30000);
        QVERIFY(!backend->offline());
    }
};

QTEST_MAIN(LiveTests)
#include "live_tests.moc"
