#pragma once

#include <QObject>
#include <QVariantMap>

class QLocalServer;
class QLockFile;

// One Paper per desktop session. The first one listens on a socket in
// XDG_RUNTIME_DIR; a second launch hands it its request (subscribe to a
// link, show Starred, or only come forward) and leaves.
class Instance : public QObject {
    Q_OBJECT
public:
    // An empty path picks the session's own socket.
    explicit Instance(const QString &path = {}, QObject *parent = nullptr);
    ~Instance() override;

    enum Role { Primary, Forwarded, Uncertain };
    // Becomes the one Paper, holding a lock in the runtime directory for as
    // long as it runs and listening for later launches; or hands the
    // request to the Paper that holds it. Uncertain: one runs, but didn't
    // confirm it took the request, and this launch must not run as well.
    Role claim(const QVariantMap &request);

    // A feed: link (feed://host/rss, feed:https://host/rss) as the address
    // it stands for; anything else as it came.
    static QString feedAddress(const QString &link);

signals:
    void requested(const QVariantMap &request);

private:
    bool forward(const QVariantMap &request, bool *connected) const;
    bool listen();

    QString m_path;
    QLocalServer *m_server = nullptr;
    QLockFile *m_lock = nullptr;
};
