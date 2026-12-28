#pragma once

#include <QCoreApplication>
#include <QHash>
#include <QList>
#include <QSize>
#include <QDateTime>
#include <QString>
#include <QStringList>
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
        // Each image's width and height as the feed gives them, or 0.
        QList<QSize> hints;
        // Each image's alt text, or its title, as plain text.
        QStringList captions;
        // The text of each footnote the article links to, as plain text,
        // by the id in its note:id links.
        QHash<QString, QString> notes;
    };

    // A link in sanitized HTML: what it says and where it goes.
    struct Link {
        QString text;
        QUrl url;
    };

    // What to draw for an image: a source and its full size, or nothing;
    // failed when it couldn't load, so its description shows instead.
    struct Picture {
        QString source;
        QSize size;
        bool failed = false;
    };

    static Sanitized sanitize(const QString &html, const QUrl &base = {});

    // The sanitized HTML with each image as picture(index) has it, drawn at
    // most maxWidth wide; an image with no source or size is left out, and
    // one that failed shows its alt text in the caption style, unless the
    // caption right after it already says so.
    static QString render(const Sanitized &article, int maxWidth, const std::function<Picture(int)> &picture);

    // Feed HTML as Markdown, for an assistant to read: sanitized first,
    // links kept, each picture as its description.
    static QString markdown(const QString &html, const QUrl &base = {});

    // The web and mail links in sanitized HTML, each address once, in order.
    static QList<Link> links(const QString &html);

    // A size at most maxWidth wide, small ones as they are.
    static QSize fit(const QSize &size, int maxWidth);

    // The article as plain text, whitespace collapsed, cut at a word near length.
    static QString excerpt(const QString &html, int length = 220);
    // The passage of the text where the words searched for first appear,
    // about as long as an excerpt, as styled text with those words in bold;
    // empty when none of them is in the text as written.
    static QString matchExcerpt(const QString &html, const QString &search, int length = 220);

    // The first image worth a thumbnail: http or https, and not a tracking pixel.
    static QString firstImage(const QString &html, const QUrl &base = {});

    // A site's sharpest icon from its page: an Apple touch icon (180 px when
    // it gives no size), or an icon declared at least 64 px, the largest.
    static QUrl touchIcon(const QString &html, const QUrl &base);

    // Named and numeric character references to text.
    static QString decodeEntities(const QString &text);

    // A page fetched in full often starts with its own headline and date,
    // which Paper already shows above it: the headline is dropped when it
    // is the article's title, and a date right after it when it is the
    // article's moment, to the minute. Anything less certain stays.
    static QString dropRepeatedHeader(const QString &html, const QString &title, const QDateTime &published);
};
