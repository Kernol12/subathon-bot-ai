// SPDX-License-Identifier: GPL-3.0-or-later
// CONFIG server-file revision 2 (#1417): rows F01-F15 and M01-M03 of the #1417 case table,
// one method per row. Expected values come from that table, the O1 draft (owner decision DR
// part 3 A), the rulings 1417.1-1417.3 and the contract header
// (server/include/subathon/server/server_file_configuration.hpp), never from the
// implementation. Revision-2 bytes are single-occurrence edits of the #1305 fixture F; their
// digests are `sha256sum` of the edited bytes. F14 runs on the SESSION-018 store. The M rows
// read the catalog source, the header and the decoder source through compile definitions.
// Revision 3 (#1793): rows C01-C22 of the milestone name, from the header and 1793.1.
#include "../config_1305/fixture.hpp"
#include "../session_018/fixture.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <array>
#include <vector>

using namespace config_1305;
namespace {
using Refusal = ServerFileRefusal;

// sha256sum of F2 (F with "revision": 2) and of F2 with channel_id "synthetic-room".
constexpr auto f2_digest = "af513cc238eba591fa4c8d3de6097bbb92e7f2ff9eeb5f11a65db86b28a43b2d";
constexpr auto f2_room_digest = "2c6d93a330cbc8dabe26ca04a4114f8b39eeee2aff60b7b056c711905f45e563";
// sha256sum of F with "revision": 3, channel_id "synthetic-room" and the callback `url`.
constexpr auto f3_digest = "29b5536ef536fc5c020465993aee5df9522218cfe66bb268a23bc8de17a11e9a";
const std::string name_path = "milestones.targets[0].name";
const std::string channel_path = "providers.streamelements.channel_id";
const std::string callback_path = "providers.twitch.installation_callback_url";
const std::string reason = "configuration.changed-after-start";
const std::string message_id = "configuration.changed_after_start";
const QByteArray url = "https://synthetic.invalid/callback";

ServerFileResolution decode(const QByteArray &bytes) { return decode_server_file(bytes); }
QByteArray f2() { return edit(f(), R"("revision": 1)", R"("revision": 2)"); }
QByteArray quoted(const QByteArray &text) { return '"' + text + '"'; }
// `bytes` with `member` after providers.streamelements.settlement_policy.
QByteArray with_se(const QByteArray &bytes, const QByteArray &member) {
    return edit(bytes, R"("accept_provider_settlement")",
                R"("accept_provider_settlement", )" + member);
}
// `bytes` with `member` first in providers. (No "//" in a raw string here: moc reads it as a
// comment.)
QByteArray with_providers(const QByteArray &bytes, const QByteArray &member) {
    return edit(bytes, R"("providers": {)", R"("providers": { )" + member + ",");
}
QByteArray channel(const QByteArray &json) { return with_se(f2(), R"("channel_id": )" + json); }
QByteArray callback(const QByteArray &json) {
    return with_providers(f2(), R"("twitch": { "installation_callback_url": )" + json + " }");
}

// The row's check that `result` resolves, reported at the row's line.
const ServerFileConfiguration &
expect_resolved(const ServerFileResolution &result, const char *label,
                const std::source_location at = std::source_location::current()) {
    const auto *file = std::get_if<ServerFileConfiguration>(&result);
    require(file != nullptr, QString(label) + ": resolves, got " + refusal_text(result), at);
    return *file;
}

// #1793. `bytes` keep their text and both references.
ServerFileConfiguration kept(const QByteArray &bytes, const std::string &r) {
    const auto result = decode(bytes);
    const auto &file = expect_resolved(result, "Kept file");
    require(file.file_document == bytes && file.configuration_ref == r &&
                file.file_ref == r + "/file",
            "Exact bytes, R and R2");
    return file;
}
QByteArray f3() { return edit(f(), R"("revision": 1)", R"("revision": 3)"); }
// `bytes` with a name, given as JSON, for the first milestone.
QByteArray named(const QByteArray &bytes, const QByteArray &json) {
    return edit(bytes, R"("target_points": "100")", R"("target_points": "100", "name": )" + json);
}
void goodName(const QByteArray &text) {
    row([&] {
        const auto bytes = named(f3(), quoted(text));
        const auto result = decode(bytes);
        require(expect_resolved(result, "Name").file_document == bytes, "The name's exact bytes");
    });
}
void badName(const QByteArray &json) {
    row([&] { expect_unresolved(decode(named(f3(), json)), Refusal::invalid_value, name_path); });
}

QByteArray read_text(const char *path) {
    QFile file(QString::fromUtf8(path));
    require(file.open(QIODevice::ReadOnly), QString("The file opens: ") + path);
    return file.readAll();
}
// The lines from the first one starting with `first` up to the next one starting with `end`.
std::vector<QByteArray> block(const QByteArray &text, const QByteArray &first,
                              const QByteArray &end) {
    std::vector<QByteArray> out;
    for (const auto &line : text.split('\n')) {
        if (out.empty() ? line.startsWith(first) : !line.startsWith(end))
            out.push_back(line);
        else if (!out.empty())
            break;
    }
    require(!out.empty(), "The block is found: " + first.toStdString());
    return out;
}
// Each whole token between successive pairs of `quote`.
std::vector<std::string> tokens(const std::vector<QByteArray> &lines, char quote) {
    std::vector<std::string> out;
    for (const auto &line : lines)
        for (qsizetype open = line.indexOf(quote), close = 0;
             open >= 0 && (close = line.indexOf(quote, open + 1)) >= 0;
             open = line.indexOf(quote, close + 1))
            out.push_back(line.mid(open + 1, close - open - 1).toStdString());
    return out;
}
// Case table section B: hyphen/underscore swapped, no prefix, a trailing character, capitals.
std::array<std::string, 4> near_misses(const std::string &token) {
    auto swapped = token, upper = token;
    for (auto &c : swapped)
        c = c == '-' ? '_' : c == '_' ? '-' : c;
    for (auto &c : upper)
        c = static_cast<char>(c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c);
    return {swapped, token.substr(std::string("configuration.").size()), token + "s", upper};
}
} // namespace

