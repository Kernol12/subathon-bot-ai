// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/http_transport.hpp"
#include "elements_setup_http.hpp"
#include "guided_setup_http.hpp"
#include "milestone_http.hpp"
#include "overlay_links_http.hpp"
#include "provider_http.hpp"
#include "rules_setup_http.hpp"
#include "sign_out_http.hpp"
#include "subathon/desktop/restore_model.hpp"
#include "subathon/desktop/review_model.hpp"
#include "time_setup_http.hpp"
#include "twitch_setup_http.hpp"
#include <QJsonDocument>
#include <QJsonObject>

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

void configureNetwork(QUrl &origin, QNetworkAccessManager &network) {
    // Plaintext traffic must stay on loopback even with a system proxy or custom DNS.
    if (origin.scheme() == u"http") {
        network.setProxy(QNetworkProxy::NoProxy);
        if (origin.host() == u"localhost")
            origin.setHost(QStringLiteral("127.0.0.1"));
    }
}

QNetworkReply *beginRequest(QNetworkAccessManager &network, const QUrl &origin,
                            std::chrono::milliseconds timeout, const QByteArray &method,
                            const QString &path,
                            const QList<std::pair<QByteArray, QByteArray>> &headers,
                            const QByteArray &body) {
    if (!QtHttpTransport::acceptsOrigin(origin) || timeout.count() <= 0 ||
        !path.startsWith(u"/api/v1/") || path.contains(u'?') || path.contains(u'#'))
        return nullptr;

    QUrl url = origin;
    url.setPath(path);
    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
    request.setTransferTimeout(timeout);
    for (const auto &[name, value] : headers)
        request.setRawHeader(name, value);
    request.setRawHeader("Accept", "application/json");
    request.setRawHeader("Accept-Encoding", "identity");
    if (method == "POST")
        request.setRawHeader("Content-Type", "application/json");

    QNetworkReply *reply;
    if (method == "POST")
        reply = network.post(request, body);
    else if (method == "GET" && body.isEmpty())
        reply = network.get(request);
    else
        reply = network.sendCustomRequest(request, method, body);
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
    deadline->start(timeout);
    return reply;
}

void finishProtected(QPointer<QNetworkReply> &pending, QNetworkReply *reply,
                     std::function<void(TransportResult)> completion) {
    if (!reply)
        return completion(TransportFailure{});
    pending = reply;
    // Finish outside the reply's own signals. Cancellation can also race a queued delivery.
    auto finish = [&pending, reply, completion = std::move(completion)] {
        if (pending != reply)
            return;
        pending.clear();
        reply->deleteLater();
        // A denial still revokes access if its body was truncated or exceeded the limit.
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401 || status == 403) {
            // Only this header of a refusal says more: the sign-in is too old for the request.
            auto headers = reply->rawHeaderPairs();
            headers.removeIf([status](const auto &header) {
                return status == 401 ||
                       header.first.compare("X-Subathon-Reauthenticate", Qt::CaseInsensitive) != 0;
            });
            return completion(HttpReply{status, headers, {}});
        }
        completion(resultOf(*reply));
    };
    if (reply->isFinished())
        QTimer::singleShot(0, reply, std::move(finish));
    else
        QObject::connect(reply, &QNetworkReply::finished, reply, std::move(finish),
                         Qt::QueuedConnection);
}

void cancelProtected(QPointer<QNetworkReply> &pending) {
    if (auto *reply = pending.data()) {
        pending.clear();
        QObject::disconnect(reply, &QNetworkReply::finished, reply, nullptr);
        reply->abort();
        reply->deleteLater();
    }
}

