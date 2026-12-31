// SPDX-License-Identifier: GPL-3.0-or-later
#include "sqlite_history_day.hpp"
#include "sqlite_migration_inspection.hpp"
#include "sqlite_rate_override_codec.hpp"
#include <QDate>
#include <set>

namespace subathon::server {
namespace {
using Refusal = HistoryDayRefusal;
using rate_sql::blob;
constexpr std::size_t batch_bytes = 532480, reference_bytes = 256;
constexpr std::string_view magic = "HDY1", provider = "Frankfurter/ECB", base = "EUR";
constexpr auto one_key = "FROM main.subathon_history_days WHERE installation_ref=? AND provider=? "
                         "AND configuration=? AND requested_day=?";

void need(bool ok, Refusal refusal = Refusal::invalid) {
    if (!ok)
        throw refusal;
}

std::string iso(core::DisplayDay day) {
    need(day.ok() && int(day.year()) >= 1 && int(day.year()) <= 9999);
    const QDate date(int(day.year()), int(unsigned(day.month())), int(unsigned(day.day())));
    return date.toString(Qt::ISODate).toStdString();
}
QVariant day_number(core::DisplayDay day) {
    return qlonglong{std::chrono::sys_days{day}.time_since_epoch().count()};
}
bool currency_code(std::string_view code) {
    return code.size() == 3 &&
           std::ranges::all_of(code, [](char c) { return c >= 'A' && c <= 'Z'; });
}

QByteArray number(std::size_t value) {
    QByteArray bytes;
    for (int shift = 24; shift >= 0; shift -= 8)
        bytes += static_cast<char>(value >> shift);
    return bytes;
}
QByteArray sized(const QByteArray &bytes) { return number(std::size_t(bytes.size())) + bytes; }
QByteArray listed(const std::vector<std::string> &codes) {
    auto bytes = number(codes.size());
    for (const auto &code : codes)
        bytes += blob(code);
    return bytes;
}

std::string requested_date(const HistoryDayKey &key) {
    need(key.provider == provider && !key.configuration.empty());
    need(key.configuration.size() <= reference_bytes, Refusal::limit);
    return iso(key.requested_day);
}

// The rules of §3 for the key and the batch, then the canonical bytes.
QByteArray encode(const HistoryDayKey &key, const HistoryDayBatch &batch) {
    const auto requested = requested_date(key);
    const auto &codes = batch.quotes;
    need(std::ranges::all_of(codes, currency_code) &&
         std::ranges::adjacent_find(codes, std::greater_equal{}) == codes.end());
    const auto others = codes.size() - std::size_t(std::ranges::binary_search(codes, base));
    need(others > 0 && !batch.groups.empty());
    need(others < 256 && batch.groups.size() <= rate_sql::observation_count, Refusal::limit);

    auto groups = number(batch.groups.size());
    std::set<std::string_view> returned, observations;
    std::set<core::DisplayDay> days;
    // One budget for the whole reply, charged as read_rates in frankfurter_rates.cpp does.
    std::size_t logical = 0;
    const auto charge = [&](std::size_t size) {
        rate_sql::charge(logical, size, rate_sql::logical_bytes);
    };
    const auto &first = batch.groups.front().observation.data().context;
    for (const auto &[day, observation] : batch.groups) {
        const auto date = iso(day);
        const auto &[context, quotes] = observation.data();
        need(days.insert(day).second && !quotes.empty() &&
             context.source_rate_time.original_text == date &&
             context.provider_ref == key.provider &&
             context.configuration_ref == key.configuration &&
             observations.insert(context.observation_ref).second &&
             context.request_ref == first.request_ref &&
             context.source_evidence_ref == first.source_evidence_ref &&
             context.fetched_at_utc_ms && context.fetched_at_utc_ms == first.fetched_at_utc_ms);
        charge(context.observation_ref.size() + provider.size() + date.size() + 8);
        charge(context.configuration_ref.size() + context.request_ref.size() +
               context.source_evidence_ref.size());
        for (const auto &quote : quotes) {
            need(quote.from_currency == base &&
                 (quote.to_currency != base || quote.rate.value() == 1) &&
                 std::ranges::binary_search(codes, quote.to_currency) &&
                 returned.insert(quote.to_currency).second);
            charge(base.size() + quote.to_currency.size() + quote.rate.original().size());
            charge(numerator(quote.rate.value()).str().size());
            charge(denominator(quote.rate.value()).str().size());
        }
        groups +=
            blob(date) + sized(rate_sql::encode("ROB1", rate_sql::document_bytes,
                                                observation.data(), rate_sql::observation_fields,
                                                rate_sql::Refusal::invalid_retained_data));
    }
    std::vector<std::string> omitted;
    std::ranges::copy_if(codes, std::back_inserter(omitted),
                         [&](const auto &code) { return !returned.contains(code); });
    need(batch.omitted == omitted);
    return blob(magic) + sized(blob(key.provider)) + sized(blob(key.configuration)) +
           blob(requested) + listed(codes) + listed(omitted) + groups;
}

// Check counts before reading elements. Re-encode to prove the key, content and canonical bytes.
class Reader {
  public:
    explicit Reader(const QByteArray &bytes) : rest_(rate_sql::view(bytes)) {}
    HistoryDayBatch batch() {
        (void)take(magic.size());
        (void)sized(reference_bytes);
        (void)sized(reference_bytes);
        (void)take(10);
        HistoryDayBatch batch{codes(1), codes(0), {}};
        for (auto left = count(1, rate_sql::observation_count); left > 0; --left) {
            const auto date = QDate::fromString(QString::fromLatin1(blob(take(10))), Qt::ISODate);
            need(date.isValid());
            const std::chrono::days since_1970{QDate(1970, 1, 1).daysTo(date)};
            const auto input = rate_sql::decode<core::FetchedRateObservationInput>(
                "ROB1", rate_sql::document_bytes, blob(sized(rate_sql::document_bytes)),
                rate_sql::observation_fields);
            batch.groups.push_back(
                {core::DisplayDay{std::chrono::sys_days{since_1970}},
                 core::make_fetched_rate_observation(input, rate_sql::storage_limits)});
        }
        return batch;
    }

