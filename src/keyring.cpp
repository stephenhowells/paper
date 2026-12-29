#include "keyring.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusReply>
#include <QDBusVariant>
#include <QMap>

namespace {

const QString Service = QStringLiteral("org.freedesktop.secrets");
const QString ServicePath = QStringLiteral("/org/freedesktop/secrets");
const QString ServiceInterface = QStringLiteral("org.freedesktop.Secret.Service");
// Local calls: a keyring that takes longer than this isn't one to wait on.
constexpr int Timeout = 1000;

// The Secret Service's secret: session, parameters, value, content type.
struct Secret {
    QDBusObjectPath session;
    QByteArray parameters;
    QByteArray value;
    QString contentType;
};

QDBusArgument &operator<<(QDBusArgument &argument, const Secret &secret) {
    argument.beginStructure();
    argument << secret.session << secret.parameters << secret.value << secret.contentType;
    argument.endStructure();
    return argument;
}

const QDBusArgument &operator>>(const QDBusArgument &argument, Secret &secret) {
    argument.beginStructure();
    argument >> secret.session >> secret.parameters >> secret.value >> secret.contentType;
    argument.endStructure();
    return argument;
}

using Attributes = QMap<QString, QString>;
using Secrets = QMap<QDBusObjectPath, Secret>;

} // namespace

Q_DECLARE_METATYPE(Secret)
Q_DECLARE_METATYPE(Secrets)

namespace {

void registerTypes() {
    static const bool done = [] {
        qDBusRegisterMetaType<Secret>();
        qDBusRegisterMetaType<Attributes>();
        qDBusRegisterMetaType<Secrets>();
        return true;
    }();
    Q_UNUSED(done);
}

QDBusMessage call(const QString &path, const QString &interface, const QString &method, const QVariantList &arguments = {}) {
    QDBusMessage message = QDBusMessage::createMethodCall(Service, path, interface, method);
    message.setArguments(arguments);
    // Never a prompt or a window: the keyring is used only as it is.
    message.setInteractiveAuthorizationAllowed(false);
    return QDBusConnection::sessionBus().call(message, QDBus::Block, Timeout);
}

Attributes attributes(const QString &account, const QString &key) {
    return {{QStringLiteral("application"), QStringLiteral("paper-reader")},
            {QStringLiteral("account"), account},
            {QStringLiteral("key"), key}};
}

// The default collection, when it's there and unlocked.
QString collection() {
    if (!QDBusConnection::sessionBus().isConnected())
        return {};
    // Asked about, never started: a keyring that isn't running stays so.
    const QDBusReply<bool> owned = QDBusConnection::sessionBus().interface()->isServiceRegistered(Service);
    if (!owned.isValid() || !owned.value())
        return {};
    const QDBusMessage alias = call(ServicePath, ServiceInterface, QStringLiteral("ReadAlias"), {QStringLiteral("default")});
    if (alias.type() != QDBusMessage::ReplyMessage || alias.arguments().isEmpty())
        return {};
    const QString path = alias.arguments().first().value<QDBusObjectPath>().path();
    if (path.isEmpty() || path == QLatin1String("/"))
        return {};
    const QDBusMessage locked = call(path, QStringLiteral("org.freedesktop.DBus.Properties"), QStringLiteral("Get"),
                                     {QStringLiteral("org.freedesktop.Secret.Collection"), QStringLiteral("Locked")});
    if (locked.type() != QDBusMessage::ReplyMessage || locked.arguments().isEmpty()
        || locked.arguments().first().value<QDBusVariant>().variant().toBool())
        return {};
    return path;
}

// A session that passes secrets as they are, over the local bus.
QDBusObjectPath session() {
    const QDBusMessage reply = call(ServicePath, ServiceInterface, QStringLiteral("OpenSession"),
                                    {QStringLiteral("plain"), QVariant::fromValue(QDBusVariant(QString()))});
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().size() < 2)
        return {};
    return reply.arguments().at(1).value<QDBusObjectPath>();
}

