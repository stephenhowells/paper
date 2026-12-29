#include "articlehtml.h"

#include <limits>

#include <QRegularExpression>
#include <QSet>
#include <QTextDocument>

namespace {

struct Token {
    enum Type { Text, Open, Close } type = Text;
    QString name;
    QList<QPair<QString, QString>> attributes;
    QString text;
    // Written <name/>, as XHTML in an Atom feed has it: nothing inside.
    bool selfClosing = false;

    QString attribute(const QString &key) const {
        for (const auto &attribute : attributes)
            if (attribute.first == key)
                return attribute.second;
        return {};
    }
};

bool isNameChar(QChar c) {
    return c.isLetterOrNumber() || c == '-' || c == '_' || c == ':';
}

// A forgiving HTML tokenizer: tags, attributes and text, with comments,
// doctypes and processing instructions dropped. It never fails; anything it
// can't read as a tag is text. Malformed markup only changes which text shows,
// never lets markup through, because everything is re-emitted from tokens.
template <typename Visit>
void tokenize(const QString &html, Visit visit) {
    static const QSet<QString> rawText{"script", "style", "textarea", "title", "xmp", "noscript"};
    const qsizetype size = html.size();
    qsizetype i = 0;
    while (i < size) {
        if (html[i] != '<') {
            const qsizetype next = html.indexOf('<', i);
            const qsizetype end = next < 0 ? size : next;
            visit(Token{Token::Text, {}, {}, html.mid(i, end - i)});
            i = end;
            continue;
        }
        if (html.mid(i, 4) == "<!--") {
            const qsizetype end = html.indexOf("-->", i + 4);
            i = end < 0 ? size : end + 3;
            continue;
        }
        if (i + 1 < size && (html[i + 1] == '!' || html[i + 1] == '?')) {
            const qsizetype end = html.indexOf('>', i);
            i = end < 0 ? size : end + 1;
            continue;
        }
        const bool closing = i + 1 < size && html[i + 1] == '/';
        qsizetype j = i + (closing ? 2 : 1);
        if (j >= size || !html[j].isLetter()) {
            visit(Token{Token::Text, {}, {}, QStringLiteral("<")});
            ++i;
            continue;
        }
        const qsizetype nameStart = j;
        while (j < size && isNameChar(html[j]))
            ++j;
        Token token{closing ? Token::Close : Token::Open, html.mid(nameStart, j - nameStart).toLower(), {}, {}};
        // Attributes, to the closing >.
        while (j < size && html[j] != '>') {
            if (html[j].isSpace() || html[j] == '/') {
                token.selfClosing = html[j] == '/';
                ++j;
                continue;
            }
            token.selfClosing = false;
            const qsizetype keyStart = j;
            while (j < size && !html[j].isSpace() && html[j] != '=' && html[j] != '>' && html[j] != '/')
                ++j;
            const QString key = html.mid(keyStart, j - keyStart).toLower();
            while (j < size && html[j].isSpace())
                ++j;
            QString value;
            if (j < size && html[j] == '=') {
                ++j;
                while (j < size && html[j].isSpace())
                    ++j;
                if (j < size && (html[j] == '"' || html[j] == '\'')) {
                    const QChar quote = html[j];
                    const qsizetype end = html.indexOf(quote, j + 1);
                    value = html.mid(j + 1, (end < 0 ? size : end) - j - 1);
                    j = end < 0 ? size : end + 1;
                } else {
                    const qsizetype valueStart = j;
                    while (j < size && !html[j].isSpace() && html[j] != '>')
                        ++j;
                    value = html.mid(valueStart, j - valueStart);
                }
            }
            if (!key.isEmpty())
                token.attributes.append({key, ArticleHtml::decodeEntities(value)});
        }
        i = j < size ? j + 1 : size;
        visit(token);
        // The content of script, style and the like is never markup.
        if (!closing && !token.selfClosing && rawText.contains(token.name)) {
            static const QString endTag = QStringLiteral("</");
            qsizetype end = i;
            while ((end = html.indexOf(endTag, end, Qt::CaseInsensitive)) >= 0
                   && html.mid(end + 2, token.name.size()).toLower() != token.name)
                end += 2;
            const qsizetype stop = end < 0 ? size : end;
            visit(Token{Token::Text, {}, {}, html.mid(i, stop - i)});
            i = stop;
        }
    }
}

const QSet<QString> &voidElements() {
    static const QSet<QString> names{"area", "base", "br", "col", "embed", "hr", "img", "input", "link",
                                     "meta", "param", "source", "track", "wbr"};
    return names;
}

// Dropped together with everything inside them.
const QSet<QString> &droppedElements() {
    static const QSet<QString> names{"script", "style", "template", "svg", "math", "object", "embed", "form",
                                     "button", "select", "textarea", "head", "title", "canvas", "noscript",
                                     "iframe", "video", "audio", "frameset", "frame", "dialog", "nav", "xmp"};
    return names;
}

// Kept as they are, with only their allowed attributes.
const QSet<QString> &keptElements() {
    static const QSet<QString> names{"p", "br", "hr", "h2", "h3", "h4", "h5", "h6", "a", "em", "i", "strong",
                                     "b", "u", "s", "del", "ins", "small", "sub", "sup", "code", "pre", "kbd",
                                     "samp", "blockquote", "q", "cite", "ul", "ol", "li", "dl", "dt", "dd",
                                     "table", "thead", "tbody", "tfoot", "tr", "td", "th", "caption", "abbr"};
    return names;
}

// Blocks Qt's rich text doesn't know, drawn as plain blocks.
const QSet<QString> &blockElements() {
    static const QSet<QString> names{"div", "figure", "section", "article", "header", "footer", "main",
                                     "aside", "center", "address", "details", "summary", "hgroup"};
    return names;
}

QUrl resolve(const QString &reference, const QUrl &base) {
    const QUrl url = base.isValid() ? base.resolved(QUrl(reference.trimmed())) : QUrl(reference.trimmed());
    return url;
}

bool isWebUrl(const QUrl &url) {
    return url.isValid() && (url.scheme() == "http" || url.scheme() == "https") && !url.host().isEmpty();
}

QString escapeText(const QString &text) {
    QString out;
    out.reserve(text.size());
    for (const QChar c : text) {
        if (c == '<')
            out += QStringLiteral("&lt;");
        else if (c == '>')
            out += QStringLiteral("&gt;");
        else if (c.unicode() < 0x20 && c != '\n' && c != '\t' && c != '\r')
            continue; // control characters, including render()'s marker
        else
            out += c;
    }
    return out;
}

// Control characters go here too: render()'s marker must only ever be
// the one the sanitizer writes for a picture.
QString escapeAttribute(const QString &value) {
    QString clean;
    clean.reserve(value.size());
    for (const QChar c : value)
        if (c.unicode() >= 0x20)
            clean += c;
    return clean.toHtmlEscaped();
}

// The image a tag shows: src, or for lazy-loading markup data-src or the
// first srcset candidate.
QUrl imageSource(const Token &token, const QUrl &base) {
    for (const QString &key : {QStringLiteral("src"), QStringLiteral("data-src"), QStringLiteral("data-original")}) {
        // An empty one would resolve to the article's own page.
        if (token.attribute(key).trimmed().isEmpty())
            continue;
        const QUrl url = resolve(token.attribute(key), base);
        if (isWebUrl(url))
            return url;
    }
    const QString srcset = token.attribute("srcset").trimmed();
    if (!srcset.isEmpty()) {
        const QUrl url = resolve(srcset.section(',', 0, 0).trimmed().section(' ', 0, 0), base);
        if (isWebUrl(url))
            return url;
    }
    return {};
}

// A video embed from a site on the allow-list, as a link to watch it there.
// Frames themselves are never drawn.
QPair<QUrl, QString> videoLink(const QUrl &src) {
    const QString host = src.host().toLower();
    const QString path = src.path();
    static const QRegularExpression youtube("^/embed/([A-Za-z0-9_-]{6,})");
    static const QRegularExpression vimeo("^/video/([0-9]+)");
    if (host == "youtube.com" || host == "www.youtube.com" || host == "youtube-nocookie.com"
        || host == "www.youtube-nocookie.com") {
        if (const auto match = youtube.match(path); match.hasMatch())
            return {QUrl("https://www.youtube.com/watch?v=" + match.captured(1)), QStringLiteral("YouTube")};
    } else if (host == "player.vimeo.com") {
        if (const auto match = vimeo.match(path); match.hasMatch())
            return {QUrl("https://vimeo.com/" + match.captured(1)), QStringLiteral("Vimeo")};
    }
    return {};
}

const QChar Marker(0x1);

} // namespace