class Config1417RevisionTests final : public QObject {
    Q_OBJECT
  private slots:
    // F01: the revision-1 fixture keeps loading under R = server-file/1/ + digest.
    void f01RevisionOneKeepsLoading() {
        row([] {
            const auto result = decode(f());
            const auto &file = expect_resolved(result, "F01");
            require(file.configuration_ref == ref_of(f_digest), "F01: R = server-file/1/ + d(F)");
            require(!file.streamelements_channel_id && !file.twitch_installation_callback_url,
                    "F01: channel and callback absent");
        });
    }

    // F02: revision 1 does not name the channel key.
    void f02RevisionOneChannelIsUnknown() {
        row([] {
            expect_unresolved(decode(with_se(f(), R"("channel_id": "synthetic-room")")),
                              Refusal::unknown_key, channel_path);
        });
    }

    // F03: revision 1 does not name providers.twitch.
    void f03RevisionOneTwitchIsUnknown() {
        row([] {
            expect_unresolved(
                decode(edit(callback(quoted(url)), R"("revision": 2)", R"("revision": 1)")),
                Refusal::unknown_key, "providers.twitch");
        });
    }

    // F04: revision 2 without the new keys resolves under server-file/2/.
    void f04RevisionTwoWithoutNewKeys() {
        row([] {
            const auto result = decode(f2());
            const auto &file = expect_resolved(result, "F04");
            const auto r = std::string("server-file/2/") + f2_digest;
            require(file.configuration_ref == r, "F04: R = server-file/2/ + d(F2)");
            require(file.file_ref == r + "/file", "F04: R2 = R + /file");
            require(!file.streamelements_channel_id && !file.twitch_installation_callback_url,
                    "F04: channel and callback absent");
        });
    }

