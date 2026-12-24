// SPDX-License-Identifier: GPL-3.0-or-later
// The encrypted backup file against an independent reader and writer (#1593). Both use libsodium
// directly and the literal offsets of the contract. No expected byte comes from the product.
#include "../../server/src/backup_envelope.hpp"
#include "../support/credential_native_controls.hpp"

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <iterator>
#include <limits>
#include <optional>
#include <ostream>
#include <sodium.h>
#include <string>
#include <tuple>
#include <unistd.h>
#include <utility>
#include <vector>

namespace backup = subathon::server::detail::backup;
namespace native = credential_native;
using backup::Result;

namespace subathon::server::detail::backup {
void PrintTo(Result result, std::ostream *out) {
    if (result == Result::feature_not_implemented)
        *out << "feature_not_implemented";
    else
        *out << "result " << static_cast<int>(result);
}
} // namespace subathon::server::detail::backup

namespace {
using Bytes = std::vector<unsigned char>;
using Key = std::array<unsigned char, 32>;
using Stream = crypto_secretstream_xchacha20poly1305_state;
constexpr unsigned char message_tag = 0;
constexpr unsigned char push_tag = 1;
constexpr unsigned char rekey_tag = 2;
constexpr unsigned char final_tag = 3;
constexpr std::uint64_t tebibyte = 1099511627776;
constexpr std::uint64_t any_maximum = std::numeric_limits<std::uint64_t>::max();
const std::atomic_bool never{false};

struct Pair {
    Key public_key{};
    Key secret_key{};
    [[nodiscard]] backup::Recipient recipient() const { return {public_key}; }
    [[nodiscard]] backup::RecoveryPair recovery() const { return {public_key, secret_key}; }
};
Pair new_pair() {
    Pair pair;
    EXPECT_EQ(crypto_box_keypair(pair.public_key.data(), pair.secret_key.data()), 0);
    return pair;
}

Bytes content(std::size_t size) {
    Bytes out(size);
    for (std::size_t i = 0; i < size; ++i)
        out[i] = static_cast<unsigned char>((i * 31 + 7) % 251);
    return out;
}

// Reads from memory in short pieces, with an optional fault or stop at one position.
class MemorySource final : public backup::Source {
  public:
    explicit MemorySource(Bytes data, std::size_t piece = any_maximum)
        : data_(std::move(data)), piece_(piece) {}
    backup::ReadResult read(std::span<unsigned char> into) noexcept override {
        ++reads;
        largest = std::max(largest, into.size());
        furthest = std::max(furthest, position_ + into.size());
        if (position_ >= fault_at)
            return fault;
        const auto count = std::min({into.size(), piece_, data_.size() - position_,
                                     static_cast<std::size_t>(fault_at) - position_});
        std::copy_n(data_.begin() + static_cast<std::ptrdiff_t>(position_), count, into.begin());
        position_ += count;
        if (count != 0)
            return {backup::ReadStatus::data, count};
        ended = true;
        if (stop_at_end)
            stop_at_end->store(true);
        return {backup::ReadStatus::end};
    }
    std::uint64_t fault_at = any_maximum;
    backup::ReadResult fault{backup::ReadStatus::failure};
    std::atomic_bool *stop_at_end = nullptr;
    std::size_t reads = 0, largest = 0, furthest = 0;
    bool ended = false;

  private:
    Bytes data_;
    std::size_t piece_;
    std::size_t position_ = 0;
};

// Keeps what it accepts. Refuses the first span that passes `capacity`.
class MemorySink final : public backup::Sink {
  public:
    backup::WriteResult write(std::span<const unsigned char> bytes) noexcept override {
        if (data.size() + bytes.size() > capacity)
            return refusal;
        data.insert(data.end(), bytes.begin(), bytes.end());
        if (stop && data.size() >= stop_at)
            stop->store(true);
        return backup::WriteResult::ok;
    }
    Bytes data;
    std::size_t capacity = any_maximum;
    backup::WriteResult refusal = backup::WriteResult::io_failure;
    std::atomic_bool *stop = nullptr;
    std::size_t stop_at = 0;
};

// One synthetic file in the test temporary directory.
class DisposableFile final : public backup::Sink {
  public:
    ~DisposableFile() {
        std::error_code ignored;
        std::filesystem::remove(path_, ignored);
    }
    backup::WriteResult write(std::span<const unsigned char> bytes) noexcept override {
        out_.write(reinterpret_cast<const char *>(bytes.data()),
                   static_cast<std::streamsize>(bytes.size()));
        return out_ ? backup::WriteResult::ok : backup::WriteResult::io_failure;
    }
    [[nodiscard]] Bytes contents() {
        out_.close();
        std::ifstream in(path_, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), {}};
    }

