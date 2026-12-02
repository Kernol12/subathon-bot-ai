// SPDX-License-Identifier: GPL-3.0-or-later
// API-039 (#1034). For the same cause, the disclosure reads map exactly as the
// execution check does. Oracles: reference-authority-v1-corrections.md Correction 3
// (158.7, 996.6, 996.7, 1034.1, 1034.2), reference-authority-v1 l.143-146 (denied ->
// Denied; missing/unavailable -> Unknown; invalid_data/stale/collision are invalid
// data) and application-service-api-v1 l.229, l.314, l.640 (disclose_denied without
// record; active_hold without details). Rows of the PR #1089 examples table and the
// tests-stage carries R1089-7/V1089-1/C1089-1 (combined rows) and V1089-2 (one case
// per code, origin and path). request_shape stays execution-only (C1089-3): no row
// expects it in disclosure. Never the current implementation.
#include "support/reference_application_adapter_fixture.hpp"
#include <new>
#include <stdexcept>
using namespace reference_adapter_fixture;
namespace {
using F = ReferenceAuthorityFailure;
using P = EffectivePermissionError;
using I = ReferenceInputError;
using S = ApplicationServiceInputError;
using Holds = std::vector<std::optional<std::string>>;
enum class Read { application, holds };
struct Scripted;
using Step = std::function<ReferenceAuthorityResolution(
    Scripted &, const ApplicationReferenceReadView &, const ReferenceAuthorityRequest &)>;

// The authority source port. Call n runs steps[n]; a missing or empty step
// delegates to the actual source over the same read view. `holds` records each
// request's historical hold reference, in call order.
struct Scripted final : ReferenceAuthoritySource {
    SqliteReferenceAuthoritySource actual;
    std::vector<Step> steps;
    Holds holds;
    unsigned calls = 0;
    ReferenceAuthorityResolution resolve(const ApplicationReferenceReadView &v,
                                         const ReferenceAuthorityRequest &r) override {
        holds.push_back(r.historical_hold);
        const auto n = calls++;
        if (n < steps.size() && steps[n])
            return steps[n](*this, v, r);
        return actual.resolve(v, r);
    }
};
// Resolve origin: the source itself throws.
template <class E> Step throws(E failure) {
    return [failure](auto &, const auto &, const auto &) -> ReferenceAuthorityResolution {
        throw failure;
    };
}
// A returned source refusal.
Step returns(F f) {
    return [f](auto &, const auto &, const auto &) { return ReferenceAuthorityResolution{f}; };
}
// Consume origin: the actual source succeeds and the test edits its facts.
Step edited(std::function<void(ReferenceAuthorityFacts &)> edit) {
    return [edit](Scripted &s, const auto &v, const auto &r) {
        auto result = s.actual.resolve(v, r);
        auto *f = std::get_if<ReferenceAuthorityFacts>(&result.value);
        require(f != nullptr, "SETUP: the actual source resolves current facts");
        edit(*f);
        return result;
    };
}
// A registry binding whose timer differs from the request: a known binding scope
// mismatch, which reference-authority-v1 classifies as invalid_data.
Step binding_mismatch() {
    return edited([](auto &f) { f.registry.binding.timer += "-other"; });
}
// An individual deny for the requested operation that still carries the allow's
// grant: a deny entry with a grant is a policy shape failure (invalid_policy,
// effective-permissions-api-v1 l.310), a non-limit permission failure raised inside
// consume. This is the examples table's "invalid_policy from consume" row.
Step deny_with_grant() {
    return edited([](auto &f) {
        auto &entries = f.permission_input.policy.entries;
        const auto &operation = f.permission_input.request.operation;
        const auto it = std::find_if(entries.begin(), entries.end(), [&](const auto &e) {
            return e.origin == PermissionOrigin::individual && e.operation == operation &&
                   e.effect == PermissionEffect::allow;
        });
        require(it != entries.end(), "SETUP: the subject holds an individual read allow");
        auto deny = *it;
        deny.effect = PermissionEffect::deny;
        entries.push_back(deny);
    });
}

// The configuration source port, one per adapter set. Load n runs steps[n];
// otherwise it delegates to the archive. `detached` answers from the archive's
// versions without reading the retained configuration document (M10 only). `calls`
// counts every call of either method, so "never called" means neither was.
using Load = std::function<ReferenceConfigurationResolution()>;
struct Configs final : ReferenceConfigurationSource {
    ReferenceConfigurationArchive archive{versions()};
    std::vector<Load> steps;
    bool detached = false;
    unsigned loads = 0;
    unsigned calls = 0;
    ReferenceConfigurationResolution snapshot(const std::string &r) override {
        ++calls;
        return archive.snapshot(r);
    }
    ReferenceConfigurationResolution load(const ApplicationReferenceReadView &v,
                                          const std::string &r) override {
        ++calls;
        const auto n = loads++;
        if (n < steps.size() && steps[n])
            return steps[n]();
        return detached ? archive.snapshot(r) : archive.load(v, r);
    }
};
// Capture origin: the configuration load throws.
template <class E> Load raises(E failure) {
    return [failure]() -> ReferenceConfigurationResolution { throw failure; };
}
// The configuration load returns an unavailable configuration.
Load unavailable() {
    return [] {
        return ReferenceConfigurationResolution{ReferenceUnavailable{
            ReferenceGate::not_ready, "reference.configuration-unavailable.v1"}};
    };
}

// Retained-document causes, applied to the literal capture after seeding.
enum class Doc { none, srx_absent, sra_absent, event_mismatch, config_mismatch };
template <class Session>
void replace_once(const Session &s, const char *table, const char *ref, const char *old_hex,
                  const char *new_hex) {
    const auto key = QByteArray::fromHex(ref);
    const auto rows =
        s.execute({QString("SELECT document FROM %1 WHERE reference=?").arg(table), {key}});
    require(rows.size() == 1, "SETUP: the literal retained document exists");
    auto document = rows[0][0].toByteArray();
    const auto old = QByteArray::fromHex(old_hex);
    const auto at = document.indexOf(old);
    require(at >= 0 && document.indexOf(old, at + 1) < 0, "SETUP: the field occurs once");
    document.replace(at, old.size(), QByteArray::fromHex(new_hex));
    (void)s.execute(
        {QString("UPDATE %1 SET document=? WHERE reference=?").arg(table), {document, key}});
}
void apply(Database &db, Doc doc) {
    db.work([&](const auto &s) {
        switch (doc) {
        case Doc::none:
            return;
        case Doc::srx_absent: // SRX1 'Y'; its index row refers to it
            (void)s.execute({"DELETE FROM subathon_reference_initial_captures", {}});
            (void)s.execute({"DELETE FROM subathon_retained_contexts WHERE reference=X'59'", {}});
            require(s.execute({"SELECT count(*) FROM subathon_retained_contexts WHERE "
                               "reference=X'59'",
                               {}})[0][0]
                            .toLongLong() == 0,
                    "SETUP: SRX1 is absent");
            return;
        case Doc::sra_absent: // SRX1's arrival reference 'X' becomes the absent 'Z'
            replace_once(s, "subathon_retained_contexts", "59", "5352583100000001590000000158",
                         "535258310000000159000000015a");
            return;
        case Doc::event_mismatch: // SRA1's event id 'E' becomes 'F' (SRX1 keeps 'E')
            replace_once(s, "subathon_retained_contexts", "58", "000000015100000001450000000000",
                         "000000015100000001460000000000");
            return;
        case Doc::config_mismatch: // the retained SRC1's policy revision 'W' becomes 'X'
            replace_once(s, "subathon_retained_configurations", "43",
                         "535243310000000143000000015700", "535243310000000143000000015800");
            return;
        }
    });
}

// The exact failure as a whole "kind:code" token.
const char *code(F f) {
    switch (f) {
    case F::denied:
        return "denied";
    case F::missing:
        return "missing";
    case F::invalid_data:
        return "invalid_data";
    case F::unavailable:
        return "unavailable";
    case F::resource_limit:
        return "resource_limit";
    case F::stale:
        return "stale";
    case F::collision:
        return "collision";
    }
    return "?";
}
const char *code(P p) {
    switch (p) {
    case P::invalid_limits:
        return "invalid_limits";
    case P::input_limit:
        return "input_limit";
    case P::invalid_reference:
        return "invalid_reference";
    case P::invalid_catalog:
        return "invalid_catalog";
    case P::invalid_facts:
        return "invalid_facts";
    case P::invalid_request:
        return "invalid_request";
    case P::invalid_policy:
        return "invalid_policy";
    case P::contradictory_individual:
        return "contradictory_individual";
    case P::invalid_number:
        return "invalid_number";
    case P::facts_unavailable:
        return "facts_unavailable";
    case P::result_limit:
        return "result_limit";
    case P::allocation_failure:
        return "allocation_failure";
    }
    return "?";
}
const char *code(I i) {
    switch (i) {
    case I::invalid_limits:
        return "invalid_limits";
    case I::input_limit:
        return "input_limit";
    case I::invalid_tag:
        return "invalid_tag";
    case I::invalid_reference:
        return "invalid_reference";
    case I::invalid_shape:
        return "invalid_shape";
    case I::invalid_value:
        return "invalid_value";
    case I::invalid_binding:
        return "invalid_binding";
    case I::unsupported_format:
        return "unsupported_format";
    case I::invalid_document:
        return "invalid_document";
    case I::result_limit:
        return "result_limit";
    case I::allocation_failure:
        return "allocation_failure";
    }
    return "?";
}
const char *code(S s) {
    switch (s) {
    case S::invalid_options:
        return "invalid_options";
    case S::invalid_key:
        return "invalid_key";
    case S::invalid_source:
        return "invalid_source";
    case S::collection_limit:
        return "collection_limit";
    case S::invalid_body:
        return "invalid_body";
    case S::invalid_conditional_group:
        return "invalid_conditional_group";
    case S::owned_byte_limit:
        return "owned_byte_limit";
    case S::result_limit:
        return "result_limit";
    }
    return "?";
}
QString token(std::exception_ptr e) {
    if (!e)
        return {};
    try {
        std::rethrow_exception(e);
    } catch (const ReferenceExecutionFailure &x) {
        return QString("execution:") + code(x.code());
    } catch (const ReferenceAuthorityInputFailure &x) {
        return QString("authority-input:") + code(x.code());
    } catch (const EffectivePermissionFailure &x) {
        return QString("permission:") + code(x.code());
    } catch (const ReferenceInputFailure &x) {
        return QString("input:") + code(x.code());
    } catch (const ApplicationServiceInputFailure &x) {
        return QString("service-input:") + code(x.error());
    } catch (const std::bad_alloc &) {
        return "std:bad_alloc";
    } catch (const std::length_error &) {
        return "std:length_error";
    } catch (...) {
    }
    return "other";
}

// The service's access port: the real execution check over its own sources, and
// the real disclosure adapters over the scripted sources. In retained-document
// rows the check is not under test (the E rows are): `fixed` stands in with an
// allowed decision recorded from an unchanged run, so the service reaches the read.
struct Access final : ExecutionAccess {
    ReferenceApplicationAdapters &checker;
    ReferenceApplicationAdapters &reader;
    std::optional<AccessDecision> fixed;
    Witness witness;
    Witness check_witness;
    std::optional<AccessDecision> decision;
    unsigned disclosures = 0;
    Access(ReferenceApplicationAdapters &c, ReferenceApplicationAdapters &r)
        : checker(c), reader(r) {}
    AccessDecision check(const ApplicationReferenceReadView &v,
                         const OriginalApplicationCommand &c) override {
        if (fixed)
            return *fixed;
        decision = check_witness.call([&] { return checker.check(v, c); });
        return *decision;
    }
    bool disclose_application(const ApplicationReferenceReadView &v,
                              const OriginalApplicationCommand &c,
                              const RecordedApplicationBundle &r) override {
        ++disclosures;
        return witness.call([&] { return reader.disclose_application(v, c, r); });
    }
    bool disclose_holds(const ApplicationReferenceReadView &v, const OriginalApplicationCommand &c,
                        const ApplicationHoldActiveSet &h) override {
        ++disclosures;
        return witness.call([&] { return reader.disclose_holds(v, c, h); });
    }
};
struct Setup {
    Read read = Read::application;
    std::vector<Step> reader{};
    std::vector<Load> loads{};
    Doc doc = Doc::none;
    bool detached = false;
    bool second_hold = false;
    bool execution = false; // E rows: the real check runs over the changed documents
    std::vector<Step> checker{};
    std::vector<Load> check_loads{};
};
struct Attempt {
    ApplicationServiceCompletion completion;
    unsigned disclosures = 0;
    unsigned reader_calls = 0;
    unsigned read_loads = 0;
    unsigned check_loads = 0;
    Holds reader_holds;
    QString escaped;
    QString check_escaped;
    std::optional<AccessDecision> decision;
    qsizetype operations = 0;
};
std::optional<AccessDecision> &recorded() {
    static std::optional<AccessDecision> decision;
    return decision;
}
// A second current hold of the same subject and historical command (as API-038).
void seed_second_hold(Database &db) {
    db.work([&](const auto &s) {
        ApplicationHoldDetection h;
        h.cause.hold_ref = "hold2";
        h.cause.source = {{ContributionId{0}}, {7}, "V", std::nullopt, "V", "C", "X"};
        h.cause.command = {{"history", "app"}, historical_command()};
        h.cause.first_observation.persisted_state_token = "S0";
        h.cause.first_observation.annotation = {"opaque.annotation", QByteArray("", 0)};
        h.cause.plan_evidence.plan = ApplicationPlanKey{"P", 1};
        h.cause.plan_evidence.occurrences = {{1, "a", "b", "R", "T", RequestedUnit::milliseconds,
                                              Exact{600000}, 600000, "reference.integer-ms.v1"}};
        h.cause.kind = ApplicationHoldCauseKind::unresolved_policy;
        h.cause.missing_policy_reason = "independent.fixture.hold";
        h.request = {"detection2",
                     std::nullopt,
                     "version2",
                     h.cause.first_observation,
                     {"opaque.audit", QByteArray("", 0)}};
        require(SqliteApplicationHoldStore(s).record_detection(h).disposition ==
                    SqliteHoldMutationDisposition::recorded,
                "SETUP: a second independent current hold");
    });
}
// One real service attempt over the seeded historical record (application) or
// current holds (holds).
Attempt attempt(const Setup &x) {
    Database db;
    seed_history(db, x.read == Read::holds);
    if (x.second_hold)
        seed_second_hold(db);
    apply(db, x.doc);
    Configs check_config;
    check_config.steps = x.check_loads;
    Configs read_config;
    read_config.steps = x.loads;
    read_config.detached = x.detached;
    Scripted check_source;
    check_source.steps = x.checker;
    Scripted read_source;
    read_source.steps = x.reader;
    Sampler sampler;
    Entropy entropy;
    ReferenceApplicationAdapters check_adapters(check_config, check_source, sampler, entropy, {});
    ReferenceApplicationAdapters read_adapters(read_config, read_source, sampler, entropy, {});
    Access access(check_adapters, read_adapters);
    if (x.doc != Doc::none && !x.execution) {
        require(recorded().has_value(), "SETUP: an allowed decision was recorded");
        access.fixed = recorded();
    }
    Ports ports(check_adapters);
    ApplicationServicePorts p{access, ports, ports, ports, ports};
    OriginalApplicationService service(db.writer, p);
    std::optional<ApplicationServiceCompletion> result;
    require(service.enqueue(command(), [&](auto v) { result = std::move(v); }).error ==
                StorageError::none,
            "Service admits the command");
    require(QTest::qWaitFor([&] { return result.has_value(); }, 10000), "Service completes");
    Attempt out{*result,
                access.disclosures,
                read_source.calls,
                read_config.calls,
                check_config.calls,
                read_source.holds,
                token(access.witness.error),
                token(access.check_witness.error),
                access.decision};
    db.work([&](const auto &s) {
        out.operations =
            s.execute({"SELECT count(*) FROM subathon_app_operations", {}})[0][0].toLongLong();
    });
    return out;
}
qsizetype seeded(Read read) { return read == Read::application ? 1 : 0; }

// Expected outcome of one disclosure row. An empty `escape` means the read answers
// false: disclose_denied without record, or active_hold without details, committed.
struct Expect {
    QString escape{};
    std::optional<unsigned> reader{};
    std::optional<unsigned> loads{};
    std::optional<Holds> holds{};
};
struct Row {
    QString name;
    Setup setup;
    Expect expect;
};
void verify(const Attempt &a, Read read, const Expect &e) {
    require(a.disclosures == 1, "The service reached the disclosure read once");
    if (e.reader)
        require(a.reader_calls == *e.reader, "The authority source was called as expected");
    if (e.loads)
        require(a.read_loads == *e.loads, "The configuration source was called as expected");
    if (e.holds)
        require(a.reader_holds == *e.holds, "Hold members were read in store order");
    const auto &c = a.completion;
    if (e.escape.isEmpty()) {
        require(a.escaped.isEmpty(), "A refusal is a disclosure answer, not an escaping failure");
        require(c.transaction == TransactionOutcome::committed && c.work_error == WorkError::none &&
                    c.response,
                "The refusal commits a normal response, never a rollback (503)");
        if (read == Read::application)
            require(c.response->disposition == ApplicationServiceDisposition::disclose_denied,
                    "Application read answers disclose_denied");
        else
            require(c.response->disposition == ApplicationServiceDisposition::active_hold &&
                        !std::get<ApplicationActiveHoldPayload>(c.response->payload).holds,
                    "Hold read answers active_hold without details");
    } else {
        require(a.escaped == e.escape, "The exact failure leaves the disclosure read");
        require(c.transaction == TransactionOutcome::rolled_back &&
                    c.work_error == WorkError::work_exception && !c.response,
                "The failure rolls back with no response, never a disclosure answer");
    }
    require(a.operations == seeded(read), "No operation record from the attempt");
}

const QString invalid = "execution:invalid_data";
// Rows run on both paths; H rows on holds only.
std::vector<Row> rows() {
    std::vector<Row> out;
    const auto both = [&](QString name, Setup s, Expect e) {
        for (const auto read : {Read::application, Read::holds}) {
            s.read = read;
            out.push_back({name.arg(read == Read::application ? "application" : "holds"), s, e});
        }
    };
    // O2 (Correction 3; 996.7): missing SRX1/SRA1 or an unavailable configuration.
    both("M1 %1 SRX1 absent", {.doc = Doc::srx_absent}, {.reader = 0});
    both("M3 %1 SRA1 absent", {.doc = Doc::sra_absent}, {.reader = 0});
    both("M7 %1 load returns ReferenceUnavailable", {.loads = {unavailable()}},
         {.reader = 0, .loads = 1});
    // 1034.1.2/1034.2 (c), unchanged: disclosure does not read the configuration
    // document, so a mismatched one changes nothing; a returned denial answers.
    both("M10 %1 configuration document mismatched",
         {.reader = {returns(F::denied)}, .doc = Doc::config_mismatch, .detached = true},
         {.reader = 1, .loads = 1});
    // C1089-1: a source mismatch is invalid data before the configuration source is
    // ever called (C0, the mismatch alone, is subsumed by C1: R1034T-3).
    const std::pair<const char *, Load> combined[] = {
        {"C1 %1 mismatch and returned ReferenceUnavailable", unavailable()},
        {"C2 %1 mismatch and thrown denied", raises(ReferenceAuthorityInputFailure(F::denied))},
        {"C3 %1 mismatch and thrown missing", raises(ReferenceAuthorityInputFailure(F::missing))},
        {"C4 %1 mismatch and thrown unavailable",
         raises(ReferenceAuthorityInputFailure(F::unavailable))},
        {"C5 %1 mismatch and thrown facts_unavailable",
         raises(EffectivePermissionFailure(P::facts_unavailable))},
        {"C6 %1 mismatch and thrown input_limit", raises(ReferenceInputFailure(I::input_limit))}};
    for (const auto &[name, load] : combined)
        both(name, {.loads = {load}, .doc = Doc::event_mismatch}, {invalid, 0, 0});
    // O3: thrown ReferenceAuthorityInputFailure.
    both("T1c %1 capture thrown denied",
         {.loads = {raises(ReferenceAuthorityInputFailure(F::denied))}}, {.reader = 0});
    for (const auto f : {F::invalid_data, F::stale, F::collision})
        both(QString("T3 %1 resolve thrown ") + code(f),
             {.reader = {throws(ReferenceAuthorityInputFailure(f))}}, {invalid, 1});
    both("T3x %1 capture thrown invalid_data",
         {.loads = {raises(ReferenceAuthorityInputFailure(F::invalid_data))}}, {invalid, 0});
    both("T3c %1 consume binding mismatch", {.reader = {binding_mismatch()}}, {invalid, 1});
    for (const auto f : {F::missing, F::unavailable})
        both(QString("T4 %1 capture thrown ") + code(f),
             {.loads = {raises(ReferenceAuthorityInputFailure(f))}}, {.reader = 0});
    // O4: non-limit failures become invalid data; facts_unavailable is Unknown.
    for (const auto p :
         {P::invalid_limits, P::invalid_reference, P::invalid_catalog, P::invalid_facts,
          P::invalid_request, P::invalid_policy, P::contradictory_individual, P::invalid_number})
        both(QString("P1 %1 resolve thrown ") + code(p),
             {.reader = {throws(EffectivePermissionFailure(p))}}, {invalid, 1});
    both("P1c %1 consume invalid_policy (deny with grant)", {.reader = {deny_with_grant()}},
         {invalid, 1});
    both("P1x %1 capture thrown invalid_policy",
         {.loads = {raises(EffectivePermissionFailure(P::invalid_policy))}}, {invalid, 0});
    both("P2 %1 capture thrown facts_unavailable",
         {.loads = {raises(EffectivePermissionFailure(P::facts_unavailable))}}, {.reader = 0});
    for (const auto i :
         {I::invalid_limits, I::invalid_tag, I::invalid_reference, I::invalid_shape,
          I::invalid_value, I::invalid_binding, I::unsupported_format, I::invalid_document})
        both(QString("P3 %1 capture thrown ") + code(i),
             {.loads = {raises(ReferenceInputFailure(i))}}, {invalid, 0});
    both("P3x %1 resolve thrown invalid_document",
         {.reader = {throws(ReferenceInputFailure(I::invalid_document))}}, {invalid, 1});
    for (const auto s : {S::invalid_options, S::invalid_key, S::invalid_source, S::invalid_body,
                         S::invalid_conditional_group})
        both(QString("P4 %1 capture thrown ") + code(s),
             {.loads = {raises(ApplicationServiceInputFailure(s))}}, {invalid, 0});
    // R1 controls missing from API-038 (V1089-2): a returned refusal answers false.
    out.push_back({"R1 holds returned missing", {Read::holds, {returns(F::missing)}}, {{}, 1}});
    out.push_back({"R1 application returned unavailable",
                   {Read::application, {returns(F::unavailable)}},
                   {{}, 1}});
    // 996.6: inability at the capture origin escapes unchanged.
    both("I1 %1 capture thrown resource_limit",
         {.loads = {raises(ReferenceAuthorityInputFailure(F::resource_limit))}},
         {"authority-input:resource_limit", 0});
    for (const auto p : {P::input_limit, P::result_limit, P::allocation_failure})
        both(QString("I2 %1 capture thrown ") + code(p),
             {.loads = {raises(EffectivePermissionFailure(p))}},
             {QString("permission:") + code(p), 0});
    for (const auto i : {I::input_limit, I::result_limit, I::allocation_failure})
        both(QString("I3 %1 capture thrown ") + code(i),
             {.loads = {raises(ReferenceInputFailure(i))}}, {QString("input:") + code(i), 0});
    for (const auto s : {S::collection_limit, S::owned_byte_limit, S::result_limit})
        both(QString("I3 %1 capture thrown service ") + code(s),
             {.loads = {raises(ApplicationServiceInputFailure(s))}},
             {QString("service-input:") + code(s), 0});
    // Hold sets (reference-authority-v1 l.137-138): every member read, none disclosed.
    const Holds two{"hold", "hold2"};
    out.push_back({"H1 holds first denied, second authorized",
                   {Read::holds,
                    {throws(ReferenceAuthorityInputFailure(F::denied)), {}},
                    {},
                    Doc::none,
                    false,
                    true},
                   {{}, 2, {}, two}});
    out.push_back({"H2 holds first unavailable configuration, second thrown invalid_data",
                   {Read::holds,
                    {throws(ReferenceAuthorityInputFailure(F::invalid_data))},
                    {unavailable(), {}},
                    Doc::none,
                    false,
                    true},
                   {invalid, 1, 2, Holds{"hold2"}}});
    out.push_back({"H3 holds first denied, second thrown resource_limit",
                   {Read::holds,
                    {throws(ReferenceAuthorityInputFailure(F::denied)),
                     throws(ReferenceAuthorityInputFailure(F::resource_limit))},
                    {},
                    Doc::none,
                    false,
                    true},
                   {"authority-input:resource_limit", 2, {}, two}});
    // V1096-1 (996.6, Correction 3): an allocator exception thrown by the borrowed
    // authority source is that dependency's own inability. Execution preserves it
    // (E-A rows), so disclosure lets the original exception escape too, never the
    // adapter's own input:allocation_failure.
    both("A1 %1 resolve thrown std::bad_alloc", {.reader = {throws(std::bad_alloc())}},
         {"std:bad_alloc", 1});
    both("A2 %1 resolve thrown std::length_error",
         {.reader = {throws(std::length_error("source"))}}, {"std:length_error", 1});
    return out;
}
const std::vector<Row> &table() {
    static const auto t = rows();
    return t;
}

// E rows (parity controls): the same causes through the execution check. Unknown
// and Denied answer `denied` with no disclosure read; invalid data rolls back.
struct ExecutionRow {
    QString name;
    Setup setup;
    QString outcome{}; // "unknown", "denied", or the escaping token
    std::optional<unsigned> loads{};
};
std::vector<ExecutionRow> execution_rows() {
    return {
        {"E-M1 SRX1 absent", {.doc = Doc::srx_absent, .execution = true}, "unknown", {}},
        {"E-M3 SRA1 absent", {.doc = Doc::sra_absent, .execution = true}, "unknown", {}},
        {"E-M7 load returns ReferenceUnavailable", {.check_loads = {unavailable()}}, "unknown", 1},
        {"E-T1 resolve thrown denied",
         {.checker = {throws(ReferenceAuthorityInputFailure(F::denied))}},
         "denied",
         {}},
        {"E-T3 resolve thrown invalid_data",
         {.checker = {throws(ReferenceAuthorityInputFailure(F::invalid_data))}},
         invalid,
         {}},
        {"E-P1 resolve thrown invalid_policy",
         {.checker = {throws(EffectivePermissionFailure(P::invalid_policy))}},
         invalid,
         {}},
        {"E-P3 capture thrown invalid_document",
         {.check_loads = {raises(ReferenceInputFailure(I::invalid_document))}},
         invalid,
         1},
        {"E-C1 mismatch and returned ReferenceUnavailable",
         {.doc = Doc::event_mismatch, .execution = true, .check_loads = {unavailable()}},
         invalid,
         0},
        {"E-M10 configuration document mismatched",
         {.doc = Doc::config_mismatch, .execution = true},
         invalid,
         0},
        {"E-A1 resolve thrown std::bad_alloc",
         {.checker = {throws(std::bad_alloc())}},
         "std:bad_alloc",
         {}},
        {"E-A2 resolve thrown std::length_error",
         {.checker = {throws(std::length_error("source"))}},
         "std:length_error",
         {}},
    };
}
const std::vector<ExecutionRow> &execution_table() {
    static const auto t = execution_rows();
    return t;
}
} // namespace

