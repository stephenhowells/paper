#include "articleimages.h"

#include <QBuffer>
#include <QImageReader>

namespace {

// About a dozen articles' worth of pictures.
constexpr int Kept = 96;

} // namespace

ArticleImages::ArticleImages()
    : QQuickImageProvider(QQuickImageProvider::Image, QQuickImageProvider::ForceAsynchronousImageLoading) {}

void ArticleImages::insert(const QString &key, const QByteArray &data) {
    QMutexLocker locker(&m_mutex);
    if (!m_data.contains(key))
        m_order.append(key);
    m_data.insert(key, data);
    while (m_order.size() > Kept)
        m_data.remove(m_order.takeFirst());
}

void ArticleImages::insertIcon(const QString &key, const QByteArray &data) {
    QMutexLocker locker(&m_mutex);
    m_icons.insert(key, data);
}

bool ArticleImages::contains(const QString &key) const {
    QMutexLocker locker(&m_mutex);
    return m_data.contains(key);
}

QImage ArticleImages::requestImage(const QString &id, QSize *size, const QSize &requestedSize) {
    QByteArray data;
    {
        QMutexLocker locker(&m_mutex);
        data = m_icons.value(id, m_data.value(id));
    }
    QBuffer buffer(&data);
    QImageReader reader(&buffer);
    reader.setAutoTransform(true);
    // Decoded at the size it is drawn, when the reader asks for one.
    if (requestedSize.isValid() && reader.size().isValid())
        reader.setScaledSize(reader.size().scaled(requestedSize, Qt::KeepAspectRatio));
    const QImage image = reader.read();
    if (size)
        *size = image.size();
    return image;
}
