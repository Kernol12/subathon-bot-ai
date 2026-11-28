// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../../server/src/startup_custody.hpp"
#include <ostream>

namespace subathon::server::startup_custody {

class BorrowedSocket {
  public:
    BorrowedSocket(int descriptor, SocketEndpoint actual, bool options_verified = true)
        : descriptor_(descriptor), actual_(std::move(actual)), options_verified_(options_verified) {
    }

    BorrowedSocket(const BorrowedSocket &) = delete;
    BorrowedSocket &operator=(const BorrowedSocket &) = delete;

    int descriptor() const {
        ++accesses_;
        return descriptor_;
    }
    const SocketEndpoint &endpoint() const {
        ++accesses_;
        return actual_;
    }
    bool verify_options() const {
        ++accesses_;
        return options_verified_;
    }
    unsigned accesses() const { return accesses_; }

  private:
    int descriptor_;
    SocketEndpoint actual_;
    bool options_verified_;
    mutable unsigned accesses_{};
};

inline void PrintTo(Route route, std::ostream *out) {
    *out << (route == Route::closing_400 ? "closing 400" : "existing route predicates");
}
inline void PrintTo(Turn turn, std::ostream *out) {
    switch (turn) {
    case Turn::pending:
        *out << "pending";
        break;
    case Turn::accepted:
        *out << "accepted";
        break;
    case Turn::stale:
        *out << "stale";
        break;
    case Turn::terminal:
        *out << "terminal";
        break;
    }
}

inline void PrintTo(const Snapshot &value, std::ostream *out) {
    const auto print = [out](const Endpoint &endpoint) {
        *out << (endpoint.binding.role == Role::application ? "application" : "overlay") << ' '
             << endpoint.binding.address << ':' << endpoint.binding.port << " options "
             << endpoint.options_verified;
    };
    *out << "application slot ";
    print(value.application);
    *out << ", overlay slot ";
    print(value.overlay);
    *out << ", scratch " << value.scratch_root;
}

} // namespace subathon::server::startup_custody

namespace subathon::server::startup_custody_candidate {
using namespace startup_custody;
using Candidate = Custody;
}