void closeSession(const QDBusObjectPath &path) {
    if (!path.path().isEmpty())
        call(path.path(), QStringLiteral("org.freedesktop.Secret.Session"), QStringLiteral("Close"));
}

// The unlocked matches, and whether the search answered at all and found
// locked ones too, which can't be read or removed.
struct Found {
    bool ok = false;
    QList<QDBusObjectPath> unlocked;
    QList<QDBusObjectPath> locked;
};

Found search(const QString &account, const QString &key) {
    const QDBusMessage reply = call(ServicePath, ServiceInterface, QStringLiteral("SearchItems"),
                                    {QVariant::fromValue(attributes(account, key))});
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().size() < 2)
        return {};
    return {true, qdbus_cast<QList<QDBusObjectPath>>(reply.arguments().at(0)),
            qdbus_cast<QList<QDBusObjectPath>>(reply.arguments().at(1))};
}

QList<QDBusObjectPath> items(const QString &account, const QString &key) {
    return search(account, key).unlocked;
}

} // namespace

QString Keyring::read(const QString &account, const QString &key) {
    registerTypes();
    if (collection().isEmpty())
        return {};
    const QList<QDBusObjectPath> found = items(account, key);
    if (found.isEmpty())
        return {};
    const QDBusObjectPath open = session();
    if (open.path().isEmpty())
        return {};
    const QDBusMessage reply = call(ServicePath, ServiceInterface, QStringLiteral("GetSecrets"),
                                    {QVariant::fromValue(QList<QDBusObjectPath>{found.first()}), QVariant::fromValue(open)});
    closeSession(open);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty())
        return {};
    const Secrets secrets = qdbus_cast<Secrets>(reply.arguments().first());
    if (secrets.isEmpty())
        return {};
    return QString::fromUtf8(secrets.first().value);
}

bool Keyring::write(const QString &account, const QString &key, const QString &secret) {
    registerTypes();
    const QString path = collection();
    if (path.isEmpty())
        return false;
    const QDBusObjectPath open = session();
    if (open.path().isEmpty())
        return false;
    const QVariantMap properties{
        {QStringLiteral("org.freedesktop.Secret.Item.Label"), QStringLiteral("Paper: %1").arg(key)},
        {QStringLiteral("org.freedesktop.Secret.Item.Attributes"), QVariant::fromValue(attributes(account, key))}};
    const Secret value{open, {}, secret.toUtf8(), QStringLiteral("text/plain; charset=utf8")};
    const QDBusMessage reply = call(path, QStringLiteral("org.freedesktop.Secret.Collection"), QStringLiteral("CreateItem"),
                                    {QVariant::fromValue(properties), QVariant::fromValue(value), true});
    closeSession(open);
    // A prompt means the keyring wants the user first: not used.
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().size() < 2
        || reply.arguments().at(1).value<QDBusObjectPath>().path() != QLatin1String("/"))
        return false;
    // Kept only once it reads back as written.
    return read(account, key) == secret;
}

bool Keyring::remove(const QString &account, const QString &key) {
    registerTypes();
    if (collection().isEmpty())
        return false;
    const Found found = search(account, key);
    if (!found.ok || !found.locked.isEmpty())
        return false;
    bool removed = true;
    for (const QDBusObjectPath &item : found.unlocked) {
        const QDBusMessage reply = call(item.path(), QStringLiteral("org.freedesktop.Secret.Item"), QStringLiteral("Delete"));
        // A prompt means the keyring wants the user first: not removed.
        removed &= reply.type() == QDBusMessage::ReplyMessage && !reply.arguments().isEmpty()
                   && reply.arguments().first().value<QDBusObjectPath>().path() == QLatin1String("/");
    }
    const Found after = search(account, key);
    return removed && after.ok && after.unlocked.isEmpty() && after.locked.isEmpty();
}