  private:
    std::filesystem::path path_ =
        std::filesystem::path(testing::TempDir()) / ("backup-envelope-" + std::to_string(getpid()));
    std::ofstream out_{path_, std::ios::binary | std::ios::trunc};
};

struct Frame {
    Bytes data;
    unsigned char tag;
};
using Frames = std::vector<Frame>;
using Sealed = std::vector<Bytes>;

Bytes join(Bytes out, const Sealed &frames) {
    for (const auto &frame : frames)
        out.insert(out.end(), frame.begin(), frame.end());
    return out;
}
void put_length(Bytes &header, std::uint64_t length) {
    for (std::size_t i = 0; i < 8; ++i)
        header[38 + i] = static_cast<unsigned char>(length >> (56 - 8 * i));
}
// The public part of a header. The sealed key and the stream header stay zero.
Bytes public_header(const Pair &pair, std::uint64_t length, unsigned char version = 1) {
    Bytes header{'S', 'B', 'K', 'E', 0, version};
    header.resize(150);
    EXPECT_EQ(crypto_hash_sha256(header.data() + 6, pair.public_key.data(), 32), 0);
    put_length(header, length);
    return header;
}
Frames whole_frames(const Bytes &plain) {
    Frames frames;
    for (std::size_t at = 0; at < plain.size(); at += 65536) {
        const auto rest = std::span(plain).subspan(at);
        const auto part = rest.first(std::min<std::size_t>(rest.size(), 65536));
        frames.push_back({{part.begin(), part.end()}, message_tag});
    }
    frames.push_back({{}, final_tag});
    return frames;
}

// Pulls frames with known borders. Empty if one of them is not authentic.
std::optional<Frames> pull_raw(const Bytes &header, const Sealed &frames, const Key &key) {
    Stream state;
    if (crypto_secretstream_xchacha20poly1305_init_pull(&state, header.data() + 126, key.data()))
        return {};
    Frames out;
    for (const auto &frame : frames) {
        Frame opened{Bytes(frame.size() - 17), 255};
        unsigned long long size{};
        if (crypto_secretstream_xchacha20poly1305_pull(&state, opened.data.data(), &size,
                                                       &opened.tag, frame.data(), frame.size(),
                                                       header.data(), header.size()) ||
            size != opened.data.size())
            return {};
        out.push_back(std::move(opened));
    }
    return out;
}
bool same_frames(const std::optional<Frames> &left, const Frames &right) {
    return left && std::ranges::equal(*left, right, [](const Frame &a, const Frame &b) {
               return a.tag == b.tag && a.data == b.data;
           });
}

struct Archive {
    Bytes header;
    Sealed frames;
    Key key{};
    [[nodiscard]] Bytes bytes() const { return join(header, frames); }
};
// The independent writer. It also proves that the SDK accepts its own frames again.
Archive write_raw(const Pair &pair, std::uint64_t length, const Frames &frames) {
    Archive out{public_header(pair, length), {}, {}};
    Stream state;
    crypto_secretstream_xchacha20poly1305_keygen(out.key.data());
    EXPECT_EQ(crypto_box_seal(out.header.data() + 46, out.key.data(), 32, pair.public_key.data()),
              0);
    EXPECT_EQ(crypto_secretstream_xchacha20poly1305_init_push(&state, out.header.data() + 126,
                                                              out.key.data()),
              0);
    for (const auto &frame : frames) {
        Bytes sealed(frame.data.size() + 17);
        EXPECT_EQ(crypto_secretstream_xchacha20poly1305_push(
                      &state, sealed.data(), nullptr, frame.data.data(), frame.data.size(),
                      out.header.data(), out.header.size(), frame.tag),
                  0);
        out.frames.push_back(std::move(sealed));
    }
    EXPECT_TRUE(same_frames(pull_raw(out.header, out.frames, out.key), frames));
    return out;
}

