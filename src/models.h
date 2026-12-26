#pragma once

#include <algorithm>

#include <QAbstractListModel>

#include "miniflux.h"

// One row of the sources pane: a smart list, a category, or a feed.
struct Source {
    enum Kind { Unread, Starred, Today, Category, Feed };
    Kind kind = Unread;
    qint64 id = 0;
    qint64 categoryId = 0;
    QString title;
    int unread = 0;
    QString icon;
    // Miniflux fetches each article's full text from its site.
    bool fullText = false;
    // Why Miniflux last couldn't fetch the feed, or empty; and paused.
    QString error = {};
    bool disabled = false;
    // Kept out of Unread and Today, and their counts (Miniflux's hide_globally).
    bool hidden = false;
};

class SourceModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)
    // How many feeds there are, none when the account is new.
    Q_PROPERTY(int feeds READ feedCount NOTIFY countChanged)

public:
    enum Role { KindRole = Qt::UserRole + 1, IdRole, TitleRole, UnreadRole, IsFeedRole, IsCategoryRole, IconRole, CategoryRole, FullTextRole, ErrorRole, DisabledRole, HiddenRole };

    using QAbstractListModel::QAbstractListModel;

    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : m_rows.size(); }
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    const QList<Source> &rows() const { return m_rows; }
    const Source &at(int row) const { return m_rows.at(row); }
    int feedCount() const {
        return int(std::count_if(m_rows.begin(), m_rows.end(), [](const Source &row) { return row.kind == Source::Feed; }));
    }
    // The same source in the new rows, so a reload keeps the selection.
    int find(Source::Kind kind, qint64 id) const;
    void setRows(const QList<Source> &rows);
    // Only the counts changed: rows stay, and so does the view's position.
    void setCounts(const QList<Source> &rows);
    void setIcon(qint64 feedId, const QString &icon);
    // The category of a row, or 0 for a smart list or no row.
    // A row's source, for QML: kind, sourceId, title, categoryId, fullText.
    Q_INVOKABLE QVariantMap rowAt(int row) const {
        if (row < 0 || row >= m_rows.size())
            return {};
        const Source &s = m_rows.at(row);
        return {{"kind", s.kind}, {"sourceId", s.id}, {"title", s.title}, {"categoryId", s.categoryId}, {"fullText", s.fullText},
                {"error", s.error}, {"disabled", s.disabled}, {"hidden", s.hidden}, {"icon", s.icon}, {"unread", s.unread}};
    }
    Q_INVOKABLE qint64 categoryAt(int row) const {
        return row >= 0 && row < m_rows.size() && m_rows[row].kind >= Source::Category ? m_rows[row].categoryId : 0;
    }

signals:
    void countChanged();

private:
    QList<Source> m_rows;
};

class EntryModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)

public:
    enum Role {
        IdRole = Qt::UserRole + 1,
        TitleRole,
        FeedRole,
        PublishedRole,
        ExcerptRole,
        ThumbnailRole,
        UnreadRole,
        StarredRole,
        FeedIconRole,
        MatchedRole,
    };

    using QAbstractListModel::QAbstractListModel;

    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : m_entries.size(); }
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    const QList<Entry> &entries() const { return m_entries; }
    const Entry &at(int row) const { return m_entries.at(row); }
    int find(qint64 id) const;
    void reset(const QList<Entry> &entries);
    void append(const QList<Entry> &entries);
    // One row at a place, if it isn't listed already.
    void insert(int row, const Entry &entry);
    void setUnread(int row, bool unread);
    void setStarred(int row, bool starred);
    void setContent(int row, const QString &content);
    void setTextMissing(int row, bool missing);
    void setFeedIcon(qint64 feedId, const QString &icon);

signals:
    void countChanged();

private:
    QList<Entry> m_entries;
};
