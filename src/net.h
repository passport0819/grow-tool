#pragma once

#include <QMetaEnum>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>

// What every request of the app keeps to.
namespace Net {

// Ends an answer that grows beyond `most` bytes or takes longer than `msec` in
// all; Qt's own transfer timeout only counts silence.
inline void limit(QNetworkReply *reply, qint64 most, int msec) {
    // The answers are read at the end, so what has come is all still there.
    QObject::connect(reply, &QNetworkReply::readyRead, reply, [reply, most] {
        if (reply->bytesAvailable() > most && reply->isRunning())
            reply->abort();
    });
    QTimer::singleShot(msec, reply, [reply] {
        if (reply->isRunning())
            reply->abort();
    });
}

// Why a request failed, in a word. Qt's own text would carry the whole
// address, and with it the access token or the controller's id.
inline QString reason(const QNetworkReply *reply) {
    const int http = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (http >= 300 || (http != 200 && reply->error() == QNetworkReply::NoError))
        return QStringLiteral("HTTP %1").arg(http);
    return QString::fromLatin1(QMetaEnum::fromType<QNetworkReply::NetworkError>().valueToKey(reply->error()));
}

}