class GuidedSetupHttp final : public GuidedSetupTransport {
  public:
    explicit GuidedSetupHttp(const QUrl &origin) : origin_(origin) {
        configureNetwork(origin_, network_);
    }
    ~GuidedSetupHttp() override {
        cancelSetup();
        cancelTrial();
    }
    void readSetup(const QByteArray &authorization, Completion completion) override {
        if (status_ || authorization.isEmpty())
            return completion(TransportFailure{});
        auto *reply = beginRequest(network_, origin_, QtHttpTransport::kRequestTimeout, "GET",
                                   "/api/v1/setup/status", {{"Authorization", authorization}}, {});
        finishProtected(status_, reply, std::move(completion));
    }
    void runTrial(const QByteArray &authorization, const QString &bits,
                  Completion completion) override {
        if (trial_ || authorization.isEmpty())
            return completion(TransportFailure{});
        const auto body = QJsonDocument(QJsonObject{{"bits", bits}}).toJson(QJsonDocument::Compact);
        auto *reply = beginRequest(network_, origin_, QtHttpTransport::kRequestTimeout, "POST",
                                   "/api/v1/setup/trial", {{"Authorization", authorization}}, body);
        finishProtected(trial_, reply, std::move(completion));
    }
    void cancelSetup() override { cancelProtected(status_); }
    void cancelTrial() override { cancelProtected(trial_); }

  private:
    QUrl origin_;
    QPointer<QNetworkReply> status_, trial_;
    QNetworkAccessManager network_;
};

class ProviderHttp final : public ProviderTransport {
  public:
    explicit ProviderHttp(const QUrl &origin) : origin_(origin) {
        configureNetwork(origin_, network_);
    }
    ~ProviderHttp() override { cancelProviders(); }

    void readProviders(const QByteArray &authorization, Completion completion) override {
        if (pending_ || authorization.isEmpty())
            return completion(TransportFailure{});
        auto *reply =
            beginRequest(network_, origin_, QtHttpTransport::kRequestTimeout, "GET",
                         "/api/v1/providers/status", {{"Authorization", authorization}}, {});
        finishProtected(pending_, reply, std::move(completion));
    }

    void cancelProviders() override { cancelProtected(pending_); }

  private:
    QUrl origin_;
    QPointer<QNetworkReply> pending_;
    QNetworkAccessManager network_;
};

// Each port has one of its own.
class MilestoneHttp final : public MilestoneTransport, public MilestoneSetupTransport {
  public:
    using Completion = MilestoneTransport::Completion;
    explicit MilestoneHttp(const QUrl &origin) : origin_(origin) {
        configureNetwork(origin_, network_);
    }
    ~MilestoneHttp() override { cancelProgress(); }

    void readProgress(const QByteArray &authorization, Completion completion) override {
        read("/api/v1/milestones/progress", authorization, std::move(completion));
    }
    void readDetails(const QByteArray &authorization, Completion completion) override {
        read("/api/v1/milestones/details", authorization, std::move(completion));
    }

    void readTargets(const QByteArray &authorization, Completion completion) override {
        read("/api/v1/setup/milestones", authorization, std::move(completion));
    }
    // As a change of the rules, whose size is counted in the same way.
    void saveTargets(const QByteArray &authorization, const QByteArray &body,
                     Completion completion) override {
        if (pending_ || authorization.isEmpty())
            return completion(TransportFailure{});
        auto *reply =
            beginRequest(network_, origin_, QtHttpTransport::kRequestTimeout, "POST",
                         "/api/v1/setup/milestones/save",
                         {{"Authorization", authorization}, {"Accept-Language", "*"}}, body);
        finishProtected(pending_, reply, std::move(completion));
    }
    QByteArray targetsHost() const override {
        return origin_.authority(QUrl::FullyEncoded).toLatin1();
    }

    void cancelProgress() override { cancelProtected(pending_); }
    void cancelTargets() override { cancelProtected(pending_); }

  private:
    void read(const QString &path, const QByteArray &authorization, Completion completion) {
        if (pending_ || authorization.isEmpty())
            return completion(TransportFailure{});
        auto *reply = beginRequest(network_, origin_, QtHttpTransport::kRequestTimeout, "GET", path,
                                   {{"Authorization", authorization}}, {});
        finishProtected(pending_, reply, std::move(completion));
    }

    QUrl origin_;
    QPointer<QNetworkReply> pending_;
    QNetworkAccessManager network_;
};

