#include "models.h"
#include <algorithm>

QVariant SourceModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= m_rows.size())
        return {};
    const Source &source = m_rows.at(index.row());
    switch (role) {
    case KindRole: return source.kind;
    case IdRole: return source.id;
    case TitleRole: return source.title;
    case UnreadRole: return source.unread;
    case IsFeedRole: return source.kind == Source::Feed;
    case IsCategoryRole: return source.kind == Source::Category;
    case IconRole: return source.icon;
    case CategoryRole: return source.categoryId;
    case FullTextRole: return source.fullText;
    case ErrorRole: return source.error;
    case DisabledRole: return source.disabled;
    case HiddenRole: return source.hidden;
    }
    return {};
}

QHash<int, QByteArray> SourceModel::roleNames() const {
    return {{KindRole, "kind"},     {IdRole, "sourceId"},     {TitleRole, "title"},
            {UnreadRole, "unread"}, {IsFeedRole, "isFeed"}, {IsCategoryRole, "isCategory"},
            {IconRole, "icon"}, {CategoryRole, "categoryId"}, {FullTextRole, "fullText"},
            {ErrorRole, "error"}, {DisabledRole, "disabled"}, {HiddenRole, "hidden"}};
}

int SourceModel::find(Source::Kind kind, qint64 id) const {
    for (int i = 0; i < m_rows.size(); ++i)
        if (m_rows[i].kind == kind && m_rows[i].id == id)
            return i;
    return -1;
}

void SourceModel::setRows(const QList<Source> &rows) {
    const bool sameShape = rows.size() == m_rows.size()
        && std::equal(rows.begin(), rows.end(), m_rows.begin(), [](const Source &a, const Source &b) {
               return a.kind == b.kind && a.id == b.id && a.title == b.title;
           });
    if (sameShape) {
        setCounts(rows);
        for (int i = 0; i < m_rows.size(); ++i)
            if (m_rows[i].fullText != rows[i].fullText || m_rows[i].error != rows[i].error
                || m_rows[i].disabled != rows[i].disabled || m_rows[i].hidden != rows[i].hidden) {
                m_rows[i].fullText = rows[i].fullText;
                m_rows[i].error = rows[i].error;
                m_rows[i].disabled = rows[i].disabled;
                m_rows[i].hidden = rows[i].hidden;
                emit dataChanged(index(i), index(i), {FullTextRole, ErrorRole, DisabledRole, HiddenRole});
            }
        return;
    }
    const bool countChanges = rows.size() != m_rows.size();
    beginResetModel();
    m_rows = rows;
    endResetModel();
    if (countChanges)
        emit countChanged();
}

void SourceModel::setCounts(const QList<Source> &rows) {
    for (int i = 0; i < m_rows.size(); ++i) {
        for (const Source &updated : rows) {
            if (updated.kind == m_rows[i].kind && updated.id == m_rows[i].id && updated.unread != m_rows[i].unread) {
                m_rows[i].unread = updated.unread;
                emit dataChanged(index(i), index(i), {UnreadRole});
            }
        }
    }
}

void SourceModel::setIcon(qint64 feedId, const QString &icon) {
    for (int i = 0; i < m_rows.size(); ++i) {
        if (m_rows[i].kind == Source::Feed && m_rows[i].id == feedId && m_rows[i].icon != icon) {
            m_rows[i].icon = icon;
            emit dataChanged(index(i), index(i), {IconRole});
        }
    }
}

QVariant EntryModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= m_entries.size())
        return {};
    const Entry &entry = m_entries.at(index.row());
    switch (role) {
    case IdRole: return entry.id;
    case TitleRole: return entry.title;
    case FeedRole: return entry.feedTitle;
    case PublishedRole: return entry.published;
    case ExcerptRole: return entry.excerpt;
    case ThumbnailRole: return entry.thumbnail;
    case UnreadRole: return entry.unread;
    case StarredRole: return entry.starred;
    case FeedIconRole: return entry.feedIcon;
    case MatchedRole: return entry.matched;
    }
    return {};
}

QHash<int, QByteArray> EntryModel::roleNames() const {
    return {{IdRole, "entryId"},       {TitleRole, "title"},         {FeedRole, "feed"},
            {PublishedRole, "published"}, {ExcerptRole, "excerpt"}, {ThumbnailRole, "thumbnail"},
            {UnreadRole, "unread"},    {StarredRole, "starred"},     {FeedIconRole, "feedIcon"}, {MatchedRole, "matched"}};
}

int EntryModel::find(qint64 id) const {
    for (int i = 0; i < m_entries.size(); ++i)
        if (m_entries[i].id == id)
            return i;
    return -1;
}

void EntryModel::reset(const QList<Entry> &entries) {
    const bool countChanges = entries.size() != m_entries.size();
    beginResetModel();
    m_entries = entries;
    endResetModel();
    if (countChanges)
        emit countChanged();
}

void EntryModel::insert(int row, const Entry &entry) {
    if (find(entry.id) >= 0)
        return;
    row = std::clamp<int>(row, 0, m_entries.size());
    beginInsertRows({}, row, row);
    m_entries.insert(row, entry);
    endInsertRows();
    emit countChanged();
}

void EntryModel::append(const QList<Entry> &entries) {
    // A page can overlap the last one when entries arrived in between.
    QList<Entry> fresh;
    for (const Entry &entry : entries)
        if (find(entry.id) < 0)
            fresh.append(entry);
    if (fresh.isEmpty())
        return;
    beginInsertRows({}, m_entries.size(), m_entries.size() + fresh.size() - 1);
    m_entries.append(fresh);
    endInsertRows();
    emit countChanged();
}

void EntryModel::setUnread(int row, bool unread) {
    if (row < 0 || row >= m_entries.size() || m_entries[row].unread == unread)
        return;
    m_entries[row].unread = unread;
    emit dataChanged(index(row), index(row), {UnreadRole});
}

void EntryModel::setStarred(int row, bool starred) {
    if (row < 0 || row >= m_entries.size() || m_entries[row].starred == starred)
        return;
    m_entries[row].starred = starred;
    emit dataChanged(index(row), index(row), {StarredRole});
}

void EntryModel::setFeedIcon(qint64 feedId, const QString &icon) {
    for (int i = 0; i < m_entries.size(); ++i) {
        if (m_entries[i].feedId == feedId && m_entries[i].feedIcon != icon) {
            m_entries[i].feedIcon = icon;
            emit dataChanged(index(i), index(i), {FeedIconRole});
        }
    }
}

void EntryModel::setTextMissing(int row, bool missing) {
    if (row >= 0 && row < m_entries.size())
        m_entries[row].textMissing = missing;
}

void EntryModel::setContent(int row, const QString &content) {
    if (row < 0 || row >= m_entries.size())
        return;
    m_entries[row].content = content;
    m_entries[row].textMissing = false;
}