class ApplicationAccessDisclosureParityTests final : public QObject {
    Q_OBJECT
  private slots:
    void initTestCase() {
        qt_test_support::fail_on_sql_warnings();
        scenario([] {
            const auto a = attempt({});
            require(a.decision && std::holds_alternative<ApplicationAccessAllowed>(*a.decision),
                    "SETUP: the unchanged execution check allows");
            recorded() = a.decision;
        });
    }
    void init() { qt_test_support::fail_on_sql_warnings(); }

    void disclosureMapsAsExecution_data() {
        QTest::addColumn<int>("row");
        for (std::size_t i = 0; i < table().size(); ++i)
            QTest::newRow(qPrintable(table()[i].name)) << int(i);
    }
    void disclosureMapsAsExecution() {
        QFETCH(int, row);
        scenario([&] {
            const auto &r = table()[std::size_t(row)];
            verify(attempt(r.setup), r.setup.read, r.expect);
        });
    }

    void executionParity_data() {
        QTest::addColumn<int>("row");
        for (std::size_t i = 0; i < execution_table().size(); ++i)
            QTest::newRow(qPrintable(execution_table()[i].name)) << int(i);
    }
    void executionParity() {
        QFETCH(int, row);
        scenario([&] {
            const auto &r = execution_table()[std::size_t(row)];
            const auto a = attempt(r.setup);
            require(a.disclosures == 0 && a.reader_calls == 0,
                    "No disclosure read after the check");
            if (r.loads)
                require(a.check_loads == *r.loads,
                        "The check called the configuration source as expected");
            const auto &c = a.completion;
            if (r.outcome == "unknown" || r.outcome == "denied") {
                require(a.check_escaped.isEmpty() && a.decision, "The check decides");
                require(r.outcome == "unknown"
                            ? std::holds_alternative<ApplicationAccessUnknown>(*a.decision)
                            : std::holds_alternative<ApplicationAccessDenied>(*a.decision),
                        "The check's exact decision");
                require(c.transaction == TransactionOutcome::committed &&
                            c.work_error == WorkError::none && c.response &&
                            c.response->disposition == ApplicationServiceDisposition::denied,
                        "A refused check answers denied");
            } else {
                require(a.check_escaped == r.outcome, "The exact failure leaves the check");
                require(c.transaction == TransactionOutcome::rolled_back &&
                            c.work_error == WorkError::work_exception && !c.response,
                        "Invalid data rolls back with no response");
            }
            require(a.operations == 1, "Only the seeded record exists");
        });
    }
};
QTEST_GUILESS_MAIN(ApplicationAccessDisclosureParityTests)
#include "application_access_disclosure_parity_tests.moc"
