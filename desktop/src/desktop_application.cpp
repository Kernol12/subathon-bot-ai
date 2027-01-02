// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/desktop_application.hpp"
#include "subathon/desktop/credited_model.hpp"
#include "subathon/desktop/http_transport.hpp"
#include "subathon/desktop/rates_model.hpp"
#include "subathon/desktop/restore_model.hpp"
#include "subathon/desktop/review_model.hpp"

#include "elements_setup_http.hpp"
#include "guided_setup_http.hpp"
#include "milestone_http.hpp"
#include "overlay_links_http.hpp"
#include "provider_http.hpp"
#include "rules_setup_http.hpp"
#include "sign_out_http.hpp"
#include "time_setup_http.hpp"
#include "twitch_setup_http.hpp"

#include <QDesktopServices>
#include <QDir>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QLocale>
#include <QQmlApplicationEngine>
#include <QStyleHints>

namespace subathon::desktop {

namespace {
std::chrono::milliseconds monotonicNow() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch());
}
// The only place that opens an address, and only without an injected transport.
struct SystemBrowser final : TwitchBrowser {
    bool open(const QUrl &address) override { return QDesktopServices::openUrl(address); }
};
} // namespace

bool limitDiskCaches(DesktopPlatform platform) {
    if (platform != DesktopPlatform::Windows)
        return true;
    // Qt would write both caches into the profile of the user. Compiled-in QML stays in use.
    QCoreApplication::setAttribute(Qt::AA_DisableShaderDiskCache);
    return qputenv("QML_DISK_CACHE", "aot");
}

QString preferencesPath(DesktopPlatform platform, const QString &program, const QString &settings) {
    const bool windows = platform == DesktopPlatform::Windows;
    const auto &root = windows ? program : settings;
    if (!QDir::isAbsolutePath(root))
        return {};
    return QDir(root).filePath(windows ? QStringLiteral("data/preferences.ini")
                                       : QStringLiteral("preferences.ini"));
}

bool useBuiltInFont(const QString &bold) {
    const auto family = QStringLiteral("Noto Sans");
    QList<int> loaded;
    for (const auto &file : {QStringLiteral(":/fonts/NotoSans-Regular.ttf"), bold}) {
        loaded << QFontDatabase::addApplicationFont(file);
        if (!QFontDatabase::applicationFontFamilies(loaded.last()).contains(family)) {
            for (const int id : loaded)
                QFontDatabase::removeApplicationFont(id);
            qWarning("The built-in font did not load. The font of the system is used.");
            return false;
        }
    }
    // Only the size of the system's font stays.
    auto font = QGuiApplication::font();
    font.setFamilies({family});
    font.setStyleName({});
    font.setWeight(QFont::Normal);
    font.setItalic(false);
    QGuiApplication::setFont(font);
    return true;
}

