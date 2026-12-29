// SPDX-License-Identifier: GPL-3.0-or-later
// ACCESS-008 (#585): the rows of the PR case table (build/evidence/585/<author>/case-table.md)
// for the local-login owner of the sign_in purpose, LA = docs/contracts/local-login-authority-v1.md
// with advisor 585.2 (Q1-Q9). The G1 rows (L07, L08) follow rebase item 6 (owner DS = A).
// "Refusal" is one reply whose bytes equal the one member `not_authorized` (Q2); "unavailable"
// ends Q with no reply. Expected values come from LA, the host contracts and the case table.
#include "support.hpp"

using namespace access008;
namespace {
using Kinds = std::vector<StageKind>;
const Kinds refused_kinds{StageKind::initial_read, StageKind::accept_verified};
const Kinds all_kinds{StageKind::initial_read,        StageKind::accept_verified,
                      StageKind::upgrade_read,        StageKind::upgrade_check_before,
                      StageKind::upgrade_check_after, StageKind::save_upgrade};
const QString reset_revision =
    "UPDATE subathon_local_credentials SET revision_ref=X'5a' WHERE hex(account_ref)='41'";
// A replacement verifier of another synthetic password, made at runtime (never a literal).
std::string other_verifier() {
    return create_password_hash(bytes("reset horse battery"), test_options().hashing);
}
// One login of the rig's (selection, password) to the end of its pipeline.
ll::AttemptView run(LoginRig &r, const host::PeerLease &p, const char *where) {
    (void)r.login(p);
    r.finished(where);
    return r.view();
}
// One login whose post of `kind` is held while `event` runs; then to the end of its pipeline.
ll::AttemptView around(LoginRig &r, const host::PeerLease &p, StageKind kind,
                       const std::function<void()> &event, const char *where) {
    const auto held = r.hold(kind);
    (void)r.login(p);
    r.held(held, where);
    event();
    r.resume();
    r.finished(where);
    return r.view();
}
bool one_refusal(LoginRig &r) {
    return r.replies().size() == 1 && same_token(r.replies()[0], refusal);
}
SqliteWorkResult work(TransactionOutcome t) {
    SqliteWorkResult w;
    w.transaction = t;
    if (t == TransactionOutcome::committed)
        w.value = QVariant(1);
    return w;
}
bool reserved(const std::variant<ll::MintReservation, Category> &v) {
    return std::holds_alternative<ll::MintReservation>(v);
}
bool refused_as(const std::variant<ll::MintReservation, Category> &v, Category c) {
    return std::holds_alternative<Category>(v) && std::get<Category>(v) == c;
}
// R585-1 rows (585.11, 585.13): one accepted login kept by the handoff port, its permit
// released. Its pipeline ran at elapsed 1000, so it was accepted at elapsed 1000 ms.
void accept_one(LoginRig &r, const host::PeerLease &p, const char *where) {
    (void)run(r, p, where);
    require(r.keep->taken.size() == 1 && r.view().accepted, where);
    r.released(where);
}
// Moves elapsed to `age_ms` after that acceptance, with a fresh edge deadline for the next Q.
void age(LoginRig &r, std::uint64_t age_ms) {
    r.at(1000 + age_ms);
    r.edge = (1000 + age_ms + 16000) * ms;
}
} // namespace

