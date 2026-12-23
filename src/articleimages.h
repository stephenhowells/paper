#pragma once

#include <QByteArray>
#include <QHash>
#include <QSet>
#include <QImage>
#include <QMutex>
#include <QQuickImageProvider>
#include <QStringList>

// The article's images, as image://article/<key>. The backend decodes each
// picture off the GUI thread before it is put here, and hands the reader's
// rich text each one with the article (Backend::showWhole). Images elsewhere,
// such as feed icons, load from here on Qt Quick's image thread. Only the
// most recent pictures are kept.
//
// It also draws what stands in for them:
//   placeholder/<w>x<h>/<fill>/<ink>/<radius>   a picture still on its way
//   art/<name>/<color>                          the line art in :/art, in a color
// Colors are hex without the #.
class ArticleImages : public QQuickImageProvider {
public:
    ArticleImages();

    void insert(const QString &key, const QImage &image);
    // The open article's pictures: kept however many there are, so a long
    // one never loses its first pictures to its last.
    void pin(const QSet<QString> &keys);
    // Feed icons are few and small, and never dropped.
    void insertIcon(const QString &key, const QByteArray &data);
    bool contains(const QString &key) const;
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;

    // A picture's bytes decoded the right way up, never wider than maxWidth.
    // Safe on any thread.
    static QImage decode(const QByteArray &data, int maxWidth);

private:
    mutable QMutex m_mutex;
    QHash<QString, QImage> m_images;
    QStringList m_order;
    QSet<QString> m_pinned;
    QHash<QString, QByteArray> m_icons;
};
