#pragma once

#include <QByteArray>
#include <QHash>
#include <QMutex>
#include <QQuickImageProvider>
#include <QStringList>

// The article's images, downloaded by the backend and handed to the reader's
// rich text as image://article/<key>. Qt Quick decodes them on its image
// thread (ForceAsynchronousImageLoading), so a large photo never stalls
// scrolling. Only the most recent images are kept.
class ArticleImages : public QQuickImageProvider {
public:
    ArticleImages();

    void insert(const QString &key, const QByteArray &data);
    // Feed icons are few and small, and never dropped.
    void insertIcon(const QString &key, const QByteArray &data);
    bool contains(const QString &key) const;
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;

private:
    mutable QMutex m_mutex;
    QHash<QString, QByteArray> m_data;
    QStringList m_order;
    QHash<QString, QByteArray> m_icons;
};
