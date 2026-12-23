// SPDX-License-Identifier: GPL-3.0-or-later
#include "fixture.hpp"
using namespace scene_sql;
namespace {
using namespace Qt::Literals::StringLiterals;
using H = TextHorizontalAlignment;
using V = TextVerticalAlignment;
using K = SceneReferenceKind;
SceneReference use(K kind) { return ref(kind, "r", "d"); }
SceneReference banner(AnnouncementContentKind type) {
    return {K::announcement_binding, std::string(scene_announcement_binding_v2_version), "r", "d",
            type};
}
SceneContent example() {
    auto s = empty();
    s.intended_outputs.push_back(SceneOutput::browser);
    s.required_features = {"x"};
    s.canvas.clip = true;
    const auto event = banner(AnnouncementContentKind::event),
               milestone = banner(AnnouncementContentKind::milestone);
    auto node = [&](std::string id, std::string style, SceneNodeContent content) {
        s.roots.push_back({id});
        SceneFrame frame{{"0"}, {"0"}, {"1"}, {"1"}, {"0"}, {"0"}, {"1"}, {"1"}, {"0"}};
        s.nodes.push_back(
            {{id}, "", frame, false, {style}, NoBindingAttachment{}, StaticVisible{}, {}, content});
    };
    node("a", "t", TimerContent{use(K::timer_binding)});
    s.nodes[0].attachment = use(K::element_bindings);
    s.nodes[0].visibility = use(K::condition);
    s.nodes[0].animations = {use(K::animation), use(K::animation)};
    node("b", "t", TextContent{LiteralText{std::string("a\0b", 3)}});
    s.nodes[1].visibility = StaticHidden{};
    node("c", "t", TextContent{use(K::text_binding)});
    node("d", "p", ProgressContent{use(K::progress_binding)});
    node("e", "i", ImageContent{use(K::visual_asset)});
    node("f", "r", ShapeContent{});
    node("g", "g", GroupContent{});
    node("h", "s", RecentSupportContent{use(K::recent_support_binding)});
    node("i", "a", AnnouncementContent{event});
    node("j", "a", AnnouncementContent{milestone});
    const auto font = use(K::font), layout = use(K::presentation_layout);
    auto text = [&](H h, V v, FontSlant slant, bool wrap) {
        return TextStyle{{1, 2, 3, 255},
                         {"1"},
                         h,
                         v,
                         wrap ? TextWrapping::word : TextWrapping::none,
                         wrap ? TextOverflow::visible : TextOverflow::clip,
                         {font, 0, slant, 400},
                         std::nullopt};
    };
    s.styles = {style("t", text(H::start, V::top, FontSlant::upright, false)),
                style("u", text(H::center, V::center, FontSlant::italic, true)),
                style("v", text(H::end, V::bottom, FontSlant::oblique, false)),
                style("i", VisualStyle{SceneFit::crop, {"0"}, {"1"}}),
                style("j", VisualStyle{SceneFit::stretch, {"0"}, {"1"}}),
                style("r", RectangleStyle{NoFill{}, black_stroke(), {"0"}}),
                style("e", EllipseStyle{Rgba{1, 2, 3, 255}, std::nullopt}),
                style("l", LineStyle{{"0"}, {"0"}, {"1"}, {"1"}, black_stroke()}),
                style("g", GroupStyle{}),
                style("p", ProgressStyle{layout}),
                style("s", RecentSupportStyle{layout}),
                style("a", AnnouncementStyle{layout})};
    s.media_attachments = {use(K::media_attachment)};
    s.external_references = {use(K::timer_binding),
                             use(K::text_binding),
                             use(K::progress_binding),
                             use(K::recent_support_binding),
                             event,
                             milestone,
                             use(K::element_bindings),
                             use(K::condition),
                             use(K::animation),
                             layout,
                             use(K::visual_asset),
                             font,
                             use(K::media_attachment)};
    return s;
}
// Hand-written §3 fragments. One-byte IDs and the same frame on each node.
const auto binding =
    "\0\0\0\056subathon.scene-bindings-conditions-timeline.v1\0\0\0\1r\0\0\0\1d\0"_ba;
const auto asset = "\0\0\0\041subathon.scene-assets-packages.v1\0\0\0\1r\0\0\0\1d\0"_ba;
const auto announcement =
    "\4\0\0\0\046subathon.scene-announcement-binding.v2\0\0\0\1r\0\0\0\1d\1"_ba;
const auto font = "\013"_ba + asset;
const auto layout = "\011"_ba + binding;
QByteArray bytes() {
    const auto hex = [](const char *s) { return QByteArray::fromHex(s); };
    const auto frame = hex("00000000 0000000130 0000000130 0000000131 0000000131 0000000130 "
                           "0000000130 0000000131 0000000131 0000000130 00");
    const auto plain = hex("000000000000");
    const auto common = hex("0000000131 00");
    const auto text = common + hex("00 010203ff 0000000131");
    const auto stroke = hex("000000ff 0000000131");
    const auto roots = hex("0000000161 0000000162 0000000163 0000000164 0000000165 0000000166 "
                           "0000000167 0000000168 0000000169 000000016a");
    // clang-format off
    return blank().first(48)+hex("00000002 0001 00000001 0000000178 0000000131 0000000131 00 0000000130 0000000130 01 0000000a")+roots+
        hex("0000000a 0000000161")+frame+hex("0000000174 01 05")+binding+hex("02 06")+binding+hex("00000002 07")+binding+hex("07")+binding+hex("00 00")+binding+
        hex("0000000162")+frame+hex("0000000174 00 01 00000000 01 00 00000003610062")+
        hex("0000000163")+frame+hex("0000000174")+plain+hex("01 01 01")+binding+
        hex("0000000164")+frame+hex("0000000170")+plain+hex("02 02")+binding+
        hex("0000000165")+frame+hex("0000000169")+plain+hex("03 0a")+asset+
        hex("0000000166")+frame+hex("0000000172")+plain+hex("04")+
        hex("0000000167")+frame+hex("0000000167")+plain+hex("05 00000000")+
        hex("0000000168")+frame+hex("0000000173")+plain+hex("06 03")+binding+
        hex("0000000169")+frame+hex("0000000161")+plain+hex("07")+announcement+hex("00")+
        hex("000000016a")+frame+hex("0000000161")+plain+hex("07")+announcement+hex("01")+
        hex("0000000c 0000000174")+text+hex("00000000")+font+hex("00 00 0190 00")+
        hex("0000000175")+text+hex("01010101")+font+hex("00 01 0190 00")+
        hex("0000000176")+text+hex("02020000")+font+hex("00 02 0190 00")+
        hex("0000000169")+common+hex("01 01 0000000130 0000000131")+
        hex("000000016a")+common+hex("01 02 0000000130 0000000131")+
        hex("0000000172")+common+hex("02 00 01")+stroke+hex("0000000130")+
        hex("0000000165")+common+hex("03 01 010203ff 00")+
        hex("000000016c")+common+hex("04 0000000130 0000000130 0000000131 0000000131")+stroke+
        hex("0000000167")+common+hex("05")+
        hex("0000000170")+common+hex("06")+layout+
        hex("0000000173")+common+hex("07")+layout+
        hex("0000000161")+common+hex("08")+layout+
        hex("0000000d 00")+binding+hex("01")+binding+hex("02")+binding+hex("03")+binding+announcement+hex("00")+announcement+hex("01")+
        hex("05")+binding+hex("06")+binding+hex("07")+binding+layout+hex("0a")+asset+font+hex("0c")+asset+
        hex("00000001 0c")+asset;
    // clang-format on
}

SceneContent maximum() {
    auto s = empty("B");
    auto body = text_base();
    body.primary_font.font = use(K::font);
    body.size = {"1"};
    s.styles = {style("t", body)};
    s.external_references = {use(K::font)};
    // 26 model + 2 IDs + 4 canvas + 16*(3 IDs + 9 decimals) + 3 style + 2*35 font = 297.
    for (int i = 0; i < 16; ++i) {
        std::string id(1, char('a' + i));
        auto node = shape_node(id, "t");
        node.frame.width = {"1"};
        node.frame.height = {"1"};
        node.label.clear();
        node.content = TextContent{LiteralText{std::string(1048576 - (i == 0 ? 297 : 0), 'x')}};
        s.roots.push_back({id});
        s.nodes.push_back(std::move(node));
    }
    return s;
}
QByteArray maximumBytes() {
    auto hex = [](const char *x) { return QByteArray::fromHex(x); };
    auto out = blank('B').first(79) + hex("00000010");
    for (char id = 'a'; id <= 'p'; ++id)
        out += hex("00000001") + id;
    out += hex("00000010");
    for (char id = 'a'; id <= 'p'; ++id) {
        out += hex("00000001") + id +
               hex("00000000 0000000130 0000000130 0000000131 0000000131 0000000130 0000000130 "
                   "0000000131 0000000131 0000000130 00 0000000174 00 00 00000000 01 00");
        out += id == 'a' ? hex("000ffed7") : hex("00100000");
        out += QByteArray(id == 'a' ? 1048279 : 1048576, 'x');
    }
    return out + hex("00000001 0000000174 0000000131 00 00 000000ff 0000000131 00000100") + font +
           hex("00 00 0190 00 00000001") + font + hex("00000000");
}
void damaged(Store &db, bool draft) {
    const auto before = db.rows();
    bool error = false, returned = false;
    auto result = raw::outcome(db.writer, [&](auto ctx) {
        try {
            SqliteSceneDraftRepository repository(ctx, "I");
            auto tx = repository.begin();
            if (draft)
                (void)tx->find_draft({"S"}, {"D"});
            else
                (void)tx->find_revision({"S"}, {"A"});
            returned = true;
        } catch (const SceneDraftStorageError &) {
            error = true;
        }
        return 1;
    });
    require(error && !returned && result.transaction == Tx::rolled_back && !result.value &&
                same(before, db.rows()),
            "Damaged record fails closed without mutation");
}
class Bytes : public QObject {
    Q_OBJECT
  private slots:
    void complete() {
        scenario([] {
            Store db;
            db.init();
            auto r = create();
            r.content = example();
            require(!validate_scene_content(r.content), "All reachable tags in a valid scene");
            db.call(r).expect(accepted("A"));
            Tables rows;
            append(rows, "A", {}, {}, "S", bytes());
            require(same(rows, db.rows()), "All stored bytes");
            db.read({r.content, {"D"}, {}});
        });
    }
    void damage_data() {
        QTest::addColumn<int>("offset");
        QTest::addColumn<int>("value");
        QTest::newRow("SceneFit") << 73 << 255;
        QTest::newRow("SceneOutput") << 52 << 255;
        QTest::newRow("SceneReferenceKind") << 458 << 255;
        QTest::newRow("AnnouncementContentKind") << 1358 << 255;
        QTest::newRow("SceneBindingAttachment") << 580 << 255;
        QTest::newRow("SceneVisibility") << 656 << 255;
        QTest::newRow("TextContent.content") << 587 << 255;
        QTest::newRow("SceneNodeContent") << 457 << 255;
        QTest::newRow("SceneFill") << 1780 << 255;
        QTest::newRow("TextHorizontalAlignment") << 1506 << 255;
        QTest::newRow("TextVerticalAlignment") << 1507 << 255;
        QTest::newRow("TextWrapping") << 1508 << 255;
        QTest::newRow("TextOverflow") << 1509 << 255;
        QTest::newRow("FontSlant") << 1560 << 255;
        QTest::newRow("SceneStyleBody") << 1496 << 255;
        QTest::newRow("magic") << 0 << 0;
        QTest::newRow("format") << 3 << 2;
        QTest::newRow("bool") << 84 << 2;
        QTest::newRow("optional") << 265 << 2;
        QTest::newRow("count") << 139 << 1;
        QTest::newRow("length") << 44 << 1;
        QTest::newRow("model") << 33 << 50;
        QTest::newRow("reference-version") << 254 << 50;
        QTest::newRow("feature-grammar") << 62 << 33;
        QTest::newRow("duplicate-root") << 98 << 97;
        QTest::newRow("scene") << 38 << 84;
        QTest::newRow("revision") << 43 << 66;
        QTest::newRow("extra") << -1 << 0;
        QTest::newRow("short") << -2 << 0;
        QTest::newRow("formatting") << -3 << 8;
        QTest::newRow("package") << -3 << 13;
    }
    void damage() {
        QFETCH(int, offset);
        QFETCH(int, value);
        scenario([&] {
            Store db;
            db.init();
            auto r = create();
            r.content = example();
            db.call(r).expect(accepted("A"));
            db.read({r.content, {"D"}, {}});
            auto blob = bytes();
            if (offset >= 0)
                blob[offset] = char(value);
            else if (offset == -1)
                blob.append('\0');
            else if (offset == -2)
                blob.chop(1);
            else {
                // Index count 13 -> 14. The extra entry has its owner's version and no use.
                blob[2092] = 14;
                blob.insert(2846, value == 8 ? "\010"_ba + binding : "\015"_ba + asset);
            }
            db.sql("UPDATE subathon_scene_revisions SET content=X'" +
                   QString::fromLatin1(blob.toHex()) + "'");
            damaged(db, false);
        });
    }
    void links_data() {
        QTest::addColumn<QString>("change");
        QTest::newRow("missing") << QString("DELETE FROM subathon_scene_revisions");
        QTest::newRow("foreign") << QString(
            "UPDATE subathon_scene_drafts SET head_id=X'42' WHERE draft_id=X'44'");
        QTest::newRow("type") << QString("UPDATE subathon_scene_drafts SET base_id='L'");
        QTest::newRow("length") << QString("UPDATE subathon_scene_drafts SET base_id=X''");
    }
    void links() {
        QFETCH(QString, change);
        scenario([&] {
            Store db;
            db.init();
            auto r = create();
            db.call(r).expect(accepted("A"));
            if (change.contains("head_id")) {
                r.draft = {"E"};
                r.content = empty("B");
                db.call(r).expect(SceneDraftAccepted{{{"S"}, {"E"}, {"B"}, KnownNoLive{}}, false});
            }
            db.read({empty(), {"D"}, {}});
            raw::corrupt(db.path, {change});
            damaged(db, true);
        });
    }
    void maximumCreate() {
        scenario([] {
            Store db;
            db.init();
            auto r = create();
            r.content = maximum();
            require(!validate_scene_content(r.content), "Maximum valid content");
            db.call(r).expect(accepted("B"));
            Store next;
            next.path = db.path;
            bool stopped = false;
            require(db.writer.shutdown([&] { stopped = true; }) == StorageError::none &&
                        QTest::qWaitFor([&] { return stopped; }),
                    "Shutdown before reopen");
            next.open();
            next.read({r.content, {"D"}, {}});
            Tables rows;
            append(rows, "B", {}, {}, "S", maximumBytes());
            require(same(next.rows(), rows), "One complete maximum root");
        });
    }
    void over() {
        scenario([] {
            Store db;
            db.init();
            auto r = create();
            r.content = maximum();
            require(!validate_scene_content(r.content), "Boundary control");
            r.content.label = "x";
            db.call(r).expect(SceneContentRefusal{SceneContentFault::aggregate_too_large},
                              Tx::not_started);
            require(same(db.rows(), {}), "Refused before storage");
        });
    }
    void defaults() {
        scenario([] {
            Store db;
            db.init(StorageLimits{});
            auto r = create();
            r.content = maximum();
            auto answer = db.call(r);
            require(std::holds_alternative<SceneDraftStorageError>(answer.value) &&
                        answer.work.transaction == Tx::rolled_back && !answer.work.value &&
                        same(db.rows(), {}),
                    "Default writer cannot fit maximum");
            db.call(create()).expect(accepted("A"));
        });
    }
    void maximumEdit() {
        scenario([] {
            // Run against the writer's cumulative meter with §4 as its exact ceiling.
            Store db;
            db.init({64, 32, 65536, 23069192, 32, 23069192});
            db.call(create()).expect(accepted("A"));
            auto r = edit();
            r.content = maximum();
            db.call(r).expect(accepted("B"));
            db.read({r.content, {"D"}, SceneRevisionId{"A"}});
        });
    }
};
} // namespace
QTEST_GUILESS_MAIN(Bytes)
#include "bytes_tests.moc"
