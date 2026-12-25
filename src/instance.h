#pragma once

#include <QObject>
#include <QVariantMap>

class QLocalServer;

// One Paper per desktop session. The first one listens on a socket in
// XDG_RUNTIME_DIR; a second launch hands it its request (subscribe to a
// link, show Starred, or only come forward) and leaves.
class Instance : public QObject {
    Q_OBJECT
public:
    // An empty path picks the session's own socket.
    explicit Instance(const QString &path = {}, QObject *parent = nullptr);

    // True once a running Paper took the request.
    bool forward(const QVariantMap &request) const;
    // Listens for later launches; false when no socket could be made.
    bool listen();

    // A feed: link (feed://host/rss, feed:https://host/rss) as the address
    // it stands for; anything else as it came.
    static QString feedAddress(const QString &link);

signals:
    void requested(const QVariantMap &request);

private:
    QString m_path;
    QLocalServer *m_server = nullptr;
};