// The independent reader of a file that the product sealed. Returns the recovered content key.
Key read_raw(const Bytes &file, const Pair &pair, const Bytes &plain) {
    Key key{};
    const auto expected = whole_frames(plain);
    EXPECT_EQ(file.size(), 150 + plain.size() + 17 * expected.size());
    if (file.size() != 150 + plain.size() + 17 * expected.size())
        return key;
    const Bytes header(file.begin(), file.begin() + 150);
    const auto wanted = public_header(pair, plain.size());
    EXPECT_TRUE(std::ranges::equal(std::span(header).first(46),
                                   std::span<const unsigned char>(wanted).first(46)));
    EXPECT_EQ(crypto_box_seal_open(key.data(), header.data() + 46, 80, pair.public_key.data(),
                                   pair.secret_key.data()),
              0);
    Sealed frames;
    auto at = file.begin() + 150;
    for (const auto &frame : expected) {
        const auto end = at + static_cast<std::ptrdiff_t>(frame.data.size() + 17);
        frames.emplace_back(at, end);
        at = end;
    }
    EXPECT_TRUE(same_frames(pull_raw(header, frames, key), expected));
    return key;
}

// What a caller does: nothing leaves the provisional sink unless the result is ok.
void expect_discarded(Result actual, Result expected, const Bytes &provisional) {
    EXPECT_EQ(actual, expected);
    const Bytes sentinel{'o', 'l', 'd'};
    auto published = sentinel;
    if (actual == Result::ok)
        published = provisional;
    EXPECT_TRUE(published == sentinel);
}
void expect_open(const Bytes &file, const backup::RecoveryPair &recovery, Result expected,
                 const Bytes &plain) {
    MemorySource source(file);
    MemorySink sink;
    expect_discarded(backup::open(source, recovery, sink, any_maximum, never), expected, sink.data);
    EXPECT_TRUE(sink.data.size() <= plain.size() &&
                std::equal(sink.data.begin(), sink.data.end(), plain.begin()))
        << "Only authenticated content may reach the sink";
}

class BackupEnvelope : public testing::Test {
  protected:
    void SetUp() override { ASSERT_TRUE(ready); }
    const bool ready = native::prepare_sdk();
    const Pair pair = new_pair();
};

TEST_F(BackupEnvelope, SealsTheDocumentedBytes) {
    const std::array<std::pair<std::size_t, std::size_t>, 3> sizes{
        {{1, 185}, {65536, 65720}, {65537, 65738}}};
    for (const auto &[size, file_size] : sizes) {
        SCOPED_TRACE(size);
        const auto plain = content(size);
        read_raw(write_raw(pair, size, whole_frames(plain)).bytes(), pair, plain);
        MemorySource source(plain, 4093);
        DisposableFile file;
        const auto result = backup::seal(source, size, pair.recipient(), file, any_maximum, never);
        EXPECT_EQ(result, Result::ok);
        if (result != Result::ok)
            continue;
        const auto bytes = file.contents();
        EXPECT_EQ(bytes.size(), file_size);
        read_raw(bytes, pair, plain);
    }
}

TEST_F(BackupEnvelope, SealsEveryFileWithAFreshKey) {
    const auto plain = content(100);
    std::array<MemorySink, 2> files;
    for (auto &file : files) {
        MemorySource source(plain);
        ASSERT_EQ(backup::seal(source, 100, pair.recipient(), file, 100, never), Result::ok);
    }
    const bool same_key =
        read_raw(files[0].data, pair, plain) == read_raw(files[1].data, pair, plain);
    EXPECT_FALSE(same_key);
}

TEST_F(BackupEnvelope, OpensAnIndependentFile) {
    for (const std::size_t size : std::vector<std::size_t>{1, 65536, 131073}) {
        const auto plain = content(size);
        const auto file = write_raw(pair, size, whole_frames(plain)).bytes();
        for (const std::size_t piece : std::vector<std::size_t>{1, 4093, file.size()}) {
            SCOPED_TRACE(std::to_string(size) + " bytes in pieces of " + std::to_string(piece));
            MemorySource source(file, piece);
            MemorySink sink;
            EXPECT_EQ(backup::open(source, pair.recovery(), sink, size, never), Result::ok);
            EXPECT_TRUE(source.ended) << "ok needs the end of the file";
            EXPECT_TRUE(sink.data == plain);
        }
    }
}

