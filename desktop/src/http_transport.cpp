// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/http_transport.hpp"

#include <QEventLoop>
#include <QHostAddress>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QTimer>

namespace subathon::desktop {
namespace {

constexpr qint64 kReplyLimit = 64 * 1024;

// Qt reports HTTP errors through error() too. Keep complete HTTP replies for the
// family classifier, but never pass a partial response through as a success.
bool completeReply(int status, QNetworkReply::NetworkError error) {
    if (status == 0)
        return false;
    if (error == QNetworkReply::NoError)
        return true;
    return status >= 400 && ((error >= QNetworkReply::ContentAccessDenied &&
                              error <= QNetworkReply::UnknownContentError) ||
                             (error >= QNetworkReply::InternalServerError &&
                              error <= QNetworkReply::UnknownServerError));
}

TransportResult resultOf(QNetworkReply &reply) {
    const int status = reply.attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (reply.property("oversized").toBool() || reply.bytesAvailable() > kReplyLimit)
        return HttpReply{};
    if (!reply.isFinished() || !completeReply(status, reply.error()))
        return TransportFailure{};
    return HttpReply{status, reply.rawHeaderPairs(), reply.readAll()};
}

} // namespace

bool QtHttpTransport::acceptsOrigin(const QUrl &origin) {
    if (!origin.isValid() || origin.host().isEmpty() || origin.port() == 0 ||
        origin.authority().contains(u'@') || origin.hasQuery() || origin.hasFragment() ||
        (!origin.path().isEmpty() && origin.path() != u"/"))
        return false;
    return origin.scheme() == u"https" ||
           (origin.scheme() == u"http" &&
            (origin.host() == u"localhost" || QHostAddress(origin.host()).isLoopback()));
}

QtHttpTransport::QtHttpTransport(const QUrl &origin, std::chrono::milliseconds timeout)
    : origin_(origin), timeout_(timeout), network_(std::make_unique<QNetworkAccessManager>()) {
    // Plaintext traffic must stay on loopback even with a system proxy or custom DNS.
    if (origin_.scheme() == u"http") {
        network_->setProxy(QNetworkProxy::NoProxy);
        if (origin_.host() == u"localhost")
            origin_.setHost(QStringLiteral("127.0.0.1"));
    }
}

QtHttpTransport::~QtHttpTransport() { cancel(); }

void QtHttpTransport::request(Kind kind, const QByteArray &authorization, const QByteArray &body,
                              Completion completion) {
    QString path;
    switch (kind) {
    case Kind::Read:
        path = QStringLiteral("/api/v1/timer");
        break;
    case Kind::Start:
        path = QStringLiteral("/api/v1/timer/start");
        break;
    case Kind::ManualPause:
        path = QStringLiteral("/api/v1/timer/manual-pause");
        break;
    }
    const bool read = kind == Kind::Read;
    if (timerReply_ || authorization.isEmpty() || (read && !body.isEmpty()))
        return completion(TransportFailure{});
    auto *reply = begin(read ? "GET" : "POST", path, {{"Authorization", authorization}}, body);
    if (!reply)
        return completion(TransportFailure{});
    timerReply_ = reply;
    // Finish outside the reply's own signals. Cancellation can also race a queued delivery.
    auto finish = [this, reply, completion = std::move(completion)] {
        if (timerReply_ != reply)
            return;
        timerReply_.clear();
        reply->deleteLater();
        // A denial still revokes access if its body was truncated or exceeded the limit.
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401 || status == 403)
            return completion(HttpReply{status, {}, {}});
        completion(resultOf(*reply));
    };
    if (reply->isFinished())
        QTimer::singleShot(0, reply, std::move(finish));
    else
        QObject::connect(reply, &QNetworkReply::finished, reply, std::move(finish),
                         Qt::QueuedConnection);
}

void QtHttpTransport::cancel() {
    if (auto *reply = timerReply_.data()) {
        timerReply_.clear();
        QObject::disconnect(reply, &QNetworkReply::finished, reply, nullptr);
        reply->abort();
        reply->deleteLater();
    }
}

TransportResult QtHttpTransport::post(const QString &path, const QByteArray &body) {
    // Owner setup is a public POST: its guard wants X-Subathon-CSRF `1`, and no Origin is
    // sent (owner-setup l.47-49). Login and negotiation keep both absent (login l.68).
    if (path == u"/api/v1/owner-setup")
        return send("POST", path, {{"X-Subathon-CSRF", "1"}}, body);
    return send("POST", path, {}, body);
}

QNetworkReply *QtHttpTransport::begin(const QByteArray &method, const QString &path,
                                      const QList<std::pair<QByteArray, QByteArray>> &headers,
                                      const QByteArray &body) {
    if (!acceptsOrigin(origin_) || timeout_.count() <= 0 ||
        !path.startsWith(u"/api/v1/") || path.contains(u'?') || path.contains(u'#'))
        return nullptr;

    QUrl url = origin_;
    url.setPath(path);
    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
    request.setTransferTimeout(timeout_);
    for (const auto &[name, value] : headers)
        request.setRawHeader(name, value);
    request.setRawHeader("Accept", "application/json");
    request.setRawHeader("Accept-Encoding", "identity");
    if (method == "POST")
        request.setRawHeader("Content-Type", "application/json");

    QNetworkReply *reply;
    if (method == "POST")
        reply = network_->post(request, body);
    else if (method == "GET" && body.isEmpty())
        reply = network_->get(request);
    else
        reply = network_->sendCustomRequest(request, method, body);
    // Leave room for the first excess byte even when Content-Length is absent.
    reply->setReadBufferSize(kReplyLimit + 1);
    QObject::connect(reply, &QNetworkReply::readyRead, reply, [reply] {
        if (reply->bytesAvailable() > kReplyLimit) {
            reply->setProperty("oversized", true);
            reply->abort();
        }
    });
    // setTransferTimeout covers inactivity. Bound the whole request as well.
    auto *deadline = new QTimer(reply);
    deadline->setSingleShot(true);
    QObject::connect(deadline, &QTimer::timeout, reply, &QNetworkReply::abort);
    QObject::connect(reply, &QNetworkReply::finished, deadline, &QTimer::stop);
    deadline->start(timeout_);
    return reply;
}

TransportResult QtHttpTransport::send(const QByteArray &method, const QString &path,
                                      const QList<std::pair<QByteArray, QByteArray>> &headers,
                                      const QByteArray &body) {
    if (active_)
        return TransportFailure{};
    QPointer<QNetworkReply> reply = begin(method, path, headers, body);
    if (!reply)
        return TransportFailure{};
    active_ = reply;
    QEventLoop loop;
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QObject::connect(reply, &QObject::destroyed, &loop, &QEventLoop::quit);
    if (!reply->isFinished())
        loop.exec(QEventLoop::ExcludeUserInputEvents);
    if (!reply)
        return TransportFailure{};

    const std::unique_ptr<QNetworkReply> finished(reply.data());
    return resultOf(*finished);
}

} // namespace subathon::desktop
