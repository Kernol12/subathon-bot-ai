// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-001c (#1118): the production twitch::HttpPort on Qt Network (advisor decision 1118.1).
// Contract: twitch_http_adapter.hpp. One private network thread runs every connection; exchange()
// posts a job to it and waits on the job until it is done or the deadline passes.
//
// not_sent proof: the network thread sets `written` under the job lock just before its first
// write, and only while the caller has not set `aborted`; a caller that gives up at the deadline
// sets `aborted` under the same lock and answers not_sent exactly when `written` is still false.
// It then tears the connection down on the network thread and waits for that, so when exchange()
// returns, the adapter neither reads the caller's request any more nor holds a reply byte.
//
// Erasure (333.43, 333.45): every reply byte the adapter reads goes into one wire::Text (wiped
// on growth and before return). The reader keeps only offsets into it. The request is written
// piecewise from the caller's strings. The response strings are built once at their final size
// on the caller's thread, after the reply was classified complete.
#include "wire.hpp"

#include <QByteArray>
#include <QHostAddress>
#include <QList>
#include <QMetaObject>
#include <QNetworkProxy>
#include <QObject>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QSslSocket>
#include <QString>
#include <QThread>
#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <subathon/server/detail/twitch_http_loopback.hpp>
#include <subathon/server/twitch_http_adapter.hpp>
#include <tuple>
#include <utility>
#include <vector>

namespace subathon::server::twitch {
namespace {

using Hosts = std::span<const std::string_view>; // Of one of these two lists.
constexpr std::array<std::string_view, 2> twitch_hosts{"id.twitch.tv", "api.twitch.tv"};
constexpr std::array<std::string_view, 1> frankfurter_hosts{"api.frankfurter.dev"};
constexpr std::size_t no_limit = std::numeric_limits<std::size_t>::max();

// --- Request rules ------------------------------------------------------------------------------

bool ascii_iequal(std::string_view a, std::string_view b) {
    return std::ranges::equal(a, b, [](char x, char y) {
        const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c; };
        return lower(x) == lower(y);
    });
}

// RFC 9110 token.
bool is_token(std::string_view text) {
    constexpr std::string_view marks = "!#$%&'*+-.^_`|~";
    return !text.empty() && std::ranges::all_of(text, [&](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               marks.find(c) != std::string_view::npos;
    });
}

bool header_allowed(std::string_view name, std::string_view value) {
    for (const std::string_view framing :
         {"Host", "Content-Length", "Transfer-Encoding", "Connection"})
        if (ascii_iequal(name, framing))
            return false;
    return is_token(name) &&
           value.find_first_of(std::string_view("\r\n\0", 3)) == std::string_view::npos;
}

// The host and the target (path plus query) of an allowed url.
struct Target {
    std::string_view host;
    std::string_view target;
};
std::optional<Target> parse_url(std::string_view url, Hosts hosts) {
    constexpr std::string_view scheme = "https://";
    if (!url.starts_with(scheme))
        return std::nullopt;
    const auto rest = url.substr(scheme.size());
    for (const auto host : hosts) {
        if (!rest.starts_with(host) || rest.size() == host.size() || rest[host.size()] != '/')
            continue;
        const auto target = rest.substr(host.size());
        if (target.find_first_of(std::string_view("# \r\n\0", 5)) != std::string_view::npos)
            return std::nullopt;
        return Target{host, target};
    }
    return std::nullopt;
}

bool request_allowed(const HttpRequest &request) {
    const bool method =
        (request.method == "GET" && request.form_body.empty()) || request.method == "POST";
    return method && request.deadline.count() > 0 &&
           std::ranges::all_of(request.headers,
                               [](const auto &h) { return header_allowed(h.first, h.second); });
}

// --- Response reader ----------------------------------------------------------------------------

// An offset range in the receive buffer.
struct Span {
    std::size_t at = 0, size = 0;
};

// Reads one HTTP/1.1 response (the header contract's response rules) incrementally from the
// bytes received so far. It keeps only offsets and numbers, never reply bytes.
class Reader {
  public:
    enum class Result { more, complete, refused };
    Reader(std::size_t max_header, std::size_t max_body)
        : max_header_(max_header), max_body_(max_body) {}

