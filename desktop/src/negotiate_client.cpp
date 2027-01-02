// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/negotiate_client.hpp"
#include "http_json.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>

#include <limits>
#include <vector>

namespace subathon::desktop {
namespace {

const QString kVersion = QStringLiteral("api.v1");
const QByteArray kUpgradeHeader = "x-subathon-upgrade";
const QByteArray kUpgradeValue = "compatible-client-or-server";
constexpr qsizetype kMaxCapabilities = 64;   // http-api-v1 §3
constexpr qsizetype kMaxFailureBytes = 1024; // CommonFailure bound, http-api-v1 §4

// Capabilities this client understands: the http-api-v1 §6 registry. Others are ignored.
const QStringList kKnownCapabilities = {
    QStringLiteral("api.timer-editorial.v1"),      QStringLiteral("api.login.v1"),
    QStringLiteral("api.timer-lifecycle.v1"),      QStringLiteral("api.milestone-progress.v1"),
    QStringLiteral("api.owner-setup.v1"),          QStringLiteral("api.provider-status.v1"),
    QStringLiteral("api.setup-status.v1"),         QStringLiteral("api.setup-trial.v1"),
    QStringLiteral("api.overlay-links.v1"),        QStringLiteral("api.twitch-setup.v1"),
    QStringLiteral("api.streamelements-setup.v1"), QStringLiteral("api.setup-time.v1"),
    QStringLiteral("api.setup-rules.v1"),          QStringLiteral("api.milestone-details.v1"),
    QStringLiteral("api.setup-milestones.v1"),     QStringLiteral("api.contribution-review.v1"),
    QStringLiteral("api.restore-review.v1"),       QStringLiteral("api.timer-adjustment.v1"),
    QStringLiteral("api.timer-debt.v1"),           QStringLiteral("api.credited-support.v1"),
    QStringLiteral("api.support-refund.v1"),       QStringLiteral("api.rates.v1"),
    QStringLiteral("api.review-previews.v1"),      QStringLiteral("api.live-rules.v1")};

// Common ProtocolIdentifier grammar, applied to the decoded value (reference §2).
bool isIdentifier(const QString &value) {
    static const QRegularExpression grammar(
        QRegularExpression::anchoredPattern(QStringLiteral("[a-z][a-z0-9_.-]{0,63}")));
    return grammar.match(value).hasMatch();
}

} // namespace

namespace http_json {

// Trimmed values of every header named `name` (names compare case-insensitively).
QList<QByteArray> headerValues(const HttpReply &reply, const QByteArray &name) {
    QList<QByteArray> values;
    for (const auto &[headerName, value] : reply.headers)
        if (headerName.compare(name, Qt::CaseInsensitive) == 0)
            values.append(value.trimmed());
    return values;
}

bool hasExactlyOne(const HttpReply &reply, const QByteArray &name, const QByteArray &value,
                   Qt::CaseSensitivity valueCase) {
    const QList<QByteArray> values = headerValues(reply, name);
    return values.size() == 1 && values.front().compare(value, valueCase) == 0;
}

// Qt folds duplicate keys and accepts non-JSON escapes. Check the original strings
// after parsing, comparing member names by their decoded value (reference §2).
bool hasInvalidStringsOrDuplicateMember(const QByteArray &json) {
    std::vector<QSet<QString>> objects; // member names of each open object
    std::vector<bool> isObject;         // one entry per open container
    bool expectName = false;
    for (qsizetype i = 0; i < json.size(); ++i) {
        const char c = json.at(i);
        if (c == '"') {
            const qsizetype start = i;
            for (++i; json.at(i) != '"'; ++i) {
                if (static_cast<unsigned char>(json.at(i)) < 0x20)
                    return true;
                if (json.at(i) == '\\' && !QByteArrayView("\"\\/bfnrtu").contains(json.at(++i)))
                    return true;
            }
            if (expectName) {
                const QByteArray token =
                    json.mid(start, i - start + 1).replace("\xEF\xBB\xBF", "\\ufeff");
                const QString name =
                    QJsonDocument::fromJson("[" + token + "]").array()[0].toString();
                if (objects.back().contains(name))
                    return true;
                objects.back().insert(name);
                expectName = false;
            }
        } else if (c == '{') {
            objects.emplace_back();
            isObject.push_back(true);
            expectName = true;
        } else if (c == '[') {
            isObject.push_back(false);
        } else if (c == '}' || c == ']') {
            if (isObject.back())
                objects.pop_back();
            isObject.pop_back();
        } else if (c == ',') {
            expectName = isObject.back();
        }
    }
    return false;
}

// A complete UTF-8 JSON object with no BOM, trailing data or duplicate member; never a
// best-effort decoding (http-api-v1 §2, §4). Qt drops a U+FEFF at the start of a text unless it is
// escaped, so it parses a copy. The strings are checked as they came.
std::optional<QJsonObject> strictObject(const QByteArray &body) {
    const QByteArray mark = "\xEF\xBB\xBF";
    if (body.startsWith(mark))
        return std::nullopt;
    QJsonParseError error{};
    const QJsonDocument document =
        QJsonDocument::fromJson(QByteArray(body).replace(mark, "\\ufeff"), &error);
    if (error.error != QJsonParseError::NoError || !document.isObject() ||
        hasInvalidStringsOrDuplicateMember(body))
        return std::nullopt;
    return document.object();
}

bool hasExactMembers(const QJsonObject &object, QStringList names) {
    QStringList keys = object.keys();
    keys.sort();
    names.sort();
    return keys == names;
}

// The code of a closed CommonFailure body: exactly `code` and `correlation_id` (null or a
// CorrelationReference, even lowercase hex of 2..512 characters), at most 1024 bytes.
std::optional<QString> failureCode(const HttpReply &reply) {
    if (reply.body.size() > kMaxFailureBytes)
        return std::nullopt;
    const std::optional<QJsonObject> object = strictObject(reply.body);
    if (!object || !hasExactMembers(*object, {"code", "correlation_id"}) ||
        !object->value("code").isString())
        return std::nullopt;
    static const QRegularExpression correlation(
        QRegularExpression::anchoredPattern(QStringLiteral("(?:[0-9a-f]{2}){1,256}")));
    const QJsonValue id = object->value("correlation_id");
    if (!id.isNull() && !(id.isString() && correlation.match(id.toString()).hasMatch()))
        return std::nullopt;
    return object->value("code").toString();
}

bool isJson(const HttpReply &reply) {
    return hasExactlyOne(reply, "content-type", "application/json", Qt::CaseInsensitive);
}

QJsonObject successObject(const HttpReply &reply, const QStringList &members) {
    const auto object =
        reply.status == 200 && isJson(reply) ? strictObject(reply.body) : std::nullopt;
    return object && hasExactMembers(*object, members) ? *object : QJsonObject{};
}

bool nextRevision(const HttpReply &reply, qint64 revision) {
    return revision < std::numeric_limits<qint64>::max() &&
           successObject(reply, {"revision"}).value("revision") == QString::number(revision + 1);
}

bool requestRefused(const HttpReply &reply) {
    const auto code = isJson(reply) ? failureCode(reply) : std::nullopt;
    return reply.status == 400
               ? code == u"invalid_encoding" || code == u"invalid_json" ||
                     code == u"invalid_primitive"
               : (reply.status == 413 || reply.status == 431) && code == u"resource_limit";
}

} // namespace http_json

namespace {
using namespace http_json;

NegotiateOutcome incompatible(IncompatibleReason reason, QString code = {}) {
    return {ConnectionState::Incompatible, reason, {}, std::move(code)};
}

// A valid negotiated 200 (http-api-v1 §3): exactly selected_version "api.v1" and 0..64 unique
// grammar-valid capabilities, of which only the known ones are kept.
NegotiateOutcome classifySuccess(const HttpReply &reply) {
    const std::optional<QJsonObject> object = strictObject(reply.body);
    if (!object || !hasExactMembers(*object, {"selected_version", "capabilities"}) ||
        object->value("selected_version") != QJsonValue(kVersion) ||
        !object->value("capabilities").isArray())
        return incompatible(IncompatibleReason::UnrecognizedResponse);
    const QJsonArray listed = object->value("capabilities").toArray();
    if (listed.size() > kMaxCapabilities)
        return incompatible(IncompatibleReason::UnrecognizedResponse);
    QSet<QString> seen;
    QStringList known;
    for (const QJsonValue &entry : listed) {
        const QString id = entry.toString();
        if (!entry.isString() || !isIdentifier(id) || seen.contains(id))
            return incompatible(IncompatibleReason::UnrecognizedResponse);
        seen.insert(id);
        if (kKnownCapabilities.contains(id))
            known.append(id);
    }
    return {ConnectionState::Connected, std::nullopt, known, {}};
}

// Design-note classification table: anything not recognized below is UnrecognizedResponse.
NegotiateOutcome classify(const HttpReply &reply) {
    if (!hasExactlyOne(reply, "content-type", "application/json", Qt::CaseInsensitive))
        return incompatible(IncompatibleReason::UnrecognizedResponse);
    if (reply.status == 200)
        return classifySuccess(reply);
    const std::optional<QString> code = failureCode(reply);
    const bool upgrade = hasExactlyOne(reply, kUpgradeHeader, kUpgradeValue, Qt::CaseSensitive);
    if (reply.status == 409 && code == u"incompatible_version" && upgrade)
        return incompatible(IncompatibleReason::NoMutualVersion, *code);
    if (reply.status == 422 && code == u"unsupported_capability" && upgrade)
        return incompatible(IncompatibleReason::RequiredCapabilityMissing, *code);
    if (reply.status == 404 && code == u"invalid_primitive")
        return incompatible(IncompatibleReason::RouteNotServed, *code);
    if (reply.status == 503 && code == u"unavailable")
        return {ConnectionState::Offline, std::nullopt, {}, *code};
    return incompatible(IncompatibleReason::UnrecognizedResponse);
}

} // namespace

NegotiateClient::NegotiateClient(NegotiateTransport &transport, QStringList requiredCapabilities)
    : transport_(transport), requiredCapabilities_(std::move(requiredCapabilities)) {}

NegotiateOutcome NegotiateClient::negotiate() {
    const QJsonObject request{
        {"supported_versions", QJsonArray{kVersion}},
        {"required_capabilities", QJsonArray::fromStringList(requiredCapabilities_)}};
    const TransportResult result = transport_.post(
        QStringLiteral("/api/v1/negotiate"), QJsonDocument(request).toJson(QJsonDocument::Compact));
    if (const auto *reply = std::get_if<HttpReply>(&result))
        return classify(*reply);
    return {ConnectionState::Offline, std::nullopt, {}, {}};
}

} // namespace subathon::desktop
