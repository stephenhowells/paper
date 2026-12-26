#include "articleimages.h"

#include <QBuffer>
#include <QColor>
#include <QFile>
#include <QImageReader>
#include <QPainter>
#include <QPainterPath>
#include <climits>

namespace {

// About a dozen articles' worth of pictures.
constexpr int Kept = 32;
// The tallest a picture is held, in pixels.
constexpr int MaxHeight = 12000;
// Drawn at twice their size, so they stay crisp on a high-density screen.
constexpr int Density = 2;

QColor hexColor(const QString &hex) {
    return QColor::fromString(QStringLiteral("#") + hex);
}

// A rounded box in a faint tint of the text, with a small picture drawn in
// lines at its middle when there is room for one.
QImage placeholder(const QStringList &parts) {
    const QStringList dims = parts.value(1).split('x');
    const int width = qBound(1, dims.value(0).toInt(), 4000);
    const int height = qBound(1, dims.value(1).toInt(), 4000);
    const QColor fill = hexColor(parts.value(2));
    const QColor ink = hexColor(parts.value(3));
    const qreal radius = parts.value(4).toDouble();

    QImage image(width * Density, height * Density, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.scale(Density, Density);
    painter.setPen(Qt::NoPen);
    painter.setBrush(fill);
    painter.drawRoundedRect(QRectF(0, 0, width, height), radius, radius);

    if (width >= 96 && height >= 64) {
        // A frame, a sun and two hills, 30 by 22.
        const QPointF origin(width / 2.0 - 15, height / 2.0 - 11);
        painter.translate(origin);
        QPen pen(ink, 1.5);
        pen.setCapStyle(Qt::RoundCap);
        pen.setJoinStyle(Qt::RoundJoin);
        painter.setPen(pen);
        painter.setBrush(Qt::NoBrush);
        painter.drawRoundedRect(QRectF(0, 0, 30, 22), 4, 4);
        painter.drawEllipse(QPointF(21, 7), 2.4, 2.4);
        QPainterPath hills;
        hills.moveTo(3, 19);
        hills.lineTo(11, 11);
        hills.lineTo(17, 17);
        hills.lineTo(20.5, 13.5);
        hills.lineTo(27, 19);
        painter.drawPath(hills);
    }
    return image;
}

// Line art from :/art, its strokes in the color asked for.
QImage art(const QStringList &parts, const QSize &requestedSize) {
    QFile file(QStringLiteral(":/art/%1.svg").arg(parts.value(1)));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    QByteArray svg = file.readAll();
    svg.replace("currentColor", hexColor(parts.value(2)).name(QColor::HexRgb).toLatin1());
    QBuffer buffer(&svg);
    QImageReader reader(&buffer, "svg");
    if (requestedSize.isValid() && reader.size().isValid())
        reader.setScaledSize(reader.size().scaled(requestedSize, Qt::KeepAspectRatio));
    return reader.read();
}

} // namespace

ArticleImages::ArticleImages()
    : QQuickImageProvider(QQuickImageProvider::Image, QQuickImageProvider::ForceAsynchronousImageLoading) {}

void ArticleImages::insert(const QString &key, const QImage &image) {
    QMutexLocker locker(&m_mutex);
    if (!m_images.contains(key))
        m_order.append(key);
    m_images.insert(key, image);
    for (qsizetype i = 0; m_order.size() > Kept && i < m_order.size();) {
        if (m_pinned.contains(m_order.at(i)))
            ++i;
        else
            m_images.remove(m_order.takeAt(i));
    }
}

void ArticleImages::pin(const QSet<QString> &keys) {
    QMutexLocker locker(&m_mutex);
    m_pinned = keys;
}

void ArticleImages::insertIcon(const QString &key, const QByteArray &data) {
    QMutexLocker locker(&m_mutex);
    m_icons.insert(key, data);
}

bool ArticleImages::contains(const QString &key) const {
    QMutexLocker locker(&m_mutex);
    return m_images.contains(key);
}

QImage ArticleImages::decode(const QByteArray &data, int maxWidth) {
    QByteArray bytes = data;
    QBuffer buffer(&bytes);
    QImageReader reader(&buffer);
    reader.setAutoTransform(true);
    const QSize stored = reader.size();
    if (stored.isValid()) {
        // The size asked for is before the picture is turned upright.
        const bool turned = reader.transformation() & QImageIOHandler::TransformationRotate90;
        const QSize upright = turned ? stored.transposed() : stored;
        // As wide as the column at most, and no taller than a long page:
        // a picture many screens tall is drawn smaller, not held whole.
        if (upright.width() > maxWidth || upright.height() > MaxHeight) {
            const QSize target = upright.scaled(std::min(upright.width(), maxWidth), std::min(upright.height(), MaxHeight),
                                                Qt::KeepAspectRatio);
            reader.setScaledSize(turned ? target.transposed() : target);
        }
    }
    return reader.read();
}

QImage ArticleImages::requestImage(const QString &id, QSize *size, const QSize &requestedSize) {
    const QStringList parts = id.split('/');
    QImage image;
    if (parts.size() == 5 && parts[0] == QLatin1String("placeholder")) {
        image = placeholder(parts);
    } else if (parts.size() == 3 && parts[0] == QLatin1String("art")) {
        image = art(parts, requestedSize);
    } else if (parts.size() == 3) {
        // A picture shown parts[1] px wide, its corners rounded parts[2] px
        // there; a small one, an icon or a symbol in the text, stays square.
        {
            QMutexLocker locker(&m_mutex);
            image = m_images.value(parts[0]);
        }
        const int shown = parts[1].toInt();
        const qreal radius = parts[2].toDouble() * image.width() / std::max(1, shown);
        if (!image.isNull() && shown >= 64 && radius > 0) {
            QImage rounded(image.size(), QImage::Format_ARGB32_Premultiplied);
            rounded.fill(Qt::transparent);
            QPainter painter(&rounded);
            painter.setRenderHint(QPainter::Antialiasing);
            QPainterPath path;
            path.addRoundedRect(QRectF(rounded.rect()), radius, radius);
            painter.setClipPath(path);
            painter.drawImage(0, 0, image);
            painter.end();
            image = rounded;
        }
    } else {
        QByteArray icon;
        {
            QMutexLocker locker(&m_mutex);
            image = m_images.value(id);
            icon = m_icons.value(id);
        }
        if (!icon.isEmpty()) {
            QBuffer buffer(&icon);
            QImageReader reader(&buffer);
            reader.setAutoTransform(true);
            if (requestedSize.isValid() && reader.size().isValid())
                reader.setScaledSize(reader.size().scaled(requestedSize, Qt::KeepAspectRatio));
            image = reader.read();
        }
    }
    // Nothing at all would show as Qt's file icon; a clear pixel shows nothing.
    if (image.isNull()) {
        image = QImage(1, 1, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
    }
    if (size)
        *size = image.size();
    return image;
}