class ReviewHttp final : public ReviewTransport {
  public:
    explicit ReviewHttp(const QUrl &origin) : origin_(origin) {
        configureNetwork(origin_, network_);
    }
    ~ReviewHttp() override {
        cancelReview();
        cancelCredited();
        cancelRates();
    }

    void readReview(const QByteArray &authorization, const QByteArray &body,
                    Completion completion) override {
        post(pending_, "/api/v1/review/list", authorization, body, std::move(completion));
    }
    void resumeReview(const QByteArray &authorization, const QByteArray &body,
                      Completion completion) override {
        post(pending_, "/api/v1/review/resume", authorization, body, std::move(completion));
    }
    void previewReview(const QByteArray &authorization, const QByteArray &body,
                       Completion completion) override {
        post(pending_, "/api/v1/review/preview", authorization, body, std::move(completion));
    }
    void previewSeveral(const QByteArray &authorization, const QByteArray &body,
                        Completion completion) override {
        post(pending_, "/api/v1/review/previews", authorization, body, std::move(completion));
    }
    void decideReview(const QByteArray &authorization, const QByteArray &body,
                      Completion completion) override {
        post(pending_, "/api/v1/review/decision", authorization, body, std::move(completion));
    }
    void cancelReview() override { cancelProtected(pending_); }
    void readCredited(const QByteArray &authorization, const QByteArray &body,
                      Completion completion) override {
        post(credited_, "/api/v1/support/credited", authorization, body, std::move(completion));
    }
    void readHistory(const QByteArray &authorization, const QByteArray &body,
                     Completion completion) override {
        post(credited_, "/api/v1/support/refund/history", authorization, body,
             std::move(completion));
    }
    void previewRefund(const QByteArray &authorization, const QByteArray &body,
                       Completion completion) override {
        post(credited_, "/api/v1/support/refund/preview", authorization, body,
             std::move(completion));
    }
    void recordRefund(const QByteArray &authorization, const QByteArray &body,
                      Completion completion) override {
        post(credited_, "/api/v1/support/refund", authorization, body, std::move(completion));
    }
    void cancelCredited() override { cancelProtected(credited_); }
    void readRates(const QByteArray &authorization, const QByteArray &body,
                   Completion completion) override {
        post(rates_, "/api/v1/rates/status", authorization, body, std::move(completion));
    }
    void chooseRates(const QByteArray &authorization, const QByteArray &body,
                     Completion completion) override {
        post(rates_, "/api/v1/rates/choose", authorization, body, std::move(completion));
    }
    void refreshRates(const QByteArray &authorization, const QByteArray &body,
                      Completion completion) override {
        post(rates_, "/api/v1/rates/refresh", authorization, body, std::move(completion));
    }
    void cancelRates() override { cancelProtected(rates_); }

  private:
    // One request at a time in this place.
    void post(QPointer<QNetworkReply> &pending, const char *path, const QByteArray &authorization,
              const QByteArray &body, Completion completion) {
        if (pending || authorization.isEmpty())
            return completion(TransportFailure{});
        auto *reply = beginRequest(network_, origin_, QtHttpTransport::kRequestTimeout, "POST",
                                   path, {{"Authorization", authorization}}, body);
        finishProtected(pending, reply, std::move(completion));
    }

    QUrl origin_;
    QPointer<QNetworkReply> pending_, credited_, rates_;
    QNetworkAccessManager network_;
};

class RestoreHttp final : public RestoreTransport {
  public:
    explicit RestoreHttp(const QUrl &origin) : origin_(origin) {
        configureNetwork(origin_, network_);
    }
    ~RestoreHttp() override { cancelRestore(); }

    void readRestore(const QByteArray &authorization, Completion completion) override {
        request("GET", "/api/v1/restore/review", authorization, {}, std::move(completion));
    }
    void continueRestore(const QByteArray &authorization, const QByteArray &body,
                         Completion completion) override {
        request("POST", "/api/v1/restore/continue", authorization, body, std::move(completion));
    }
    void cancelRestore() override { cancelProtected(pending_); }

