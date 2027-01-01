// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/appearance_model.hpp"
#include "subathon/desktop/language_model.hpp"
#include "subathon/desktop/login_model.hpp"
#include "subathon/desktop/owner_setup_model.hpp"

#include "subathon/desktop/timer_view_model.hpp"

#include <QTimeZone>

#include <memory>

class QQmlApplicationEngine;

namespace subathon::desktop {

// What depends on the system: where the preferences are kept and which caches Qt may write. Both
// functions take the system, so that either host can try both.
enum class DesktopPlatform { Linux, Windows };
#ifdef Q_OS_WIN
inline constexpr auto nativePlatform = DesktopPlatform::Windows;
#else
inline constexpr auto nativePlatform = DesktopPlatform::Linux;
#endif

// Runs before the QGuiApplication. False: a setting did not take effect.
bool limitDiskCaches(DesktopPlatform platform);
// The preferences file for the folder of the program and that of the user's settings, both
// absolute. Empty without the one that this system uses; there is no second place.
QString preferencesPath(DesktopPlatform platform, const QString &program, const QString &settings);

// Makes the built-in Noto Sans the font of the program. Runs once, after the QGuiApplication and
// before the first QML engine. False: a font did not load, the font of the system stays and one
// line in the log says so. Only a test names another file for the bold one.
bool useBuiltInFont(const QString &bold = QStringLiteral(":/fonts/NotoSans-Bold.ttf"));

// The application outlives the shell. The injected transport and clock are borrowed. `zone`
// says in which time zone the hard end is shown; as a rule it is this computer's.
class DesktopApplication final : public QObject {
    Q_OBJECT
    Q_PROPERTY(ConnectionModel *connection READ connection NOTIFY modelsChanged)
    Q_PROPERTY(TimerViewModel *timerView READ timerView NOTIFY modelsChanged)
    Q_PROPERTY(LoginModel *login READ login NOTIFY modelsChanged)
    Q_PROPERTY(OwnerSetupModel *ownerSetup READ ownerSetup NOTIFY modelsChanged)
    Q_PROPERTY(QObject *credits READ credits CONSTANT) // a CreditedModel
    Q_PROPERTY(QObject *rates READ rates CONSTANT)     // a RatesModel

  public:
    explicit DesktopApplication(QObject *parent = nullptr);
    DesktopApplication(NegotiateTransport &transport, Clock &clock, QObject *parent = nullptr,
                       std::function<QTimeZone()> zone = &QTimeZone::systemTimeZone);
    ~DesktopApplication() override;

    // Reads the appearance and the language from the file `preferences` and saves there what the
    // user chooses (see the two models). An empty or relative name keeps both in memory only.
    bool loadShell(QQmlApplicationEngine &engine, const QString &preferences = {});
    // False rejects the address before sending anything. An accepted address starts negotiation.
    Q_INVOKABLE bool connectToServer(const QString &address);
    ConnectionModel *connection() const;
    TimerViewModel *timerView() const;
    LoginModel *login() const;
    class GuidedSetupModel *guidedSetup() const;
    class RulesSetupModel *rulesSetup() const;
    class MilestoneSetupModel *milestoneSetup() const;
    class ReviewModel *review() const;
    class RestoreModel *restore() const;
    QObject *credits() const;
    QObject *rates() const;
    // Offered next to login on the same connection (#1187).
    OwnerSetupModel *ownerSetup() const;
    const Clock *clock() const;
    RetryPolicy retryPolicy() const;

  signals:
    void modelsChanged();

  private:
    struct Models;
    std::unique_ptr<Models> models_;
};

} // namespace subathon::desktop