    Result advance(std::string_view raw) {
        while (true) {
            if (phase_ == Phase::done)
                return Result::complete;
            if (phase_ == Phase::body || phase_ == Phase::chunk_data) {
                const auto take = std::min(remaining_, raw.size() - pos_);
                if (take > 0)
                    body_.push_back({pos_, take});
                pos_ += take;
                remaining_ -= take;
                if (remaining_ > 0)
                    return Result::more;
                phase_ = phase_ == Phase::body ? Phase::done : Phase::chunk_end;
                continue;
            }
            std::string_view line;
            switch (next_line(raw, line)) {
            case Result::more:
                return Result::more;
            case Result::refused:
                return Result::refused;
            case Result::complete:
                break;
            }
            if (!take_line(line))
                return Result::refused;
        }
    }

    int status() const { return status_; }
    const std::vector<std::pair<Span, Span>> &fields() const { return fields_; }
    const std::vector<Span> &body() const { return body_; }
    std::size_t body_size() const { return body_size_; }

  private:
    enum class Phase {
        status_line,
        fields,
        body,
        chunk_size,
        chunk_data,
        chunk_end,
        trailers,
        done
    };

    // The next CRLF-terminated line, counted against max_header_bytes; a bare CR or LF, a NUL or
    // a partial line already over the bound is refused.
    Result next_line(std::string_view raw, std::string_view &line) {
        const auto lf = raw.find('\n', pos_);
        if (lf == std::string_view::npos) {
            const auto partial = raw.size() - pos_;
            return partial > max_header_ - std::min(max_header_, header_used_) ? Result::refused
                                                                               : Result::more;
        }
        const auto length = lf + 1 - pos_;
        if (length > max_header_ - std::min(max_header_, header_used_) || lf == pos_ ||
            raw[lf - 1] != '\r')
            return Result::refused;
        line = raw.substr(pos_, length - 2);
        line_at_ = pos_;
        if (line.find_first_of(std::string_view("\r\n\0", 3)) != std::string_view::npos)
            return Result::refused;
        header_used_ += length;
        pos_ = lf + 1;
        return Result::complete;
    }

    bool take_line(std::string_view line) {
        switch (phase_) {
        case Phase::status_line:
            return take_status(line);
        case Phase::fields:
            return line.empty() ? end_of_fields() : take_field(line, !interim_);
        case Phase::chunk_size:
            return take_chunk_size(line);
        case Phase::chunk_end:
            phase_ = Phase::chunk_size;
            return line.empty();
        case Phase::trailers:
            if (line.empty()) {
                phase_ = Phase::done;
                return true;
            }
            return take_field(line, false);
        default:
            return false;
        }
    }

    bool take_status(std::string_view line) {
        if (line.size() < 13 || !(line.starts_with("HTTP/1.1 ") || line.starts_with("HTTP/1.0 ")) ||
            line[12] != ' ')
            return false;
        int code = 0;
        for (std::size_t i = 9; i < 12; ++i) {
            if (line[i] < '0' || line[i] > '9')
                return false;
            code = code * 10 + (line[i] - '0');
        }
        if (code < 100 || code > 599)
            return false;
        for (const char c : line.substr(13)) {
            const auto u = static_cast<unsigned char>(c);
            if (u != '\t' && (u < 0x20 || u == 0x7f))
                return false;
        }
        interim_ = code < 200;
        status_ = code;
        phase_ = Phase::fields;
        return true;
    }

    bool take_field(std::string_view line, bool record) {
        if (line.front() == ' ' || line.front() == '\t')
            return false; // obs-fold
        const auto colon = line.find(':');
        if (colon == std::string_view::npos || !is_token(line.substr(0, colon)))
            return false;
        auto value = line.substr(colon + 1);
        const auto first = value.find_first_not_of(" \t");
        value = first == std::string_view::npos ? std::string_view{} : value.substr(first);
        value = value.substr(0, value.find_last_not_of(" \t") + 1);
        const auto name = line.substr(0, colon);
        if (!record)
            return true;
        const std::size_t name_at = line_at_;
        const std::size_t value_at = value.empty()
                                         ? line_at_ + colon + 1
                                         : line_at_ + std::size_t(value.data() - line.data());
        fields_.push_back({{name_at, name.size()}, {value_at, value.size()}});
        if (ascii_iequal(name, "Content-Length")) {
            std::size_t length = 0;
            const auto [end, error] =
                std::from_chars(value.data(), value.data() + value.size(), length);
            if (value.empty() || error != std::errc{} || end != value.data() + value.size() ||
                (content_length_ && *content_length_ != length))
                return false;
            content_length_ = length;
        } else if (ascii_iequal(name, "Transfer-Encoding")) {
            ++transfer_encodings_;
            chunked_ = ascii_iequal(value, "chunked");
        }
        return true;
    }

