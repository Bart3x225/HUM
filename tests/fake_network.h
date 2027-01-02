#pragma once

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QUrlQuery>

// The music services are played by this object: no test leaves the computer.
class FakeReply : public QNetworkReply {
public:
    QByteArray verb, sent, payload;
    FakeReply(const QNetworkRequest &request, const QByteArray &method, QIODevice *body, QObject *parent)
        : QNetworkReply(parent), verb(method), sent(body ? body->readAll() : QByteArray())
    {
        setRequest(request);
        setUrl(request.url());
        open(QIODevice::ReadOnly);
    }
    void abort() override { }
    qint64 bytesAvailable() const override { return payload.size() + QNetworkReply::bytesAvailable(); }
    qint64 readData(char *data, qint64 max) override
    {
        const auto size = qMin(max, qint64(payload.size()));
        if (!size)
            return -1;
        memcpy(data, payload.constData(), size);
        payload.remove(0, size);
        return size;
    }
    void complete(const QJsonObject &body, int status = 200, const QByteArray &retryAfter = {})
    {
        // Some answers are a bare list, which a test writes as {"array": [...]}.
        payload = (body.contains("array") ? QJsonDocument(body.value("array").toArray()) : QJsonDocument(body)).toJson();
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, status);
        if (!retryAfter.isEmpty())
            setRawHeader("Retry-After", retryAfter);
        if (status >= 400)
            setError(UnknownContentError, "Refused");
        setFinished(true);
        emit finished();
    }
    void drop()
    {
        setError(TimeoutError, "Gone");
        setFinished(true);
        emit finished();
    }
    QJsonObject json() const { return QJsonDocument::fromJson(sent).object(); }
    QString field(const QString &name) const { return QUrlQuery(QString::fromLatin1(sent)).queryItemValue(name, QUrl::FullyDecoded); }
};

class FakeNetwork : public QNetworkAccessManager {
public:
    QList<FakeReply *> all;
    QNetworkReply *createRequest(Operation op, const QNetworkRequest &request, QIODevice *body) override
    {
        const QByteArray verb = op == GetOperation ? "GET" : op == PostOperation ? "POST"
            : request.attribute(QNetworkRequest::CustomVerbAttribute).toByteArray();
        if (request.url().scheme() != "https"
            || !QStringList {"api.spotify.com", "accounts.spotify.com", "openapi.tidal.com", "auth.tidal.com"}.contains(request.url().host()))
            qFatal("Unexpected address");
        return all.emplace_back(new FakeReply(request, verb, body, this));
    }
    FakeReply *take() { return all.isEmpty() ? nullptr : all.takeFirst(); }
};
