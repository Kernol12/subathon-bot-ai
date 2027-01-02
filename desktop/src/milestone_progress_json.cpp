// SPDX-License-Identifier: GPL-3.0-or-later
#include "milestone_progress_json.hpp"
#include "http_json.hpp"
#include "rules_setup_json.hpp"

#include <QJsonArray>
#include <QSet>

#include <algorithm>

namespace subathon::desktop::milestone_json {
namespace {
using namespace http_json;

// The bytes of a reference in lowercase hex.
bool validRef(const QString &hex, int bytes = 256) {
    return !hex.isEmpty() && hex.size() <= 2 * bytes && hex.size() % 2 == 0 &&
           std::all_of(hex.begin(), hex.end(), [](QChar c) {
               return (c >= u'0' && c <= u'9') || (c >= u'a' && c <= u'f');
           });
}

// Any text of 1 to 160 bytes in one line that is not only spaces.
bool validName(const QString &name) {
    const auto bytes = name.toUtf8().size();
    return bytes >= 1 && bytes <= 160 && name.isValidUtf16() &&
           std::none_of(name.begin(), name.end(),
                        [](QChar c) {
                            return c.category() == QChar::Other_Control ||
                                   c.category() == QChar::Separator_Line ||
                                   c.category() == QChar::Separator_Paragraph;
                        }) &&
           !std::all_of(name.begin(), name.end(),
                        [](QChar c) { return c.category() == QChar::Separator_Space; });
}

std::optional<qint64> signedValue(const QJsonValue &value) {
    const auto text = value.toString();
    bool ok = false;
    const auto number = text.toLongLong(&ok);
    if (!ok || QString::number(number) != text)
        return std::nullopt;
    return number;
}

// The object of a whole answer of one of the routes.
std::optional<QJsonObject> bodyOf(const HttpReply &reply) {
    if (reply.status != 200 || reply.body.size() > 65536 ||
        !hasExactlyOne(reply, "content-type", "application/json", Qt::CaseInsensitive))
        return std::nullopt;
    return strictObject(reply.body);
}

std::optional<quint64> distance(const QJsonValue &value) {
    const auto text = value.toString();
    bool ok = false;
    const auto number = text.toULongLong(&ok);
    if (!ok || QString::number(number) != text)
        return std::nullopt;
    return number;
}

// Subtract only ordered operands. Their difference fits even across the signed extremes.
quint64 gap(qint64 high, qint64 low) {
    return static_cast<quint64>(high) - static_cast<quint64>(low);
}

// Exact points from micro-points, without zeros at the end of the decimals.
QString points(quint64 magnitude, const QLocale &locale) {
    const auto whole = QString::number(magnitude / 1000000);
    auto fraction = QString::number(magnitude % 1000000).rightJustified(6, '0');
    while (fraction.endsWith('0'))
        fraction.chop(1);
    return fraction.isEmpty() ? whole : whole + locale.decimalPoint() + fraction;
}

} // namespace

bool isName(const QString &name) { return validName(name); }

QString signedPoints(qint64 value, const QLocale &locale) {
    return value < 0 ? "-" + points(gap(0, value), locale)
                     : points(static_cast<quint64>(value), locale);
}

namespace {
// Long division for a proper fraction. Add the remainder ten times modulo the
// denominator so neither the scale nor the rounding comparison can overflow.
MilestoneFill fill(quint64 numerator, quint64 denominator) {
    auto remainder = numerator;
    int units = 0;
    int percent = 0;
    for (int place = 1; place <= 6; ++place) {
        const auto add = remainder;
        remainder = 0;
        units *= 10;
        for (int i = 0; i < 10; ++i) {
            if (remainder >= denominator - add) {
                remainder -= denominator - add;
                ++units;
            } else {
                remainder += add;
            }
        }
        if (place == 2) {
            percent = units;
            const auto complement = denominator - remainder;
            if (remainder > complement || (remainder == complement && percent % 2))
                ++percent;
        }
    }
    return {numerator, denominator, units, QString::number(percent) + "%"};
}
} // namespace

void write(MilestoneSample &sample, const QLocale &locale) {
    auto &[shown, score, targets, usual] = sample;
    const auto k = shown.reached;
    shown.score = signedPoints(score, locale);
    shown.targets.clear();
    for (const auto target : std::as_const(targets))
        shown.targets.append(signedPoints(target, locale));
    if (k)
        shown.previous = shown.targets[k - 1];
    if (k && targets[k - 1] > score)
        shown.deficit = points(gap(targets[k - 1], score), locale);
    if (k < targets.size()) {
        shown.next = shown.targets[k];
        shown.remaining = points(gap(targets[k], score), locale);
    }
}

std::optional<MilestoneDisplay> decode(const HttpReply &reply, const QLocale &locale, bool details,
                                       MilestoneSample *sample) {
    const auto body = bodyOf(reply);
    if (!body ||
        !hasExactMembers(*body, {"track_ref", "score_micro_points", "milestones", "completed_count",
                                 "deficit_micro_points", "remaining_micro_points", "interval"}) ||
        !validRef(body->value("track_ref").toString()) || !body->value("milestones").isArray())
        return std::nullopt;

    const auto entries = body->value("milestones").toArray();
    const auto score = signedValue(body->value("score_micro_points"));
    const auto count = distance(body->value("completed_count"));
    const auto deficit = distance(body->value("deficit_micro_points"));
    if (!score || !count || !deficit || entries.size() > 64 ||
        *count > static_cast<quint64>(entries.size()))
        return std::nullopt;

    MilestoneSample all{.score = *score};
    auto &[result, points, targets, usual] = all;
    QStringList members{"milestone_ref", "target_micro_points"};
    if (details)
        members << "name" << "reached_utc_ms";
    QSet<QString> refs;
    for (const auto &entry : entries) {
        const auto object = entry.toObject();
        const auto ref = object.value("milestone_ref").toString();
        const auto target = signedValue(object.value("target_micro_points"));
        if (!hasExactMembers(object, members) || !validRef(ref) || refs.contains(ref) || !target ||
            (!targets.isEmpty() && *target <= targets.last()))
            return std::nullopt;
        refs.insert(ref);
        targets.append(*target);
        if (details) {
            const auto name = object.value("name"), time = object.value("reached_utc_ms");
            const auto utc = signedValue(time);
            if ((!name.isNull() && !validName(name.toString())) || (!time.isNull() && !utc))
                return std::nullopt;
            result.names.append(name.toString());
            result.reachedUtcMs.append(utc);
        }
    }

    // The server owns the prefix. Check its projection identities without advancing it.
    const auto k = static_cast<qsizetype>(*count);
    const bool hasNext = k < targets.size();
    const auto remaining = body->value("remaining_micro_points");
    const auto interval = body->value("interval");
    // All that are reached have a time or, without a history on the server, none. No other has one.
    const auto &times = result.reachedUtcMs;
    for (qsizetype i = 0; i < times.size(); ++i)
        if (times[i].has_value() != (i < k && times[0].has_value()))
            return std::nullopt;
    result.reached = static_cast<int>(k);
    result.count = QString::number(k) + "/" + QString::number(targets.size());
    if (*deficit != (k && targets[k - 1] > *score ? gap(targets[k - 1], *score) : 0))
        return std::nullopt;
    if (hasNext) {
        const auto left = distance(remaining);
        if (!left || targets[k] <= *score || *left != gap(targets[k], *score))
            return std::nullopt;
    } else if (!remaining.isNull()) {
        return std::nullopt;
    }

    if (k && hasNext) {
        const auto data = interval.toObject();
        const auto earned = distance(data.value("earned_micro_points"));
        const auto span = distance(data.value("span_micro_points"));
        if (!hasExactMembers(data, {"earned_micro_points", "span_micro_points"}) || !earned ||
            !span || *earned >= *span || *span != gap(targets[k], targets[k - 1]) ||
            *earned != (*score > targets[k - 1] ? gap(*score, targets[k - 1]) : 0))
            return std::nullopt;
        result.positionId = "scene.track.position.between_targets";
        result.fill = fill(*earned, *span);
    } else if (!interval.isNull()) {
        return std::nullopt;
    } else if (hasNext) {
        result.positionId = "scene.track.position.before_first";
        // Decision DO applies to display only. The wire interval remains absent.
        if (targets.first() > 0)
            result.fill = fill(*score > 0 ? gap(*score, 0) : 0, gap(targets.first(), 0));
    } else {
        result.positionId = k ? "scene.track.position.all_completed" : "scene.track.position.empty";
    }
    write(all, locale);
    if (sample)
        *sample = all;
    return result;
}

std::optional<Saved> decodeSaved(const HttpReply &reply, const QLocale &locale) {
    const auto body = bodyOf(reply);
    if (!body || !hasExactMembers(
                     *body, {"configuration_ref", "revision", "editable", "track_ref", "targets"}))
        return std::nullopt;
    const auto text = [&](const char *member) { return body->value(member).toString(); };
    Saved result{text("configuration_ref"), text("revision"), text("track_ref"),
                 body->value("editable").toBool()};
    const auto revision = signedValue(result.revision);
    const auto entries = body->value("targets").toArray();
    if (!validRef(result.configuration, 4096) || !revision || *revision < 0 ||
        !validRef(result.track) || !body->value("editable").isBool() ||
        !body->value("targets").isArray() || entries.size() > 64)
        return std::nullopt;
    qint64 last = 0;
    for (const auto &entry : entries) {
        const auto object = entry.toObject();
        const auto ref = object.value("milestone_ref").toString();
        const auto target = signedValue(object.value("target_micro_points"));
        const auto name = object.value("name");
        if (!hasExactMembers(object, {"milestone_ref", "target_micro_points", "name"}) ||
            !validRef(ref) || result.refs.contains(ref) || !target || *target <= last ||
            (!name.isNull() && !validName(name.toString())))
            return std::nullopt;
        last = *target;
        result.refs.append(ref);
        result.targets.append(signedPoints(last, locale));
        result.names.append(name.toString());
        result.micro.append(QString::number(last));
    }
    return result;
}

Outcome decodeOutcome(const HttpReply &reply, const Saved &base, bool removes) {
    const auto refused = [](const QString &why, const QString &place = {}) {
        return Outcome{.problem = why, .place = place};
    };
    if (reply.status == 403)
        return refused("time.forbidden");
    if (guided::failure(reply, 409, "conflict"))
        return refused("time.conflict");
    if (reply.status != 200) {
        // As for the rules: neither a full queue nor an answer that says nothing proves anything.
        const auto why = rules_json::refusal(reply);
        return why == u"time.unavailable" || why == u"time.protocol" ? Outcome{} : refused(why);
    }
    const auto body = bodyOf(reply).value_or(QJsonObject());
    const auto text = [&](const char *member) { return body.value(member).toString(); };
    if (hasExactMembers(body, {"accepted", "revision", "configuration_ref"})) {
        const auto next = signedValue(body.value("revision"));
        const bool stored = body.value("accepted") == true && next && *next > 0 &&
                            QString::number(*next - 1) == base.revision &&
                            validRef(text("configuration_ref"), 4096);
        return stored ? Outcome{text("configuration_ref"), text("revision")} : Outcome{};
    }
    if (!hasExactMembers(body, {"accepted", "code", "place"}) || body.value("accepted") != false)
        return {};
    const auto code = text("code"), place = text("place");
    if (code == u"resource_limit" && place == u"milestones")
        return refused("rules.resource_limit");
    if (code == u"invalid_value" && place == u"milestone_ref")
        return refused("time.invalid");
    if (code == u"invalid_value" && !removes &&
        (place == u"name" || place == u"target_micro_points"))
        return refused("rules.invalid_value", place);
    return {};
}

} // namespace subathon::desktop::milestone_json
