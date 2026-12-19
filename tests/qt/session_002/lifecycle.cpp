// SPDX-License-Identifier: GPL-3.0-or-later
#include "host.hpp"
using namespace session_002;
using Check = std::function<void(Host &)>;
Q_DECLARE_METATYPE(Check)

class LifecycleTests final : public QObject {
    Q_OBJECT
    static void row(const char *name, Check check) { QTest::newRow(name) << check; }
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }
    void lifecycle_data() {
        QTest::addColumn<Check>("check");
        // LC 429–436,626–631 and N 108–129. Literal expiries, including both signed edges.
        row("normal", [](Host &h) {
            h.seed({});
            QVERIFY(h.credential(86401000));
        });
        row("remember", [](Host &h) {
            h.issue.retention = Ret::remembered;
            QVERIFY(h.credential(2592001000) && h.page({"S", "T"}));
        });
        row("policy", [](Host &h) {
            h.policy.normal_ms = 2000;
            QVERIFY(h.credential(3000));
        });
        row("unused", [](Host &h) {
            h.policy.remembered_ms = 0;
            QVERIFY(h.refused(h.issue, F::invalid_stored_data));
        });
        row("empty-revision", [](Host &h) {
            h.policy.revision_ref.clear();
            QVERIFY(h.refused(h.issue, F::invalid_stored_data));
        });
        for (auto duration : {UINT64_MAX, UINT64_MAX - 1, std::uint64_t(0)})
            QTest::addRow("min-%llu", static_cast<unsigned long long>(duration))
                << Check([=](Host &h) {
                       h.at(INT64_MIN);
                       h.facts.accepted.accepted_utc_ms = INT64_MIN;
                       h.policy.normal_ms = duration;
                       if (!duration) {
                           QVERIFY(h.refused(h.issue, F::invalid_stored_data));
                           return;
                       }
                       QVERIFY(h.credential(duration == UINT64_MAX ? INT64_MAX : INT64_MAX - 1));
                   });
        row("max", [](Host &h) {
            h.at(9223372036768375807);
            h.facts.accepted.accepted_utc_ms = h.exec->now;
            QVERIFY(h.credential(INT64_MAX));
        });
        row("overflow", [](Host &h) {
            h.at(9223372036768375808);
            h.facts.accepted.accepted_utc_ms = h.exec->now;
            QVERIFY(h.refused(h.issue, F::expiry_not_representable));
        });
        // LC 373–381,493–499,650 and SR 225–235. Separate observations on either side of expiry.
        for (auto ret : {Ret::normal, Ret::remembered}) {
            for (int delta : {-1, 0, 1})
                QTest::addRow("expiry-%d-%d", int(ret), delta) << Check([=](Host &h) {
                    h.base.expires_utc_ms = ret == Ret::normal ? 86401000 : 2592001000;
                    auto other = h.base;
                    other.digest.fill(2);
                    other.session_ref = "U";
                    other.expires_utc_ms = INT64_MAX;
                    h.seed({physical(h.base, ret), physical(other)});
                    h.at(h.base.expires_utc_ms + delta);
                    if (delta >= 0) {
                        QVERIFY(h.refused(h.inspect, F::authentication_required));
                        h.inspect.actor.original_digest = other.digest;
                    }
                    QVERIFY(h.page({"S", "U"}, {}, delta < 0 ? "S" : "U"));
                    QVERIFY(h.reply<Page>()->sessions[0].state ==
                            (delta < 0 ? State::active : State::expired));
                });
            for (int change : {0, 1, 2})
                QTest::addRow("epoch-%d-%d", int(ret), change) << Check([=](Host &h) {
                    h.seed({physical(h.base, ret)});
                    if (!change) {
                        QVERIFY(h.page({"S"}));
                        return;
                    }
                    corrupt(h.db.path,
                            {change == 1
                                 ? "UPDATE subathon_accounts SET session_epoch_ref=X'47'"
                                 : "UPDATE subathon_accounts SET application_access_enabled=0"});
                    QVERIFY(h.refused(h.inspect, F::authentication_required) && !h.exec->calls);
                });
        }
        // LC 438–443,632–633, SR 232–235. Sensitive guard uses the real resolver on the new digest.
        for (int t : {300999, 301000, 301001})
            QTest::addRow("fresh-%d", t) << Check([=](Host &h) {
                h.at(t);
                QVERIFY(h.credential(86401000, true));
                AccountSessionResolution result;
                h.work([&](auto s) {
                    SqliteAccountSessionUnit u(s, {});
                    result = resolve_current_account_session({"I", h.d1}, true, u, *h.exec);
                });
                if (t == 301001)
                    QVERIFY(std::get_if<SessionFailure>(&result) &&
                            std::get<SessionFailure>(result) ==
                                SessionFailure::fresh_authentication_required);
                else
                    QVERIFY(std::get_if<ResolvedAccountSession>(&result) &&
                            std::get<ResolvedAccountSession>(result).fresh);
                h.inspect.actor.original_digest = h.d1;
                QVERIFY(h.page({"S"}));
            });
        // N 63–85, LC 392–398. No nonself disclosure or renewal in MVP.
        row("reauth", [](Host &h) {
            QVERIFY(h.refused(ReauthenticateAccountSession{h.actor, "t"}, F::unavailable));
        });
        row("other-view", [](Host &h) {
            h.inspect.target_account_ref = "B";
            QVERIFY(h.refused(h.inspect, F::unavailable) && !h.pages);
        });
        row("other-end", [](Host &h) {
            h.revoke.target_account_ref = "B";
            QVERIFY(h.refused(h.revoke, F::unavailable) && !h.selected);
        });
        // LC 392–412,456–464,651, AS 593–594. Current owner session U selects S.
        for (auto kind : {"rotated", "stale", "absent-target", "revoked", "expired", "old-epoch"})
            row(kind, [=](Host &h) {
                h.fault = kind;
                h.at(301001);
                h.other();
                auto target = h.base;
                target.digest = h.d1;
                target.record_revision_ref = "V";
                if (h.fault == "revoked")
                    target.state = SessionRecordState::revoked;
                if (h.fault == "expired")
                    target.expires_utc_ms = 2000;
                if (h.fault == "old-epoch")
                    target.account_epoch_ref = "G";
                h.seed({physical(target), h.image()[2][1]});
                if (h.fault == "stale") {
                    h.fault = "cas";
                    QVERIFY(h.refused(h.revoke, F::stale_session, 1, 0, 1));
                    return;
                }
                if (h.fault == "absent-target") {
                    h.revoke.target_session_ref = "X";
                    QVERIFY(h.refused(h.revoke, F::selected_target_missing));
                    return;
                }
                auto want = h.image();
                target.state = SessionRecordState::revoked;
                if (h.fault != "revoked")
                    target.record_revision_ref = "Q";
                want[2][0] = physical(target);
                QVERIFY(h.call(h.revoke));
                auto m = h.reply<SessionRevocationMetadata>();
                QVERIFY(m && m->session_ref == "S" &&
                        m->record_revision_ref == target.record_revision_ref && h.image() == want &&
                        !h.emissions && h.writes == (h.fault != "revoked"));
            });
        row("repeat-logout", [](Host &h) {
            h.at(301001);
            QVERIFY(h.call(h.logout));
            h.identities = h.writes = 0;
            QVERIFY(h.refused(h.logout, F::authentication_required));
        });
        // LC 257–265,382–391,636–637,655. LA 411–418 real login lineage is in T2.
        row("reset", [](Host &h) {
            h.facts.authenticator_revision_ref = "N";
            QVERIFY(h.refused(h.issue, F::stale_authentication));
        });
        row("upgraded", [](Host &h) {
            h.at(1001);
            h.facts.authenticator_revision_ref = h.facts.accepted.authenticator_revision_ref = "N";
            corrupt(h.db.path, {"UPDATE subathon_local_credentials SET revision_ref=X'4e'"});
            QVERIFY(h.credential(86401001));
        });
        row("restore", [](Host &h) {
            h.facts.installation.session_epoch_ref = "H";
            QVERIFY(h.refused(h.issue, F::stale_authentication));
        });
        row("restored-actor", [](Host &h) {
            corrupt(h.db.path,
                    {"UPDATE subathon_account_installation SET session_epoch_ref=X'48'"});
            QVERIFY(h.refused(h.inspect, F::authentication_required));
        });
        row("inclusive", [](Host &h) {
            h.at(301000);
            QVERIFY(h.credential(86701000));
        });
        row("too-old", [](Host &h) {
            h.at(301001);
            QVERIFY(h.refused(h.issue, F::stale_authentication));
        });
        row("early", [](Host &h) {
            h.at(999);
            QVERIFY(h.refused(h.issue, F::unavailable));
        });
        // LC 638,640–641. Both original digests are admitted before writer dispatch.
        for (int second : {0, 1, 2})
            QTest::addRow("queued-%d", second) << Check([=](Host &h) {
                bool logout = second == 1;
                auto want = h.image();
                auto r = h.base;
                r.record_revision_ref = "Q";
                if (logout)
                    r.state = SessionRecordState::revoked;
                else
                    r.digest = h.d1;
                want[2][0] = physical(r);
                QVERIFY(h.post(h.prepare(logout ? Cmd(h.logout) : Cmd(h.rotate))));
                QVERIFY(h.post(h.prepare(second == 0 ? Cmd(h.revoke)
                                         : logout    ? Cmd(h.rotate)
                                                     : Cmd(h.inspect))) &&
                        h.wait(2));
                QVERIFY(h.first->reply && h.last->failure == F::authentication_required &&
                        !h.last->reply && h.image() == want && h.writes == 1 && h.identities == 1 &&
                        native.draws == unsigned(!logout) && h.emissions == !logout);
            });
        row("replay", [](Host &h) { QVERIFY(h.page({"S"}) && h.page({"S"}) && h.actors == 2); });
        // LC 642,406–408 and AS 363–368,418–422. One draw, no adoption.
        row("own-digest", [](Host &h) {
            native.fill = 0;
            QVERIFY(h.refused(h.rotate, F::unavailable, 1, 1, 1));
        });
        row("other-digest", [](Host &h) {
            h.base.digest = h.d1;
            h.seed({physical(h.base)});
            QVERIFY(h.refused(h.issue, F::unavailable, 1, 1, 1));
        });
        row("collision", [](Host &h) {
            h.new_key = "S";
            QVERIFY(h.refused(h.issue, F::unavailable, 1, 1, 1));
        });
        for (auto kind : {"duplicate", "malformed", "same-success"})
            row(kind, [=](Host &h) {
                h.fault = kind;
                h.revision = h.fault == "malformed" ? "" : "R";
                const bool refused = h.refused(
                    h.rotate, h.fault == "duplicate" ? F::unavailable : F::invalid_stored_data, 1);
                AccountSessionRead<CompleteSessionFacts> seen;
                h.work([&](auto s) {
                    seen = SqliteAccountSessionUnit(s, {}).read_selected("I", "A", "S");
                });
                auto p = std::get_if<CompleteSessionFacts>(&seen);
                QVERIFY(refused && p && physical(p->session) == physical(h.base));
            });
        // LC 476–499,652–654,657. Two rows and a cursor cost 70 + 43 extra snapshot bytes.
        for (auto kind : {"page", "end", "insert", "probe", "three", "two"})
            row(kind, [=](Host &h) {
                h.keys({"a", "b", "c"});
                h.fault = kind;
                if (h.fault == "probe") {
                    QVERIFY(h.refused(h.inspect, F::invalid_stored_data));
                    return;
                }
                if (h.fault == "three" || h.fault == "two")
                    h.limits.result_bytes = 113;
                if (h.fault == "three") {
                    h.inspect.page_size = 3;
                    QVERIFY(h.refused(h.inspect, F::resource_limit));
                    return;
                }
                QVERIFY(h.page({"a", "b"}, "b", "a") && h.probes == 3);
                h.inspect.after_session_ref = h.fault == "end" ? "z" : "b";
                if (h.fault == "insert") {
                    h.work([](auto s) {
                        for (auto key : {"aa", "d"})
                            (void)s.execute(
                                {"INSERT INTO subathon_account_sessions VALUES"
                                 "(X'49',X'41',?,X'45',X'46',X'52',1,?,0,0,1000,1000,86401000)",
                                 {blob(key), QByteArray(32, *key)}});
                    });
                    QVERIFY(h.page({"c", "d"}));
                    h.inspect.after_session_ref.reset();
                    QVERIFY(h.page({"a", "aa"}, "aa", "a") && h.actors == 3);
                } else if (h.fault == "end")
                    QVERIFY(h.page({}));
                else
                    QVERIFY(h.page({"c"}) && h.actors == 2);
            });
        row("binary", [](Host &h) {
            Text zero(1, 0), prefix("A\0", 2), high(1, char(255));
            h.keys({zero, "A", prefix, high});
            QVERIFY(h.page({zero, "A"}, "A", zero));
            h.inspect.after_session_ref = "A";
            QVERIFY(h.page({prefix, high}));
        });
        for (int k : {0, 1, 2, 3})
            QTest::addRow("page-state-%d", k) << Check([=](Host &h) {
                h.other();
                h.inspect.actor = h.revoke.actor;
                h.at(2000);
                auto r = h.base;
                r.expires_utc_ms = 2000;
                if (k == 2) {
                    r.expires_utc_ms = 3000;
                    r.authenticated_utc_ms = 2001;
                }
                if (k == 1 || k == 3)
                    r.state = SessionRecordState::revoked;
                h.seed({physical(r), h.image()[2][1]});
                if (k < 2)
                    h.fault = "bad-page";
                if (k == 3)
                    QVERIFY(h.page({"S", "U"}, {}, "U") &&
                            h.reply<Page>()->sessions[0].state == State::revoked);
                else
                    QVERIFY(h.refused(h.inspect, k == 2 ? F::unavailable : F::invalid_stored_data));
            });
        // LC 529–548,643–645. Preserve actual transaction truth under each fault.
        for (auto kind : {"sql", "lost", "cleanup", "after", "absent", "wrong", "foreign"})
            row(kind, [=](Host &h) {
                h.fault = kind;
                auto want = h.image();
                if (h.fault == "foreign") {
                    h.fault = "save";
                    QVERIFY(h.page({"S"}) && h.foreign);
                    h.fault = kind;
                }
                bool cleanup = h.fault == "cleanup", unknown = cleanup || h.fault == "lost",
                     sql = h.fault == "sql";
                if (unknown) {
                    using Fault = testing::WorkControlFault;
                    QVERIFY(testing::SqliteWriterWorkAccess::inject_next_control_ack_loss(
                                h.db.writer, cleanup ? Fault::lose_next_rollback_ack
                                                     : Fault::lose_next_commit_ack) ==
                            StorageError::none);
                    if (cleanup)
                        h.policy.normal_ms = 0;
                }
                QVERIFY(h.post(h.prepare(h.issue)));
                if (unknown)
                    QVERIFY(h.db.writer.enqueue_work([](auto) { return QVariant(1); },
                                                     [&](auto r) { h.queued = r; }) ==
                            StorageError::none);
                QVERIFY(h.wait(h.fault == "foreign" ? 2 : 1));
                if (!cleanup && !sql) {
                    auto r = h.base;
                    r.session_ref = "T";
                    r.record_revision_ref = "Q";
                    r.digest = h.d1;
                    want[2].append(physical(r));
                }
                QVERIFY(h.image() == want && !h.last->reply && !h.emissions && !h.pub->calls);
                if (unknown)
                    QVERIFY(h.last->transaction == Tx::outcome_unknown &&
                            h.last->work_error == WorkError::uncertain_outcome &&
                            QTest::qWaitFor([&] { return bool(h.queued); }) &&
                            h.queued->transaction == Tx::not_started &&
                            h.queued->error == WorkError::writer_unavailable);
                else if (sql)
                    QVERIFY(h.last->transaction == Tx::rolled_back &&
                            h.last->work_error == WorkError::sql_failure);
                else
                    QVERIFY(h.last->transaction == Tx::committed &&
                            (h.fault == "after" ? h.last->work_error == WorkError::work_exception
                                                : h.last->failure == F::unavailable));
            });
        // LC 563–585,598–606,646–647 and SC 208–212. Independent publication after commit.
        row("last-ms", [](Host &h) {
            h.pub->now = 86400999;
            QVERIFY(h.credential(86401000));
        });
        for (auto kind : {"at", "later", "before", "unavailable", "scope", "unknown", "invalid",
                          "throw", "not-requested", "suppressed"})
            row(kind, [=](Host &h) {
                h.fault = kind;
                h.pub->unavailable = h.fault == "unavailable";
                h.pub->now = h.fault == "at"       ? 86401000
                             : h.fault == "later"  ? 86401001
                             : h.fault == "before" ? 999
                                                   : 1000;
                bool hand = h.pub->now == 1000 && !h.pub->unavailable && h.fault != "scope";
                auto want = h.image();
                auto r = h.base;
                r.digest = h.d1;
                r.session_ref = "T";
                r.record_revision_ref = "Q";
                want[2].append(physical(r));
                QVERIFY(h.call(h.issue) && h.image() == want && h.emissions == hand &&
                        h.exec->calls == 1 && h.pub->calls == (h.fault != "scope") &&
                        h.last->transaction == Tx::committed && !h.last->reply &&
                        h.last->failure == F::unavailable &&
                        h.last->publication == (hand ? Pub::delivery_unknown : Pub::suppressed) &&
                        (!hand || native.wiped));
            });
        row("lost-reply", [](Host &h) {
            h.seed({});
            QVERIFY(h.credential(86401000));
            h.last.reset();
            h.first.reset();
            h.facts.accepted.attempt_ref = h.issue.accepted_attempt_ref = "u";
            h.new_key = "U";
            native.fill = 0;
            QVERIFY(h.call(h.issue) && h.reply<Meta>() && h.emissions == 2);
            h.revoke.target_session_ref = "T";
            h.revision = "V";
            QVERIFY(h.page({"T", "U"}, {}, "U") && h.call(h.revoke) && h.emissions == 2);
            QVERIFY(h.page({"T", "U"}, {}, "U") &&
                    h.reply<Page>()->sessions[0].state == State::revoked &&
                    h.reply<Page>()->sessions[1].state == State::active);
        });
        // SR 21–50,59–65,331–333 and LC 338–349. Exercise full values and negative controls.
        row("vector", [](Host &h) {
            auto hex = bytes(h.d1).toHex();
            auto changed = hex;
            changed[0] = '0';
            const QByteArray token(64, 'f');
            auto miss = token;
            miss[0] = 'e';
            QVERIFY(token != miss && token != token.chopped(1) && token != token.toUpper());
            QVERIFY(hex != changed && hex != hex.chopped(1) && hex != hex.toUpper() &&
                    h.credential(86401000));
        });
        row("native", [](Host &h) {
            native.random = true;
            QVERIFY(h.call(h.issue) && h.reply<Meta>() && h.emissions == 1 &&
                    native.initializations && native.draws == 1 && !native.bad_size &&
                    native.hashes == 1);
        });
        row("init-failure", [](Host &h) {
            native.fail_init = true;
            QVERIFY(h.refused(h.issue, F::unavailable, 1) && native.initializations);
        });
        row("hash-failure", [](Host &h) {
            native.fail_hash = true;
            QVERIFY(h.refused(h.issue, F::unavailable, 1, 1) && native.hashes == 1);
        });
        // N 155–176, S 349,359 and LC 485–488,563–585. Scan every reply, Qt diagnostic and stored column.
        for (auto kind :
             {"audit-issue", "audit-rotate", "audit-failure", "audit-loss", "audit-revoke"})
            row(kind, [=](Host &h) {
                QVERIFY(leak("x" + Text(32, char(255))) && leak("x" + Text(64, 'f')));
                Text k = kind;
                if (k == "audit-failure") {
                    native.fail_hash = true;
                    QVERIFY(h.refused(h.issue, F::unavailable, 1, 1));
                } else if (k == "audit-loss") {
                    h.fault = "unknown";
                    QVERIFY(h.call(h.issue) && h.emissions == 1 && !h.last->reply);
                } else if (k == "audit-revoke") {
                    QVERIFY(h.call(h.revoke) && !h.emissions &&
                            h.reply<SessionRevocationMetadata>());
                } else {
                    QVERIFY(h.credential(86401000, k == "audit-rotate"));
                    if (k == "audit-rotate")
                        h.inspect.actor.original_digest = h.d1;
                }
                if (k != "audit-revoke")
                    QVERIFY(h.page(k == "audit-issue" || k == "audit-loss"
                                       ? std::vector<Text>{"S", "T"}
                                       : std::vector<Text>{"S"}));
                for (auto &table : h.image())
                    for (auto &r : table)
                        for (auto &v : r)
                            QVERIFY(!leak(v.toByteArray().toStdString()));
                QVERIFY(!leaked);
            });
        // S 347, SC 214–217. Independent host work remains runnable after access ends.
        for (int k : {0, 1, 2})
            QTest::addRow("independent-%d", k) << Check([=](Host &h) {
                h.at(k == 0 ? 86401000 : 1000);
                h.exec->unavailable = k == 2;
                if (k == 1)
                    QVERIFY(h.call(h.logout) && h.reply<SessionRevocationMetadata>());
                else
                    QVERIFY(
                        h.refused(h.inspect, k == 0 ? F::authentication_required : F::unavailable));
                bool tick = false;
                h.work([&](auto) { tick = true; });
                QVERIFY(tick && !QCoreApplication::closingDown());
            });
        // LC 137–146,293–309,366–370,659–668. No port, SQL or admission on bad preparation.
        row("fits", [](Host &h) {
            h.limits.request_bytes = 5;
            QVERIFY(h.credential(86401000));
        });
        for (auto kind : {"empty", "cursor", "zero", "oversize", "limits", "short",
                          "foreign-thread", "callback", "missing-emitter", "extra-emitter"})
            row(kind, [=](Host &h) {
                Text k = kind;
                auto before = h.image();
                auto expected = F::invalid_input;
                if (k == "empty")
                    h.inspect.target_account_ref.clear();
                if (k == "cursor")
                    h.inspect.after_session_ref = "";
                if (k == "zero")
                    h.inspect.page_size = 0;
                if (k == "oversize")
                    h.inspect.page_size = 65;
                if (k == "limits") {
                    h.limits.page_rows = 0;
                    expected = F::invalid_limits;
                }
                if (k == "short") {
                    h.limits.request_bytes = 4;
                    expected = F::resource_limit;
                }
                SessionLifecycleService service(h, h.limits);
                bool misuse = k == "callback" || k == "missing-emitter" || k == "extra-emitter" ||
                              k == "foreign-thread";
                auto test = [&] {
                    SessionLifecycleService::Completion cb = [](Result) {};
                    if (k == "callback")
                        cb = {};
                    try {
                        (void)service.make_work(
                            k == "short" || k == "missing-emitter" ? Cmd(h.issue) : Cmd(h.inspect),
                            k == "extra-emitter" || k == "short" ? &h : nullptr, cb);
                    } catch (SessionLifecycleInputFailure &e) {
                        return !misuse && e.code() == expected;
                    } catch (SessionLifecyclePreparationFailure &e) {
                        return misuse &&
                               e.code() == (k == "foreign-thread" ? StorageError::wrong_thread
                                                                  : StorageError::invalid_work);
                    }
                    return false;
                };
                bool ok =
                    k == "foreign-thread" ? std::async(std::launch::async, test).get() : test();
                QVERIFY(h.image() == before && !h.bindings && !native.draws && !h.emissions && ok);
            });
        // LC 230–240,251–275,359–391,419–421. No later producers after first refusal.
        for (auto kind : {"ingress", "clock", "link", "retention", "large", "revoked"})
            row(std::string_view(kind) == "revoked" ? "revoked-actor" : kind, [=](Host &h) {
                h.fault = kind;
                h.exec->unavailable = true;
                if (h.fault != "clock") {
                    h.base.state = SessionRecordState::revoked;
                    h.seed({physical(h.base)});
                }
                F f = h.fault == "large"                            ? F::resource_limit
                      : h.fault == "revoked"                        ? F::authentication_required
                      : h.fault == "link" || h.fault == "retention" ? F::invalid_stored_data
                                                                    : F::unavailable;
                QVERIFY(h.refused(h.inspect, f) && h.actors == (h.fault != "ingress") &&
                        h.exec->calls == (h.fault == "clock") && !h.pages);
            });
        for (auto src : {Source::missing, Source::denied, Source::stale, Source::unavailable,
                         Source::invalid_data, Source::resource_limit})
            QTest::addRow("accepted-%d", int(src)) << Check([=](Host &h) {
                h.acceptance_failure = src;
                auto f = src == Source::unavailable      ? F::unavailable
                         : src == Source::invalid_data   ? F::invalid_stored_data
                         : src == Source::resource_limit ? F::resource_limit
                                                         : F::stale_authentication;
                QVERIFY(h.refused(h.issue, f) && h.accepted == 1 && !h.exec->calls && !h.settings);
            });
        // LC 32,382–384,387–388,399 (262.17 B1). An empty acceptance snapshot is empty data,
        // refused before the execution sample and the policy read.
        row("empty-snapshot", [](Host &h) {
            h.facts.snapshot_ref.clear();
            QVERIFY(h.refused(h.issue, F::invalid_stored_data) && h.accepted == 1 &&
                    !h.exec->calls && !h.settings);
        });
        for (bool actor : {false, true})
            QTest::addRow("waiting-%d", int(actor)) << Check([=](Host &h) {
                auto before = h.image();
                auto pending = h.prepare(actor ? Cmd(h.inspect) : Cmd(h.issue));
                QVERIFY(pending.first && pending.second);
                if (actor) {
                    h.base.state = SessionRecordState::revoked;
                    before[2][0] = physical(h.base);
                }
                QVERIFY(h.db.writer.enqueue_work(
                            [&](auto ctx) {
                                auto s = ctx.begin();
                                Cleanup cleanup{s};
                                if (actor)
                                    (void)s.execute(
                                        {"UPDATE subathon_account_sessions SET state=1", {}});
                                else
                                    h.facts.account_revision_ref = "M";
                                s.commit();
                                return QVariant(1);
                            },
                            [](auto) {}) == StorageError::none);
                QVERIFY(h.post(std::move(pending)));
                QVERIFY(h.wait(1) && h.image() == before && !h.last->reply && !h.emissions &&
                        !h.identities && !native.draws &&
                        h.last->failure ==
                            (actor ? F::authentication_required : F::stale_authentication));
            });
        row("twitch", [](Host &h) {
            h.facts.accepted.method = AcceptedSignInMethod::verified_twitch;
            QVERIFY(h.refused(h.issue, F::unavailable));
        });
    }
    void lifecycle() {
        QFETCH(Check, check);
        scenario([&] {
            Host h;
            check(h);
        });
    }
};
QTEST_GUILESS_MAIN(LifecycleTests)
#include "lifecycle.moc"