  private:
    void request(const char *method, const char *path, const QByteArray &authorization,
                 const QByteArray &body, Completion completion) {
        if (pending_ || authorization.isEmpty())
            return completion(TransportFailure{});
        auto *reply = beginRequest(network_, origin_, QtHttpTransport::kRequestTimeout, method,
                                   path, {{"Authorization", authorization}}, body);
        finishProtected(pending_, reply, std::move(completion));
    }

    QUrl origin_;
    QPointer<QNetworkReply> pending_;
    QNetworkAccessManager network_;
};

class TimeSetupHttp final : public TimeSetupTransport {
  public:
    explicit TimeSetupHttp(const QUrl &origin) : origin_(origin) {
        configureNetwork(origin_, network_);
    }
    ~TimeSetupHttp() override { cancelTime(); }

    void readTime(const QByteArray &authorization, Completion completion) override {
        if (pending_ || authorization.isEmpty())
            return completion(TransportFailure{});
        auto *reply = beginRequest(network_, origin_, QtHttpTransport::kRequestTimeout, "GET",
                                   "/api/v1/setup/time", {{"Authorization", authorization}}, {});
        finishProtected(pending_, reply, std::move(completion));
    }

    void saveTime(const QByteArray &authorization, const QByteArray &body,
                  Completion completion) override {
        if (pending_ || authorization.isEmpty())
            return completion(TransportFailure{});
        auto *reply =
            beginRequest(network_, origin_, QtHttpTransport::kRequestTimeout, "POST",
                         "/api/v1/setup/time/save", {{"Authorization", authorization}}, body);
        finishProtected(pending_, reply, std::move(completion));
    }

    void cancelTime() override { cancelProtected(pending_); }

  private:
    QUrl origin_;
    QPointer<QNetworkReply> pending_;
    QNetworkAccessManager network_;
};

class RulesSetupHttp final : public RulesSetupTransport {
  public:
    explicit RulesSetupHttp(const QUrl &origin) : origin_(origin) {
        configureNetwork(origin_, network_);
    }
    ~RulesSetupHttp() override {
        cancelRules();
        cancelTry();
        cancelSave();
    }

    void readRules(const QByteArray &authorization, Completion completion) override {
        if (read_ || authorization.isEmpty())
            return completion(TransportFailure{});
        auto *reply = beginRequest(network_, origin_, QtHttpTransport::kRequestTimeout, "GET",
                                   "/api/v1/setup/rules", {{"Authorization", authorization}}, {});
        finishProtected(read_, reply, std::move(completion));
    }

    void tryRules(const QByteArray &authorization, const QString &bits,
                  Completion completion) override {
        if (trial_ || authorization.isEmpty())
            return completion(TransportFailure{});
        const auto body = QJsonDocument(QJsonObject{{"bits", bits}}).toJson(QJsonDocument::Compact);
        auto *reply =
            beginRequest(network_, origin_, QtHttpTransport::kRequestTimeout, "POST",
                         "/api/v1/setup/rules/try", {{"Authorization", authorization}}, body);
        finishProtected(trial_, reply, std::move(completion));
    }

    QByteArray host() const override { return origin_.authority(QUrl::FullyEncoded).toLatin1(); }

    void tryDraft(const QByteArray &authorization, const QByteArray &body,
                  Completion completion) override {
        change("/api/v1/setup/rules/draft", trial_, authorization, body, std::move(completion));
    }

    void cancelRules() override { cancelProtected(read_); }
    void cancelTry() override { cancelProtected(trial_); }

    void saveDraft(const QByteArray &authorization, const QByteArray &body,
                   Completion completion) override {
        change("/api/v1/setup/rules/save", save_, authorization, body, std::move(completion));
    }
    void cancelSave() override { cancelProtected(save_); }

