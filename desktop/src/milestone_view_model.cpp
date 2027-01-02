// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/milestone_view_model.hpp"
#include "http_json.hpp"
#include "milestone_progress_json.hpp"

#include <QDateTime>
#include <QPointer>

#include <algorithm>

namespace subathon::desktop {
using namespace std::chrono_literals;

namespace {
const QString kProgress = QStringLiteral("api.milestone-progress.v1");
const QString kDetails = QStringLiteral("api.milestone-details.v1");

// "28 December 2026, 20:45", in German with a point after the day. Only for the years 1 to 9999.
QString moment(qint64 utc, const QTimeZone &zone, const QLocale &locale) {
    const auto local = QDateTime::fromMSecsSinceEpoch(utc, zone);
    const auto year = local.date().year();
    if (!local.isValid() || year < 1 || year > 9999)
        return {};
    const auto day = QString(locale.language() == QLocale::German ? "d." : "d");
    return locale.toString(local, day + " MMMM yyyy, HH:mm");
}
} // namespace

MilestoneViewModel::MilestoneViewModel(Clock &wake, std::function<Time()> now,
                                       std::function<QTimeZone()> zone)
    : wake_(wake), now_(std::move(now)), zone_(std::move(zone)) {}

MilestoneViewModel::~MilestoneViewModel() { cancel(); }

void MilestoneViewModel::setLanguageModel(LanguageModel &language) {
    const auto refresh = [this, &language] {
        numbers_ = language.formatLocale();
        locale_ = numbers_.value_or(QLocale(language.language()));
        if (sample_)
            milestone_json::write(*sample_, numbers_.value_or(sample_->usual));
        emit changed();
    };
    connect(&language, &LanguageModel::displayChanged, this, refresh);
    refresh();
}

void MilestoneViewModel::bind(ConnectionModel &connection, LoginModel &login,
                              MilestoneTransport &transport) {
    detach();
    connection_ = &connection;
    login_ = &login;
    transport_ = &transport;
    // Login forwards each connection change, including renegotiation.
    connect(login_, &LoginModel::changed, this, &MilestoneViewModel::sessionChanged);
    sessionChanged();
}

void MilestoneViewModel::cancel() {
    ++generation_;
    wake_.cancel();
    if (std::exchange(pending_, false))
        transport_->cancelProgress();
}

void MilestoneViewModel::detach() {
    if (!login_)
        return;
    disconnect(login_, nullptr, this, nullptr);
    cancel();
    login_ = nullptr;
    connection_ = nullptr;
    transport_ = nullptr;
    visible_ = connected_ = false;
    sample_.reset();
    status_.clear();
    emit changed();
}

void MilestoneViewModel::sessionChanged() {
    const bool signedIn = login_->state() == LoginModel::State::SignedIn;
    if (signedIn &&
        (connection_->hasCapability(kDetails) || connection_->hasCapability(kProgress))) {
        if (connected_)
            return;
        connected_ = visible_ = true;
        if (!sample_)
            status_ = "milestone.loading";
        nextPoll_ = now_();
    } else {
        if (!visible_)
            return;
        cancel();
        connected_ = false;
        const auto state = connection_->state();
        visible_ = signedIn &&
                   (state == ConnectionState::Reconnecting || state == ConnectionState::Offline);
        if (!visible_) {
            sample_.reset();
            status_.clear();
        } else if (!sample_) {
            status_ = "milestone.unavailable";
        }
    }
    update();
}

void MilestoneViewModel::update() {
    const auto now = now_();
    if (sample_ && now >= expires_) {
        sample_.reset();
        status_ = "milestone.unavailable";
    }
    const bool dispatch = connected_ && !pending_ && now >= nextPoll_;
    if (dispatch) {
        ++generation_;
        pending_ = true;
        nextPoll_ = now + 1s;
    }

    // An outstanding request or a disconnected session still needs the expiry wake.
    std::optional<Time> due;
    if (connected_ && !pending_)
        due = nextPoll_;
    if (sample_)
        due = std::min(due.value_or(expires_), expires_);
    wake_.cancel();
    const auto generation = generation_;
    QPointer<MilestoneViewModel> self(this);
    if (due) {
        wake_.singleShot(*due - now, [self, generation] {
            if (self && self->generation_ == generation)
                self->update();
        });
    }
    emit changed();
    if (!dispatch || !self || generation != generation_)
        return;
    const auto authorization = login_->authorizationValue();
    if (authorization.isEmpty())
        return login_->invalidateSession();
    session_ = login_->session();
    const bool details = connection_->hasCapability(kDetails);
    const auto read =
        details ? &MilestoneTransport::readDetails : &MilestoneTransport::readProgress;
    (transport_->*read)(authorization, [self, generation, details](TransportResult result) {
        if (self && self->generation_ == generation && self->pending_)
            self->complete(result, details);
    });
}

void MilestoneViewModel::complete(const TransportResult &result, bool details) {
    pending_ = false;
    const auto *reply = std::get_if<HttpReply>(&result);
    if (!reply)
        return connection_->transportLost();
    if (reply->status == 401 && login_->denied(session_))
        return;

    const auto received = now_();
    if (received >= nextPoll_)
        nextPoll_ = received + 1s;
    if (reply->status == 401) // for an earlier session: it tells nothing about the state
        return update();
    MilestoneSample read;
    const bool valid =
        milestone_json::decode(*reply, numbers_.value_or(read.usual), details, &read).has_value();
    sample_ = valid ? std::optional(read) : std::nullopt;
    if (sample_) {
        expires_ = received + 3001ms;
        status_.clear();
    } else if (reply->status == 403) {
        status_ = "milestone.denied";
    } else if (reply->status == 503 &&
               http_json::hasExactlyOne(*reply, "content-type", "application/json",
                                        Qt::CaseInsensitive) &&
               http_json::failureCode(*reply) == u"unavailable") {
        status_ = "milestone.unavailable";
    } else {
        status_ = "milestone.protocol";
    }
    update();
}

QString MilestoneViewModel::statusId() const {
    return sample_ && now_() >= expires_ ? QStringLiteral("milestone.unavailable") : status_;
}

std::optional<MilestoneDisplay> MilestoneViewModel::view() const {
    return sample_ && now_() < expires_ ? std::optional(sample_->display) : std::nullopt;
}

QVariantMap MilestoneViewModel::display() const {
    const auto value = view();
    if (!value)
        return {};
    QStringList times;
    const auto zone = zone_();
    for (const auto &utc : value->reachedUtcMs)
        times.append(utc ? moment(*utc, zone, locale_) : QString());
    // Keep full-width quantities native. QML only receives text and bounded fill units.
    QVariantMap fields{{"positionId", value->positionId},
                       {"score", value->score},
                       {"count", value->count},
                       {"previous", value->previous},
                       {"next", value->next},
                       {"remaining", value->remaining},
                       {"deficit", value->deficit},
                       {"targets", value->targets},
                       {"reached", value->reached},
                       {"names", value->names},
                       {"times", times}};
    if (value->fill) {
        fields.insert("fill", value->fill->fillMillionths);
        fields.insert("percent", value->fill->percent);
    }
    return fields;
}

} // namespace subathon::desktop