QString ArticleHtml::decodeEntities(const QString &text) {
    if (!text.contains('&'))
        return text;
    static const QHash<QString, QString> named{
        {"amp", "&"},         {"lt", "<"},           {"gt", ">"},          {"quot", "\""},
        {"apos", "'"},        {"nbsp", QString(QChar(0xa0))},             {"mdash", QString(QChar(0x2014))},
        {"ndash", QString(QChar(0x2013))},          {"hellip", QString(QChar(0x2026))},
        {"lsquo", QString(QChar(0x2018))},          {"rsquo", QString(QChar(0x2019))},
        {"ldquo", QString(QChar(0x201c))},          {"rdquo", QString(QChar(0x201d))},
        {"laquo", QString(QChar(0xab))},            {"raquo", QString(QChar(0xbb))},
        {"copy", QString(QChar(0xa9))},             {"reg", QString(QChar(0xae))},
        {"trade", QString(QChar(0x2122))},          {"middot", QString(QChar(0xb7))},
        {"bull", QString(QChar(0x2022))},           {"times", QString(QChar(0xd7))},
        {"deg", QString(QChar(0xb0))},              {"eacute", QString(QChar(0xe9))},
        {"euro", QString(QChar(0x20ac))},           {"pound", QString(QChar(0xa3))},
        {"thinsp", QString(QChar(0x2009))},         {"zwj", QString(QChar(0x200d))},
    };
    static const QRegularExpression reference("&(#[0-9]{1,7}|#[xX][0-9a-fA-F]{1,6}|[A-Za-z][A-Za-z0-9]{1,31});");
    QString out;
    qsizetype last = 0;
    for (auto it = reference.globalMatch(text); it.hasNext();) {
        const auto match = it.next();
        const QString name = match.captured(1);
        QString replacement;
        if (name.startsWith('#')) {
            bool ok = false;
            const uint code = name.size() > 1 && (name[1] == 'x' || name[1] == 'X') ? name.mid(2).toUInt(&ok, 16)
                                                                                     : name.mid(1).toUInt(&ok, 10);
            if (ok && code > 0 && code <= 0x10ffff && !(code >= 0xd800 && code <= 0xdfff)) {
                const char32_t point = code;
                replacement = QString::fromUcs4(&point, 1);
            }
        } else {
            replacement = named.value(name);
        }
        if (replacement.isNull())
            continue;
        out += text.mid(last, match.capturedStart() - last) + replacement;
        last = match.capturedEnd();
    }
    return out + text.mid(last);
}