struct DesktopApplication::Models {
    std::function<QTimeZone()> zone = &QTimeZone::systemTimeZone;
    std::unique_ptr<LanguageModel> language;
    std::unique_ptr<AppearanceModel> appearance;
    std::unique_ptr<QTimerClock> timer;
    Clock *clock = nullptr;
    NegotiateTransport *injected = nullptr;
    std::unique_ptr<QtHttpTransport> http;
    std::unique_ptr<ConnectionModel> connection;
    std::unique_ptr<SignOutTransport> signOutHttp; // outlives login
    QTimerClock loginWake;
    std::unique_ptr<LoginModel> login;
    std::unique_ptr<GuidedSetupTransport> guidedHttp;
    QTimerClock guidedWake;
    GuidedSetupModel guided{guidedWake, monotonicNow};
    std::unique_ptr<ProviderTransport> providerHttp;
    QTimerClock providerWake;
    ProviderStatusModel providers{providerWake, monotonicNow};
    std::unique_ptr<OverlayLinksTransport> overlayHttp;
    QTimerClock overlayWake;
    OverlayLinksModel overlays{overlayWake, monotonicNow};
    std::unique_ptr<TwitchSetupTransport> twitchHttp;
    SystemBrowser browser;
    QTimerClock twitchWake;
    TwitchSetupModel twitch{twitchWake, monotonicNow};
    std::unique_ptr<ElementsSetupTransport> elementsHttp;
    QTimerClock elementsWake;
    ElementsSetupModel elements{elementsWake, monotonicNow};
    std::unique_ptr<MilestoneTransport> progressHttp;
    QTimerClock progressWake;
    MilestoneViewModel milestones{progressWake, monotonicNow, [this] { return zone(); }};
    std::unique_ptr<TimeSetupTransport> timeHttp;
    QTimerClock timeWake;
    TimeSetupModel time{timeWake, monotonicNow, [this] { return zone(); }};
    std::unique_ptr<RulesSetupTransport> rulesHttp;
    QTimerClock rulesWake;
    RulesSetupModel rules{rulesWake, monotonicNow, [this] { return zone(); }};
    std::unique_ptr<MilestoneSetupTransport> targetsHttp;
    QTimerClock targetsWake;
    MilestoneSetupModel targets{targetsWake, monotonicNow};
    std::unique_ptr<ReviewTransport> reviewHttp;
    ReviewModel review{[this] { return zone(); }};
    CreditedModel credits{[this] { return zone(); }};
    RatesModel rates{[this] { return zone(); }};
    std::unique_ptr<RestoreTransport> restoreHttp; // outlives restore
    RestoreModel restore{[this] { return zone(); }};
    std::unique_ptr<QTimerClock> wake;
    std::unique_ptr<TimerViewModel> timerView;
    std::unique_ptr<OwnerSetupModel> setup; // destroyed before login and connection
};

DesktopApplication::DesktopApplication(QObject *parent)
    : QObject(parent), models_(std::make_unique<Models>()) {
    models_->timer = std::make_unique<QTimerClock>();
    models_->clock = models_->timer.get();
}

DesktopApplication::DesktopApplication(NegotiateTransport &transport, Clock &clock, QObject *parent,
                                       std::function<QTimeZone()> zone)
    : QObject(parent), models_(std::make_unique<Models>()) {
    models_->injected = &transport;
    models_->clock = &clock;
    models_->zone = std::move(zone);
}

DesktopApplication::~DesktopApplication() = default;

bool DesktopApplication::loadShell(QQmlApplicationEngine &engine, const QString &preferences) {
    auto *hints = QGuiApplication::styleHints();
    models_->appearance = std::make_unique<AppearanceModel>(hints->colorScheme(), preferences);
    auto *appearance = models_->appearance.get();
    connect(hints, &QStyleHints::colorSchemeChanged, appearance,
            [appearance](Qt::ColorScheme scheme) {
                appearance->setSystemDark(scheme == Qt::ColorScheme::Dark);
            });
    models_->language = LanguageModel::fromPreferences(QLocale::system().name(), preferences);
    models_->guided.setLanguageModel(*models_->language);
    models_->overlays.setLanguageModel(*models_->language);
    models_->milestones.setLanguageModel(*models_->language);
    models_->targets.setLanguageModel(*models_->language);
    models_->time.setLanguageModel(*models_->language);
    models_->rules.setLanguageModel(*models_->language);
    models_->review.setLanguageModel(*models_->language);
    models_->credits.setLanguageModel(*models_->language);
    models_->rates.setLanguageModel(*models_->language);
    models_->restore.setLanguageModel(*models_->language);
    if (timerView())
        timerView()->setLanguageModel(*models_->language);
    engine.setInitialProperties({{"desktop", QVariant::fromValue(this)},
                                 {"appearance", QVariant::fromValue(appearance)},
                                 {"guidedSetup", QVariant::fromValue(guidedSetup())},
                                 {"providerStatus", QVariant::fromValue(&models_->providers)},
                                 {"overlayLinks", QVariant::fromValue(&models_->overlays)},
                                 {"twitchSetup", QVariant::fromValue(&models_->twitch)},
                                 {"elementsSetup", QVariant::fromValue(&models_->elements)},
                                 {"milestoneView", QVariant::fromValue(&models_->milestones)},
                                 {"milestoneSetup", QVariant::fromValue(milestoneSetup())},
                                 {"review", QVariant::fromValue(review())},
                                 {"restore", QVariant::fromValue(restore())},
                                 {"timeSetup", QVariant::fromValue(&models_->time)},
                                 {"rulesSetup", QVariant::fromValue(rulesSetup())},
                                 {"language", QVariant::fromValue(models_->language.get())},
                                 {"visible", true}});
    engine.loadFromModule("Subathon.Desktop", "ShellWindow");
    return !engine.rootObjects().isEmpty();
}

