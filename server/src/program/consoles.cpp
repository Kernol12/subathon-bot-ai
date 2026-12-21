// SPDX-License-Identifier: GPL-3.0-or-later
#include "intake.hpp"

namespace subathon::server::program {
struct ProviderConsoles::State {};
ProviderConsoles::ProviderConsoles(const Program::Bound &, ProviderIO,
                                   std::optional<chain_state::ChainStoreLimits>) {}
ProviderConsoles::~ProviderConsoles() = default;
void ProviderConsoles::listen(const QStringList &, std::function<void(ConsoleReport)> done) {
    done({});
}
ConsoleReport ProviderConsoles::status() const { return {}; }
void ProviderConsoles::stop(Intake::Drained done) { done(); }
std::variant<Inert, std::optional<int>> provider_client(const QStringList &, int, std::ostream &) {
    return Inert{};
}
} // namespace subathon::server::program
