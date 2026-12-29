#pragma once

#include <QByteArray>
#include <QJsonDocument>
#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QUrl>

// The AI providers a TL;DR can come from, and how each one's API is asked:
// Claude (Anthropic), OpenAI, Gemini (Google) and OpenRouter. Only the
// shapes of the requests and answers live here; Backend sends them, with
// the reader's own key.
namespace Ai {

// A call to a provider's API, relative to its server.
struct Request {
    QByteArray verb = "GET";
    QString path;
    QByteArray body;
    QList<QPair<QByteArray, QByteArray>> headers;
};

// Their ids, in the order Integrations lists them.
QStringList providers();
bool isProvider(const QString &id);
// Each one's own name, not translated.
QString name(const QString &id);
QUrl server(const QString &id);
// Where its keys are made, for the connect dialog.
QUrl keysPage(const QString &id);

// Asks whether the key works. For all but OpenRouter it is the model list
// too; OpenRouter's key is checked on its own, then lists the models it may use.
Request check(const QString &id, const QString &key);
Request models(const QString &id, const QString &key);
// The models that can write a summary, newest first.
QStringList parseModels(const QString &id, const QJsonDocument &json);
// A quick, inexpensive one from the list, which the reader can change.
QString pickModel(const QString &id, const QStringList &models);

// The instructions, in the language named, and the article to summarize:
// a sentence and key points, or a short paragraph.
QString instructions(const QString &language, bool paragraph);
QString article(const QString &title, const QString &feed, const QString &author, const QString &markdown);
Request summarize(const QString &id, const QString &key, const QString &model, const QString &instructions,
                  const QString &article);
// The summary in the answer, tidied, or empty; a paragraph as one line.
QString parseSummary(const QString &id, const QJsonDocument &json, bool paragraph);
// What the provider said went wrong, when it said.
QString errorMessage(const QJsonDocument &json);

} // namespace Ai
