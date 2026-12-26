// libsecret pulls in GLib, whose headers use "signals" as a name; Qt defines
// it as a macro, so GLib comes first with the macro out of the way.
#pragma push_macro("signals")
#undef signals
#include <libsecret/secret.h>
#pragma pop_macro("signals")

#include "secretstore.h"

namespace {
const SecretSchema *schema() {
    static const SecretSchema s = {
        "org.omarchy.calmag", SECRET_SCHEMA_NONE,
        {{"application", SECRET_SCHEMA_ATTRIBUTE_STRING},
         {"key", SECRET_SCHEMA_ATTRIBUTE_STRING},
         {nullptr, SECRET_SCHEMA_ATTRIBUTE_STRING}},
        0, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};
    return &s;
}
}

QString KeyringStore::read(const QString &key) {
    GError *error = nullptr;
    const QByteArray k = key.toUtf8();
    gchar *value = secret_password_lookup_sync(schema(), nullptr, &error,
                                               "application", "calmag", "key", k.constData(), nullptr);
    if (error)
        g_error_free(error);
    if (!value)
        return {};
    const QString result = QString::fromUtf8(value);
    secret_password_free(value);
    return result;
}

bool KeyringStore::write(const QString &key, const QString &value) {
    GError *error = nullptr;
    const QByteArray k = key.toUtf8(), v = value.toUtf8();
    const QByteArray label = "Grow Tool: " + k;
    const gboolean ok = secret_password_store_sync(schema(), SECRET_COLLECTION_DEFAULT, label.constData(),
                                                   v.constData(), nullptr, &error,
                                                   "application", "calmag", "key", k.constData(), nullptr);
    if (error)
        g_error_free(error);
    return ok;
}

bool KeyringStore::remove(const QString &key) {
    GError *error = nullptr;
    const QByteArray k = key.toUtf8();
    secret_password_clear_sync(schema(), nullptr, &error, "application", "calmag", "key", k.constData(), nullptr);
    const bool ok = !error;
    if (error)
        g_error_free(error);
    return ok;
}
