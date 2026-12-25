#pragma once

#include <QString>

// The desktop's keyring, through the freedesktop Secret Service (GNOME
// Keyring, KeePassXC, KWallet's bridge), when one is running and unlocked.
// Paper never starts one or asks to unlock it: without it, secrets stay in
// the config file, readable by the user alone.
//
// Each secret is named by a key (such as "api_key") and the account it
// belongs to. The calls are local D-Bus calls, quick and synchronous.
class Keyring {
public:
    // A running Secret Service whose default collection is unlocked.
    static bool available();
    // The secret, or a null string when there is none or no keyring.
    static QString read(const QString &account, const QString &key);
    // False when there's no keyring, or it wouldn't take the secret.
    static bool write(const QString &account, const QString &key, const QString &secret);
    static void remove(const QString &account, const QString &key);
};