    bool end_of_fields() {
        if (interim_) { // 1xx: dropped; the next response follows
            phase_ = Phase::status_line;
            return true;
        }
        if (transfer_encodings_ > 0 && (content_length_ || transfer_encodings_ > 1 || !chunked_))
            return false;
        if (status_ == 204 || status_ == 304) {
            phase_ = Phase::done;
            return true;
        }
        if (transfer_encodings_ == 1) {
            phase_ = Phase::chunk_size;
            return true;
        }
        if (!content_length_ || *content_length_ > max_body_)
            return false; // close-delimited, or over the body bound
        remaining_ = body_size_ = *content_length_;
        phase_ = remaining_ == 0 ? Phase::done : Phase::body;
        return true;
    }

    bool take_chunk_size(std::string_view line) {
        const auto digits = line.substr(0, line.find(';'));
        std::size_t size = 0;
        const auto [end, error] =
            std::from_chars(digits.data(), digits.data() + digits.size(), size, 16);
        if (digits.empty() || error != std::errc{} || end != digits.data() + digits.size())
            return false; // malformed or overflowing
        if (size == 0) {
            phase_ = Phase::trailers;
            return true;
        }
        if (size > max_body_ - body_size_)
            return false;
        body_size_ += size;
        remaining_ = size;
        phase_ = Phase::chunk_data;
        return true;
    }

    std::size_t max_header_, max_body_;
    Phase phase_ = Phase::status_line;
    std::size_t pos_ = 0, line_at_ = 0, header_used_ = 0, remaining_ = 0, body_size_ = 0;
    int status_ = 0;
    bool interim_ = false, chunked_ = false;
    int transfer_encodings_ = 0;
    std::optional<std::size_t> content_length_;
    std::vector<std::pair<Span, Span>> fields_;
    std::vector<Span> body_;
};

// One exchange, shared by the caller and the network thread. The flags and the outcome are read
// and written under `lock`; the network thread reads `request` only before it sets `done` and
// while the caller waits.
struct Job {
    Job(const HttpRequest &r, Target t)
        : request(r), where(t), reader(r.max_header_bytes, r.max_body_bytes) {}
    const HttpRequest &request;
    Target where;
    QString connect_to;
    std::uint16_t port = 443;
    std::mutex lock;
    std::condition_variable changed;
    bool aborted = false, written = false, done = false;
    std::optional<TransportFailure> failure;
    // On success exchange takes the buffer because the shared job can outlive the call.
    wire::Text raw;
    Reader reader;
};

// The network thread's side of one exchange.
struct Link {
    std::shared_ptr<Job> job;
    QSslSocket *socket = nullptr;
    wire::Text raw;
    std::size_t capacity = 0, limit = 0;
};

// The HttpResponse, each string allocated once at its final size.
HttpResponse response_of(std::string_view raw, const Reader &reader) {
    HttpResponse out;
    out.status = reader.status();
    out.headers.reserve(reader.fields().size());
    for (const auto &[name, value] : reader.fields())
        out.headers.emplace_back(std::piecewise_construct,
                                 std::forward_as_tuple(raw.data() + name.at, name.size),
                                 std::forward_as_tuple(raw.data() + value.at, value.size));
    std::string body(reader.body_size(), '\0');
    std::size_t at = 0;
    for (const auto &piece : reader.body()) {
        std::copy_n(raw.data() + piece.at, piece.size, body.data() + at);
        at += piece.size;
    }
    out.body = std::move(body);
    return out;
}

} // namespace

struct TwitchHttpAdapter::State {
    explicit State(Hosts only) : hosts(only) {}

    const Hosts hosts;
    QThread thread;
    QObject *context = nullptr; // lives on `thread`
    bool loopback = false;
    std::vector<detail::LoopbackRoute> routes;
    QList<QSslCertificate> trusted;
    std::map<const Job *, std::unique_ptr<Link>> links; // network thread only

    template <class F> void on_thread(F &&f, Qt::ConnectionType type) {
        QMetaObject::invokeMethod(context, std::forward<F>(f), type);
    }

    QSslConfiguration tls() const {
        auto config = QSslConfiguration::defaultConfiguration();
        if (loopback)
            config.setCaCertificates(trusted);
        config.setPeerVerifyMode(QSslSocket::VerifyPeer);
        config.setProtocol(QSsl::SecureProtocols);
        config.setAllowedNextProtocols({QByteArrayLiteral("http/1.1")});
        config.setSslOption(QSsl::SslOptionDisableSessionTickets, true);
        config.setSslOption(QSsl::SslOptionDisableSessionSharing, true);
        config.setSslOption(QSsl::SslOptionDisableSessionPersistence, true);
        return config;
    }

