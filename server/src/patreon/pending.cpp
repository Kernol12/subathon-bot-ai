// SPDX-License-Identifier: GPL-3.0-or-later
// PATREON-001 tests commit only. Explicit missing behavior, including on
// negative paths. No storage, verification or provider operations.
#include <subathon/server/patreon/routes.hpp>

namespace subathon::server::patreon {
namespace {
constexpr auto pending = Result::not_implemented;
}
bool authentic(QByteArrayView, QByteArrayView, QByteArrayView) { return false; }
GrantWriter::GrantWriter(SqliteWriter &, const CredentialKey &, Authority &) {}
Snapshot GrantWriter::read(const Initiator &, Operation) {
    return {pending, {}, ConnectorConsent::unknown};
}
Result GrantWriter::install(const Attempt &, const Evidence &) { return pending; }
Result GrantWriter::disconnect(const Attempt &) { return pending; }
Result publication(const SqliteWorkResult &, Result) { return pending; }

Routes::Routes(Installation, GrantWriter &, Provider &, Runtime &) {}
Guidance Routes::setup(const Initiator &) { return {pending, {}, {}}; }
Link Routes::begin(const Initiator &) { return {pending, {}}; }
Result Routes::disconnect(const Initiator &) { return pending; }
Health Routes::health(const Initiator &) { return {pending, pending, {}}; }
void Routes::callback(Callback, Response response) { response.deliver({501, pending}); }
void Routes::webhook(Webhook, Response response) { response.deliver({501, pending}); }
} // namespace subathon::server::patreon
