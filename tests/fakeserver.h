#pragma once

#include <QHash>
#include <QList>
#include <QTcpServer>
#include <QTcpSocket>
#include <functional>

// A tiny HTTP server on 127.0.0.1 for tests: answers each request with what
// the handler returns for its path, and keeps every request it saw.
class FakeServer : public QObject {
public:
    struct Request {
        QByteArray method, path, query, body;
        QHash<QByteArray, QByteArray> headers;   // lower-case names
    };
    // Returned by the handler: close the connection without an answer.
    static inline const QByteArray Drop = "\x01drop";
    // Returns the JSON body to send with status 200.
    std::function<QByteArray(const Request &)> handler;
    QList<Request> requests;
    QByteArray status = "200 OK";   // of every answer

    FakeServer() {
        if (!m_server.listen(QHostAddress::LocalHost, 0))
            qFatal("The test server cannot listen: %s", qPrintable(m_server.errorString()));
        connect(&m_server, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket *socket = m_server.nextPendingConnection())
                serve(socket);
        });
    }

    QString url() const { return QStringLiteral("http://127.0.0.1:%1").arg(m_server.serverPort()); }
    QString host() const { return QStringLiteral("127.0.0.1:%1").arg(m_server.serverPort()); }

private:
    void serve(QTcpSocket *socket) {
        auto *buffer = new QByteArray;
        connect(socket, &QTcpSocket::disconnected, socket, [socket, buffer] { delete buffer; socket->deleteLater(); });
        connect(socket, &QTcpSocket::readyRead, socket, [this, socket, buffer] {
            buffer->append(socket->readAll());
            const int end = buffer->indexOf("\r\n\r\n");
            if (end < 0)
                return;
            Request r;
            const QList<QByteArray> lines = buffer->left(end).split('\n');
            const QList<QByteArray> first = lines.value(0).trimmed().split(' ');
            r.method = first.value(0);
            const QByteArray target = first.value(1);
            const int q = target.indexOf('?');
            r.path = q < 0 ? target : target.left(q);
            r.query = q < 0 ? QByteArray() : target.mid(q + 1);
            for (int i = 1; i < lines.size(); ++i) {
                const int colon = lines[i].indexOf(':');
                if (colon > 0)
                    r.headers.insert(lines[i].left(colon).trimmed().toLower(), lines[i].mid(colon + 1).trimmed());
            }
            const int length = r.headers.value("content-length").toInt();
            if (buffer->size() < end + 4 + length)
                return;
            r.body = buffer->mid(end + 4, length);
            buffer->clear();
            requests << r;
            const QByteArray json = handler ? handler(r) : QByteArray("{}");
            if (json == Drop) {   // a network failure: no answer at all
                socket->abort();
                return;
            }
            socket->write("HTTP/1.1 " + status + "\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: "
                          + QByteArray::number(json.size()) + "\r\n\r\n" + json);
            socket->disconnectFromHost();
        });
    }

    QTcpServer m_server;
};