TEST_F(BackupEnvelope, OpensOnlyWithTheRecoveryPair) {
    const auto plain = content(5);
    const auto file = write_raw(pair, 5, whole_frames(plain)).bytes();
    const auto other = new_pair();
    {
        MemorySource source(file);
        MemorySink sink;
        expect_discarded(backup::open(source, other.recovery(), sink, any_maximum, never),
                         Result::other_recipient, sink.data);
        EXPECT_TRUE(sink.data.empty());
        EXPECT_LE(source.furthest, 150U);
    }
    expect_open(file, {pair.public_key, other.secret_key}, Result::invalid, {});
    Key account_code{}; // The bytes of a made-up recovery code, filled up with zeros.
    for (std::size_t i = 0; i < 20; ++i)
        account_code[i] = static_cast<unsigned char>('A' + i);
    expect_open(file, {pair.public_key, account_code}, Result::invalid, {});
}

TEST_F(BackupEnvelope, RefusesAnUnusableRecipientBeforeTheFirstWrite) {
    MemorySource source(content(5));
    MemorySink sink;
    const Key zeros{};
    expect_discarded(backup::seal(source, 5, {zeros}, sink, any_maximum, never), Result::invalid,
                     sink.data);
    EXPECT_TRUE(sink.data.empty());
}

TEST_F(BackupEnvelope, RefusesEveryChangedByte) {
    const auto plain = content(65537);
    const auto archive = write_raw(pair, 65537, whole_frames(plain));
    using enum Result;
    const std::vector<std::tuple<std::string, std::size_t, int, Result>> changes{
        {"magic", 3, 1, invalid},
        {"fingerprint", 6, 1, other_recipient},
        {"fingerprint end", 37, 1, other_recipient},
        {"length down", 45, 1, invalid},
        {"length up", 45, 2, invalid},
        {"sealed key", 46, 1, invalid},
        {"stream header", 126, 1, invalid},
        {"first frame", 150, 1, invalid},
        {"second frame", 65703, 1, invalid},
        {"last byte", 65737, 1, invalid}};
    for (const auto &[name, offset, mask, expected] : changes) {
        SCOPED_TRACE(name);
        auto changed = archive.bytes();
        changed.at(offset) ^= static_cast<unsigned char>(mask);
        expect_open(changed, pair.recovery(), expected, plain);
    }
    SCOPED_TRACE("the same content key sealed again");
    auto header = archive.header;
    ASSERT_EQ(crypto_box_seal(header.data() + 46, archive.key.data(), 32, pair.public_key.data()),
              0);
    expect_open(join(header, archive.frames), pair.recovery(), Result::invalid, {});
}

TEST_F(BackupEnvelope, RefusesWrongFileBordersAndOrder) {
    const auto plain = content(131073);
    const auto archive = write_raw(pair, 131073, whole_frames(plain));
    const auto file = archive.bytes();
    const auto &f = archive.frames;
    ASSERT_EQ(f.size(), 4U);
    std::vector<std::pair<std::string, Bytes>> cases;
    for (const std::size_t size :
         std::vector<std::size_t>{0, 3, 5, 149, 150, 70000, file.size() - 1})
        cases.emplace_back("cut to " + std::to_string(size),
                           Bytes(file.begin(), file.begin() + static_cast<std::ptrdiff_t>(size)));
    cases.emplace_back("no final frame", join(archive.header, {f[0], f[1], f[2]}));
    cases.emplace_back("one more byte", join(file, {Bytes{0}}));
    cases.emplace_back("second final frame", join(file, {f[3]}));
    cases.emplace_back("full frames swapped", join(archive.header, {f[1], f[0], f[2], f[3]}));
    cases.emplace_back("frame twice", join(archive.header, {f[0], f[0], f[1], f[2], f[3]}));
    cases.emplace_back("frame replaced", join(archive.header, {f[0], f[0], f[2], f[3]}));
    cases.emplace_back("frame missing", join(archive.header, {f[0], f[2], f[3]}));
    for (const auto &[name, bytes] : cases) {
        SCOPED_TRACE(name);
        expect_open(bytes, pair.recovery(), Result::invalid, plain);
    }
}

