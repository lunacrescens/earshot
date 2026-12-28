#pragma once

#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrl>

#include <functional>

/// Just enough HTTP to stand in for the Worker.
class FakeServer : public QTcpServer {
public:
    struct Request {
        QByteArray line;
        QByteArray body;
        QByteArray head;
        QJsonObject json() const { return QJsonDocument::fromJson(body).object(); }
    };
    QList<Request> requests;
    QByteArray status = "200 OK";
    QByteArray reply = R"({"ok":true})";
    /// Answers with a status and JSON. Without one, every reply is the same.
    std::function<std::pair<int, QByteArray>(const Request &)> answer;

    FakeServer()
    {
        listen(QHostAddress::LocalHost);
        connect(this, &QTcpServer::newConnection, this, [this] {
            QTcpSocket *socket = nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, this, [this, socket] {
                QByteArray data = socket->property("data").toByteArray() + socket->readAll();
                socket->setProperty("data", data);
                const auto end = data.indexOf("\r\n\r\n");
                if (end < 0) return;
                const QByteArray head = data.left(end);
                qsizetype length = 0;
                for (const QByteArray &line : head.split('\n'))
                    if (line.toLower().startsWith("content-length:")) length = line.mid(15).trimmed().toInt();
                if (data.size() < end + 4 + length) return;
                requests.append({head.left(head.indexOf(" HTTP")), data.mid(end + 4), head});
                QByteArray line = status, body = reply;
                if (answer) {
                    const auto [code, json] = answer(requests.last());
                    line = QByteArray::number(code) + " Answer";
                    body = json;
                }
                socket->write("HTTP/1.1 " + line + "\r\nConnection: close\r\nContent-Length: "
                              + QByteArray::number(body.size()) + "\r\n\r\n" + body);
                socket->disconnectFromHost();
            });
        });
    }
    QUrl url() const { return QUrl(QString("http://127.0.0.1:%1").arg(serverPort())); }
};