    // Network thread: opens the connection unless the caller already gave up.
    void start(const std::shared_ptr<Job> &job) {
        {
            std::lock_guard lock(job->lock);
            if (job->aborted)
                return;
        }
        auto link = std::make_unique<Link>();
        link->job = job;
        link->limit = job->request.max_header_bytes > no_limit - job->request.max_body_bytes
                          ? no_limit
                          : job->request.max_header_bytes + job->request.max_body_bytes;
        link->capacity = std::min<std::size_t>(link->limit, 4096);
        link->raw = wire::Text(link->capacity);
        auto *socket = link->socket = new QSslSocket(context);
        socket->setProxy(QNetworkProxy::NoProxy);
        socket->setSslConfiguration(tls());
        const Job *key = job.get();
        links.emplace(key, std::move(link));
        QObject::connect(socket, &QSslSocket::encrypted, context, [this, key] { encrypted(key); });
        QObject::connect(socket, &QIODevice::readyRead, context, [this, key] { read(key); });
        QObject::connect(socket, &QAbstractSocket::errorOccurred, context,
                         [this, key] { ended(key); });
        QObject::connect(socket, &QAbstractSocket::disconnected, context,
                         [this, key] { ended(key); });
        socket->connectToHostEncrypted(job->connect_to, job->port,
                                       QString::fromLatin1(job->where.host), QIODevice::ReadWrite);
    }

    Link *find(const Job *key) {
        const auto it = links.find(key);
        return it == links.end() ? nullptr : it->second.get();
    }

    // Network thread: the handshake is done; writes the request unless the caller gave up.
    void encrypted(const Job *key) {
        auto *link = find(key);
        if (!link)
            return;
        const auto alpn = link->socket->sslConfiguration().nextNegotiatedProtocol();
        if (!alpn.isEmpty() && alpn != QByteArrayLiteral("http/1.1"))
            return finish(key, TransportFailure::not_sent);
        {
            std::lock_guard lock(link->job->lock);
            if (link->job->aborted)
                return;
            link->job->written = true;
        }
        // The caller waits for this thread before it releases the request (see exchange()).
        const auto &request = link->job->request;
        auto *socket = link->socket;
        const auto put = [socket](std::string_view text) {
            socket->write(text.data(), static_cast<qint64>(text.size()));
        };
        put(request.method);
        put(" ");
        put(link->job->where.target);
        put(" HTTP/1.1\r\nHost: ");
        put(link->job->where.host);
        put("\r\n");
        for (const auto &[name, value] : request.headers) {
            put(name);
            put(": ");
            put(value);
            put("\r\n");
        }
        if (request.method == "POST") {
            std::array<char, 24> digits{};
            const auto end = std::to_chars(digits.data(), digits.data() + digits.size(),
                                           request.form_body.size())
                                 .ptr;
            put("Content-Length: ");
            put({digits.data(), static_cast<std::size_t>(end - digits.data())});
            put("\r\n");
        }
        put("Accept-Encoding: identity\r\nConnection: close\r\n\r\n");
        put(request.form_body);
    }

    // Network thread: moves the received bytes into the wiped buffer and reads them.
    void read(const Job *key) {
        auto *link = find(key);
        if (!link)
            return;
        {
            std::lock_guard lock(link->job->lock);
            if (!link->job->written)
                return;
        }
        auto *socket = link->socket;
        char c = 0;
        while (socket->bytesAvailable() > 0) {
            if (link->raw.size() == link->capacity && !grow(*link))
                break;
            if (!socket->getChar(&c))
                break;
            link->raw.push_back(c);
        }
        c = 0;
        switch (link->job->reader.advance(link->raw.view())) {
        case Reader::Result::complete:
            return finish(key, std::nullopt);
        case Reader::Result::refused:
            return finish(key, TransportFailure::outcome_unknown);
        case Reader::Result::more:
            if (link->raw.size() == link->limit && socket->bytesAvailable() > 0)
                return finish(key, TransportFailure::outcome_unknown); // over a bound
            return;
        }
    }

    // A larger wiped buffer; the old one is wiped when it goes.
    static bool grow(Link &link) {
        if (link.capacity >= link.limit)
            return false;
        const auto next = link.capacity > link.limit / 2
                              ? link.limit
                              : std::max<std::size_t>(4096, link.capacity * 2);
        wire::Text bigger(next);
        for (const char c : link.raw.view())
            bigger.push_back(c);
        link.raw = std::move(bigger);
        link.capacity = next;
        return true;
    }

