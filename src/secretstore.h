#pragma once

#include <QHash>
#include <QString>

// Where the cloud login lives. The app never writes a password or access
// token to its own files; the desktop keyring (Secret Service, e.g.
// gnome-keyring) keeps them, locked with the user's login.
class SecretStore {
public:
    virtual ~SecretStore() = default;
    // An empty string when nothing is stored or the keyring is unavailable.
    virtual QString read(const QString &key) = 0;
    virtual bool write(const QString &key, const QString &value) = 0;
    virtual bool remove(const QString &key) = 0;
};

#ifndef Q_OS_ANDROID
// The desktop keyring through the Secret Service (secretstore_linux.cpp). Items carry
// the attributes application=calmag and key=<key>.
class KeyringStore : public SecretStore {
public:
    QString read(const QString &key) override;
    bool write(const QString &key, const QString &value) override;
    bool remove(const QString &key) override;
};
#else
// Android (secretstore_android.cpp, SecretVault.java): each value is
// encrypted with AES-GCM under a key that the Android Keystore holds and
// never hands out; only the encrypted bytes are stored, in the app's private
// files. The app and its look in the background share them.
class VaultStore : public SecretStore {
public:
    QString read(const QString &key) override;
    bool write(const QString &key, const QString &value) override;
    bool remove(const QString &key) override;
};
#endif

// For tests: keeps everything in memory.
class MemoryStore : public SecretStore {
public:
    QString read(const QString &key) override { return m_values.value(key); }
    bool write(const QString &key, const QString &value) override { m_values.insert(key, value); return true; }
    bool remove(const QString &key) override { m_values.remove(key); return true; }
    QHash<QString, QString> m_values;
};
