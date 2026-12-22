#include "cachednetwork.h"

#include <QNetworkDiskCache>
#include <QNetworkRequest>

CachedNetwork::CachedNetwork(QObject *parent) : QNetworkAccessManager(parent) {}

void CachedNetwork::setCacheDirectory(const QString &directory, qint64 maximumBytes) {
    auto *cache = new QNetworkDiskCache(this);
    cache->setCacheDirectory(directory);
    cache->setMaximumCacheSize(maximumBytes);
    setCache(cache);
}

QNetworkReply *CachedNetwork::createRequest(Operation operation, const QNetworkRequest &request, QIODevice *data) {
    // Qt uses a cached copy only while its headers call it fresh, and many
    // image hosts send none that do, so a copy on disk is used as it is.
    QNetworkRequest cached(request);
    if (operation == GetOperation && cache() && cache()->metaData(request.url()).isValid())
        cached.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysCache);
    return QNetworkAccessManager::createRequest(operation, cached, data);
}

QNetworkAccessManager *CachedNetworkFactory::create(QObject *parent) {
    auto *network = new CachedNetwork(parent);
    network->setCacheDirectory(m_directory + "/" + QString::number(m_created++), 128LL * 1024 * 1024);
    return network;
}
