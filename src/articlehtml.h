#pragma once

#include <QCoreApplication>
#include <QHash>
#include <QList>
#include <QSize>
#include <QString>
#include <QUrl>
#include <functional>

// Feed HTML is untrusted. ArticleHtml turns it into the small, safe subset of
// HTML that Qt's rich text draws: an allow-list of tags and attributes, links
// only to http, https and mailto, no scripts, styles, frames or forms, and
// images pulled out so the app loads them itself, off the GUI thread.
class ArticleHtml {
    Q_DECLARE_TR_FUNCTIONS(ArticleHtml)

public:
    struct Sanitized {
        // Safe HTML, with each image left as a marker that render() fills in.
        QString html;
        QList<QUrl> images;
    };

    static Sanitized sanitize(const QString &html, const QUrl &base = {});

    // The sanitized HTML with every image whose size is known drawn at most
    // maxWidth wide, through source(url). Images not loaded yet are left out.
    static QString render(const Sanitized &article, const QHash<QUrl, QSize> &sizes, int maxWidth,
                          const std::function<QString(const QUrl &)> &source);

    // The article as plain text, whitespace collapsed, cut at a word near length.
    static QString excerpt(const QString &html, int length = 220);

    // The first image worth a thumbnail: http or https, and not a tracking pixel.
    static QString firstImage(const QString &html, const QUrl &base = {});

    // Named and numeric character references to text.
    static QString decodeEntities(const QString &text);
};
