// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/owner_setup_model.hpp"

namespace subathon::desktop {

// #1187 phase T stub: fails closed. Setup is never offered, nothing is sent and a submit
// reports failure. Phase C replaces the bodies.

OwnerSetupModel::OwnerSetupModel(ConnectionModel &connection, NegotiateTransport &transport,
                                 QObject *parent)
    : QObject(parent), connection_(connection), transport_(transport) {}

OwnerSetupModel::~OwnerSetupModel() { wipeCodes(); }

OwnerSetupModel::State OwnerSetupModel::state() const { return state_; }
bool OwnerSetupModel::canSetUp() const { return false; }
QString OwnerSetupModel::labelId() const { return {}; }
QStringList OwnerSetupModel::recoveryCodes() const { return {}; }

void OwnerSetupModel::submit(QString setupCode, const QString &, QString password) {
    setupCode.fill(QChar::Null);
    password.fill(QChar::Null);
    state_ = State::Failed;
    emit changed();
}

void OwnerSetupModel::acknowledgeCodes() {}

void OwnerSetupModel::wipeCodes() {
    for (auto &code : codes_)
        code.fill(QChar::Null);
    codes_.clear();
}

} // namespace subathon::desktop