// Every frame here is authentic. write_raw has already pulled it again.
TEST_F(BackupEnvelope, RefusesAuthenticFramesWithWrongTagsOrSizes) {
    const auto plain = content(65537);
    const Bytes full(plain.begin(), plain.end() - 1);
    const Bytes rest{plain.back()};
    const Frame end{{}, final_tag};
    const std::vector<std::pair<std::string, Frames>> cases{
        {"early FINAL", {{full, final_tag}, {rest, message_tag}, end}},
        {"PUSH", {{full, push_tag}, {rest, message_tag}, end}},
        {"REKEY", {{full, rekey_tag}, {rest, message_tag}, end}},
        {"FINAL on the last data frame", {{full, message_tag}, {rest, final_tag}, end}},
        {"empty MESSAGE at the end", {{full, message_tag}, {rest, message_tag}, {{}, message_tag}}},
        {"content in FINAL", {{full, message_tag}, {rest, final_tag}}},
        {"content after the declared length",
         {{full, message_tag}, {rest, message_tag}, {rest, final_tag}}}};
    for (const auto &[name, frames] : cases) {
        SCOPED_TRACE(name);
        expect_open(write_raw(pair, 65537, frames).bytes(), pair.recovery(), Result::invalid,
                    plain);
    }
}

TEST_F(BackupEnvelope, ChecksVersionAndLimitsBeforeTheBody) {
    const auto other = new_pair();
    // The other recipient shows that the limits come before the fingerprint.
    const std::vector<std::tuple<std::string, Bytes, std::uint64_t, Result>> cases{
        {"version 2", public_header(pair, 0, 2), any_maximum, Result::unsupported},
        {"version 2 alone", {'S', 'B', 'K', 'E', 0, 2}, any_maximum, Result::unsupported},
        {"version 256", {'S', 'B', 'K', 'E', 1, 0}, any_maximum, Result::unsupported},
        {"N = 0", public_header(other, 0), any_maximum, Result::invalid},
        {"N = 2^40 + 1", public_header(other, tebibyte + 1), any_maximum, Result::limit},
        {"N = 2^64 - 1", public_header(other, any_maximum), any_maximum, Result::limit},
        {"N = 2 over the maximum 1", public_header(other, 2), 1, Result::limit}};
    for (const auto &[name, header, maximum, expected] : cases) {
        SCOPED_TRACE(name);
        auto file = header;
        if (file.size() == 150)
            file.resize(400);
        MemorySource source(file);
        MemorySink sink;
        expect_discarded(backup::open(source, pair.recovery(), sink, maximum, never), expected,
                         sink.data);
        EXPECT_LE(source.furthest, 150U);
        EXPECT_TRUE(sink.data.empty());
    }
    const auto plain = content(2);
    MemorySource source(write_raw(pair, 2, whole_frames(plain)).bytes());
    MemorySink sink;
    EXPECT_EQ(backup::open(source, pair.recovery(), sink, 2, never), Result::ok);
    EXPECT_TRUE(sink.data == plain);
}

TEST_F(BackupEnvelope, ChecksTheDeclaredLengthBeforeSealing) {
    const std::vector<std::tuple<std::uint64_t, std::uint64_t, Result>> cases{
        {0, any_maximum, Result::invalid},
        {tebibyte + 1, any_maximum, Result::limit},
        {any_maximum, any_maximum, Result::limit},
        {2, 1, Result::limit}};
    for (const auto &[size, maximum, expected] : cases) {
        SCOPED_TRACE(size);
        MemorySource source(content(2));
        MemorySink sink;
        expect_discarded(backup::seal(source, size, pair.recipient(), sink, maximum, never),
                         expected, sink.data);
        EXPECT_EQ(source.reads, 0U);
        EXPECT_TRUE(sink.data.empty());
    }
}

TEST_F(BackupEnvelope, SealsExactlyTheDeclaredContent) {
    for (const std::size_t actual : std::vector<std::size_t>{1, 3}) {
        SCOPED_TRACE(actual);
        MemorySource source(content(actual));
        MemorySink sink;
        expect_discarded(backup::seal(source, 2, pair.recipient(), sink, 2, never), Result::invalid,
                         sink.data);
        EXPECT_LE(sink.data.size(), 169U) << "No final frame may follow a wrong length";
    }
    SCOPED_TRACE("2^40 bytes are inside the limit");
    MemorySource source(Bytes{});
    source.fault_at = 0;
    MemorySink sink;
    expect_discarded(backup::seal(source, tebibyte, pair.recipient(), sink, tebibyte, never),
                     Result::io_failure, sink.data);
    EXPECT_EQ(source.reads, 1U);
    EXPECT_LE(source.largest, 65536U);
}

