// SPDX-License-Identifier: GPL-3.0-or-later
#include "deployment.hpp"
#include "account_capture_identity.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <algorithm>
#include <cerrno>
#include <charconv>
#include <cstring>
#include <fcntl.h>
#include <string_view>
#include <sys/stat.h>
#include <unistd.h>

namespace subathon::server::program {
namespace {
using View = std::string_view;
using Options = QMap<QString, QString>;
constexpr auto invalid = "deployment.invalid";
constexpr auto unavailable = "deployment.unavailable";
constexpr auto bad_arguments = "deployment.arguments";
constexpr View characters = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-";
constexpr View hex = "0123456789abcdef";

bool path_syntax(View path) {
    if (path.size() > 4095 || !path.starts_with('/'))
        return false;
    do {
        path.remove_prefix(1);
        const auto slash = path.find('/');
        const auto name = path.substr(0, slash);
        if (name.empty() || name == "." || name == ".." || !std::ranges::all_of(name, [](char c) {
                return c == '+' || characters.find(c) != View::npos;
            }))
            return false;
        if (slash == View::npos)
            return true;
        path.remove_prefix(slash);
    } while (true);
}

struct Descriptor {
    int fd;
    explicit Descriptor(int value) : fd(value) {}
    Descriptor(const Descriptor &) = delete;
    Descriptor &operator=(const Descriptor &) = delete;
    ~Descriptor() {
        if (fd >= 0)
            ::close(fd);
    }
};

// Walk from / using the checked directory itself for each lookup.
int open_record(View path) {
    constexpr int directory = O_PATH | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW;
    Descriptor parent(::open("/", directory));
    for (;;) {
        struct stat st{};
        if (::fstat(parent.fd, &st) != 0 || (st.st_uid != 0 && st.st_uid != geteuid()) ||
            ((st.st_mode & 0022) && !(st.st_uid == 0 && (st.st_mode & S_ISVTX))))
            return -1;
        path.remove_prefix(1);
        const auto slash = path.find('/');
        const std::string name(path.substr(0, slash));
        if (slash == View::npos) {
            if (st.st_uid != geteuid() || (st.st_mode & 07777) != 0700)
                return -1;
            return ::openat(parent.fd, name.c_str(),
                            O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK | O_NOCTTY);
        }
        const int next = ::openat(parent.fd, name.c_str(), directory);
        ::close(parent.fd);
        parent.fd = next;
        path.remove_prefix(slash);
    }
}

bool same_file(const struct stat &a, const struct stat &b) {
    return a.st_dev == b.st_dev && a.st_ino == b.st_ino;
}

bool separate(const Options &options, const struct stat &record) {
    for (auto key : {"--configuration", "--database", "--credential-key"}) {
        if (!options.contains(key))
            continue;
        const auto other = options.value(key);
        const auto absolute = QFileInfo(other).absoluteFilePath();
        if (absolute == options.value("--deployment"))
            return false;
        // Check both the supplied name and the absolute path used by the store.
        for (const auto &path : {other, absolute}) {
            struct stat st{};
            if (::stat(QFile::encodeName(path).constData(), &st) == 0) {
                if (same_file(st, record))
                    return false;
            } else if (errno != ENOENT) {
                return false;
            }
        }
    }
    return true;
}

bool stable(const struct stat &a, const struct stat &b) {
    return same_file(a, b) && a.st_size == b.st_size && a.st_mode == b.st_mode &&
           a.st_uid == b.st_uid && a.st_nlink == b.st_nlink &&
           a.st_mtim.tv_sec == b.st_mtim.tv_sec && a.st_mtim.tv_nsec == b.st_mtim.tv_nsec &&
           a.st_ctim.tv_sec == b.st_ctim.tv_sec && a.st_ctim.tv_nsec == b.st_ctim.tv_nsec;
}

// Every field is mandatory and nonempty. Consume exactly one LF-terminated line in order.
View field(View &input, View key) {
    const auto end = input.find('\n');
    if (end == View::npos || !input.starts_with(key))
        return {};
    const auto value = input.substr(key.size(), end - key.size());
    input.remove_prefix(end + 1);
    return value;
}

template <typename UInt> bool number(View value, UInt &out) {
    if (value.empty() || value.front() == '0')
        return false;
    const auto end = value.data() + value.size();
    const auto result = std::from_chars(value.data(), end, out);
    return result.ec == std::errc{} && result.ptr == end;
}

bool origin(View authority, std::string &out) {
    out = "https://";
    out += authority;
    const auto dot = authority.rfind('.');
    if (dot == View::npos || !session_transport_detail::canonical_origin(out))
        return false;
    const auto last = authority.substr(dot + 1);
    return last.find_first_not_of("0123456789") != View::npos &&
           !(last.starts_with("0x") && last.substr(2).find_first_not_of(hex) == View::npos);
}

bool digest(View value) { return value.size() == 64 && value.find_first_not_of(hex) == View::npos; }

bool matches_digest(View value, const std::array<std::byte, 32> &selected) {
    const auto bytes = QByteArray::fromHex(QByteArray(value.data(), 64));
    return std::memcmp(bytes.constData(), selected.data(), selected.size()) == 0;
}

const char *parse_record(View input, const QString &installation, Launch &launch) {
    if (field(input, "version=") != "1")
        return invalid;
    const auto ref = field(input, "installation_ref=");
    if (ref.empty() || ref.size() > 8192 || ref.size() % 2 ||
        ref.find_first_not_of(hex) != View::npos)
        return invalid;

    auto &d = launch.deployment;
    auto &edge = d.edge.emplace();
    auto &f = edge.facts;
    if (!number(field(input, "installation="), f.installation) ||
        !origin(field(input, "authority="), f.origin))
        return invalid;
    const auto upstream = field(input, "upstream=");
    constexpr View prefix = "127.0.0.1:";
    if (!upstream.starts_with(prefix) ||
        !number(upstream.substr(prefix.size()), d.listeners.http_port))
        return invalid;
    const auto peer = field(input, "peer=");
    if (peer != "127.0.0.1" || !number(field(input, "foundation="), f.foundation) ||
        !number(field(input, "native_abi="), f.native_abi) ||
        !number(field(input, "native_artifact="), f.native_artifact))
        return invalid;
    const auto artifact = field(input, "artifact_sha256=");
    if (!digest(artifact) || !number(field(input, "profile="), f.profile))
        return invalid;
    const auto profile = field(input, "profile_sha256=");
    if (!digest(profile) || !number(field(input, "edge_artifact="), f.edge_artifact) ||
        !number(field(input, "edge_config="), f.edge_config) ||
        !number(field(input, "forwarding_grammar="), f.forwarding_grammar) ||
        !number(field(input, "logging="), f.logging) ||
        !number(field(input, "isolation="), f.isolation) ||
        !number(field(input, "normalization="), f.normalization))
        return invalid;
    const auto config = field(input, "configuration=");
    if (!input.empty() || config.empty() || config.size() > 128 ||
        config.find_first_not_of(characters) != View::npos)
        return invalid;

    namespace selected = account_capture::detail::selected;
    launch.installation =
        QByteArray::fromHex(QByteArray(ref.data(), static_cast<qsizetype>(ref.size())))
            .toStdString();
    if (launch.installation != installation.toStdString() ||
        !matches_digest(artifact, selected::artifact) ||
        !matches_digest(profile, selected::profile))
        return unavailable;

    edge.registry.artifacts.emplace_back(f.native_artifact, selected::artifact);
    edge.registry.profiles.emplace_back(f.profile, selected::profile);
    edge.edge = {f.edge_artifact, f.edge_config, f.forwarding_grammar};
    f.configuration = config;
    f.mode = session_policy::Facts::Mode::proxied;
    f.forwarded_metadata = true;
    f.admitted_tls = false;
    f.limits = AccountTransportLimits{};
    f.address = peer;
    f.peers = {f.address};
    d.listeners.address = upstream.substr(0, prefix.size() - 1);
    d.origin = f.origin;
    d.network_auth = true;
    return nullptr;
}

const char *read_deployment(const Options &options, Launch &launch) {
    const auto path = options.value("--deployment").toStdString();
    if (!path_syntax(path))
        return invalid;
    Descriptor file(open_record(path));
    struct stat before{}, after{};
    if (file.fd < 0 || ::fstat(file.fd, &before) != 0 || !S_ISREG(before.st_mode) ||
        before.st_uid != geteuid() || (before.st_mode & 07777) != 0400 || before.st_nlink != 1 ||
        !separate(options, before))
        return unavailable;
    if (before.st_size <= 0 || before.st_size > 12288)
        return invalid;
    std::string input(static_cast<std::size_t>(before.st_size), '\0');
    std::size_t used = 0;
    while (used < input.size()) {
        const auto count = ::read(file.fd, input.data() + used, input.size() - used);
        if (count <= 0)
            return unavailable;
        used += static_cast<std::size_t>(count);
    }
    char extra;
    if (::read(file.fd, &extra, 1) != 0 || ::fstat(file.fd, &after) != 0 || !stable(before, after))
        return unavailable;
    return parse_record(input, options.value("--installation"), launch);
}
} // namespace

std::variant<Launch, const char *> split_launch(const QStringList &arguments) {
    Launch launch;
    launch.arguments = arguments;
    if (std::ranges::none_of(arguments, [](const QString &arg) {
            return arg == "--deployment" || arg.startsWith("--deployment=");
        }))
        return launch;
    if (arguments.size() != 10 && arguments.size() != 12)
        return bad_arguments;
    Options options;
    for (qsizetype i = 0; i < arguments.size(); i += 2) {
        const auto &value = arguments[i + 1];
        if (value.isEmpty() || value.contains(QChar::Null) || value.startsWith("--") ||
            options.contains(arguments[i]))
            return bad_arguments;
        options.insert(arguments[i], value);
    }
    for (auto key :
         {"--configuration", "--database", "--installation", "--runtime-directory", "--deployment"})
        if (!options.contains(key))
            return bad_arguments;
    if (options.size() == 6 && !options.contains("--credential-key"))
        return bad_arguments;
    launch.arguments.remove(arguments.indexOf("--deployment"), 2);
    if (auto error = read_deployment(options, launch))
        return error;
    return launch;
}

std::optional<Deployment> bind_deployment(const Program::Bound &bound, const Launch &launch) {
    auto d = launch.deployment;
    d.listeners.scratch_parent = QDir(bound.runtime_directory).canonicalPath().toStdString();
    if (d.edge) {
        if (d.listeners.scratch_parent.empty() || launch.installation != bound.installation)
            return {};
    } else {
        d.origin = "https://localhost";
    }
    d.stop_on_signal = true;
    d.twitch_callback = bound.configuration.twitch_installation_callback_url;
    // Only a checked record names the public address. A value in the file always wins.
    if (!d.twitch_callback && d.edge && d.edge->facts.origin == d.origin)
        d.twitch_callback = d.origin + "/twitch";
    return d;
}

bool Launch::matches(const std::optional<api_host::ListenerEndpoints> &observed) const {
    const auto &expected = deployment.listeners;
    return !deployment.edge || (observed && observed->http_port == expected.http_port &&
                                observed->port != 0 && observed->port != observed->http_port &&
                                std::strncmp(observed->address.data(), expected.address.c_str(),
                                             observed->address.size()) == 0);
}

} // namespace subathon::server::program