  private:
    void change(const QString &path, QPointer<QNetworkReply> &pending,
                const QByteArray &authorization, const QByteArray &body, Completion completion) {
        if (pending || authorization.isEmpty())
            return completion(TransportFailure{});
        // Qt would choose a language, and the size of these requests is counted before
        // (rules_json::Request).
        auto *reply =
            beginRequest(network_, origin_, QtHttpTransport::kRequestTimeout, "POST", path,
                         {{"Authorization", authorization}, {"Accept-Language", "*"}}, body);
        finishProtected(pending, reply, std::move(completion));
    }

    QUrl origin_;
    QPointer<QNetworkReply> read_, trial_, save_;
    QNetworkAccessManager network_;
};

class OverlayLinksHttp final : public OverlayLinksTransport {
  public:
    explicit OverlayLinksHttp(const QUrl &origin) : origin_(origin) {
        configureNetwork(origin_, network_);
    }
    ~OverlayLinksHttp() override { cancelOverlayLinks(); }

    void requestOverlayLinks(OverlayLinkAction action, const QByteArray &authorization,
                             const QByteArray &body, Completion completion) override {
        if (pending_ || authorization.isEmpty())
            return completion(TransportFailure{});
        using enum OverlayLinkAction;
        const QString path = action == Issue ? "/issue" : action == Revoke ? "/revoke" : "";
        auto *reply = beginRequest(network_, origin_, QtHttpTransport::kRequestTimeout,
                                   action == Read ? "GET" : "POST", "/api/v1/overlay-links" + path,
                                   {{"Authorization", authorization}}, body);
        finishProtected(pending_, reply, std::move(completion));
    }

    void cancelOverlayLinks() override { cancelProtected(pending_); }

  private:
    QUrl origin_;
    QPointer<QNetworkReply> pending_;
    QNetworkAccessManager network_;
};

class SignOutHttp final : public SignOutTransport {
  public:
    SignOutHttp(const QUrl &origin, std::chrono::milliseconds timeout)
        : origin_(origin), timeout_(timeout) {
        configureNetwork(origin_, network_);
    }
    ~SignOutHttp() override { cancelEndSession(); }

    void endSession(const QByteArray &authorization, Completion completion) override {
        if (pending_ || authorization.isEmpty())
            return completion(TransportFailure{});
        auto *reply = beginRequest(network_, origin_, timeout_, "POST", "/api/v1/logout",
                                   {{"Authorization", authorization}}, "{}");
        finishProtected(pending_, reply, std::move(completion));
    }

    void cancelEndSession() override { cancelProtected(pending_); }

  private:
    QUrl origin_;
    std::chrono::milliseconds timeout_;
    QPointer<QNetworkReply> pending_;
    QNetworkAccessManager network_;
};

class ElementsSetupHttp final : public ElementsSetupTransport {
  public:
    ElementsSetupHttp(const QUrl &origin, std::chrono::milliseconds timeout)
        : origin_(origin), timeout_(timeout) {
        configureNetwork(origin_, network_);
    }
    ~ElementsSetupHttp() override { cancelElements(); }

    void requestElements(const QByteArray &authorization, const QByteArray &body,
                         Completion completion) override {
        if (pending_ || authorization.isEmpty())
            return completion(TransportFailure{});
        const bool read = body.isEmpty();
        auto *reply =
            beginRequest(network_, origin_, timeout_, read ? "GET" : "POST",
                         read ? QStringLiteral("/api/v1/providers/streamelements/setup")
                              : QStringLiteral("/api/v1/providers/streamelements/token/check"),
                         {{"Authorization", authorization}}, body);
        finishProtected(pending_, reply, std::move(completion));
    }

    void cancelElements() override { cancelProtected(pending_); }

  private:
    QUrl origin_;
    std::chrono::milliseconds timeout_;
    QPointer<QNetworkReply> pending_;
    QNetworkAccessManager network_;
};

class TwitchSetupHttp final : public TwitchSetupTransport {
  public:
    TwitchSetupHttp(const QUrl &origin, std::chrono::milliseconds timeout)
        : origin_(origin), timeout_(timeout) {
        configureNetwork(origin_, network_);
    }
    ~TwitchSetupHttp() override { cancelTwitch(); }

