#include "cachednetwork.h"

#include <QDateTime>
#include <QMutex>
#include <QPointer>
#include <QNetworkDiskCache>
#include <QNetworkInformation>
#include <QNetworkRequest>

namespace {
QMutex networksLock;
QList<CachedNetwork *> networks;
} // namespace

CachedNetwork::CachedNetwork(QObject *parent) : QNetworkAccessManager(parent) {
    const QMutexLocker locker(&networksLock);
    networks.append(this);
}

CachedNetwork::~CachedNetwork() {
    const QMutexLocker locker(&networksLock);
    networks.removeOne(this);
}

void CachedNetwork::clearAll() {
    const QMutexLocker locker(&networksLock);
    for (CachedNetwork *network : std::as_const(networks))
        QMetaObject::invokeMethod(network, [network = QPointer<CachedNetwork>(network)] {
            if (network && network->cache())
                network->cache()->clear();
        });
}

void CachedNetwork::setCacheDirectory(const QString &directory, qint64 maximumBytes) {
    auto *cache = new QNetworkDiskCache(this);
    cache->setCacheDirectory(directory);
    cache->setMaximumCacheSize(maximumBytes);
    setCache(cache);
}

QNetworkReply *CachedNetwork::createRequest(Operation operation, const QNetworkRequest &request, QIODevice *data) {
    // Qt uses a cached copy only while its headers call it fresh, and many
    // image hosts send none that do, so a copy on disk is used as it is.
    // One whose host said when it goes stale is asked after again once it
    // has, while the network is up; offline, any copy is better than none.
    QNetworkRequest cached(request);
    const QNetworkCacheMetaData meta = operation == GetOperation && cache() ? cache()->metaData(request.url())
                                                                             : QNetworkCacheMetaData();
    const auto *network = QNetworkInformation::instance();
    const bool online = network && network->reachability() == QNetworkInformation::Reachability::Online;
    const bool stale = meta.expirationDate().isValid() && meta.expirationDate() < QDateTime::currentDateTimeUtc();
    // Only a picture that arrived: an error page is never kept to.
    const bool arrived = meta.attributes().value(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200;
    if (meta.isValid() && arrived && !(stale && online))
        cached.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysCache);
    return QNetworkAccessManager::createRequest(operation, cached, data);
}

QNetworkAccessManager *CachedNetworkFactory::create(QObject *parent) {
    auto *network = new CachedNetwork(parent);
    network->setCacheDirectory(m_directory + "/" + QString::number(m_created++), 128LL * 1024 * 1024);
    return network;
}
