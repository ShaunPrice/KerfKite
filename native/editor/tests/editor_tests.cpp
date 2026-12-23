// The native editor's document and JSON, without Qt or a display. validation/native_editor_parity.py checks the
// same derivation against the web editor itself in a browser.
#include <cmath>
#include <iostream>
#include <limits>
#include <string>

#include "doc_json.hpp"
#include "document.hpp"

using namespace kerfkite::editor;

namespace {

int failures = 0, checks = 0;

void check(bool ok, const std::string &what) {
    ++checks;
    if (!ok) {
        ++failures;
        std::cerr << "FAIL " << what << "\n";
    }
}

void same(const std::string &got, const std::string &want, const std::string &what) {
    check(got == want, what + ": got " + got + ", want " + want);
}

template <typename F>
std::string error_of(F &&f) {
    try {
        f();
    } catch (const std::exception &e) {
        return e.what();
    }
    return "";
}

void numbers() {
    // Number.prototype.toString, as JSON.stringify writes numbers.
    const std::pair<double, const char *> cases[] = {
        {0.0, "0"},
        {-0.0, "0"},
        {1, "1"},
        {-1, "-1"},
        {0.1, "0.1"},
        {3.175, "3.175"},
        {0.1 + 0.2, "0.30000000000000004"},
        {100, "100"},
        {1e20, "100000000000000000000"},
        {1e21, "1e+21"},
        {123456789012345680000.0, "123456789012345680000"},
        {0.000001, "0.000001"},
        {1.5e-7, "1.5e-7"},
        {-2.5e-8, "-2.5e-8"},
        {5e-324, "5e-324"},
        {1.7976931348623157e308, "1.7976931348623157e+308"},
        {-0.944683, "-0.944683"},
        {1e-6, "0.000001"},
        {1e-7, "1e-7"},
        {2.5, "2.5"},
        {0.95 * 1000, "950"},
        {0.7 * 1000, "700"},
        {0.29 * 1000, "290"},
        {0.57 * 1000, "570"},
        {0.07 * 1000, "70"},
    };
    for (const auto &[value, text] : cases) same(js_number(value), text, "js_number");
    same(js_number(std::numeric_limits<double>::quiet_NaN()), "null", "NaN");
    same(js_number(std::numeric_limits<double>::infinity()), "null", "Infinity");
}

void json() {
    const std::string text = "{\n  \"b\": 1,\n  \"a\": [\n    1.5,\n    \"x\"\n  ],\n  \"e\": [],\n  \"o\": {}\n}";
    same(Value::parse(text).dump(), text, "order and indentation");
    same(Value::parse(" {\"a\":[1,2],\"b\":{\"c\":null}} ").dump(false), "{\"a\":[1,2],\"b\":{\"c\":null}}", "compact");
    same(Value::parse("{\"a\":1,\"b\":2,\"a\":3}").dump(false), "{\"a\":3,\"b\":2}", "repeated name");
    same(Value::parse("\"\\u0001\\n\\\"\\\\\\/\"").dump(), "\"\\u0001\\n\\\"\\\\/\"", "escapes");
    same(Value::parse("\"\\ud800x\"").dump(), "\"\\ud800x\"", "lone surrogate");
    same(Value::parse("\"\\ud83d\\ude00\"").dump(), "\"\xF0\x9F\x98\x80\"", "surrogate pair");
    same(Value::parse("\"\xE2\x80\xA8\"").dump(), "\"\xE2\x80\xA8\"", "line separator kept");
    same(Value::parse("\xEF\xBB\xBF[1]").dump(false), "[1]", "byte order mark");
    same(Value::parse("[1e3,-0.5E-2,0]").dump(false), "[1000,-0.005,0]", "number forms");
    for (const char *bad : {"[1,]", "{\"a\":1,}", "01", "[.5]", "[1.]", "'a'", "[NaN]", "\"\x01\"", "\"\xC0\x80\"", "[1] 2", ""})
        check(!error_of([&] { Value::parse(bad); }).empty(), std::string("refuses ") + bad);
    std::string deep(300, '[');
    deep += std::string(300, ']');
    check(!error_of([&] { Value::parse(deep); }).empty(), "depth limit");
    Value v = Value::parse("{\"a\":1}");
    v.set("b", 2);
    v.set("a", 3);
    v.erase("missing");
    same(v.dump(false), "{\"a\":3,\"b\":2}", "set keeps place");
}

// A project as the web editor writes one.
std::string project(const std::string &objects, const std::string &extras = "{}", const std::string &settings = "{}") {
    return "{\"format\":\"pi-cnc-studio/1\",\"settings\":" + settings + ",\"objects\":" + objects +
           ",\"metadata\":{\"name\":\"Test\"},\"extras\":" + extras + "}";
}

const char *SQUARE = "[[0,0],[10,0],[10,10],[0,10],[0,0]]";

void opening() {
    const auto refused = [](const std::string &text) {
        return error_of([&] { Document::open(text, "t.cncstudio.json"); });
    };
    same(refused("{\"format\":\"other\",\"objects\":[]}"), "Invalid project file", "format");
    same(refused(project("[{\"paths\":[]}]")), "Invalid project file", "object without a name");
    same(refused(project("[{\"name\":\"a\",\"paths\":[[[0,0]]]}]")), "Invalid project geometry", "one point");
    same(refused(project("[{\"name\":\"a\",\"paths\":[[[0,0],[2001,0]]]}]")), "Invalid project geometry", "beyond 2000");
    same(refused(project(std::string("[{\"name\":\"a\",\"paths\":[") + SQUARE + "],\"depths\":[[0,0,0,0,1]]}]")),
         "Invalid vertex depths", "depth above zero");
    same(refused(project(std::string("[{\"name\":\"a\",\"paths\":[") + SQUARE + "],\"powers\":[[0,1]]}]")),
         "Invalid vertex powers", "powers per vertex");
    same(refused("{\"format\":\"pi-cnc-studio/1\",\"objects\":[]}"), "Invalid project file", "no settings");
    same(refused(project("[]", "[]")), "Invalid project extras", "extras");
    same(refused(project("[]", "{\"designLayers\":[]}")), "Use 1\xE2\x80\x93" "64 design layers.", "no layers");
    same(refused(project("[]", "{\"designLayers\":[{\"id\":\"x\",\"name\":\"X\",\"color\":\"#000000\",\"visible\":true,"
                               "\"output\":true,\"settings\":{}}]}")),
         "The Default layer is required.", "default layer");
    check(refused("[1").rfind("This file is not valid JSON", 0) == 0, "not JSON");

    Document named = Document::open("{\"format\":\"pi-cnc-studio/1\",\"settings\":{},\"objects\":[]}", "My part.CNCSTUDIO.json");
    same(named.name(), "My part", "a name from the file name");
}

void deriving() {
    // Two layers in cutting order; the second layer and one object carry settings of their own.
    const std::string extras =
        "{\"designLayers\":[{\"id\":\"default\",\"name\":\" Default \",\"color\":\"#176a9a\",\"visible\":true,"
        "\"output\":true,\"settings\":{\"feed\":800,\"unknown\":1}},{\"id\":\"cut\",\"name\":\"Cut\",\"color\":\"#c77829\","
        "\"visible\":false,\"output\":true,\"settings\":{\"depth\":3,\"operation\":\"outside\"}}]}";
    const std::string objects = std::string("[{\"name\":\"one\",\"designLayerId\":\"cut\",\"paths\":[") + SQUARE +
                                "]},{\"name\":\"two\",\"paths\":[" + SQUARE +
                                "],\"operationSettings\":{\"depth\":2,\"mode\":\"laser\",\"power\":500},\"powers\":[[1,0.5,1,0.5,1]]},"
                                "{\"name\":\"three\",\"output\":false,\"paths\":[" + SQUARE + "]}]";
    Document d = Document::open(project(objects, extras, "{\"depth\":1,\"feed\":600,\"mode\":\"router\"}"), "t.json");
    const Value p = d.machining_project();
    const Value &ops = *p.find("operations");
    check(ops.as_array().size() == 2, "two operations: the excluded object is left out");
    same(ops.as_array()[0].find("paths")->dump(false), Value::parse(std::string("[") + SQUARE + "]").dump(false), "layer order: default first");
    same(js_number(ops.as_array()[0].find("depth")->as_number()), "2", "the object's own depth wins");
    same(ops.as_array()[0].find("mode")->as_string(), "laser", "the object's own head");
    same(ops.as_array()[0].find("path_powers")->dump(false), "[[500,250,500,250,500]]", "powers scaled by the object's power");
    same(js_number(ops.as_array()[0].find("feed")->as_number()), "800", "the layer's feed");
    check(!ops.as_array()[0].has("unknown"), "only layer settings are taken");
    same(js_number(ops.as_array()[1].find("depth")->as_number()), "3", "the second layer's depth");
    same(ops.as_array()[1].find("operation")->as_string(), "outside", "the second layer's operation");
    check(ops.as_array()[1].find("feed")->as_number() == 600, "the base feed below the second layer");
    // The base keeps the form's order: paths and operations come last.
    const auto &members = p.as_object();
    same(members[0].first, "stock_thickness", "the base starts with the form's first field");
    same(members[members.size() - 2].first, "paths", "paths after the base");
    same(members.back().first, "operations", "operations last");
    same(d.layers()[0].name, "Default", "layer names trimmed");
    check(!d.layers()[1].visible, "hidden layer");
}

void editing() {
    const std::string text = project(std::string("[{\"name\":\"a\",\"paths\":[") + SQUARE + "]}]");
    Document d = Document::open(text, "t.json");
    same(d.save_text(), text, "unchanged: the bytes that were read");
    check(!d.changed(), "not changed after opening");
    same(error_of([&] { d.move_object(0, 1995, 0); }), "That move would take the object beyond 2000 mm from the origin",
         "a move too far");
    check(!d.changed() && d.object_paths(0)[0][1][0] == 10, "a refused move leaves the design");
    d.move_object(0, 5, -2);
    check(d.changed() && d.object_paths(0)[0][0][0] == 5 && d.object_paths(0)[0][0][1] == -2, "moved");
    d.rename_object(0, "b");
    same(d.object_name(0), "b", "renamed");
    d.set_layer_visible("default", false);
    check(!d.layers()[0].visible, "layer hidden");
    check(Value::parse(d.save_text()).find("extras")->has("designLayers"), "the layer catalogue is saved after a layer change");
    d.delete_object(0);
    check(d.object_count() == 0, "deleted");
    d.mark_saved();
    check(!d.changed(), "saved");

    Document blank = Document::blank();
    const Value saved = Value::parse(blank.save_text());
    same(saved.find("metadata")->find("name")->as_string(), "Untitled project", "a new project's name");
    check(saved.find("settings")->find("operations")->as_array().empty(), "a new project has no operations");
}

void laser_order() {
    const std::string text = project(std::string("[{\"name\":\"a\",\"paths\":[") + SQUARE + "]}]",
                                     "{\"laserOrder\":{\"enabled\":true}}", "{\"mode\":\"laser\",\"saved\":1}");
    Document d = Document::open(text, "t.json");
    check(d.machining_project().has("saved"), "unchanged: the saved machining project");
    d.move_object(0, 1, 1);
    check(error_of([&] { d.machining_project(); }).find("Laser cut-order planning") == 0, "changed: refused here");
}

}  // namespace

int main() {
    numbers();
    json();
    opening();
    deriving();
    editing();
    laser_order();
    std::cout << checks - failures << " passed, " << failures << " failed\n";
    return failures ? 1 : 0;
}