    // F05: the channel id is decoded.
    void f05ChannelResolves() {
        row([] {
            const auto result = decode(channel(R"("synthetic-room")"));
            require(expect_resolved(result, "F05").streamelements_channel_id == "synthetic-room",
                    "F05: channel = synthetic-room");
        });
    }

    // F06: the channel id is 1-256 bytes.
    void f06ChannelLengthBounds() {
        row([] {
            for (const int size : {1, 256}) {
                const auto value = std::string(static_cast<std::size_t>(size), 'a');
                const auto result = decode(channel(quoted(QByteArray(size, 'a'))));
                require(expect_resolved(result, "F06").streamelements_channel_id == value,
                        QString("F06: channel of %1 bytes kept").arg(size));
            }
            expect_unresolved(decode(channel(quoted(QByteArray(257, 'a')))), Refusal::invalid_value,
                              channel_path);
            expect_unresolved(decode(channel(R"("")")), Refusal::invalid_value, channel_path);
        });
    }

    // F07: null, a number and an array are invalid channel values.
    void f07ChannelWrongTypes() {
        row([] {
            for (const QByteArray json : {"null", "42", "[]"})
                expect_unresolved(decode(channel(json)), Refusal::invalid_value, channel_path);
        });
    }

    // F08: no trimming and no case folding.
    void f08ChannelIsByteExact() {
        row([] {
            const auto result = decode(channel(R"(" Synthetic-Room ")"));
            require(expect_resolved(result, "F08").streamelements_channel_id == " Synthetic-Room ",
                    "F08: channel kept byte-exactly");
        });
    }

    // F09: the callback URL is decoded.
    void f09CallbackResolves() {
        row([] {
            const auto result = decode(callback(quoted(url)));
            require(expect_resolved(result, "F09").twitch_installation_callback_url ==
                        url.toStdString(),
                    "F09: callback = https://synthetic.invalid/callback");
        });
    }

    // F10: https:// plus at least one byte, bytes 0x21-0x7E, at most 2048 bytes.
    void f10CallbackRules() {
        row([] {
            for (const QByteArray text :
                 {"http://synthetic.invalid/cb", "https://", "", "https://synthetic.invalid/a b"})
                expect_unresolved(decode(callback(quoted(text))), Refusal::invalid_value,
                                  callback_path);
            const auto longest = "https://" + QByteArray(2040, 'a');
            const auto result = decode(callback(quoted(longest)));
            require(expect_resolved(result, "F10 2048").twitch_installation_callback_url ==
                        longest.toStdString(),
                    "F10: a 2048-byte callback is kept");
            expect_unresolved(decode(callback(quoted("https://" + QByteArray(2041, 'a')))),
                              Refusal::invalid_value, callback_path);
        });
    }

    // F11: providers.twitch is an object whose only key is the callback URL.
    void f11TwitchObject() {
        row([] {
            const auto result = decode(with_providers(f2(), R"("twitch": {})"));
            require(!expect_resolved(result, "F11 {}").twitch_installation_callback_url,
                    "F11: callback absent");
            expect_unresolved(decode(with_providers(f2(), R"("twitch": [])")),
                              Refusal::invalid_value, "providers.twitch");
            expect_unresolved(decode(with_providers(f2(), R"("twitch": {"other":1})")),
                              Refusal::unknown_key, "providers.twitch.other");
        });
    }

    // F12: revision 4 is unsupported; 2.0 is not an integer.
    void f12OtherRevisions() {
        row([] {
            expect_unresolved(decode(edit(f(), R"("revision": 1)", R"("revision": 4)")),
                              Refusal::unsupported_value, "revision");
            expect_unresolved(decode(edit(f(), R"("revision": 1)", R"("revision": 2.0)")),
                              Refusal::invalid_value, "revision");
        });
    }

