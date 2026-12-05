// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <string_view>

// RATES-009 T1 literal vectors, hand-derived from exact-valuation-storage-v1 §5
// (B(x) = U32 length + bytes, O = 00 | 01 X, V = U32 count + items). No codec
// produced these bytes.
namespace subathon::test::exact_valuation {
inline constexpr std::string_view erv1_format = "subathon.internal.exact-valuation.v1";
inline constexpr std::string_view evk1_format = "subathon.internal.exact-valuation-key.v1";
inline constexpr std::string_view rsv1_format = "subathon.internal.valuation-snapshot.v1";

template <std::size_t N> constexpr std::string_view bytes(const char (&value)[N]) {
    return {value, N - 1};
}
// clang-format off: byte groups follow the §5 tokens.
// Snapshot S (E1): observation o/p/c/r/e, all optionals absent, quote EUR->USD
// 1.20, constraint (o, ordinal 1), component EUR 1/1, USD 6/5.
// 27 outer + 31 context + 4 + 22 quote + 14 constraint + 4 + 34 members = 136.
inline constexpr char rsv1_s_bytes[] =
    "\x52\x53\x56\x31" "\x00\x00\x00\x01\x53" "\x00" "\x00"
    "\x00\x00\x00\x01"
    "\x00\x00\x00\x01\x6f" "\x00\x00\x00\x01\x70" "\x00\x00\x00\x01\x63"
    "\x00\x00\x00\x01\x72" "\x00\x00\x00\x01\x65" "\x00\x00\x00\x00\x00\x00"
    "\x00\x00\x00\x01"
    "\x00\x00\x00\x03\x45\x55\x52" "\x00\x00\x00\x03\x55\x53\x44" "\x00\x00\x00\x04\x31\x2e\x32\x30"
    "\x00\x00\x00\x00"
    "\x00\x00\x00\x01" "\x00" "\x00\x00\x00\x01\x6f" "\x00\x00\x00\x00\x00\x00\x00\x01"
    "\x00\x00\x00\x01" "\x00\x00\x00\x02"
    "\x00\x00\x00\x03\x45\x55\x52" "\x00\x00\x00\x01\x31" "\x00\x00\x00\x01\x31"
    "\x00\x00\x00\x03\x55\x53\x44" "\x00\x00\x00\x01\x36" "\x00\x00\x00\x01\x35";

// Common fields of E1: r, 1.20, USD, EUR, 5, 6 (4 magic + 37).
#define SUBATHON_E1_COMMON                                                                         \
    "\x00\x00\x00\x01\x72" "\x00\x00\x00\x04\x31\x2e\x32\x30" "\x00\x00\x00\x03\x55\x53\x44"       \
    "\x00\x00\x00\x03\x45\x55\x52" "\x00\x00\x00\x01\x35" "\x00\x00\x00\x01\x36"
// ERV1 E1: basis 01 + B(136-byte RSV1). Total 4 + 37 + 1 + 4 + 136 = 182.
inline constexpr char erv1_e1_head_bytes[] = "\x45\x52\x56\x31" SUBATHON_E1_COMMON "\x01\x00\x00\x00\x88";
// EVK1 E1: basis 01 + B(S). Total 4 + 37 + 1 + 5 = 47.
inline constexpr char evk1_e1_bytes[] = "\x45\x56\x4b\x31" SUBATHON_E1_COMMON "\x01\x00\x00\x00\x01\x53";
#undef SUBATHON_E1_COMMON

// E3 identity: ERV1 B(r) B(1) B(U) B(U) B(1) B(1) 00 = 4 + 6*5 + 1 = 35 (SC l.655-657).
#define SUBATHON_E3_BODY                                                                           \
    "\x00\x00\x00\x01\x72" "\x00\x00\x00\x01\x31" "\x00\x00\x00\x01\x55" "\x00\x00\x00\x01\x55"     \
    "\x00\x00\x00\x01\x31" "\x00\x00\x00\x01\x31" "\x00"
inline constexpr char erv1_identity_bytes[] = "\x45\x52\x56\x31" SUBATHON_E3_BODY;
inline constexpr char evk1_identity_bytes[] = "\x45\x56\x4b\x31" SUBATHON_E3_BODY;
#undef SUBATHON_E3_BODY

// E4 manual U->V 2/1, entered U->V 2, d/a/x: 35 + 6*5 + 1 = 66; UTC 0 adds 8 = 74.
#define SUBATHON_E4_BODY                                                                           \
    "\x45\x52\x56\x31" "\x00\x00\x00\x01\x72" "\x00\x00\x00\x01\x31" "\x00\x00\x00\x01\x55"         \
    "\x00\x00\x00\x01\x56" "\x00\x00\x00\x01\x32" "\x00\x00\x00\x01\x31" "\x02"                     \
    "\x00\x00\x00\x01\x55" "\x00\x00\x00\x01\x56" "\x00\x00\x00\x01\x32"                            \
    "\x00\x00\x00\x01\x64" "\x00\x00\x00\x01\x61" "\x00\x00\x00\x01\x78"
inline constexpr char erv1_manual_bytes[] = SUBATHON_E4_BODY "\x00";
inline constexpr char erv1_manual_utc0_bytes[] = SUBATHON_E4_BODY "\x01\x00\x00\x00\x00\x00\x00\x00\x00";
// V553T-2: I64(-258) = U64(2^64 - 258) = ff ff ff ff ff ff fe fe (SC l.303-304).
inline constexpr char erv1_manual_m258_bytes[] = SUBATHON_E4_BODY "\x01\xff\xff\xff\xff\xff\xff\xfe\xfe";
// V553T-3: I64(2^32 + 1) = 00 00 00 01 00 00 00 01 (SC l.303-304).
inline constexpr char erv1_manual_2p32p1_bytes[] = SUBATHON_E4_BODY "\x01\x00\x00\x00\x01\x00\x00\x00\x01";
// V553T-4: I64 = two's complement in U64, big-endian (SC l.303-304); hand-derived in fix-r6/README.md.
inline constexpr auto erv1_manual_2p53p1 = bytes(SUBATHON_E4_BODY "\x01\x00\x20\x00\x00\x00\x00\x00\x01"); // V553T-4
inline constexpr auto erv1_manual_i64min = bytes(SUBATHON_E4_BODY "\x01\x80\x00\x00\x00\x00\x00\x00\x00"); // V553T-4
inline constexpr auto erv1_manual_i64max = bytes(SUBATHON_E4_BODY "\x01\x7f\xff\xff\xff\xff\xff\xff\xff"); // V553T-4
inline constexpr auto erv1_manual_b1to8 = bytes(SUBATHON_E4_BODY "\x01\x01\x02\x03\x04\x05\x06\x07\x08"); // V553T-5
// r8 (553.13): the 65 bytes before O(I64); presence byte at offset 65 (fix-r8 grammar Table 1).
inline constexpr auto erv1_manual_head = bytes(SUBATHON_E4_BODY); // r8
#undef SUBATHON_E4_BODY
// E4 as EVK1 (SC l.356-358: same common fields and manual alternative), written out
// by hand again: magic, r 1 U V 2 1, tag 02, U V 2, decision d BEFORE actor a, x.
#define SUBATHON_E4_KEY                                                                            \
    "\x45\x56\x4b\x31" "\x00\x00\x00\x01\x72" "\x00\x00\x00\x01\x31" "\x00\x00\x00\x01\x55"         \
    "\x00\x00\x00\x01\x56" "\x00\x00\x00\x01\x32" "\x00\x00\x00\x01\x31" "\x02"                     \
    "\x00\x00\x00\x01\x55" "\x00\x00\x00\x01\x56" "\x00\x00\x00\x01\x32"                            \
    "\x00\x00\x00\x01\x64" "\x00\x00\x00\x01\x61" "\x00\x00\x00\x01\x78"
inline constexpr char evk1_manual_bytes[] = SUBATHON_E4_KEY "\x00";
inline constexpr char evk1_manual_utc0_bytes[] = SUBATHON_E4_KEY "\x01\x00\x00\x00\x00\x00\x00\x00\x00";
inline constexpr char evk1_manual_m258_bytes[] = SUBATHON_E4_KEY "\x01\xff\xff\xff\xff\xff\xff\xfe\xfe";
inline constexpr char evk1_manual_2p32p1_bytes[] = SUBATHON_E4_KEY "\x01\x00\x00\x00\x01\x00\x00\x00\x01"; // V553T-3
inline constexpr auto evk1_manual_2p53p1 = bytes(SUBATHON_E4_KEY "\x01\x00\x20\x00\x00\x00\x00\x00\x01"); // V553T-4
inline constexpr auto evk1_manual_i64min = bytes(SUBATHON_E4_KEY "\x01\x80\x00\x00\x00\x00\x00\x00\x00"); // V553T-4
inline constexpr auto evk1_manual_i64max = bytes(SUBATHON_E4_KEY "\x01\x7f\xff\xff\xff\xff\xff\xff\xff"); // V553T-4
inline constexpr auto evk1_manual_b1to8 = bytes(SUBATHON_E4_KEY "\x01\x01\x02\x03\x04\x05\x06\x07\x08"); // V553T-5
inline constexpr auto evk1_manual_head = bytes(SUBATHON_E4_KEY); // r8: grammar Table 2
#undef SUBATHON_E4_KEY
// r8 (553.13, V553T-8): E4 with reason "xy" (B = 00 00 00 02 78 79), written out by hand;
// the presence byte moves to offset 66 and the I64 payload to 67-74.
inline constexpr auto erv1_manual_xy_head = bytes(
    "\x45\x52\x56\x31" "\x00\x00\x00\x01\x72" "\x00\x00\x00\x01\x31" "\x00\x00\x00\x01\x55"
    "\x00\x00\x00\x01\x56" "\x00\x00\x00\x01\x32" "\x00\x00\x00\x01\x31" "\x02"
    "\x00\x00\x00\x01\x55" "\x00\x00\x00\x01\x56" "\x00\x00\x00\x01\x32"
    "\x00\x00\x00\x01\x64" "\x00\x00\x00\x01\x61" "\x00\x00\x00\x02\x78\x79");
inline constexpr auto evk1_manual_xy_head = bytes(
    "\x45\x56\x4b\x31" "\x00\x00\x00\x01\x72" "\x00\x00\x00\x01\x31" "\x00\x00\x00\x01\x55"
    "\x00\x00\x00\x01\x56" "\x00\x00\x00\x01\x32" "\x00\x00\x00\x01\x31" "\x02"
    "\x00\x00\x00\x01\x55" "\x00\x00\x00\x01\x56" "\x00\x00\x00\x01\x32"
    "\x00\x00\x00\x01\x64" "\x00\x00\x00\x01\x61" "\x00\x00\x00\x02\x78\x79");
// r8: E3 identity fields r 1 U U 1 1 before the basis tag (offset 34; grammar Tables 3-4).
inline constexpr auto erv1_identity_head = bytes(
    "\x45\x52\x56\x31" "\x00\x00\x00\x01\x72" "\x00\x00\x00\x01\x31" "\x00\x00\x00\x01\x55"
    "\x00\x00\x00\x01\x55" "\x00\x00\x00\x01\x31" "\x00\x00\x00\x01\x31");
inline constexpr auto evk1_identity_head = bytes(
    "\x45\x56\x4b\x31" "\x00\x00\x00\x01\x72" "\x00\x00\x00\x01\x31" "\x00\x00\x00\x01\x55"
    "\x00\x00\x00\x01\x55" "\x00\x00\x00\x01\x31" "\x00\x00\x00\x01\x31");
// r8 grammar Tables 1-2, every refuse cell: the bytes after B(reason), payload fill
// 01 02 .. 09. Each is malformed_document (SC l.305-307, l.384-386, l.513-519).
inline constexpr std::string_view presence_refusals[] = {
    bytes(""),                                         // missing presence byte (V553T-9)
    bytes("\x00\x01"),                                 // 00 + 1..9: trailing (V553T-11)
    bytes("\x00\x01\x02"),
    bytes("\x00\x01\x02\x03"),
    bytes("\x00\x01\x02\x03\x04"),
    bytes("\x00\x01\x02\x03\x04\x05"),
    bytes("\x00\x01\x02\x03\x04\x05\x06"),
    bytes("\x00\x01\x02\x03\x04\x05\x06\x07"),
    bytes("\x00\x01\x02\x03\x04\x05\x06\x07\x08"),
    bytes("\x00\x01\x02\x03\x04\x05\x06\x07\x08\x09"),
    bytes("\x01"),                                     // 01 + 0..7: short I64 (V553T-9, -7)
    bytes("\x01\x01"),
    bytes("\x01\x01\x02"),
    bytes("\x01\x01\x02\x03"),
    bytes("\x01\x01\x02\x03\x04"),
    bytes("\x01\x01\x02\x03\x04\x05"),
    bytes("\x01\x01\x02\x03\x04\x05\x06"),
    bytes("\x01\x01\x02\x03\x04\x05\x06\x07"),
    bytes("\x01\x01\x02\x03\x04\x05\x06\x07\x08\x09"), // 01 + 9: trailing (V553T-11)
    bytes("\x02"),                                     // 02 + 0..9: undefined tag (V553T-10)
    bytes("\x02\x01"),
    bytes("\x02\x01\x02"),
    bytes("\x02\x01\x02\x03"),
    bytes("\x02\x01\x02\x03\x04"),
    bytes("\x02\x01\x02\x03\x04\x05"),
    bytes("\x02\x01\x02\x03\x04\x05\x06"),
    bytes("\x02\x01\x02\x03\x04\x05\x06\x07"),
    bytes("\x02\x01\x02\x03\x04\x05\x06\x07\x08"),
    bytes("\x02\x01\x02\x03\x04\x05\x06\x07\x08\x09"),
    bytes("\xff"),                                     // ff + 0..9: undefined tag (V553T-10)
    bytes("\xff\x01"),
    bytes("\xff\x01\x02"),
    bytes("\xff\x01\x02\x03"),
    bytes("\xff\x01\x02\x03\x04"),
    bytes("\xff\x01\x02\x03\x04\x05"),
    bytes("\xff\x01\x02\x03\x04\x05\x06"),
    bytes("\xff\x01\x02\x03\x04\x05\x06\x07"),
    bytes("\xff\x01\x02\x03\x04\x05\x06\x07\x08"),
    bytes("\xff\x01\x02\x03\x04\x05\x06\x07\x08\x09")};
// r8 grammar Tables 3-4, every refuse cell: the bytes after B(effective_denominator),
// fill 00 00 00 09 01 02 03 04 05 (a declared 9-byte body never fits). All malformed.
inline constexpr std::string_view basis_refusals[] = {
    bytes(""),                                         // missing basis tag
    bytes("\x00\x00"),                                 // 00 + 1..9: trailing
    bytes("\x00\x00\x00"),
    bytes("\x00\x00\x00\x00"),
    bytes("\x00\x00\x00\x00\x09"),
    bytes("\x00\x00\x00\x00\x09\x01"),
    bytes("\x00\x00\x00\x00\x09\x01\x02"),
    bytes("\x00\x00\x00\x00\x09\x01\x02\x03"),
    bytes("\x00\x00\x00\x00\x09\x01\x02\x03\x04"),
    bytes("\x00\x00\x00\x00\x09\x01\x02\x03\x04\x05"),
    bytes("\x01"),                                     // 01 + 0..9: short length or body
    bytes("\x01\x00"),
    bytes("\x01\x00\x00"),
    bytes("\x01\x00\x00\x00"),
    bytes("\x01\x00\x00\x00\x09"),
    bytes("\x01\x00\x00\x00\x09\x01"),
    bytes("\x01\x00\x00\x00\x09\x01\x02"),
    bytes("\x01\x00\x00\x00\x09\x01\x02\x03"),
    bytes("\x01\x00\x00\x00\x09\x01\x02\x03\x04"),
    bytes("\x01\x00\x00\x00\x09\x01\x02\x03\x04\x05"),
    bytes("\x02"),                                     // 02 + 0..9: short entered_from
    bytes("\x02\x00"),
    bytes("\x02\x00\x00"),
    bytes("\x02\x00\x00\x00"),
    bytes("\x02\x00\x00\x00\x09"),
    bytes("\x02\x00\x00\x00\x09\x01"),
    bytes("\x02\x00\x00\x00\x09\x01\x02"),
    bytes("\x02\x00\x00\x00\x09\x01\x02\x03"),
    bytes("\x02\x00\x00\x00\x09\x01\x02\x03\x04"),
    bytes("\x02\x00\x00\x00\x09\x01\x02\x03\x04\x05"),
    bytes("\x03"),                                     // 03 + 0..9: unknown basis
    bytes("\x03\x00"),
    bytes("\x03\x00\x00"),
    bytes("\x03\x00\x00\x00"),
    bytes("\x03\x00\x00\x00\x09"),
    bytes("\x03\x00\x00\x00\x09\x01"),
    bytes("\x03\x00\x00\x00\x09\x01\x02"),
    bytes("\x03\x00\x00\x00\x09\x01\x02\x03"),
    bytes("\x03\x00\x00\x00\x09\x01\x02\x03\x04"),
    bytes("\x03\x00\x00\x00\x09\x01\x02\x03\x04\x05"),
    bytes("\xff"),                                     // ff + 0..9: unknown basis
    bytes("\xff\x00"),
    bytes("\xff\x00\x00"),
    bytes("\xff\x00\x00\x00"),
    bytes("\xff\x00\x00\x00\x09"),
    bytes("\xff\x00\x00\x00\x09\x01"),
    bytes("\xff\x00\x00\x00\x09\x01\x02"),
    bytes("\xff\x00\x00\x00\x09\x01\x02\x03"),
    bytes("\xff\x00\x00\x00\x09\x01\x02\x03\x04"),
    bytes("\xff\x00\x00\x00\x09\x01\x02\x03\x04\x05")};
static_assert(std::size(presence_refusals) == 39 && std::size(basis_refusals) == 50); // r8
static_assert(erv1_manual_head.size() == 65 && evk1_manual_head.size() == 65);         // r8
static_assert(erv1_manual_xy_head.size() == 66 && evk1_manual_xy_head.size() == 66);   // r8
static_assert(erv1_identity_head.size() == 34 && evk1_identity_head.size() == 34);     // r8
// r9 (553.14) grammar v2 Tables A-B: E4 common r 1 U V 2 1, E4 manual body after tag 02
// (U V 2 d a x, absent time), E1 common r 1.20 USD EUR 5 6; ASCII bytes written as text.
#define SUBATHON_R9_E4_COMMON                                                                      \
    "\x00\x00\x00\x01" "r" "\x00\x00\x00\x01" "1" "\x00\x00\x00\x01" "U" "\x00\x00\x00\x01" "V"     \
    "\x00\x00\x00\x01" "2" "\x00\x00\x00\x01" "1"
#define SUBATHON_R9_E1_COMMON                                                                      \
    "\x00\x00\x00\x01" "r" "\x00\x00\x00\x04" "1.20" "\x00\x00\x00\x03" "USD"                       \
    "\x00\x00\x00\x03" "EUR" "\x00\x00\x00\x01" "5" "\x00\x00\x00\x01" "6"
inline constexpr auto erv1_e4_common = bytes("ERV1" SUBATHON_R9_E4_COMMON); // r9
inline constexpr auto evk1_e4_common = bytes("EVK1" SUBATHON_R9_E4_COMMON); // r9
inline constexpr auto erv1_e1_common = bytes("ERV1" SUBATHON_R9_E1_COMMON); // r9
inline constexpr auto evk1_e1_common = bytes("EVK1" SUBATHON_R9_E1_COMMON); // r9
inline constexpr auto e4_manual_body = bytes(
    "\x00\x00\x00\x01" "U" "\x00\x00\x00\x01" "V" "\x00\x00\x00\x01" "2" "\x00\x00\x00\x01" "d"
    "\x00\x00\x00\x01" "a" "\x00\x00\x00\x01" "x" "\x00");
#undef SUBATHON_R9_E4_COMMON
#undef SUBATHON_R9_E1_COMMON
// r9 offset sweep (R553T8-3): A forward, presence at 115; B backward, presence at 117.
#define SUBATHON_R9_OFFSET_A                                                                       \
    "\x00\x00\x00\x05" "rrrrr" "\x00\x00\x00\x07" "1.25000" "\x00\x00\x00\x03" "UUU"                \
    "\x00\x00\x00\x04" "VVVV" "\x00\x00\x00\x01" "3" "\x00\x00\x00\x02" "16" "\x02"                 \
    "\x00\x00\x00\x03" "UUU" "\x00\x00\x00\x04" "VVVV" "\x00\x00\x00\x09" "0.1875000"               \
    "\x00\x00\x00\x06" "dddddd" "\x00\x00\x00\x08" "aaaaaaaa" "\x00\x00\x00\x0a" "xxxxxxxxxx"       \
    "\x01\x01\x02\x03\x04\x05\x06\x07\x08"
#define SUBATHON_R9_OFFSET_B                                                                       \
    "\x00\x00\x00\x06" "rrrrrr" "\x00\x00\x00\x08" "1.250000" "\x00\x00\x00\x04" "UUUU"             \
    "\x00\x00\x00\x03" "VVV" "\x00\x00\x00\x02" "25" "\x00\x00\x00\x01" "3" "\x02"                  \
    "\x00\x00\x00\x03" "VVV" "\x00\x00\x00\x04" "UUUU" "\x00\x00\x00\x0a" "0.12000000"              \
    "\x00\x00\x00\x05" "ddddd" "\x00\x00\x00\x07" "aaaaaaa" "\x00\x00\x00\x0b" "xxxxxxxxxxx"        \
    "\x01\x08\x07\x06\x05\x04\x03\x02\x01"
inline constexpr auto erv1_offset_a = bytes("ERV1" SUBATHON_R9_OFFSET_A); // r9
inline constexpr auto evk1_offset_a = bytes("EVK1" SUBATHON_R9_OFFSET_A); // r9
inline constexpr auto erv1_offset_b = bytes("ERV1" SUBATHON_R9_OFFSET_B); // r9
inline constexpr auto evk1_offset_b = bytes("EVK1" SUBATHON_R9_OFFSET_B); // r9
#undef SUBATHON_R9_OFFSET_A
#undef SUBATHON_R9_OFFSET_B
static_assert(erv1_e4_common.size() == 34 && evk1_e4_common.size() == 34 && e4_manual_body.size() == 31);
static_assert(erv1_e1_common.size() == 41 && evk1_e1_common.size() == 41);                  // r9
static_assert(erv1_offset_a.size() == 124 && evk1_offset_a.size() == 124 &&
              erv1_offset_b.size() == 126 && evk1_offset_b.size() == 126);                  // r9
// r11 (553.17), fix-r11-table-v3/case-table-v3.md sections 5 and 7: the head before a
// 256-byte reason (E4 manual with B(reason) declaring 256; the reason bytes follow in the
// test) and the head of the RSV1 document whose snapshot_ref is SKEY.
#define SUBATHON_R11_R256                                                                          \
    "\x00\x00\x00\x01" "r" "\x00\x00\x00\x01" "1" "\x00\x00\x00\x01" "U" "\x00\x00\x00\x01" "V"     \
    "\x00\x00\x00\x01" "2" "\x00\x00\x00\x01" "1" "\x02"                                           \
    "\x00\x00\x00\x01" "U" "\x00\x00\x00\x01" "V" "\x00\x00\x00\x01" "2" "\x00\x00\x00\x01" "d"     \
    "\x00\x00\x00\x01" "a" "\x00\x00\x01\x00"
inline constexpr auto erv1_r256_head = bytes("ERV1" SUBATHON_R11_R256); // r11
inline constexpr auto evk1_r256_head = bytes("EVK1" SUBATHON_R11_R256); // r11
#undef SUBATHON_R11_R256
inline constexpr auto rsv1_skey_head = bytes("RSV1" "\x00\x00\x00\x04" "SKEY"); // r11
static_assert(erv1_r256_head.size() == 64 && evk1_r256_head.size() == 64);      // r11
static_assert(rsv1_skey_head.size() == 12);                                     // r11

// clang-format on
inline constexpr auto rsv1_s = bytes(rsv1_s_bytes);
inline constexpr auto erv1_e1_head = bytes(erv1_e1_head_bytes);
inline constexpr auto evk1_e1 = bytes(evk1_e1_bytes);
inline constexpr auto erv1_identity = bytes(erv1_identity_bytes);
inline constexpr auto evk1_identity = bytes(evk1_identity_bytes);
inline constexpr auto erv1_manual = bytes(erv1_manual_bytes);
inline constexpr auto erv1_manual_utc0 = bytes(erv1_manual_utc0_bytes);
inline constexpr auto evk1_manual = bytes(evk1_manual_bytes);
inline constexpr auto evk1_manual_utc0 = bytes(evk1_manual_utc0_bytes);
inline constexpr auto erv1_manual_m258 = bytes(erv1_manual_m258_bytes);
inline constexpr auto evk1_manual_m258 = bytes(evk1_manual_m258_bytes);
static_assert(erv1_manual_m258.size() == 74 && evk1_manual_m258.size() == 74);
inline constexpr auto erv1_manual_2p32p1 = bytes(erv1_manual_2p32p1_bytes); // V553T-3
inline constexpr auto evk1_manual_2p32p1 = bytes(evk1_manual_2p32p1_bytes);
static_assert(erv1_manual_2p32p1.size() == 74 && evk1_manual_2p32p1.size() == 74);
static_assert(erv1_manual_2p53p1.size() == 74 && evk1_manual_2p53p1.size() == 74); // V553T-4
static_assert(erv1_manual_i64min.size() == 74 && evk1_manual_i64min.size() == 74); // V553T-4
static_assert(erv1_manual_i64max.size() == 74 && evk1_manual_i64max.size() == 74); // V553T-4
static_assert(erv1_manual_b1to8.size() == 74 && evk1_manual_b1to8.size() == 74);   // V553T-5
static_assert(evk1_manual.size() == 66 && evk1_manual_utc0.size() == 74);
static_assert(erv1_format.size() == 36 && evk1_format.size() == 40 && rsv1_format.size() == 39);
static_assert(rsv1_s.size() == 136 && erv1_e1_head.size() + 136 == 182 && evk1_e1.size() == 47);
static_assert(erv1_identity.size() == 35 && evk1_identity.size() == 35);
static_assert(erv1_manual.size() == 66 && erv1_manual_utc0.size() == 74);
} // namespace subathon::test::exact_valuation
