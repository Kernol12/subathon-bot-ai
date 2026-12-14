// SPDX-License-Identifier: GPL-3.0-or-later
// API-004 (#284) rows S01-S03 (EXAMPLES.md): the overlay page server, pure. Synthetic pages
// P1 and P2 stand in for a build's overlay output (the test-only substitute of built()).
// Each test compares the whole Reply: status, the full ordered header list and the body.
#include <QtTest>
#include <subathon/server/overlay_assets.hpp>

namespace {
namespace an = subathon::server::api_negotiation;
namespace oa = subathon::server::overlay_assets;

constexpr std::string_view p1 = "<!doctype html><title>P1</title><p>synthetic timer page</p>";
constexpr std::string_view p2 = "<!doctype html><title>P2</title><p>synthetic progress page</p>";
std::span<const std::byte> bytes(std::string_view s) {
    return {reinterpret_cast<const std::byte *>(s.data()), s.size()};
}
const std::array<oa::Asset, 2> synthetic{
    {{"/overlay/timer", bytes(p1)}, {"/overlay/progress", bytes(p2)}}};

QByteArray render(std::uint16_t status, const std::vector<an::Header> &headers,
                  std::string_view body) {
    QByteArray out = QByteArray::number(status) + '\n';
    for (const auto &h : headers)
        out += QByteArray::fromStdString(h.name + ": " + h.value + '\n');
    return out + '\n' + QByteArray(body.data(), qsizetype(body.size()));
}
QByteArray render(const an::Reply &reply) {
    return render(reply.status, reply.headers, reply.body);
}

const std::vector<an::Header> page = {{"Cache-Control", "no-store"},
                                      {"Content-Type", "text/html; charset=utf-8"},
                                      {"X-Content-Type-Options", "nosniff"}};
const std::vector<an::Header> json = {{"Cache-Control", "no-store"},
                                      {"Content-Type", "application/json"},
                                      {"X-Content-Type-Options", "nosniff"}};

QByteArray get(std::span<const oa::Asset> pages, std::string_view target) {
    const std::array<an::Field, 2> fields{{{"Host", "subathon.example"}, {"Accept", "text/html"}}};
    return render(oa::serve(pages, {"GET", target, fields, {}}));
}
} // namespace

class OverlayAssetsTests : public QObject {
    Q_OBJECT
  private slots:
    void S01_timer_page() { QCOMPARE(get(synthetic, "/overlay/timer"), render(200, page, p1)); }
    void S02_progress_page() {
        QCOMPARE(get(synthetic, "/overlay/progress"), render(200, page, p2));
    }
    void S03_page_not_built_is_unavailable() {
        QCOMPARE(get({}, "/overlay/timer"),
                 render(503, json, R"({"code":"unavailable","correlation_id":null})"));
    }
};

QTEST_GUILESS_MAIN(OverlayAssetsTests)
#include "overlay_assets_tests.moc"