  private:
    std::string_view take(std::size_t size) {
        need(size <= rest_.size());
        const auto bytes = rest_.substr(0, size);
        rest_.remove_prefix(size);
        return bytes;
    }
    std::size_t u32() {
        std::size_t value = 0;
        for (const unsigned char byte : take(4))
            value = value << 8 | byte;
        return value;
    }
    std::size_t count(std::size_t least, std::size_t most) {
        const auto value = u32();
        need(value >= least);
        need(value <= most, Refusal::limit);
        return value;
    }
    std::string_view sized(std::size_t maximum) {
        const auto size = u32();
        need(size <= maximum);
        return take(size);
    }
    std::vector<std::string> codes(std::size_t least) {
        std::vector<std::string> result;
        for (auto left = count(least, 256); left > 0; --left)
            result.emplace_back(take(3));
        return result;
    }
    std::string_view rest_;
};

// Runs one codec step and turns the errors of the shared codec and of core into a refusal.
auto checked(auto step) {
    try {
        return step();
    } catch (rate_sql::Refusal refusal) {
        throw refusal == rate_sql::Refusal::resource_limit ? Refusal::limit : Refusal::invalid;
    } catch (const core::RateSnapshotFailure &failure) {
        throw failure.code() == core::RateSnapshotError::resource_limit ? Refusal::limit
                                                                        : Refusal::invalid;
    }
}

void require_store(const SqliteWorkSession &session, const HistoryDayKey &key) {
    need(key.installation.size() <= 4096, Refusal::limit);
    need(!key.installation.isEmpty());
    need((detail::CatalogWriterAccess::verified_release(session) ||
          detail::CatalogWriterAccess::verified_v33(session) ||
          detail::CatalogWriterAccess::verified_v34(session) ||
          detail::CatalogWriterAccess::verified_v35(session) ||
          detail::CatalogWriterAccess::verified_v36(session) ||
          detail::CatalogWriterAccess::verified_v37(session) ||
          detail::CatalogWriterAccess::verified_v38(session)) &&
             session.execute({"SELECT 1 FROM main.subathon_account_installation WHERE "
                              "singleton=1 AND installation_ref=?",
                              {key.installation}})
                     .size() == 1,
         Refusal::unavailable);
}

QVariantList bound(const HistoryDayKey &key) {
    return {key.installation, blob(key.provider), blob(key.configuration),
            day_number(key.requested_day)};
}

struct Stored {
    QByteArray bytes;
    HistoryDayBatch batch;
};
// The size comes first, so that a missing row, a damaged row and too little remaining capacity
// stay different answers.
std::optional<Stored> read(const SqliteWorkSession &session, const HistoryDayKey &key) {
    const auto size = session.execute(
        {QString("SELECT CASE WHEN typeof(batch)='blob' AND length(batch) BETWEEN 1 AND %1 "
                 "THEN length(batch) ELSE 0 END %2")
             .arg(batch_bytes)
             .arg(one_key),
         bound(key)});
    if (size.empty())
        return {};
    const auto bytes = size.front().front().toLongLong();
    need(size.size() == 1 && bytes > 0, Refusal::corrupt);
    session.preflight_result(1, 8 + bytes);
    const auto rows = session.execute({QString("SELECT batch %1").arg(one_key), bound(key)});
    need(rows.size() == 1, Refusal::corrupt);
    auto stored = rows.front().front().toByteArray();
    try {
        auto batch = checked([&] { return Reader(stored).batch(); });
        need(checked([&] { return encode(key, batch); }) == stored);
        return Stored{std::move(stored), std::move(batch)};
    } catch (Refusal) {
        throw Refusal::corrupt;
    }
}
} // namespace

HistoryDayFound find_history_day(const SqliteWorkSession &session, const HistoryDayKey &key) try {
    require_store(session, key);
    (void)requested_date(key);
    if (auto stored = read(session, key))
        return std::move(stored->batch);
    return HistoryDayMissing{};
} catch (Refusal refusal) {
    return refusal;
}

HistoryDayStoreResult store_history_day(const SqliteWorkSession &session, const HistoryDayKey &key,
                                        core::DisplayDay today, const HistoryDayBatch &batch) try {
    require_store(session, key);
    const auto bytes = checked([&] { return encode(key, batch); });
    need(today.ok() && key.requested_day < today);
    // Parsed decimals count towards the logical limit, so prove that a read accepts the bytes.
    (void)checked([&] { return Reader(bytes).batch(); });
    if (const auto stored = read(session, key)) {
        need(stored->bytes == bytes, Refusal::conflict);
        return HistoryDayStored::identical;
    }
    auto values = bound(key);
    values.append(bytes);
    (void)session.execute({"INSERT INTO main.subathon_history_days(installation_ref,provider,"
                           "configuration,requested_day,batch) VALUES(?,?,?,?,?)",
                           values});
    if (session.execute({"SELECT changes()", {}}).front().front().toLongLong() != 1)
        detail::CatalogWriterAccess::refuse_closure(session);
    return HistoryDayStored::staged;
} catch (Refusal refusal) {
    return refusal;
}
} // namespace subathon::server