// The file has 150 + 65553 + 65553 + 18 + 17 = 131291 bytes.
TEST_F(BackupEnvelope, ReportsPortFaultsAndStop) {
    const auto plain = content(131073);
    const auto file = write_raw(pair, 131073, whole_frames(plain)).bytes();
    constexpr std::size_t none = any_maximum;
    constexpr backup::ReadResult broken{backup::ReadStatus::failure};
    constexpr backup::ReadResult no_byte{backup::ReadStatus::data, 0};
    constexpr backup::ReadResult too_much{backup::ReadStatus::data, none};
    using enum Result;
    struct Case {
        std::string name;
        bool opening;
        Result expected;
        std::size_t kept; // What the sink accepted.
        std::size_t stop_at = none, capacity = none, fault_at = none;
        backup::ReadResult fault = broken;
    };
    const std::vector<Case> cases{
        {"seal, stopped before", false, cancelled, 0, 0},
        {"seal, stopped after a frame", false, cancelled, 65703, 65703},
        {"seal, stopped at the end", false, cancelled, 131291, 131291},
        {"seal, header refused", false, io_failure, 0, none, 149},
        {"seal, disk full at a frame", false, disk_full, 65703, none, 65703},
        {"seal, disk full at the final frame", false, disk_full, 131274, none, 131290},
        {"seal, read failed", false, io_failure, 65703, none, none, 70000},
        {"seal, read of no byte", false, io_failure, 65703, none, none, 70000, no_byte},
        {"seal, read of too much", false, io_failure, 65703, none, none, 70000, too_much},
        {"open, stopped before", true, cancelled, 0, 0},
        {"open, stopped after a frame", true, cancelled, 65536, 65536},
        {"open, stopped at the end", true, cancelled, 131073},
        {"open, sink failed after a frame", true, io_failure, 65536, none, 65536},
        {"open, disk full at the last byte", true, disk_full, 131072, none, 131072},
        {"open, read of the header failed", true, io_failure, 0, none, none, 100},
        {"open, read of a frame failed", true, io_failure, 65536, none, none, 70000},
        {"open, read of the end failed", true, io_failure, 131073, none, none, 131291}};
    for (const auto &[name, opening, expected, kept, stop_at, capacity, fault_at, fault] : cases) {
        SCOPED_TRACE(name);
        std::atomic_bool stop{stop_at == 0};
        MemorySource source(opening ? file : plain);
        source.fault_at = fault_at;
        source.fault = fault;
        if (opening && expected == cancelled)
            source.stop_at_end = &stop;
        MemorySink sink;
        sink.capacity = capacity;
        sink.refusal = expected == disk_full ? backup::WriteResult::disk_full
                                             : backup::WriteResult::io_failure;
        sink.stop = &stop;
        sink.stop_at = stop_at;
        const auto result =
            opening ? backup::open(source, pair.recovery(), sink, any_maximum, stop)
                    : backup::seal(source, 131073, pair.recipient(), sink, any_maximum, stop);
        expect_discarded(result, expected, sink.data);
        EXPECT_EQ(sink.data.size(), kept);
        if (stop_at == 0) {
            EXPECT_EQ(source.reads, 0U);
        }
    }
}

TEST_F(BackupEnvelope, FailsClosedWithoutLibsodiumOrProtectedKeyMemory) {
    const auto plain = content(5);
    const auto file = write_raw(pair, 5, whole_frames(plain)).bytes();
    for (const auto fault : {native::Fault::readiness, native::Fault::allocation,
                             native::Fault::lock, native::Fault::none}) {
        const auto expected =
            fault == native::Fault::none ? Result::ok : Result::crypto_unavailable;
        for (const bool opening : {false, true}) {
            SCOPED_TRACE((opening ? "open, fault " : "seal, fault ") +
                         std::to_string(static_cast<int>(fault)));
            MemorySource source(opening ? file : plain);
            MemorySink sink;
            const native::Controls controls(fault, 32);
            const auto result = opening ? backup::open(source, pair.recovery(), sink, 5, never)
                                        : backup::seal(source, 5, pair.recipient(), sink, 5, never);
            EXPECT_EQ(result, expected);
            EXPECT_EQ(sink.data.empty(), fault != native::Fault::none);
            const auto seen = controls.observation();
            const bool locked = fault == native::Fault::lock || fault == native::Fault::none;
            EXPECT_EQ(seen.allocations, fault == native::Fault::readiness ? 0U : 1U);
            EXPECT_EQ(seen.locks, locked ? 1U : 0U);
            EXPECT_EQ(seen.releases, locked ? 1U : 0U);
        }
    }
}
} // namespace
