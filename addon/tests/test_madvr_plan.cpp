#include "madvr_plan.hpp"
#include "test_util.hpp"

using namespace cinebridge::madvr_plan;
using cinebridge::json::Value;

TEST(plan_zoom_order) {
    Value p = Value::parse(R"({"type":"cmd","req":1,"cmd":"madvr.set_zoom","factor_y":1.2,"mode":"touchInside","factor_x":1.2,"align_y":"center","offset_y":-5,"ar_override":2.4})");
    auto ops = plan_zoom(p);
    CHECK(ops.has_value());
    CHECK(ops->size() == 6);
    const char* expected[] = {"setArOverride", "setZoomMode", "setZoomFactorX", "setZoomFactorY", "setZoomAlignY", "setZoomOffsetY"};
    for (size_t i = 0; i < ops->size() && i < 6; ++i) CHECK((*ops)[i].command == expected[i]);
    CHECK((*ops)[1].kind == Op::Kind::String && (*ops)[1].text == "touchInside");
    CHECK((*ops)[2].number == 1.2);
}

TEST(plan_zoom_rejects_invalid) {
    CHECK(!plan_zoom(Value::parse(R"({"mode":"zoomzoom"})")));
    CHECK(!plan_zoom(Value::parse(R"({"factor_x":"1.0"})")));
    CHECK(!plan_zoom(Value::parse(R"({"factor_x":0})")));
    CHECK(!plan_zoom(Value::parse(R"({"align_x":"top"})")));
    CHECK(!plan_zoom(Value::parse(R"({"offset_x":500})")));
    CHECK(!plan_zoom(Value::parse(R"({"ar_override":-1})")));
    CHECK(!plan_zoom(Value::parse(R"({"type":"cmd","req":1})")));  // nichts zu tun
}

TEST(plan_zoom_modes) {
    CHECK(is_valid_zoom_mode("autoDetect"));
    CHECK(is_valid_zoom_mode("100%"));
    CHECK(is_valid_zoom_mode("800%"));
    CHECK(!is_valid_zoom_mode("autodetect"));
    CHECK(!is_valid_zoom_mode("55%"));
    CHECK(plan_zoom(Value::parse(R"({"mode":"stretch"})")).has_value());
}