    // #1793, C01-C22: the optional milestone name of revision 3.
    void c01RevisionOneKept() {
        row([] { kept(f(), ref_of(f_digest)); });
    }
    void c02RevisionTwoKept() {
        row([] { kept(f2(), std::string("server-file/2/") + f2_digest); });
    }
    void c03RevisionOneNameIsUnknown() {
        row([] {
            expect_unresolved(decode(named(f(), R"("x")")), Refusal::unknown_key, name_path);
        });
    }
    void c04RevisionTwoNameIsUnknown() {
        row([] {
            expect_unresolved(decode(named(f2(), R"("x")")), Refusal::unknown_key, name_path);
        });
    }
    void c05RevisionThreeWithoutNames() {
        row([] {
            const auto &file = kept(
                with_providers(with_se(f3(), R"("channel_id": "synthetic-room")"),
                               R"("twitch": { "installation_callback_url": )" + quoted(url) + " }"),
                std::string("server-file/3/") + f3_digest);
            require(file.streamelements_channel_id == "synthetic-room" &&
                        file.twitch_installation_callback_url == url.toStdString(),
                    "C05: both provider options");
        });
    }
    void c06NameOfOneByte() { goodName("x"); }
    void c07NameOf160Bytes() { goodName(QByteArray("\xF0\x9F\x98\x80").repeated(40)); }
    // U+FEFF, outer spaces, a decomposed letter and markup.
    void c08NameKeptExactly() { goodName("\xEF\xBB\xBF  e\xCC\x81 <b>&  "); }
    void c09NameEmpty() { badName(R"("")"); }
    void c10NameOf161Bytes() { badName(quoted(QByteArray("\xF0\x9F\x98\x80").repeated(40) + "x")); }
    void c11NameNul() { badName(R"("a\u0000b")"); }
    void c12NameLineFeed() { badName(R"("a\nb")"); }
    void c13NameLastC0() { badName(R"("a\u001fb")"); }
    void c14NameDelete() { badName(R"("a\u007fb")"); }
    void c15NameFirstC1() { badName(R"("a\u0080b")"); }
    void c16NameLastC1() { badName(R"("a\u009fb")"); }
    void c17NameLineSeparator() { badName(R"("a\u2028b")"); }
    void c18NameParagraphSeparator() { badName(R"("a\u2029b")"); }
    void c19NameOnlySpaces() { badName(R"("   ")"); }
    void c20NameOnlyOtherSpaces() { badName(R"("\u00a0\u3000")"); }
    void c21NameNull() { badName("null"); }
    void c22NameNumber() { badName("42"); }

    // F13: step 5 (unknown_key) comes before step 7 (the empty channel).
    void f13UnknownKeyBeforeInvalidChannel() {
        row([] {
            expect_unresolved(decode(edit(channel(R"("")"), R"("currency": "EUR",)",
                                          R"("currency": "EUR", "extra": 1,)")),
                              Refusal::unknown_key, "extra");
        });
    }

    // F14: the settlement setting resolves under R2; the source account is not consulted.
    void f14SettlementIgnoresTheChannel() {
        row([] {
            session_018::Store store;
            const auto result = decode(channel(R"("synthetic-room")"));
            const auto &file = expect_resolved(result, "F14");
            require(!store
                         .run<std::optional<Refusal>>([&](const SqliteWorkSession &s) {
                             return retain_server_file(s, file);
                         })
                         .has_value(),
                    "F14: retention succeeds");
            const auto answer =
                store.run<SourceSettlementResolution>([&](const SqliteWorkSession &s) {
                    return resolve_source_settlement(s, result, {"streamelements", "other-room"});
                });
            const SourceSettlementResolution expected =
                SourceSettlementSetting{core::SettlementPolicy::accept_provider_settlement,
                                        std::string("server-file/2/") + f2_room_digest + "/file"};
            require(answer == expected, "F14: {accept_provider_settlement, R2 of the file}");
        });
    }

