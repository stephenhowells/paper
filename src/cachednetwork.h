#pragma once

#include <QNetworkAccessManager>
#include <QQmlNetworkAccessManagerFactory>
#include <atomic>

// Fetches pictures through a disk cache, which it reads instead of the network:
// a picture seen once, or fetched ahead, shows at once and offline. Pictures
// in feeds don't change under their address, so a cached one is never
// checked again; the cache drops the oldest once it is full.
class CachedNetwork : public QNetworkAccessManager {
    Q_OBJECT

public:
    explicit CachedNetwork(QObject *parent = nullptr);
    ~CachedNetwork() override;
    void setCacheDirectory(const QString &directory, qint64 maximumBytes);
    // Empties every network's cache, each on its own thread, so none reads
    // a file as it goes.
    static void clearAll();

protected:
    QNetworkReply *createRequest(Operation operation, const QNetworkRequest &request,
                                 QIODevice *data = nullptr) override;
};

// The QML engine's networks, for the list's thumbnails. The engine may ask
// from more than one thread, and a disk cache serves one network, so each
// gets a directory of its own.
class CachedNetworkFactory : public QQmlNetworkAccessManagerFactory {
public:
    explicit CachedNetworkFactory(const QString &directory) : m_directory(directory) {}
    QNetworkAccessManager *create(QObject *parent) override;

private:
    QString m_directory;
    std::atomic<int> m_created{0};
};