    void requestTwitch(TwitchRequest kind, const QByteArray &authorization, const QByteArray &body,
                       Completion completion) override {
        if (pending_ || authorization.isEmpty())
            return completion(TransportFailure{});
        using enum TwitchRequest;
        const QString path = kind == Read          ? "setup"
                             : kind == Application ? "application"
                             : kind == Start       ? "link/start"
                                                   : "link/complete";
        auto *reply = beginRequest(network_, origin_, timeout_, kind == Read ? "GET" : "POST",
                                   "/api/v1/providers/twitch/" + path,
                                   {{"Authorization", authorization}}, body);
        finishProtected(pending_, reply, std::move(completion));
    }

    void cancelTwitch() override { cancelProtected(pending_); }

  private:
    QUrl origin_;
    std::chrono::milliseconds timeout_;
    QPointer<QNetworkReply> pending_;
    QNetworkAccessManager network_;
};

} // namespace

std::unique_ptr<GuidedSetupTransport> makeGuidedSetupHttp(const QUrl &origin) {
    return std::make_unique<GuidedSetupHttp>(origin);
}

std::unique_ptr<ProviderTransport> makeProviderHttp(const QUrl &origin) {
    return std::make_unique<ProviderHttp>(origin);
}

std::unique_ptr<OverlayLinksTransport> makeOverlayLinksHttp(const QUrl &origin) {
    return std::make_unique<OverlayLinksHttp>(origin);
}

std::unique_ptr<MilestoneTransport> makeMilestoneHttp(const QUrl &origin) {
    return std::make_unique<MilestoneHttp>(origin);
}
std::unique_ptr<MilestoneSetupTransport> makeMilestoneSetupHttp(const QUrl &origin) {
    return std::make_unique<MilestoneHttp>(origin);
}

std::unique_ptr<ReviewTransport> makeReviewHttp(const QUrl &origin) {
    return std::make_unique<ReviewHttp>(origin);
}
std::unique_ptr<RestoreTransport> makeRestoreHttp(const QUrl &origin) {
    return std::make_unique<RestoreHttp>(origin);
}
std::unique_ptr<TimeSetupTransport> makeTimeSetupHttp(const QUrl &origin) {
    return std::make_unique<TimeSetupHttp>(origin);
}

std::unique_ptr<RulesSetupTransport> makeRulesSetupHttp(const QUrl &origin) {
    return std::make_unique<RulesSetupHttp>(origin);
}

std::unique_ptr<SignOutTransport> makeSignOutHttp(const QUrl &origin,
                                                  std::chrono::milliseconds timeout) {
    return std::make_unique<SignOutHttp>(origin, timeout);
}

std::unique_ptr<ElementsSetupTransport> makeElementsSetupHttp(const QUrl &origin,
                                                              std::chrono::milliseconds timeout) {
    return std::make_unique<ElementsSetupHttp>(origin, timeout);
}

std::unique_ptr<TwitchSetupTransport> makeTwitchSetupHttp(const QUrl &origin,
                                                          std::chrono::milliseconds timeout) {
    return std::make_unique<TwitchSetupHttp>(origin, timeout);
}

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
    configureNetwork(origin_, *network_);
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
    case Kind::AdjustmentRead:
        path = QStringLiteral("/api/v1/timer/adjustment");
        break;
    case Kind::Correction:
        path = QStringLiteral("/api/v1/timer/editorial-commands");
        break;
    case Kind::DebtRead:
        path = QStringLiteral("/api/v1/timer/with-debt");
        break;
    }
    const bool read = kind == Kind::Read || kind == Kind::AdjustmentRead || kind == Kind::DebtRead;
    if (timerReply_ || authorization.isEmpty() || (read && !body.isEmpty()))
        return completion(TransportFailure{});
    auto *reply = begin(read ? "GET" : "POST", path, {{"Authorization", authorization}}, body);
    finishProtected(timerReply_, reply, std::move(completion));
}

void QtHttpTransport::cancel() { cancelProtected(timerReply_); }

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
    return beginRequest(*network_, origin_, timeout_, method, path, headers, body);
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
