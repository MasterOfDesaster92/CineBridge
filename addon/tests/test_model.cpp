#include "model.hpp"
#include "test_util.hpp"

using namespace cinebridge::model;
using cinebridge::json::Value;

TEST(model_clean_text) {
    CHECK(clean_text("  Rauschfilter\n ") == "Rauschfilter");
    CHECK(clean_text("a\nb") == "a b");
    CHECK(clean_text(std::string("x\0", 2)) == "x");
    CHECK(clean_text("   ") == "");
}

TEST(model_split_items) {
    const char data[] = "AUS\0gering\0mittel\0";
    auto items = split_items(data, sizeof(data) - 1);  // ohne letztes NUL von sizeof
    CHECK(items.size() == 3 && items[0] == "AUS" && items[2] == "mittel");
    CHECK(split_items(nullptr, 0).empty());
    const char no_term[] = "a\0b";
    CHECK(split_items(no_term, 3).size() == 2);
}

TEST(model_id) {
    CHECK(make_id("x.fx", "a6DF") == "x.fx::a6DF");
    auto p = split_id("nn_reworked.fx::a6DF");
    CHECK(p && p->first == "nn_reworked.fx" && p->second == "a6DF");
    CHECK(!split_id("nodelimiter"));
    CHECK(!split_id("::x"));
    CHECK(!split_id("x::"));
}

TEST(model_uniform_json_matches_protocol_example) {
    UniformInfo u;
    u.effect = "nnDYKOREL_reworked_no_logo.fx";
    u.name = "a6DF";
    u.type = UniformType::Int;
    u.values = {2};
    u.ui_type = "combo";
    u.label = "Rauschfilter";
    u.category = "EINFACHE KONFIGURATION";
    u.items = {"AUS", "gering", "mittel", "stark", "sehr stark"};
    u.tooltip = "Wie stark";
    CHECK(uniform_to_json(u).dump() ==
          R"({"id":"nnDYKOREL_reworked_no_logo.fx::a6DF","effect":"nnDYKOREL_reworked_no_logo.fx","name":"a6DF","type":"int",)"
          R"("components":1,"value":2,"ui_type":"combo","label":"Rauschfilter","category":"EINFACHE KONFIGURATION",)"
          R"("items":["AUS","gering","mittel","stark","sehr stark"],"min":null,"max":null,"step":null,"tooltip":"Wie stark"})");
}

TEST(model_value_types) {
    CHECK(value_to_json(UniformType::Bool, {1}).dump() == "true");
    CHECK(value_to_json(UniformType::Float, {0.25}).dump() == "0.25");
    CHECK(value_to_json(UniformType::Float, {1, 2}).dump() == "[1,2]");
}

TEST(model_coerce_value) {
    CHECK(coerce_value(UniformType::Int, 1, Value(3)).value()[0] == 3.0);
    CHECK(coerce_value(UniformType::Int, 1, Value(3.0)).value()[0] == 3.0);
    CHECK(!coerce_value(UniformType::Int, 1, Value(3.5)));
    CHECK(!coerce_value(UniformType::Int, 1, Value("3")));
    CHECK(!coerce_value(UniformType::Uint, 1, Value(-1)));
    CHECK(!coerce_value(UniformType::Int, 1, Value(3000000000LL)));
    CHECK(coerce_value(UniformType::Bool, 1, Value(true)).value()[0] == 1.0);
    CHECK(coerce_value(UniformType::Bool, 1, Value(0)).value()[0] == 0.0);
    CHECK(!coerce_value(UniformType::Bool, 1, Value("true")));
    CHECK(coerce_value(UniformType::Float, 1, Value(0.5)).value()[0] == 0.5);
    CHECK(!coerce_value(UniformType::Float, 1, Value()));
    // Vektor
    Value v = Value::array();
    v.push_back(0.1);
    v.push_back(0.2);
    CHECK(coerce_value(UniformType::Float, 2, v).value().size() == 2);
    CHECK(!coerce_value(UniformType::Float, 3, v));
    CHECK(!coerce_value(UniformType::Float, 2, Value(0.1)));
}

TEST(model_preset_file_filter) {
    CHECK(is_preset_file_name("JVC NZ9.ini"));
    CHECK(is_preset_file_name("NZ9 Rauschen.INI"));
    CHECK(!is_preset_file_name("ReShade.ini"));
    CHECK(!is_preset_file_name("ReShade5.ini"));
    CHECK(!is_preset_file_name("reshade12.ini"));
    CHECK(is_preset_file_name("ReShadeLook.ini"));
    CHECK(!is_preset_file_name("notes.txt"));
    CHECK(!is_preset_file_name(".ini"));
}

TEST(model_resolve_preset) {
    std::vector<std::string> presets = {"C:\\Program Files\\MPC-HC\\JVC NZ9.ini", "C:\\Program Files\\MPC-HC\\NZ9 Rauschen.ini"};
    CHECK(resolve_preset("JVC NZ9", presets) == presets[0]);
    CHECK(resolve_preset("jvc nz9.ini", presets) == presets[0]);
    CHECK(resolve_preset("c:\\program files\\mpc-hc\\nz9 rauschen.ini", presets) == presets[1]);
    CHECK(!resolve_preset("C:\\Windows\\evil.ini", presets));
    CHECK(!resolve_preset("..\\evil", presets));
    CHECK(!resolve_preset("", presets));
}

TEST(model_within_bounds) {
    CHECK(within_bounds("combo", 5, std::nullopt, std::nullopt, {0}));
    CHECK(within_bounds("combo", 5, std::nullopt, std::nullopt, {4}));
    CHECK(!within_bounds("combo", 5, std::nullopt, std::nullopt, {5}));
    CHECK(!within_bounds("combo", 5, std::nullopt, std::nullopt, {-1}));
    CHECK(within_bounds("slider", 0, 0.0, 1.0, {0.5}));
    CHECK(!within_bounds("slider", 0, 0.0, 1.0, {1.5}));
    CHECK(!within_bounds("slider", 0, 0.0, 1.0, {0.5, -0.1}));
    CHECK(within_bounds("slider", 0, std::nullopt, std::nullopt, {1e9}));
    CHECK(within_bounds("combo", 0, std::nullopt, std::nullopt, {7}));  // combo ohne Items: keine Grenze
}

TEST(model_preset_file_filter_extra) {
    CHECK(!is_preset_file_name("cinebridge.ini"));
    CHECK(!is_preset_file_name("ReShadeGUI.ini"));
}