    // Network thread: the connection failed or closed.
    void ended(const Job *key) {
        auto *link = find(key);
        if (!link)
            return;
        bool written = false;
        {
            std::lock_guard lock(link->job->lock);
            written = link->job->written;
        }
        if (!written)
            return finish(key, TransportFailure::not_sent);
        read(key); // bytes that arrived with the close
        if (find(key))
            finish(key, TransportFailure::outcome_unknown);
    }

    // Network thread: ends the exchange. nullopt hands the buffer and the reader to the caller.
    void finish(const Job *key, std::optional<TransportFailure> failure) {
        const auto it = links.find(key);
        if (it == links.end())
            return;
        auto link = std::move(it->second);
        links.erase(it);
        QObject::disconnect(link->socket, nullptr, context, nullptr);
        link->socket->abort();
        link->socket->deleteLater();
        if (failure)
            link->raw = wire::Text{}; // The caller can return as soon as we unlock.
        auto &job = *link->job;
        std::lock_guard lock(job.lock);
        if (job.aborted || job.done)
            return;
        job.done = true;
        job.failure = failure;
        if (!failure)
            job.raw = std::move(link->raw);
        job.changed.notify_all();
    }

    // Network thread: the caller gave up; tears the connection down (the buffer is wiped).
    void abort(const Job *key) { finish(key, TransportFailure::outcome_unknown); }
};

TwitchHttpAdapter::TwitchHttpAdapter(std::unique_ptr<State> state) : state_(std::move(state)) {
    state_->context = new QObject;
    state_->context->moveToThread(&state_->thread);
    state_->thread.start();
}

TwitchHttpAdapter::TwitchHttpAdapter() : TwitchHttpAdapter(std::make_unique<State>(twitch_hosts)) {}
TwitchHttpAdapter::TwitchHttpAdapter(Frankfurter)
    : TwitchHttpAdapter(std::make_unique<State>(frankfurter_hosts)) {}

TwitchHttpAdapter::~TwitchHttpAdapter() {
    state_->on_thread(
        [s = state_.get()] {
            s->links.clear();
            delete s->context;
            s->context = nullptr;
        },
        Qt::BlockingQueuedConnection);
    state_->thread.quit();
    state_->thread.wait();
}

std::variant<HttpResponse, TransportFailure>
TwitchHttpAdapter::exchange(const HttpRequest &request) {
    const auto deadline = std::chrono::steady_clock::now() + request.deadline;
    const auto target = parse_url(request.url, state_->hosts);
    if (!target || !request_allowed(request))
        return TransportFailure::not_sent;
    auto job = std::make_shared<Job>(request, *target);
    if (state_->loopback) {
        const auto route =
            std::ranges::find(state_->routes, target->host, &detail::LoopbackRoute::host);
        if (route == state_->routes.end())
            return TransportFailure::not_sent;
        const QHostAddress ip(QString::fromStdString(route->address));
        if (!(ip.isNull() ? route->address.ends_with(".invalid") : ip.isLoopback()))
            return TransportFailure::not_sent;
        job->connect_to = QString::fromStdString(route->address);
        job->port = route->port;
    } else {
        job->connect_to = QString::fromLatin1(target->host);
    }
    auto *state = state_.get();
    state->on_thread([state, job] { state->start(job); }, Qt::QueuedConnection);

    std::unique_lock lock(job->lock);
    job->changed.wait_until(lock, deadline, [&] { return job->done; });
    if (!job->done) {
        job->aborted = true;
        const auto outcome =
            job->written ? TransportFailure::outcome_unknown : TransportFailure::not_sent;
        lock.unlock();
        const Job *key = job.get();
        state->on_thread([state, key] { state->abort(key); }, Qt::BlockingQueuedConnection);
        return outcome;
    }
    lock.unlock();
    if (job->failure)
        return *job->failure;
    wire::Text raw = std::move(job->raw);
    return std::variant<HttpResponse, TransportFailure>(response_of(raw.view(), job->reader));
}

std::unique_ptr<TwitchHttpAdapter>
detail::TwitchHttpLoopback::make(std::vector<LoopbackRoute> routes, std::string ca_pem,
                                 LoopbackHosts hosts) {
    auto adapter = hosts == LoopbackHosts::frankfurter
                       ? std::make_unique<TwitchHttpAdapter>(TwitchHttpAdapter::Frankfurter{})
                       : std::make_unique<TwitchHttpAdapter>();
    adapter->state_->loopback = true;
    adapter->state_->routes = std::move(routes);
    adapter->state_->trusted =
        QSslCertificate::fromData(QByteArray::fromStdString(ca_pem), QSsl::Pem);
    return adapter;
}

} // namespace subathon::server::twitch
