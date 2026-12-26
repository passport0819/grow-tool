// VaultStore: the login in the Android Keystore, through SecretVault.java.

#include "secretstore.h"

#include <QCoreApplication>
#include <QJniObject>

namespace {
const char *const Vault = "org/omarchy/calmag/SecretVault";
QJniObject context() { return QNativeInterface::QAndroidApplication::context(); }
}

QString VaultStore::read(const QString &key) {
    return QJniObject::callStaticObjectMethod(Vault, "read", "(Landroid/content/Context;Ljava/lang/String;)Ljava/lang/String;",
                                              context().object(), QJniObject::fromString(key).object<jstring>())
        .toString();
}

bool VaultStore::write(const QString &key, const QString &value) {
    return QJniObject::callStaticMethod<jboolean>(Vault, "write",
                                                  "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;)Z",
                                                  context().object(), QJniObject::fromString(key).object<jstring>(),
                                                  QJniObject::fromString(value).object<jstring>());
}

bool VaultStore::remove(const QString &key) {
    return QJniObject::callStaticMethod<jboolean>(Vault, "remove", "(Landroid/content/Context;Ljava/lang/String;)Z",
                                                  context().object(), QJniObject::fromString(key).object<jstring>());
}