ArticleHtml::Sanitized ArticleHtml::sanitize(const QString &html, const QUrl &base) {
    Sanitized result;
    QString &out = result.html;
    QString skipping; // a dropped element whose content is being skipped
    int skipDepth = 0;
    // The text of each element with an id, so a link to it in the same
    // article, a footnote, can show it where it is read.
    struct Capture {
        QString id, name, text;
        int depth = 1;
    };
    QList<Capture> captures;
    QHash<QString, QString> targets;
    // Each element with an id gets an anchor, s:N, for a link within the
    // article (a table of contents) to land on.
    QHash<QString, int> anchors;
    const auto anchorFor = [&](const Token &token) -> QString {
        const QString id = decodeEntities(token.attribute("id")).trimmed();
        if (id.isEmpty() || anchors.contains(id) || anchors.size() >= 500)
            return {};
        const int n = int(anchors.size());
        anchors.insert(id, n);
        return QStringLiteral("<a name=\"s:%1\"></a>").arg(n);
    };
    const QUrl page = base.adjusted(QUrl::RemoveFragment);

    tokenize(html, [&](const Token &token) {
        if (skipDepth > 0) {
            if (token.name == skipping)
                skipDepth += token.type == Token::Open && !token.selfClosing ? 1 : token.type == Token::Close ? -1 : 0;
            return;
        }
        if (token.type == Token::Text) {
            out += escapeText(token.text);
            for (Capture &capture : captures)
                capture.text += token.text.left(std::max<qsizetype>(0, 2000 - capture.text.size()));
            return;
        }
        if (!captures.isEmpty() && !token.selfClosing && !voidElements().contains(token.name)) {
            for (qsizetype i = captures.size() - 1; i >= 0; --i) {
                Capture &capture = captures[i];
                if (capture.name != token.name)
                    continue;
                capture.depth += token.type == Token::Open ? 1 : -1;
                if (capture.depth == 0) {
                    const Capture done = captures.takeAt(i);
                    targets.insert(done.id, decodeEntities(done.text));
                }
            }
        }
        if (token.type == Token::Open && !token.selfClosing && !voidElements().contains(token.name)
            && !droppedElements().contains(token.name) && captures.size() < 8) {
            if (const QString id = decodeEntities(token.attribute("id")).trimmed(); !id.isEmpty() && targets.size() < 500)
                captures.append(Capture{id, token.name, {}, 1});
        }
        const QString &name = token.name;
        const bool open = token.type == Token::Open;

        if (droppedElements().contains(name)) {
            if (!open)
                return;
            // A frame or player is shown as a link to it, never embedded.
            if (name == "iframe") {
                const auto [link, site] = videoLink(resolve(token.attribute("src"), base));
                if (link.isValid())
                    out += QStringLiteral("<p><a href=\"%1\">%2</a></p>")
                               .arg(escapeAttribute(link.toString(QUrl::FullyEncoded)),
                                    escapeText(tr("Watch the video on %1").arg(site)));
            } else if (name == "video" || name == "audio") {
                const QUrl src = resolve(token.attribute("src"), base);
                if (isWebUrl(src))
                    out += QStringLiteral("<p><a href=\"%1\">%2</a></p>")
                               .arg(escapeAttribute(src.toString(QUrl::FullyEncoded)),
                                    escapeText(name == "video" ? tr("Play the video") : tr("Play the audio")));
            }
            if (!voidElements().contains(name) && !token.selfClosing) {
                skipping = name;
                skipDepth = 1;
            }
            return;
        }

        if (name == "img") {
            if (!open)
                return;
            const QUrl src = imageSource(token, base);
            if (!src.isValid())
                return;
            bool ok = false;
            const int width = token.attribute("width").toInt(&ok);
            const int w = ok ? width : 0;
            const int height = token.attribute("height").toInt(&ok);
            const int h = ok ? height : 0;
            // A tracking pixel shows nothing, so it holds no place either.
            if ((w > 0 && w <= 2) || (h > 0 && h <= 2))
                return;
            out += Marker + QString::number(result.images.size()) + Marker;
            result.images.append(src);
            result.hints.append(QSize(std::max(0, w), std::max(0, h)));
            QString caption = decodeEntities(token.attribute("alt")).simplified();
            if (caption.isEmpty())
                caption = decodeEntities(token.attribute("title")).simplified();
            result.captions.append(caption);
            return;
        }

        QString tag = name;
        if (name == "h1")
            tag = "h2";
        else if (blockElements().contains(name))
            tag = "div";
        else if (name == "figcaption")
            tag = "p";
        else if (!keptElements().contains(name)) {
            // Unknown or inline-only: keep the text, and a place to land,
            // drop the tag.
            if (open)
                out += anchorFor(token);
            return;
        }

        if (!open) {
            if (!voidElements().contains(tag))
                out += "</" + tag + ">";
            return;
        }

        QString attributes;
        if (tag == "a") {
            const QString href = token.attribute("href");
            const QUrl url = resolve(href, base);
            // A link within the article, kept for now as #id, marked when
            // it says it is a footnote's.
            if (const QString fragment = url.fragment(QUrl::FullyDecoded);
                !fragment.isEmpty() && (href.trimmed().startsWith('#') || (page.isValid() && url.adjusted(QUrl::RemoveFragment) == page))) {
                const QString hints = (token.attribute("class") + ' ' + token.attribute("rel") + ' ' + token.attribute("role")).toLower();
                attributes += QStringLiteral(" href=\"#%1\"").arg(escapeAttribute(fragment));
                if (hints.contains("footnote") || hints.contains("noteref") || hints.contains("fnref"))
                    attributes += QStringLiteral(" class=\"fnref\"");
            }
            else if (isWebUrl(url) || (url.scheme() == "mailto" && !url.path().isEmpty()))
                attributes += QStringLiteral(" href=\"%1\"").arg(escapeAttribute(url.toString(QUrl::FullyEncoded)));
        } else if (tag == "td" || tag == "th") {
            for (const QString &key : {QStringLiteral("colspan"), QStringLiteral("rowspan")}) {
                bool ok = false;
                const int value = token.attribute(key).toInt(&ok);
                if (ok && value > 1 && value < 100)
                    attributes += QStringLiteral(" %1=\"%2\"").arg(key).arg(value);
            }
        } else if (tag == "ol") {
            bool ok = false;
            const int start = token.attribute("start").toInt(&ok);
            if (ok)
                attributes += QStringLiteral(" start=\"%1\"").arg(start);
        } else if (name == "figcaption") {
            attributes += QStringLiteral(" class=\"caption\"");
        }
        out += "<" + tag + attributes + ">";
        if (!voidElements().contains(tag) && tag != "a")
            out += anchorFor(token);
    });

    // A footnote's number, a link within the page set as a superscript (or
    // around one) or marked as a footnote's, opens its note as note:N. One
    // back from a note (↩) has nowhere to go in a popover, so it goes. Any
    // other link within the page, such as a table of contents, goes to that
    // place in the article, or in the original when it isn't there.
    static const QRegularExpression inPage(QStringLiteral("<a href=\"#([^\"]*)\"( class=\"fnref\")?>(.*?)</a>"),
                                           QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression arrows(QStringLiteral("^[\\s\\x{21A9}\\x{21B5}\\x{2934}\\x{FE0E}\\x{FE0F}]*$"),
                                           QRegularExpression::UseUnicodePropertiesOption);
    static const QRegularExpression strayArrows(QStringLiteral("[\\x{21A9}\\x{21B5}\\x{2934}][\\x{FE0E}\\x{FE0F}]?"));
    static const QRegularExpression tags(QStringLiteral("<[^>]*>"));
    QHash<QString, QString> keys; // the note each id became, once
    QSet<int> used; // the anchors a link goes to
    QString linked;
    qsizetype last = 0;
    for (auto it = inPage.globalMatch(out); it.hasNext();) {
        const QRegularExpressionMatch match = it.next();
        const QString inner = match.captured(3);
        linked += QStringView(out).mid(last, match.capturedStart() - last);
        last = match.capturedEnd();
        const QString id = decodeEntities(match.captured(1));
        const bool back = arrows.match(decodeEntities(QString(inner).remove(tags))).hasMatch();
        if (back)
            continue;
        static const QRegularExpression supBefore(QStringLiteral("<sup>(<a name=\"s:\\d+\"></a>)?$"));
        const bool superscript = inner.contains(QLatin1String("<sup>")) || supBefore.matchView(QStringView(linked).right(40)).hasMatch();
        const QString note = targets.value(id).remove(strayArrows).simplified();
        if (!note.isEmpty() && (superscript || !match.captured(2).isEmpty())) {
            QString key = keys.value(id);
            if (key.isEmpty()) {
                key = QString::number(result.notes.size());
                keys.insert(id, key);
                result.notes.insert(key, note);
            }
            linked += QStringLiteral("<a class=\"note\" href=\"note:%1\">%2</a>").arg(key, inner);
        } else if (anchors.contains(id)) {
            used.insert(anchors.value(id));
            linked += QStringLiteral("<a href=\"section:%1\">%2</a>").arg(anchors.value(id)).arg(inner);
        } else if (isWebUrl(page)) {
            QUrl there = page;
            there.setFragment(id);
            linked += QStringLiteral("<a href=\"%1\">%2</a>").arg(escapeAttribute(there.toString(QUrl::FullyEncoded)), inner);
        } else {
            linked += inner;
        }
    }
    if (last > 0) {
        linked += QStringView(out).mid(last);
        out = linked;
    }
    // Only the places a link goes to keep their anchors.
    if (!anchors.isEmpty()) {
        static const QRegularExpression anchor(QStringLiteral("<a name=\"s:(\\d+)\"></a>"));
        QString kept;
        qsizetype from = 0;
        for (auto it = anchor.globalMatch(out); it.hasNext();) {
            const QRegularExpressionMatch match = it.next();
            kept += QStringView(out).mid(from, match.capturedStart() - from);
            if (used.contains(match.captured(1).toInt()))
                kept += match.captured(0);
            from = match.capturedEnd();
        }
        out = kept + QStringView(out).mid(from);
    }

    // A code block as one block of lines, so the reader can draw one ground
    // under it: its line breaks as <br>, less the first and last.
    static const QRegularExpression pre(QStringLiteral("<pre>(.*?)</pre>"), QRegularExpression::DotMatchesEverythingOption);
    // Its tags, such as <code>, may come before the first line or after the last.
    static const QRegularExpression firstBreak(QStringLiteral("^((?:<[^>]*>)*)\\n"));
    static const QRegularExpression lastBreaks(QStringLiteral("\\n+((?:<[^>]*>)*)$"));
    QString joined;
    last = 0;
    for (auto it = pre.globalMatch(out); it.hasNext();) {
        const QRegularExpressionMatch match = it.next();
        QString code = match.captured(1);
        code.replace(firstBreak, QStringLiteral("\\1"));
        code.replace(lastBreaks, QStringLiteral("\\1"));
        joined += QStringView(out).mid(last, match.capturedStart() - last);
        joined += "<pre>" + code.replace('\n', QStringLiteral("<br>")) + "</pre>";
        last = match.capturedEnd();
    }
    if (last > 0) {
        joined += QStringView(out).mid(last);
        out = joined;
    }
    return result;
}

QString ArticleHtml::markdown(const QString &html, const QUrl &base) {
    QTextDocument document;
    document.setHtml(render(sanitize(html, base), 0, [](int) { return Picture{{}, {}, true}; }));
    QString text = document.toMarkdown(QTextDocument::MarkdownDialectGitHub).trimmed();
    // Paper's own links within the article mean nothing outside it: a
    // footnote stays its mark in brackets, a link to a section its words.
    // The words may hold escaped brackets: a footnote "[1]" is \[1\].
    static const QRegularExpression note(QStringLiteral("\\[((?:\\\\.|[^\\]\\\\])*)\\]\\(note:\\d+\\)"));
    static const QRegularExpression section(QStringLiteral("\\[((?:\\\\.|[^\\]\\\\])*)\\]\\(section:\\d+\\)"));
    text.replace(section, QStringLiteral("\\1"));
    QString out;
    qsizetype at = 0;
    for (auto it = note.globalMatch(text); it.hasNext();) {
        const QRegularExpressionMatch match = it.next();
        const QString mark = match.captured(1);
        out += QStringView(text).mid(at, match.capturedStart() - at);
        out += mark.startsWith(QStringLiteral("\\[")) ? mark : '[' + mark + ']';
        at = match.capturedEnd();
    }
    return out + QStringView(text).mid(at);
}

QString ArticleHtml::render(const Sanitized &article, int maxWidth, const std::function<Picture(int)> &picture) {
    QString out;
    out.reserve(article.html.size() + article.images.size() * 80);
    const QString &html = article.html;
    qsizetype i = 0;
    while (i < html.size()) {
        const qsizetype start = html.indexOf(Marker, i);
        if (start < 0) {
            out += QStringView(html).mid(i);
            break;
        }
        const qsizetype end = html.indexOf(Marker, start + 1);
        out += QStringView(html).mid(i, start - i);
        // A marker without its pair isn't a picture: what follows is text.
        if (end < 0) {
            out += QStringView(html).mid(start + 1);
            break;
        }
        const int index = QStringView(html).mid(start + 1, end - start - 1).toInt();
        i = end + 1;
        if (index < 0 || index >= article.images.size())
            continue;
        const Picture shown = picture(index);
        if (shown.failed) {
            const QString caption = article.captions.value(index);
            // What a figure's own caption says after it needn't be said twice.
            const QString after = QStringView(html).mid(i, 160 + caption.size() * 2).toString();
            if (!caption.isEmpty() && !after.contains(caption.toHtmlEscaped(), Qt::CaseInsensitive)
                && !after.contains(caption, Qt::CaseInsensitive))
                out += QStringLiteral("<span class=\"caption\">%1</span>").arg(escapeAttribute(caption));
            continue;
        }
        if (shown.source.isEmpty() || shown.size.isEmpty())
            continue;
        const QSize size = fit(shown.size, maxWidth);
        out += QStringLiteral("<img src=\"%1\" width=\"%2\" height=\"%3\">")
                   .arg(escapeAttribute(shown.source))
                   .arg(size.width())
                   .arg(size.height());
    }
    return out;
}

// Sanitized HTML writes every link as <a href="…"> and nests none, so a
// pattern reads it whole.
QList<ArticleHtml::Link> ArticleHtml::links(const QString &html) {
    static const QRegularExpression anchor(QStringLiteral("<a href=\"([^\"]*)\">(.*?)</a>"),
                                           QRegularExpression::DotMatchesEverythingOption);
    // Tags, and the markers an image leaves, say nothing.
    static const QRegularExpression tags(QStringLiteral("<[^>]*>|\\x{1}[0-9]*\\x{1}"));
    QList<Link> found;
    QSet<QUrl> seen;
    for (auto it = anchor.globalMatch(html); it.hasNext();) {
        const QRegularExpressionMatch match = it.next();
        const QUrl url(decodeEntities(match.captured(1)), QUrl::StrictMode);
        // A footnote's number, or a place in the article, goes nowhere outside it.
        if (!url.isValid() || url.scheme() == "note" || url.scheme() == "section" || seen.contains(url))
            continue;
        seen.insert(url);
        QString text = decodeEntities(QString(match.captured(2)).remove(tags)).simplified();
        if (text.isEmpty())
            text = url.scheme() == "mailto" ? url.path() : url.host();
        found.append({text, url});
    }
    return found;
}

QSize ArticleHtml::fit(const QSize &size, int maxWidth) {
    // Never wider than the column; small images keep their own size.
    const int width = std::min(size.width(), std::max(1, maxWidth));
    return QSize(width, std::max(1, int(qint64(size.height()) * width / std::max(1, size.width()))));
}

QString ArticleHtml::excerpt(const QString &html, int length) {
    static const QSet<QString> breaks{"p", "br", "li", "div", "h1", "h2", "h3", "h4", "h5", "h6", "blockquote",
                                      "tr", "td", "th", "dt", "dd", "pre", "section", "article", "figure"};
    QString text;
    QString skipping;
    int skipDepth = 0;
    tokenize(html, [&](const Token &token) {
        if (skipDepth > 0) {
            if (token.name == skipping)
                skipDepth += token.type == Token::Open && !token.selfClosing ? 1 : token.type == Token::Close ? -1 : 0;
            return;
        }
        if (token.type == Token::Text) {
            text += token.text;
        } else if (token.type == Token::Open
                   && (droppedElements().contains(token.name) || token.name == "figcaption"
                       // A footnote's number, a link within the page, reads as noise.
                       || (token.name == "a" && (token.attribute("href").trimmed().startsWith('#')
                                                 || token.attribute("href").startsWith(QLatin1String("note:")))))
                   && !voidElements().contains(token.name) && !token.selfClosing) {
            skipping = token.name;
            skipDepth = 1;
        } else if (breaks.contains(token.name)) {
            text += ' ';
        }
    });
    text = decodeEntities(text).simplified();
    if (text.size() <= length)
        return text;
    qsizetype cut = text.lastIndexOf(' ', length);
    if (cut < length / 2)
        cut = length;
    return text.left(cut).trimmed() + QChar(0x2026);
}

QUrl ArticleHtml::touchIcon(const QString &html, const QUrl &base) {
    QUrl best;
    int bestSize = 0;
    tokenize(html, [&](const Token &token) {
        if (token.type != Token::Open || token.name != "link")
            return;
        const QStringList rel = token.attribute("rel").toLower().split(' ', Qt::SkipEmptyParts);
        const bool touch = rel.contains("apple-touch-icon") || rel.contains("apple-touch-icon-precomposed");
        if (!touch && !rel.contains("icon"))
            return;
        // An empty address would be the page itself.
        if (token.attribute("href").trimmed().isEmpty())
            return;
        // A touch icon without sizes is Apple's 180 px; with them, as given.
        const QStringList sizes = token.attribute("sizes").toLower().split(' ', Qt::SkipEmptyParts);
        int size = touch && sizes.isEmpty() ? 180 : 0;
        for (const QString &entry : sizes)
            size = std::max(size, entry.section('x', 0, 0).toInt());
        const QUrl url = resolve(token.attribute("href"), base);
        if (size >= 64 && size > bestSize && isWebUrl(url)) {
            best = url;
            bestSize = size;
        }
    });
    return best;
}

QString ArticleHtml::matchExcerpt(const QString &html, const QString &search, int length) {
    // Miniflux's own search matches word forms too ("reading" for "read");
    // only words and quoted phrases found as written are shown, whole, so a
    // match is never invented. Its operators aren't words to find.
    QList<QRegularExpression> terms;
    static const QRegularExpression parts(QStringLiteral("\"([^\"]+)\"|(\\S+)"));
    for (auto it = parts.globalMatch(search); it.hasNext();) {
        const QRegularExpressionMatch part = it.next();
        QString term = part.captured(1).simplified();
        if (term.isEmpty()) {
            term = part.captured(2);
            if (term.startsWith('-') || term.compare("or", Qt::CaseInsensitive) == 0
                || term.compare("and", Qt::CaseInsensitive) == 0 || term.compare("not", Qt::CaseInsensitive) == 0)
                continue;
            term.remove(QRegularExpression(QStringLiteral("^[\"'(]+|[\"')]+$")));
        }
        if (term.size() < 2)
            continue;
        QString pattern = QRegularExpression::escape(term);
        pattern.replace(QLatin1String("\\ "), QLatin1String("\\s+"));
        terms.append(QRegularExpression(QStringLiteral("(?<![\\w])") + pattern + QStringLiteral("(?![\\w])"),
                                        QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption));
    }
    if (terms.isEmpty())
        return {};
    const QString text = excerpt(html, std::numeric_limits<int>::max());
    // The earliest place any of them is.
    qsizetype first = -1;
    for (const QRegularExpression &term : std::as_const(terms))
        if (const QRegularExpressionMatch hit = term.match(text); hit.hasMatch() && (first < 0 || hit.capturedStart() < first))
            first = hit.capturedStart();
    if (first < 0)
        return {};
    // A little before it, so it lands on the first of two lines: from its
    // sentence's start when that is close, else from a word before it.
    constexpr qsizetype Lead = 36;
    qsizetype start = 0;
    if (first > Lead) {
        start = first - Lead;
        static const QRegularExpression sentenceEnd(QStringLiteral("[.!?]\\s"));
        const qsizetype sentence = text.lastIndexOf(sentenceEnd, first);
        if (sentence >= start)
            start = sentence + 2;
        else if (const qsizetype space = text.indexOf(' ', start); space >= 0 && space < first)
            start = space + 1;
        else
            start = first;
    }
    qsizetype end = std::min(text.size(), start + length);
    if (end < text.size()) {
        const qsizetype space = text.lastIndexOf(' ', end);
        if (space > first)
            end = space;
    }
    // Every place a term is inside that passage, in order.
    const QString passage = text.mid(start, end - start);
    QList<QPair<qsizetype, qsizetype>> hits;
    for (const QRegularExpression &term : std::as_const(terms))
        for (auto it = term.globalMatch(passage); it.hasNext();) {
            const QRegularExpressionMatch hit = it.next();
            hits.append({hit.capturedStart(), hit.capturedEnd()});
        }
    std::sort(hits.begin(), hits.end());
    QString out = start > 0 ? QString(QChar(0x2026)) : QString();
    qsizetype at = 0;
    for (const auto &[from, to] : std::as_const(hits)) {
        if (from < at)
            continue;
        out += passage.mid(at, from - at).toHtmlEscaped() + "<b>" + passage.mid(from, to - from).toHtmlEscaped() + "</b>";
        at = to;
    }
    out += passage.mid(at).toHtmlEscaped();
    if (end < text.size())
        out += QChar(0x2026);
    return out;
}

QString ArticleHtml::firstImage(const QString &html, const QUrl &base) {
    QString found;
    // Pictures inside what the reader drops (a noscript, a player) are
    // never shown, so they never stand for the article either.
    QString skipping;
    int skipDepth = 0;
    tokenize(html, [&](const Token &token) {
        if (!found.isEmpty())
            return;
        if (skipDepth > 0) {
            if (token.name == skipping)
                skipDepth += token.type == Token::Open && !token.selfClosing ? 1 : token.type == Token::Close ? -1 : 0;
            return;
        }
        if (token.type == Token::Open && droppedElements().contains(token.name) && !voidElements().contains(token.name)
            && !token.selfClosing) {
            skipping = token.name;
            skipDepth = 1;
            return;
        }
        if (token.type != Token::Open || token.name != "img")
            return;
        bool ok = false;
        const int width = token.attribute("width").toInt(&ok);
        if (ok && width <= 2)
            return;
        const int height = token.attribute("height").toInt(&ok);
        if (ok && height <= 2)
            return;
        const QUrl url = imageSource(token, base);
        if (url.isValid())
            found = url.toString(QUrl::FullyEncoded);
    });
    return found;
}

QString ArticleHtml::dropRepeatedHeader(const QString &html, const QString &title, const QDateTime &published) {
    static const QRegularExpression tags("<[^>]*>");
    static const QRegularExpression heading(R"(^\s*<(h[1-6])>(.*?)</\1>)", QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression paragraph(R"(^\s*<p>(.*?)</p>)", QRegularExpression::DotMatchesEverythingOption);
    const auto plain = [](const QString &text) {
        QString out = decodeEntities(QString(text).remove(tags)).simplified().toCaseFolded();
        while (!out.isEmpty() && out.back().isPunct())
            out.chop(1);
        return out;
    };
    const QRegularExpressionMatch head = heading.match(html);
    if (!head.hasMatch() || title.isEmpty() || plain(head.captured(2)) != plain(title))
        return html;
    QString rest = html.mid(head.capturedEnd());
    const QRegularExpressionMatch date = paragraph.match(rest);
    if (date.hasMatch() && published.isValid()) {
        const QString text = decodeEntities(date.captured(1).remove(tags)).simplified();
        QDateTime when = QDateTime::fromString(text, Qt::RFC2822Date);
        if (!when.isValid())
            when = QDateTime::fromString(text, Qt::ISODate);
        if (when.isValid() && std::abs(when.secsTo(published)) < 60)
            rest = rest.mid(date.capturedEnd());
    }
    return rest;
}