    // F15: a revision-2 file after a Start under the revision-1 R is unavailable (D11).
    void f15ChangedAfterStart() {
        row([] {
            const auto result = decode(channel(R"("synthetic-room")"));
            const auto check =
                server_file_policy_check(expect_resolved(result, "F15"), ref_of(f_digest));
            require(check.has_value() && check->reason_ref == reason,
                    "F15: ApplicationUnavailable{configuration.changed-after-start}");
        });
    }

    // M01: messages.json holds exactly one configuration.changed_after_start, in en and de.
    void m01MessageExists() {
        row([] {
            const auto document = QJsonDocument::fromJson(read_text(CONFIG_1417_MESSAGES));
            const auto messages = document.object().value("messages").toArray();
            require(!messages.isEmpty(), "M01: the catalog has messages");
            const auto count = [&messages](const std::string &id) {
                return std::count_if(messages.begin(), messages.end(), [&id](const auto &m) {
                    return m.toObject().value("id").toString().toStdString() == id;
                });
            };
            require(count(message_id) == 1,
                    "M01: exactly one message configuration.changed_after_start");
            for (const auto &probe : near_misses(message_id))
                require(count(probe) == 0, "M01: no message " + probe);
            for (const auto &value : messages) {
                const auto m = value.toObject();
                if (m.value("id").toString().toStdString() != message_id)
                    continue;
                const auto texts = m.value("translations").toObject();
                for (const auto *locale : {"en", "de"})
                    require(!texts.value(locale).toObject().value("text").toString().isEmpty(),
                            QString("M01: a non-empty %1 text").arg(locale));
                require(m.value("parameters").toObject().isEmpty() &&
                            m.value("parameters").isObject() && m.value("plural").isNull(),
                        "M01: no parameters, no plural");
            }
        });
    }

    // M02: the mapping line after D11 names the reason, then the message id.
    void m02HeaderMapsReasonToMessage() {
        row([] {
            const auto d11 =
                block(read_text(CONFIG_1417_HEADER),
                      "// 1305.2 D11:", "[[nodiscard]] std::optional<ApplicationUnavailable>");
            // The mapping sentence: from its first line to the line ending in '.', joined.
            int starts = 0;
            QByteArray sentence;
            for (const auto &line : d11) {
                starts += line.startsWith("// #1417 (owner DR part 3, 1417.2):") ? 1 : 0;
                if (starts == 1 && !sentence.endsWith('.'))
                    sentence += (sentence.isEmpty() ? "" : " ") + line.mid(3);
            }
            require(starts == 1 && sentence.endsWith('.'),
                    "M02: one mapping sentence in the D11 comment");
            const auto named = tokens({sentence}, '`');
            require(named == std::vector<std::string>{reason, message_id},
                    "M02: the sentence names the reason, then the message id");
            for (const auto &probe : near_misses(reason))
                require(named[0] != probe, "M02: the reason is not " + probe);
            for (const auto &probe : near_misses(message_id))
                require(named[1] != probe, "M02: the message id is not " + probe);
        });
    }

    // M03: the reason code is unchanged in D11 and in server_file_policy_check's return.
    void m03ReasonCodeUnchanged() {
        row([] {
            const auto in_header = tokens(
                block(read_text(CONFIG_1417_HEADER),
                      "// 1305.2 D11:", "[[nodiscard]] std::optional<ApplicationUnavailable>"),
                '"');
            const auto in_source =
                tokens(block(read_text(CONFIG_1417_SOURCE), "server_file_policy_check(", "}"), '"');
            for (const auto &[found, where] :
                 {std::pair{in_header, "D11"}, {in_source, "source"}}) {
                require(found == std::vector<std::string>{reason},
                        QString("M03: %1 names configuration.changed-after-start").arg(where));
                for (const auto &probe : near_misses(reason))
                    require(found[0] != probe,
                            QString("M03: %1 is not ").arg(where) + QString::fromStdString(probe));
            }
        });
    }
};

QTEST_GUILESS_MAIN(Config1417RevisionTests)
#include "revision_tests.moc"
