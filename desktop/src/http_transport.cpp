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

QtHttpTransport::~QtHttpTransport() = default;

void QtHttpTransport::request(Kind, const QByteArray &, const QByteArray &, Completion) {}
void QtHttpTransport::cancel() {}

TransportResult QtHttpTransport::post(const QString &path, const QByteArray &body) {
    // Owner setup is a public POST: its guard wants X-Subathon-CSRF `1`, and no Origin is
    // sent (owner-setup l.47-49). Login and negotiation keep both absent (login l.68).
    if (path == u"/api/v1/owner-setup")
        return send("POST", path, {{"X-Subathon-CSRF", "1"}}, body);
    return send("POST", path, {}, body);
}

TransportResult QtHttpTransport::send(const QByteArray &method, const QString &path,
                                      const QList<std::pair<QByteArray, QByteArray>> &headers,
                                      const QByteArray &body) {
    if (active_ || !acceptsOrigin(origin_) || timeout_.count() <= 0 ||
        !path.startsWith(u"/api/v1/") || path.contains(u'?') || path.contains(u'#'))
        return TransportFailure{};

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

    QEventLoop loop;
    QTimer deadline;
    deadline.setSingleShot(true);
    QPointer<QNetworkReply> reply = method == "POST"
                                        ? network_->post(request, body)
                                        : network_->sendCustomRequest(request, method, body);
    active_ = reply;
    // Leave room for the first excess byte even when Content-Length is absent.
    reply->setReadBufferSize(kReplyLimit + 1);
    bool oversized = false;
    QObject::connect(reply, &QNetworkReply::readyRead, &loop, [&] {
        if (reply->bytesAvailable() > kReplyLimit) {
            oversized = true;
            reply->abort();
        }
    });
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QObject::connect(reply, &QObject::destroyed, &loop, &QEventLoop::quit);
    // setTransferTimeout covers inactivity. Bound the whole request as well.
    QObject::connect(&deadline, &QTimer::timeout, reply, &QNetworkReply::abort);
    deadline.start(timeout_);
    if (!reply->isFinished())
        loop.exec(QEventLoop::ExcludeUserInputEvents);
    if (!reply)
        return TransportFailure{};

    const std::unique_ptr<QNetworkReply> finished(reply.data());
    if (oversized || finished->bytesAvailable() > kReplyLimit)
        return HttpReply{}; // unrecognized response, not a lost connection
    const int status = finished->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (!finished->isFinished() || !completeReply(status, finished->error()))
        return TransportFailure{};
    return HttpReply{status, finished->rawHeaderPairs(), finished->readAll()};
}

} // namespace subathon::desktop