bool DesktopApplication::connectToServer(const QString &address) {
    const QUrl origin(address, QUrl::StrictMode);
    if (!QtHttpTransport::acceptsOrigin(origin))
        return false;

    // Only replace a failed connection. An in-flight request can be running a
    // nested event loop, and a connected session belongs to its original server.
    if (connection()) {
        const auto state = connection()->state();
        if (state != ConnectionState::Offline && state != ConnectionState::Incompatible)
            return false;
        models_->clock->cancel();
        models_->guided.detach();
        models_->guidedHttp.reset();
        models_->providers.detach();
        models_->providerHttp.reset();
        models_->overlays.detach();
        models_->overlayHttp.reset();
        models_->twitch.detach();
        models_->twitchHttp.reset();
        models_->elements.detach();
        models_->elementsHttp.reset();
        models_->milestones.detach();
        models_->progressHttp.reset();
        models_->targets.detach();
        models_->targetsHttp.reset();
        models_->review.detach();
        models_->credits.detach();
        models_->rates.detach();
        models_->reviewHttp.reset();
        models_->restore.detach();
        models_->restoreHttp.reset();
        models_->time.detach();
        models_->timeHttp.reset();
        models_->rules.detach();
        models_->rulesHttp.reset();
        models_->timerView.reset();
        models_->setup.reset();
        models_->login.reset();
        models_->signOutHttp.reset();
        models_->connection.reset();
    }

    auto *transport = models_->injected;
    auto *guided = dynamic_cast<GuidedSetupTransport *>(transport);
    auto *progress = dynamic_cast<MilestoneTransport *>(transport);
    auto *targets = dynamic_cast<MilestoneSetupTransport *>(transport);
    auto *review = dynamic_cast<ReviewTransport *>(transport);
    auto *restore = dynamic_cast<RestoreTransport *>(transport);
    auto *time = dynamic_cast<TimeSetupTransport *>(transport);
    auto *rules = dynamic_cast<RulesSetupTransport *>(transport);
    auto *providers = dynamic_cast<ProviderTransport *>(transport);
    auto *overlays = dynamic_cast<OverlayLinksTransport *>(transport);
    auto *twitch = dynamic_cast<TwitchSetupTransport *>(transport);
    auto *browser = dynamic_cast<TwitchBrowser *>(transport);
    auto *elements = dynamic_cast<ElementsSetupTransport *>(transport);
    auto *signOut = dynamic_cast<SignOutTransport *>(transport);
    if (!transport) {
        models_->http = std::make_unique<QtHttpTransport>(origin);
        transport = models_->http.get();
        models_->guidedHttp = makeGuidedSetupHttp(origin);
        guided = models_->guidedHttp.get();
        models_->progressHttp = makeMilestoneHttp(origin);
        progress = models_->progressHttp.get();
        models_->targetsHttp = makeMilestoneSetupHttp(origin);
        targets = models_->targetsHttp.get();
        models_->reviewHttp = makeReviewHttp(origin);
        review = models_->reviewHttp.get();
        models_->restoreHttp = makeRestoreHttp(origin);
        restore = models_->restoreHttp.get();
        models_->timeHttp = makeTimeSetupHttp(origin);
        time = models_->timeHttp.get();
        models_->rulesHttp = makeRulesSetupHttp(origin);
        rules = models_->rulesHttp.get();
        models_->providerHttp = makeProviderHttp(origin);
        providers = models_->providerHttp.get();
        models_->overlayHttp = makeOverlayLinksHttp(origin);
        overlays = models_->overlayHttp.get();
        models_->twitchHttp = makeTwitchSetupHttp(origin);
        twitch = models_->twitchHttp.get();
        browser = &models_->browser;
        models_->elementsHttp = makeElementsSetupHttp(origin);
        elements = models_->elementsHttp.get();
        models_->signOutHttp = makeSignOutHttp(origin);
        signOut = models_->signOutHttp.get();
    }
    models_->connection = std::make_unique<ConnectionModel>(*transport, QStringList{},
                                                            retryPolicy(), *models_->clock);
    models_->login =
        std::make_unique<LoginModel>(*connection(), *transport, models_->loginWake, monotonicNow);
    if (signOut)
        login()->bindSignOut(*signOut);
    models_->setup = std::make_unique<OwnerSetupModel>(*connection(), *transport);
    if (auto *timerTransport = dynamic_cast<TimerTransport *>(transport)) {
        models_->wake = std::make_unique<QTimerClock>();
        models_->timerView = std::make_unique<TimerViewModel>(
            *connection(), *login(), *timerTransport, *models_->wake, monotonicNow);
        if (models_->language)
            timerView()->setLanguageModel(*models_->language);
    }
    if (guided)
        models_->guided.bind(*connection(), *login(), *guided);
    if (providers)
        models_->providers.bind(*connection(), *login(), *providers);
    if (overlays)
        models_->overlays.bind(*connection(), *login(), *overlays);
    if (twitch)
        models_->twitch.bind(*connection(), *login(), *twitch, browser);
    if (elements)
        models_->elements.bind(*connection(), *login(), *elements);
    if (progress)
        models_->milestones.bind(*connection(), *login(), *progress);
    if (review) {
        models_->review.bind(*connection(), *login(), *review);
        models_->credits.bind(*connection(), *login(), *review);
        models_->rates.bind(*connection(), *login(), *review);
    }
    if (restore)
        models_->restore.bind(*connection(), *login(), *restore);
    if (time)
        models_->time.bind(*connection(), *login(), *time);
    if (rules)
        models_->rules.bind(*connection(), *login(), *rules, &models_->time, &models_->guided,
                            timerView());
    if (targets)
        models_->targets.bind(
            *connection(), *login(), *targets,
            {timerView(), &models_->milestones, &models_->time, &models_->guided});
    emit modelsChanged();
    connection()->start();
    return true;
}

ConnectionModel *DesktopApplication::connection() const { return models_->connection.get(); }
TimerViewModel *DesktopApplication::timerView() const { return models_->timerView.get(); }
GuidedSetupModel *DesktopApplication::guidedSetup() const { return &models_->guided; }
RulesSetupModel *DesktopApplication::rulesSetup() const { return &models_->rules; }
MilestoneSetupModel *DesktopApplication::milestoneSetup() const { return &models_->targets; }
ReviewModel *DesktopApplication::review() const { return &models_->review; }
RestoreModel *DesktopApplication::restore() const { return &models_->restore; }
QObject *DesktopApplication::credits() const { return &models_->credits; }
QObject *DesktopApplication::rates() const { return &models_->rates; }
LoginModel *DesktopApplication::login() const { return models_->login.get(); }
OwnerSetupModel *DesktopApplication::ownerSetup() const { return models_->setup.get(); }
const Clock *DesktopApplication::clock() const { return models_->clock; }
RetryPolicy DesktopApplication::retryPolicy() const { return default_retry_policy(); }

} // namespace subathon::desktop
