// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/language_model.hpp"
#include "subathon/desktop/review_model.hpp"

namespace subathon::desktop {

// The exchange rates of the server (http-api-rates-v1). They are read on entry, by hand, after each
// command, and once after a connection that was lost and came back with the same session. They are
// forgotten when the page is left, the connection is lost or the session ends or is renewed.
// A choice of the source and a fetch are commands. Without a clear answer one is kept until the
// session ends, only retry() sends it again, and no other can be sent meanwhile. Detach before
// replacing a borrowed session or port.
class RatesModel final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool offered READ offered NOTIFY offeredChanged)
    Q_PROPERTY(QString statusId READ statusId NOTIFY changed) // why there are no rows, or empty
    // Lines as in ReviewModel. One with a text and a word has both: a value and what it means.
    Q_PROPERTY(QVariantList rows READ rows NOTIFY linesChanged)
    Q_PROPERTY(bool canCheck READ canCheck NOTIFY changed)
    // That of the last good read, which is "0" before the first choice, or empty.
    Q_PROPERTY(QString revision READ revision NOTIFY changed)
    Q_PROPERTY(bool canChoose READ canChoose NOTIFY changed) // or fetch
    // What became of the last command.
    Q_PROPERTY(QVariantList report READ report NOTIFY linesChanged)
    Q_PROPERTY(QString retryId READ retryId NOTIFY changed) // what retry() repeats, or empty

  public:
    explicit RatesModel(std::function<QTimeZone()> zone) : zone_(std::move(zone)) {
        connect(this, &RatesModel::changed, this, &RatesModel::linesChanged);
    }
    ~RatesModel() override { clear(); }
    void bind(ConnectionModel &connection, LoginModel &login, ReviewTransport &transport);
    void detach();
    // Spells rows and report in the chosen format, or else as the system did at their answer.
    void setLanguageModel(LanguageModel &language);
    bool offered() const { return offered_; }
    QString statusId() const { return status_; }
    QVariantList rows() const { return rows_; }
    bool canCheck() const { return open_ && connected_ && !waiting_; }
    QString revision() const { return revision_; }
    bool canChoose() const { return canCheck() && !revision_.isEmpty() && !kept_; }
    QVariantList report() const;
    QString retryId() const;
    Q_INVOKABLE void enter();
    Q_INVOKABLE void leave();
    Q_INVOKABLE void check();  // reads them again
    Q_INVOKABLE void choose(); // the only source there is
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void retry(); // the kept command, byte for byte

  signals:
    void changed();
    void linesChanged(); // also if only the format is another, which is no news of the page
    void offeredChanged();

  private:
    struct Command {
        bool choice; // or a fetch
        QString id;
        QByteArray bytes;
        bool repeated = false;
    };
    struct Source {
        QJsonObject state;
        QTimeZone zone;
        QLocale usual;
    };
    struct Moment {
        qint64 utc;
        QTimeZone zone;
        QLocale usual;
    };
    void tell(const QVariantList &report = {});
    void sessionChanged();
    void clear();
    void send(bool choice);
    void request();
    void complete(const TransportResult &result);
    void completeCommand(const HttpReply &reply);
    QString take(const HttpReply &reply);

    std::function<QTimeZone()> zone_;
    ConnectionModel *connection_ = nullptr;
    LoginModel *login_ = nullptr;
    ReviewTransport *transport_ = nullptr;
    std::unique_ptr<QObject> links_; // all connections end with it
    quint64 generation_ = 0, session_ = 0;
    bool offered_ = false, connected_ = false, open_ = false, waiting_ = false;
    bool returned_ = false; // read again by itself after a loss, and not answered since
    QString status_, revision_;
    QVariantList rows_, report_;
    std::optional<Source> source_;   // of the rows, if they show a state
    std::optional<Moment> eligible_; // the last line of the report, if it has one
    std::optional<QLocale> format_;  // the chosen one
    QMetaObject::Connection languageConnection_;
    std::optional<Command> sending_, kept_; // under way, and sent without a clear answer
};

} // namespace subathon::desktop