class Access008Tests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    // L01 (LA01, LA:368-369): the empty password for h0 is accepted and handed off; no reply.
    // LA shutdown() (#1877): every live Q ends, also this one after its handoff.
    void L01_accept_empty() {
        scenario([] {
            LoginRig r;
            r.start_login();
            auto p = r.peer();
            const auto sessions = r.store.sessions();
            const auto v = run(r, p, "L01: the pipeline of the correct empty password ends");
            require(r.keep->taken.size() == 1, "L01: one accepted login handed off");
            require(v.accepted && v.accepted->validity == ll::Validity::live &&
                        v.accepted->mint == ll::Mint::available,
                    "L01: the acceptance is live with its mint available");
            require(same_token(r.keep->taken[0].attempt_ref(), v.accepted->attempt_ref),
                    "L01: the handoff carries this attempt");
            require(v.accepted->accepted_utc_ms == 1000, "L01: accepted at the stage's UTC");
            require(r.replies().empty(), "L01: no reply bytes of either kind");
            require(r.store.sessions() == sessions, "L01: no session written");
            require(r.keep->taken[0].request().status().state == auth::RequestState::live,
                    "L01: Q stays live for its continuation");
            r.owner->shutdown();
            require(r.replies().empty() && r.store.sessions() == sessions,
                    "L01: shutdown gives no reply and no session");
            require(r.keep->taken[0].request().status().state != auth::RequestState::live,
                    "L01: shutdown ends Q after its handoff");
        });
    }
    // L02 (LA01, LA §4): "hashcat" against hashcat_record is accepted as in L01; no leak.
    void L02_accept_hashcat() {
        scenario([] {
            Messages m;
            LoginRig r;
            r.seed(credential_sql("41", pv::hashcat_record));
            r.password = std::string(pv::hashcat_password);
            r.start_login();
            auto p = r.peer();
            const auto v = run(r, p, "L02: the pipeline of the hashcat password ends");
            require(r.keep->taken.size() == 1 && v.accepted && v.verified,
                    "L02: one accepted login handed off");
            require(r.replies().empty(), "L02: no reply bytes");
            require(!Messages::contain(pv::hashcat_password), "L02: no password in messages");
        });
    }
    // L03 (LA03, 600.7, LA:607-609, Q1): a wrong password is one refusal from the refusal
    // stage of kind accept_verified; no acceptance, check, hash or save; two works.
    void L03_wrong_password() {
        scenario([] {
            Messages m;
            LoginRig r;
            r.password = std::string(wrong);
            r.start_login();
            auto p = r.peer();
            const auto before = r.everything();
            const auto v = run(r, p, "L03: the pipeline of the wrong password ends");
            require(one_refusal(r), "L03: one refusal, the whole member");
            require(v.stages == refused_kinds, "L03: initial read, then the refusal stage");
            require(!v.verified && !v.accepted && !v.upgrade && r.keep->taken.empty(),
                    "L03: no acceptance, check, hash or save");
            require(category_seen(v, Category::denied), "L03: internal category denied");
            require(r.everything() == before, "L03: nothing changed");
            require(!Messages::contain(wrong) && r.replies()[0].find(wrong) == std::string::npos,
                    "L03: no password bytes in messages or replies");
            r.released("L03: the permit is released");
        });
    }
    // L04 (LA03, C:623): 61 00 62 against h0 is not successful; bytes reach the helper intact.
    void L04_nul_password() {
        scenario([] {
            LoginRig r;
            r.password = text(pv::with_nul);
            r.start_login();
            auto p = r.peer();
            const auto v = run(r, p, "L04: the pipeline of the NUL password ends");
            require(one_refusal(r), "L04: one refusal, the whole member");
            require(v.stages == refused_kinds && !v.verified && !v.accepted,
                    "L04: refused after the native verify, no acceptance");
        });
    }
    // L05 (LA02, R1:123-128): account H without a local credential: missing, refusal from
    // initial_read, no crypto.
    void L05_no_local_credential() {
        scenario([] {
            LoginRig r;
            r.seed(helper_account);
            r.selection = "helper";
            r.start_login();
            auto p = r.peer();
            const auto v = run(r, p, "L05: the pipeline of the credential-less account ends");
            require(one_refusal(r), "L05: one refusal, the whole member");
            require(v.stages == Kinds{StageKind::initial_read} && !v.verified,
                    "L05: refused from initial_read with no crypto");
            require(category_seen(v, Category::denied), "L05: internal category denied");
        });
    }
    // L07 (LA02, G1 rebase item 6, owner DS = A): `nobody` is not in the directory: the same
    // refusal as a wrong password, from initial_read, with no crypto.
    void L07_unknown_username() {
        scenario([] {
            LoginRig r;
            r.selection = "nobody";
            r.start_login();
            auto p = r.peer();
            const auto before = r.everything();
            const auto v = run(r, p, "L07: the pipeline of the unknown username ends");
            require(one_refusal(r), "L07: one refusal, the whole member");
            require(v.stages == Kinds{StageKind::initial_read} && !v.verified && !v.accepted &&
                        r.keep->taken.empty(),
                    "L07: refused from initial_read with no crypto and no acceptance");
            require(category_seen(v, Category::denied), "L07: internal category denied");
            require(r.everything() == before, "L07: nothing changed");
            r.released("L07: the permit is released");
        });
    }
    // L07 with G1 item 6's comparison: `streamer` resolves at initial_read (Q's installation
    // facts stored); then the directory answers `missing` and the installation epoch E->F is
    // committed. The next stage's item-6 read differs: failed comparison, unavailable.
    void L07_installation_changed() {
        scenario([] {
            LoginRig r;
            r.start_login();
            auto p = r.peer();
            const auto v = around(
                r, p, StageKind::accept_verified,
                [&] {
                    r.dir->set("streamer", AccountSessionReadFailure::missing);
                    r.change(p,
                             {"UPDATE subathon_account_installation SET session_epoch_ref=X'47'"});
                },
                "L07: the pipeline of the changed installation ends");
            require(category_seen(v, Category::unavailable) && !category_seen(v, Category::denied),
                    "L07: a failed comparison, unavailable, never a refusal decision");
            require(r.replies().empty() && v.refusals == 0, "L07: no reply");
            require(!v.accepted && r.keep->taken.empty(), "L07: no acceptance");
        });
    }
    // L06 (LA02, LA:341): disabled access is a refusal from initial_read; no crypto.
    void L06_access_disabled() {
        scenario([] {
            LoginRig r;
            r.seed({"UPDATE subathon_accounts SET application_access_enabled=0"});
            r.start_login();
            auto p = r.peer();
            const auto v = run(r, p, "L06: the pipeline of the disabled account ends");
            require(one_refusal(r), "L06: one refusal, the whole member");
            require(v.stages == Kinds{StageKind::initial_read} && !v.verified,
                    "L06: refused from initial_read with no crypto");
        });
    }
    // L09 (IS:11-12, LA:555-557, Q9) and L12 (R2:46-55, LA:314): a username failing the
    // format rule (P6 invalid_data) or a directory read failure is unavailable, no crypto.
    void L09_L12_directory_failure_data() {
        QTest::addColumn<int>("failure");
        QTest::newRow("invalid_username") << int(AccountSessionReadFailure::invalid_data);
        QTest::newRow("unavailable") << int(AccountSessionReadFailure::unavailable);
        QTest::newRow("resource_limit") << int(AccountSessionReadFailure::resource_limit);
    }
    void L09_L12_directory_failure() {
        QFETCH(int, failure);
        scenario([failure] {
            LoginRig r;
            const auto f = AccountSessionReadFailure(failure);
            if (f == AccountSessionReadFailure::invalid_data)
                r.selection = "ab"; // fails U1: fewer than three characters
            r.dir->set(r.selection, f);
            r.start_login();
            auto p = r.peer();
            const auto before = r.everything();
            const auto v = run(r, p, "L09/L12: the pipeline of the directory failure ends");
            require(r.replies().empty(), "L09/L12: no reply");
            require(v.stages == Kinds{StageKind::initial_read} && !v.verified && !v.accepted,
                    "L09/L12: no crypto, no acceptance");
            require(category_seen(v, Category::unavailable), "L09/L12: category unavailable");
            require(r.everything() == before, "L09/L12: nothing changed");
            r.released("L09/L12: the permit is released");
        });
    }
    // L10 (LA04): a malformed or unsupported stored record is an invalid-source refusal that
    // ends Q unavailable, with no native verification.
    void L10_stored_record_data() {
        QTest::addColumn<QString>("record");
        QTest::newRow("malformed") << QString("$argon2id$v=19$m=4882");
        QTest::newRow("unsupported") << QString::fromLatin1(pv::h0.data(), qsizetype(pv::h0.size()))
                                            .replace("$argon2id$", "$argon2i$");
    }
    void L10_stored_record() {
        QFETCH(QString, record);
        scenario([record] {
            LoginRig r;
            r.seed(credential_sql("41", record.toStdString()));
            r.start_login();
            auto p = r.peer();
            const auto v = run(r, p, "L10: the pipeline of the bad record ends");
            require(r.replies().empty(), "L10: no reply");
            require(!v.verified && !v.accepted, "L10: no verification, no acceptance");
            require(category_seen(v, Category::invalid_source), "L10: category invalid source");
        });
    }
    // L11 (LA04, password-hashing-api): a stored cost above the admitted memory is a resource
    // refusal, unavailable, before any native call.
    void L11_cost_above_admitted() {
        scenario([] {
            LoginRig r;
            r.options.hashing.admitted_memory_bytes = 67108864;
            r.seed(credential_sql("41", pv::ph13_record));
            r.password = std::string(pv::ph13_password);
            r.start_login();
            auto p = r.peer();
            const auto v = run(r, p, "L11: the pipeline of the costly record ends");
            require(r.replies().empty(), "L11: no reply");
            require(!v.verified && !v.accepted, "L11: no verification, no acceptance");
            require(category_seen(v, Category::resource_refusal), "L11: category resource");
        });
    }
    // L13-L16 (LA05, LA06): a change between verification and acceptance loses the login as
    // stale with unchanged installation facts: one refusal, no acceptance or rehash.
    void L13_L16_stale_before_accept_data() {
        QTest::addColumn<QString>("change");
        QTest::newRow("L13_reset") << "reset";
        QTest::newRow("L14_same_revision_new_bytes") << "bytes";
        QTest::newRow("L15_disabled")
            << "UPDATE subathon_accounts SET application_access_enabled=0";
        QTest::newRow("L16_account_epoch")
            << "UPDATE subathon_accounts SET session_epoch_ref=X'47'";
        QTest::newRow("L16_account_revision") << "UPDATE subathon_accounts SET revision_ref=X'4d'";
    }
    void L13_L16_stale_before_accept() {
        QFETCH(QString, change);
        scenario([change] {
            LoginRig r;
            r.start_login();
            auto p = r.peer();
            QStringList sql{change};
            if (change == "reset" || change == "bytes")
                sql = credential_sql("41", other_verifier());
            if (change == "reset")
                sql.append(reset_revision);
            SqlRows after;
            const auto v = around(
                r, p, StageKind::accept_verified,
                [&] {
                    r.apply(p, sql);
                    after = r.everything();
                },
                "L13-L16: the pipeline of the changed source ends");
            require(one_refusal(r), "L13-L16: one refusal, the whole member");
            require(v.verified && !v.accepted && !v.upgrade && r.keep->taken.empty(),
                    "L13-L16: verified but never accepted, no rehash");
            require(category_seen(v, Category::stale) && !category_seen(v, Category::denied),
                    "L13-L16: stale, never relabeled as a wrong password");
            require(r.everything() == after, "L13-L16: the change stays");
        });
    }
    // L17 (LA06, R2:58-69) and L18 (LA06, A:689-691): a changed installation or directory
    // binding fails the host comparison: unavailable, no reply, never another account.
    void L17_L18_comparison_fails_data() {
        QTest::addColumn<QString>("change");
        QTest::newRow("L17_installation_epoch")
            << "UPDATE subathon_account_installation SET session_epoch_ref=X'47'";
        QTest::newRow("L17_installation_revision")
            << "UPDATE subathon_account_installation SET revision_ref=X'4d'";
        QTest::newRow("L18_directory_rebound") << "rebind";
    }
    void L17_L18_comparison_fails() {
        QFETCH(QString, change);
        scenario([change] {
            LoginRig r;
            r.start_login();
            auto p = r.peer();
            const auto v = around(
                r, p, StageKind::accept_verified,
                [&] {
                    if (change == "rebind")
                        r.dir->set("streamer", auth::DirectoryEntry{"H", "b2", "r2"});
                    else
                        r.change(p, {change});
                },
                "L17/L18: the pipeline of the failed comparison ends");
            require(r.replies().empty(), "L17/L18: no reply");
            require(!v.accepted && r.keep->taken.empty(), "L17/L18: no acceptance");
        });
    }
    // L19 (LA07), L21 (LA08), L23 (LA §4 step 1, C:601): disconnect, an unavailable clock or a
    // superseded policy before acceptance: no acceptance and no reply.
    void L19_L21_L23_no_acceptance_data() {
        QTest::addColumn<QString>("event");
        QTest::newRow("L19_disconnected") << "disconnect";
        QTest::newRow("L21_clock_unavailable") << "clock";
        QTest::newRow("L23_policy_changed") << "policy";
    }
    void L19_L21_L23_no_acceptance() {
        QFETCH(QString, event);
        scenario([event] {
            LoginRig r;
            r.start_login();
            auto p = r.peer();
            const auto v = around(
                r, p, StageKind::accept_verified,
                [&] {
                    if (event == "disconnect")
                        r.disconnect(p);
                    if (event == "clock")
                        r.utc->up = false;
                    if (event == "policy")
                        r.publish_g2();
                },
                "L19/L21/L23: the pipeline ends");
            require(!v.accepted && r.keep->taken.empty(), "L19/L21/L23: no acceptance");
            require(r.replies().empty(), "L19/L21/L23: no reply");
            if (event == "clock")
                require(category_seen(v, Category::unavailable), "L21: category unavailable");
            r.released("L19/L21/L23: the permit is released");
        });
    }
    // L22 (LA27, LA11): accepted at UTC 1000; with_accepted at 301000 is fresh, 301001 stale,
    // 999 unavailable.
    void L22_freshness_data() {
        QTest::addColumn<int>("utc");
        QTest::newRow("301000") << 301000;
        QTest::newRow("301001") << 301001;
        QTest::newRow("999") << 999;
    }
    void L22_freshness() {
        QFETCH(int, utc);
        scenario([utc] {
            LoginRig r;
            r.start_login();
            auto p = r.peer();
            (void)run(r, p, "L22: the accepted pipeline ends");
            require(r.keep->taken.size() == 1, "L22: one accepted login");
            const auto got = r.reserve(0, 1, utc);
            if (utc == 301000)
                return require(reserved(got), "L22: age 300000 is fresh");
            require(refused_as(got, utc == 999 ? Category::unavailable : Category::stale),
                    "L22: age 300001 stale, a time before acceptance unavailable");
        });
    }
    // L24 (LA:498): upgrade not needed for hashcat_record; exact bytes kept, no hash or save.
    void L24_upgrade_not_needed() {
        scenario([] {
            LoginRig r;
            r.seed(credential_sql("41", pv::hashcat_record));
            r.password = std::string(pv::hashcat_password);
            r.start_login();
            auto p = r.peer();
            const auto v = run(r, p, "L24: the pipeline without upgrade ends");
            require(v.upgrade == PasswordUpgradeOutcome::not_needed, "L24: not needed");
            require(r.credential() ==
                        std::pair<std::string, std::string>{"L", std::string(pv::hashcat_record)},
                    "L24: exact stored bytes kept");
            require(v.stages == Kinds{StageKind::initial_read, StageKind::accept_verified,
                                      StageKind::upgrade_read, StageKind::upgrade_check_before},
                    "L24: one source read and one check, no second check or save");
        });
    }
    // L25 (LA19): h0 upgrades to the joined cost m=65536,t=2; both checks pass; the save
    // commits; only this acceptance's lineage advances; accepted time and epochs kept.
    void L25_upgrade_saved() {
        scenario([] {
            LoginRig r;
            r.start_login();
            auto p = r.peer();
            const auto accounts = r.rows("SELECT * FROM subathon_accounts");
            const auto v = run(r, p, "L25: the upgraded pipeline ends");
            require(v.stages == all_kinds, "L25: the six stages in order");
            require(v.upgrade == PasswordUpgradeOutcome::replacement_ready, "L25: replacement");
            const auto [revision, verifier] = r.credential();
            require(revision != "L" && verifier.rfind("$argon2id$v=19$m=65536,t=2,p=1$", 0) == 0,
                    "L25: a fresh revision and the joined-cost verifier");
            require(verify_password({}, verifier, test_options().hashing) ==
                        PasswordVerification::verified,
                    "L25: the new verifier verifies the password");
            require(v.accepted && v.accepted->credential_revision == revision &&
                        v.accepted->verifier == verifier && v.accepted->accepted_utc_ms == 1000 &&
                        v.accepted->mint == ll::Mint::available,
                    "L25: the lineage advanced; accepted time and mint kept");
            require(r.rows("SELECT * FROM subathon_accounts") == accounts &&
                        r.keep->taken.size() == 1,
                    "L25: accounts and epochs unchanged; the login is handed off");
        });
    }
    // L27 (LA16): a reset between the two checks: check 2 is stale, the replacement is
    // discarded, never relabeled wrong password; one refusal.
    void L27_reset_between_checks() {
        scenario([] {
            LoginRig r;
            r.start_login();
            auto p = r.peer();
            auto sql = credential_sql("41", other_verifier());
            sql.append(reset_revision);
            SqlRows after;
            const auto v = around(
                r, p, StageKind::upgrade_check_after,
                [&] {
                    r.apply(p, sql);
                    after = r.everything();
                },
                "L27: the pipeline of the reset between checks ends");
            require(one_refusal(r), "L27: one refusal, the whole member");
            require(std::count(v.stages.begin(), v.stages.end(), StageKind::save_upgrade) == 0,
                    "L27: no save");
            require(category_seen(v, Category::stale) && !category_seen(v, Category::denied) &&
                        v.verified,
                    "L27: stale, never a wrong password");
            require(r.everything() == after && r.keep->taken.empty(),
                    "L27: the reset stays; nothing handed off");
        });
    }
    // L28 (LA17, R1:153-171) and L42 (R600C-24): a reset after both checks loses the save as
    // stale; the bar is set; the reset wins; one refusal and never a success.
    void L28_L42_reset_before_save_data() {
        QTest::addColumn<bool>("bar");
        QTest::newRow("L28_reset_wins") << false;
        QTest::newRow("L42_no_success_after_stale") << true;
    }
    void L28_L42_reset_before_save() {
        QFETCH(bool, bar);
        scenario([bar] {
            LoginRig r;
            r.start_login();
            auto p = r.peer();
            auto sql = credential_sql("41", other_verifier());
            sql.append(reset_revision);
            SqlRows after;
            const auto v = around(
                r, p, StageKind::save_upgrade,
                [&] {
                    r.apply(p, sql);
                    after = r.everything();
                },
                "L28/L42: the pipeline of the reset before save ends");
            if (bar)
                return require(v.refusals == 1 && r.replies().size() == 1 && r.keep->taken.empty(),
                               "L42: one refusal finish and no success after the stale save");
            require(one_refusal(r), "L28: one refusal, the whole member");
            require(r.everything() == after, "L28: the reset wins");
            require(category_seen(v, Category::stale), "L28: category stale");
        });
    }
    // L29 (R1:160-161): the save is stale with changed installation facts: unavailable.
    void L29_installation_changed_before_save() {
        scenario([] {
            LoginRig r;
            r.start_login();
            auto p = r.peer();
            const auto v = around(
                r, p, StageKind::save_upgrade,
                [&] {
                    r.change(p, {"UPDATE subathon_account_installation SET revision_ref=X'4d'"});
                },
                "L29: the pipeline of the changed installation ends");
            require(r.replies().empty() && r.keep->taken.empty(), "L29: no reply, no handoff");
            require(r.credential() == std::pair<std::string, std::string>{"L", std::string(pv::h0)},
                    "L29: no overwrite");
            require(v.accepted && v.accepted->validity != ll::Validity::live,
                    "L29: the acceptance is no longer live");
        });
    }
    // L30 (LA20, R2:56-57): the save commits and its ACK is lost: outcome unknown poisons
    // the acceptance; no retry, no handoff, storage inactive.
    void L30_save_ack_lost() {
        scenario([] {
            LoginRig r;
            r.start_login();
            auto p = r.peer();
            using subathon::server::testing::WorkControlFault;
            const auto v = around(
                r, p, StageKind::save_upgrade,
                [&] {
                    success(hooks::HostAccess::inject_next_control_ack_loss(
                                *r.instance, WorkControlFault::lose_next_commit_ack),
                            "Arm one lost commit acknowledgement");
                },
                "L30: the pipeline of the lost save ACK ends");
            require(v.accepted && v.accepted->validity == ll::Validity::poisoned,
                    "L30: the acceptance is poisoned");
            require(r.keep->taken.empty() && r.replies().empty(), "L30: no handoff, no reply");
            require(std::count(v.stages.begin(), v.stages.end(), StageKind::save_upgrade) == 1 &&
                        !r.instance->inspect().storage_active,
                    "L30: no retry; storage inactive");
        });
    }
    // L33 (LA23, LA21; advisor 585.4): X accepts r/H0 and its upgrade cannot generate (LA21:
    // the address-space cap after its verification); X drains with request and acceptance
    // live. Q then accepts r/H0 and commits z/H2. Only Q advances; X's lineage is stale for a
    // later mint.
    void L33_lineage_isolated() {
        scenario([] {
            LoginRig r;
            r.start_login();
            auto p = r.peer();
            AddressSpaceCap cap;
            const auto held = r.hold(StageKind::upgrade_check_before);
            (void)r.login(p);
            r.held(held, "L33: X's first upgrade check is held after its verification");
            cap.apply();
            r.resume();
            r.finished("L33: X's pipeline ends");
            cap.restore();
            const auto x = r.view(0);
            require(x.upgrade == PasswordUpgradeOutcome::upgrade_unavailable,
                    "L33: X's upgrade generation is unavailable (LA21)");
            require(r.credential() == std::pair<std::string, std::string>{"L", std::string(pv::h0)},
                    "L33: no replacement persisted");
            require(x.accepted && x.accepted->credential_revision == "L" &&
                        x.accepted->verifier == pv::h0 &&
                        x.accepted->validity == ll::Validity::live && r.keep->taken.size() == 1 &&
                        r.live_requests() == 1 && r.replies().empty(),
                    "L33: X is handed off on r/H0; request and acceptance stay live; no reply");
            r.released("L33: X's permit is released");
            auto p2 = r.peer();
            (void)r.login(p2);
            r.finished("L33: Q's pipeline ends", 1);
            const auto q = r.view(1);
            const auto [revision, verifier] = r.credential();
            require(q.upgrade == PasswordUpgradeOutcome::replacement_ready && revision != "L" &&
                        verifier.rfind("$argon2id$v=19$m=65536,t=2,p=1$", 0) == 0,
                    "L33: Q commits z/H2");
            require(q.accepted && q.accepted->credential_revision == revision &&
                        q.accepted->verifier == verifier && r.keep->taken.size() == 2,
                    "L33: Q's lineage advances; Q is handed off");
            require(r.view(0).accepted->credential_revision == "L",
                    "L33: X's lineage does not advance");
            require(refused_as(r.reserve(0, 1, 2000), Category::stale),
                    "L33: X is stale for a later mint");
            require(reserved(r.reserve(1, 2, 2000)), "L33: Q reserves");
        });
    }
    // L34 (LA24, C:617): a second login while Q's permit is held is busy at admission.
    void L34_busy_permit() {
        scenario([] {
            LoginRig r;
            r.start_login();
            Access::pause(*r.owner, {}, {}, true);
            auto p = r.peer();
            (void)r.login(p);
            require(QTest::qWaitFor([&] { return !r.views().empty() && r.view().native_held; },
                                    wait_ms),
                    "L34: Q's worker holds the permit at its native call");
            auto p2 = r.peer();
            refused(r.begin(p2), AuthFailure::busy, "L34: the second login is busy");
            r.resume();
            r.finished("L34: Q's pipeline ends");
            require(r.views().size() == 1, "L34: no second attempt");
        });
    }
    // L35 (LA24): with every registry slot taken, start refuses before any stage, no eviction.
    void L35_registry_full() {
        scenario([] {
            LoginRig r;
            r.options.slot_count = 1;
            r.start_login();
            auto p = r.peer();
            (void)run(r, p, "L35: the first login's pipeline ends");
            r.released("L35: the first login's permit is released");
            auto p2 = r.peer();
            require(r.login(p2) == Category::resource_refusal, "L35: the full registry refuses");
            require(r.views().size() == 1 && r.keep->taken.size() == 1 && r.replies().empty(),
                    "L35: no new attempt, no eviction, no reply");
        });
    }
    // L36 (LA24, C:622): a 1024-byte password runs the pipeline; 1025 refuses before a job.
    void L36_password_size_data() {
        QTest::addColumn<int>("n");
        QTest::newRow("1024") << 1024;
        QTest::newRow("1025") << 1025;
    }
    void L36_password_size() {
        QFETCH(int, n);
        scenario([n] {
            LoginRig r;
            r.password = std::string(std::size_t(n), 'p');
            r.start_login();
            auto p = r.peer();
            if (n == 1025) {
                refused(r.begin(p), AuthFailure::resource_limit, "L36: 1025 refuses before a job");
                return require(r.views().empty(), "L36: the owner never starts");
            }
            const auto v = run(r, p, "L36: the 1024-byte pipeline ends");
            require(v.stages == refused_kinds && one_refusal(r), "L36: verified and refused");
        });
    }
    // L37 (LA25): the worker waits in a source cell while Q is cancelled: it wakes unavailable,
    // no acceptance is handed off and the permit is released after it returns.
    void L37_cancel_while_waiting() {
        scenario([] {
            LoginRig r;
            r.start_login();
            auto p = r.peer();
            const auto v = around(
                r, p, StageKind::upgrade_read, [&] { r.disconnect(p); },
                "L37: the pipeline of the cancelled source ends");
            require(r.keep->taken.empty() && r.replies().empty(), "L37: no handoff, no reply");
            require(v.upgrade != PasswordUpgradeOutcome::replacement_ready &&
                        v.upgrade != PasswordUpgradeOutcome::not_needed,
                    "L37: the source answered unavailable");
            r.released("L37: the permit is released");
        });
    }
    // L38 (LA26): disconnect during the native call: no acceptance; the password region is
    // kept until the worker returns, then wiped.
    void L38_disconnect_during_native() {
        scenario([] {
            LoginRig r;
            r.password = std::string(wrong);
            r.start_login();
            Access::pause(*r.owner, {}, {}, true);
            auto p = r.peer();
            (void)r.login(p);
            require(QTest::qWaitFor([&] { return !r.views().empty() && r.view().native_held; },
                                    wait_ms),
                    "L38: the worker waits at its native call");
            r.disconnect(p);
            require(r.released_regions().empty(), "L38: the job is kept during the call");
            r.resume();
            r.finished("L38: the pipeline ends after the native call");
            require(!r.view().accepted && r.replies().empty(), "L38: no acceptance, no reply");
            require(QTest::qWaitFor([&] { return r.released_regions().size() == 1; }, wait_ms),
                    "L38: the region is released once after the call");
            require(r.released_regions()[0].zero, "L38: the released region is wiped");
            r.released("L38: the permit is released");
        });
    }
    // L39 (LA31, G3, Q5): the worker waits in a cell that is never answered; at its own
    // deadline (admission + deadline_ms, lowered to 5000) it gives up and Q ends.
    void L39_worker_own_deadline() {
        scenario([] {
            LoginRig r;
            r.options.deadline_ms = 5000;
            r.start_login();
            auto p = r.peer();
            const auto held = r.hold(StageKind::upgrade_check_before);
            (void)r.login(p);
            r.held(held, "L39: the check post is held");
            r.at(5999);
            QTest::qWait(200);
            require(!r.views().empty() && !r.view().done, "L39: before the deadline it waits");
            r.at(6000);
            r.finished("L39: at the deadline the pipeline ends");
            require(r.keep->taken.empty() && r.replies().empty(), "L39: no handoff, no reply");
            require(category_seen(r.view(), Category::unavailable), "L39: unavailable");
            r.released("L39: the permit is released");
        });
    }
    // L40 (LA32, LA28): a host stop during source work: no acceptance, no reply, committed
    // truth kept.
    void L40_stop_during_source() {
        scenario([] {
            LoginRig r;
            r.start_login();
            auto p = r.peer();
            const auto v = around(
                r, p, StageKind::upgrade_read,
                [&] {
                    r.instance->request_stop();
                    require(QTest::qWaitFor(
                                [&] { return r.instance->inspect().state == host::State::stopped; },
                                wait_ms),
                            "L40: the host stops");
                },
                "L40: the pipeline ends after stop");
            require(r.keep->taken.empty() && r.replies().empty(), "L40: no handoff, no reply");
            require(v.upgrade != PasswordUpgradeOutcome::replacement_ready,
                    "L40: no replacement after stop");
            require(r.credential() == std::pair<std::string, std::string>{"L", std::string(pv::h0)},
                    "L40: the stored credential is kept");
        });
    }
    // L41 (600.8, R600C-24) and L08 for the written paths: every refusing path publishes one
    // reply, the whole member, never success; read back: nothing else changed; no leak.
    void L41_refusal_sweep_data() {
        QTest::addColumn<QString>("path");
        for (const char *path : {"wrong", "nul", "no_credential", "disabled", "unknown_username",
                                 "stale_accept", "stale_check", "stale_save"})
            QTest::newRow(path) << QString(path);
    }
    void L41_refusal_sweep() {
        QFETCH(QString, path);
        scenario([path] {
            Messages m;
            LoginRig r;
            if (path == "wrong")
                r.password = std::string(wrong);
            if (path == "nul")
                r.password = text(pv::with_nul);
            if (path == "no_credential") {
                r.seed(helper_account);
                r.selection = "helper";
            }
            if (path == "disabled")
                r.seed({"UPDATE subathon_accounts SET application_access_enabled=0"});
            if (path == "unknown_username") // L08's L07 member (G1, owner DS = A)
                r.selection = "nobody";
            r.start_login();
            auto p = r.peer();
            auto before = r.everything();
            const auto stale =
                std::map<QString, StageKind>{{"stale_accept", StageKind::accept_verified},
                                             {"stale_check", StageKind::upgrade_check_after},
                                             {"stale_save", StageKind::save_upgrade}};
            if (const auto s = stale.find(path); s != stale.end()) {
                auto sql = credential_sql("41", other_verifier());
                sql.append(reset_revision);
                (void)around(
                    r, p, s->second,
                    [&] {
                        r.apply(p, sql);
                        before = r.everything();
                    },
                    "L41: the stale pipeline ends");
            } else {
                (void)run(r, p, "L41: the refusing pipeline ends");
            }
            require(r.replies().size() == 1, "L41: exactly one reply");
            const auto got = r.replies()[0];
            require(same_token(got, refusal), "L41: the whole refusal member");
            require(!same_token(got + " ", refusal), "L41: near miss, a trailing byte differs");
            require(!same_token(got.substr(1), refusal), "L41: near miss, a byte short differs");
            require(!same_token("N" + got.substr(1), refusal), "L41: near miss, case differs");
            require(!same_token(got + std::string(1, '\0'), refusal), "L41: near miss, a NUL");
            require(r.everything() == before, "L41: read back, nothing changed");
            require(r.keep->taken.empty() && r.view().refusals == 1, "L41: never a success");
            require(r.password.empty() || !Messages::contain(r.password),
                    "L41: no password bytes in messages");
        });
    }
    // L43 (RC20, R3:162-168): stage_kinds() is exactly the six kinds.
    void L43_stage_kinds() {
        scenario([] {
            ll::LocalLoginOwner owner(test_options());
            const auto k = owner.stage_kinds();
            Kinds got(k.begin(), k.end());
            std::sort(got.begin(), got.end());
            require(got == all_kinds, "L43: exactly the six kinds, each once");
        });
    }
    // L44 (LA29): a recovery-style epoch change of A invalidates A's accepted login; H's stays.
    void L44_recovery_epoch() {
        scenario([] {
            LoginRig r;
            r.seed(helper_account);
            r.seed({"INSERT INTO subathon_local_credentials SELECT installation_ref,X'48',X'4c',1,"
                    "encoded_verifier FROM subathon_local_credentials WHERE account_ref=X'41'"});
            r.seed(credential_sql("48", pv::hashcat_record));
            r.start_login();
            auto p = r.peer();
            (void)run(r, p, "L44: A's pipeline ends");
            r.released("L44: A's permit is released");
            r.selection = "helper";
            r.password = std::string(pv::hashcat_password);
            auto p2 = r.peer();
            (void)r.login(p2);
            r.finished("L44: H's pipeline ends", 1);
            require(r.keep->taken.size() == 2, "L44: both accepted");
            r.change(p, {"UPDATE subathon_accounts SET session_epoch_ref=X'47' WHERE "
                         "account_ref=X'41'"});
            require(refused_as(r.reserve(0, 1, 2000), Category::stale), "L44: A's login is stale");
            require(reserved(r.reserve(1, 2, 2000, 2000, "48")), "L44: H's login is unaffected");
        });
    }
    // L45 (LA10-LA13, Q4): one reservation per available login; commit consumes; a rollback
    // releases while current; unknown poisons; a stale reservation settles nothing.
    void L45_reservation_data() {
        QTest::addColumn<int>("outcome");
        QTest::newRow("committed") << int(TransactionOutcome::committed);
        QTest::newRow("rolled_back") << int(TransactionOutcome::rolled_back);
        QTest::newRow("not_started") << int(TransactionOutcome::not_started);
        QTest::newRow("outcome_unknown") << int(TransactionOutcome::outcome_unknown);
    }
    void L45_reservation() {
        QFETCH(int, outcome);
        scenario([outcome] {
            LoginRig r;
            r.start_login();
            auto p = r.peer();
            (void)run(r, p, "L45: the accepted pipeline ends");
            const auto first = r.reserve(0, 7, 2000);
            require(reserved(first), "L45: the first work reserves");
            require(!reserved(r.reserve(0, 8, 2000)), "L45: a second work cannot reserve");
            require(r.view().accepted->mint == ll::Mint::reserved, "L45: mint reserved");
            const auto t = TransactionOutcome(outcome);
            r.owner->settle_mint(std::get<ll::MintReservation>(first), work(t));
            const auto a = *r.view().accepted;
            if (t == TransactionOutcome::committed)
                require(a.mint == ll::Mint::consumed && a.validity == ll::Validity::live,
                        "L45: committed consumes, the login stays valid");
            if (t == TransactionOutcome::outcome_unknown)
                require(a.validity == ll::Validity::poisoned, "L45: unknown poisons");
            if (t == TransactionOutcome::rolled_back || t == TransactionOutcome::not_started)
                require(a.mint == ll::Mint::available && a.validity == ll::Validity::live,
                        "L45: a known non-commit releases while current");
            const auto again = r.reserve(0, 9, 2000);
            require(reserved(again) == (a.mint == ll::Mint::available),
                    "L45: only an available login reserves again");
            r.owner->settle_mint(std::get<ll::MintReservation>(first),
                                 work(TransactionOutcome::committed));
            require(r.view().accepted->mint == (reserved(again) ? ll::Mint::reserved : a.mint),
                    "L45: the stale reservation settles nothing");
        });
    }
    // L46 (LA14): after its request ended, or on another owner, the login is no member.
    void L46_after_request_end_data() {
        QTest::addColumn<bool>("other");
        QTest::newRow("request_ended") << false;
        QTest::newRow("other_owner") << true;
    }
    void L46_after_request_end() {
        QFETCH(bool, other);
        scenario([other] {
            LoginRig r;
            r.start_login();
            auto p = r.peer();
            (void)run(r, p, "L46: the accepted pipeline ends");
            require(r.keep->taken.size() == 1, "L46: one accepted login");
            auto &login = r.keep->taken[0];
            const std::string attempt(login.attempt_ref());
            if (other) {
                ll::LocalLoginOwner second(test_options());
                const auto got =
                    second.with_accepted(login, 1, attempt, r.current(), 2000, 2000 * ms);
                return require(!reserved(got), "L46: another owner has no member");
            }
            login.request().cancel();
            require(!reserved(r.reserve(0, 1, 2000)), "L46: an ended request has no member");
            require(r.view().accepted->validity == ll::Validity::invalidated,
                    "L46: request end invalidates the acceptance");
        });
    }
    // L47 (R585-1 R1; LA l.201-203, l.417): at age 299999 ms the kept login is inside its
    // retention; the one-slot registry refuses the next login with no eviction (585.13).
    void L47_retention_299999() {
        scenario([] {
            LoginRig r;
            r.options.slot_count = 1;
            r.start_login();
            auto p = r.peer();
            accept_one(r, p, "L47: the first login is accepted and kept");
            const auto first = r.view();
            age(r, 299999);
            auto p2 = r.peer();
            require(r.login(p2) == Category::resource_refusal, "L47: the registry refuses");
            require(r.views().size() == 1 && r.view().generation == first.generation &&
                        r.view().accepted->validity == ll::Validity::live &&
                        r.keep->taken.size() == 1 && r.replies().empty(),
                    "L47: no new attempt, no eviction, no reply");
        });
    }
    // L48 (R585-1 R2; LA l.201-203, l.417, l.423 "retention expiry includes equality"): at
    // age 300000 ms the unreserved kept login is retired and the next login is admitted.
    void L48_retention_300000() {
        scenario([] {
            LoginRig r;
            r.options.slot_count = 1;
            r.start_login();
            auto p = r.peer();
            accept_one(r, p, "L48: the first login is accepted and kept");
            const auto first = r.view();
            age(r, 300000);
            auto p2 = r.peer();
            require(!r.login(p2), "L48: the expired login is retired, the next one admitted");
            require(r.view().generation != first.generation, "L48: the slot holds the new Q");
            r.finished("L48: the new login's pipeline ends");
            require(r.keep->taken.size() == 2 && r.view().accepted,
                    "L48: the new login is accepted");
        });
    }
    // L49 (R585-1 R3; LA l.201-202): a login with its mint reserved is never retired, even at
    // the retention cutoff; the one-slot registry refuses the next login with no eviction.
    void L49_reserved_not_retired() {
        scenario([] {
            LoginRig r;
            r.options.slot_count = 1;
            r.start_login();
            auto p = r.peer();
            accept_one(r, p, "L49: the first login is accepted and kept");
            require(reserved(r.reserve(0, 7, 2000)), "L49: the kept login reserves its mint");
            const auto first = r.view();
            age(r, 300000);
            auto p2 = r.peer();
            require(r.login(p2) == Category::resource_refusal, "L49: a reserved login stays");
            require(r.views().size() == 1 && r.view().generation == first.generation &&
                        r.view().accepted->mint == ll::Mint::reserved && r.replies().empty(),
                    "L49: no new attempt, no eviction, no reply");
        });
    }
    // L50 (R585-1 R4; LA l.163 "Retained stale handles fail membership/generation checks",
    // LA14 "No actual member exists/current; refuse"): the retired login's handle never
    // reaches the slot's new occupant.
    void L50_retired_handle() {
        scenario([] {
            LoginRig r;
            r.options.slot_count = 1;
            r.start_login();
            auto p = r.peer();
            accept_one(r, p, "L50: the first login is accepted and kept");
            age(r, 300000);
            auto p2 = r.peer();
            require(!r.login(p2), "L50: the expired login is retired, the next one admitted");
            r.finished("L50: the new login's pipeline ends");
            require(r.keep->taken.size() == 2 && r.view().accepted,
                    "L50: the new login is accepted");
            require(!reserved(r.reserve(0, 1, 2000, 301000)),
                    "L50: the retired login's handle reserves nothing");
            require(r.view().accepted->mint == ll::Mint::available,
                    "L50: the new login's entry is untouched");
            require(reserved(r.reserve(1, 2, 2000, 301000)),
                    "L50: the new login reserves through its own handle");
        });
    }
};

QTEST_GUILESS_MAIN(Access008Tests)
#include "local_login_tests.moc"
