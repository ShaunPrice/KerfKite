// The desktop editor's document. With a file name, prints the job request made from that project, which
// tests/js/desktop-document.test.cjs compares with the web editor's.
#include <cmath>
#include <cstdio>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>

#include "../desktop/document.hpp"
#include "kerfkite/cam.hpp"
#include "kerfkite/errors.hpp"

using kerfkite::Json;
using kerfkite::desktop::Box;
using kerfkite::desktop::Document;

namespace {

int checks = 0, failed = 0;

#define CHECK(condition) check((condition), #condition, __LINE__)
void check(bool holds, const char *what, int line) {
    ++checks;
    if (!holds) {
        ++failed;
        std::printf("line %d: %s\n", line, what);
    }
}

bool refused(const std::function<void()> &act) {
    try {
        act();
    } catch (const kerfkite::ValueError &) {
        return true;
    }
    return false;
}

void drawing() {
    Document d;
    CHECK(d.objects().empty() && !d.modified() && !d.can_undo());
    const size_t box = d.add_rectangle(10, 20, 60, 30);
    CHECK(d.modified() && d.objects().size() == 1);
    CHECK((d.bounds(box) == Box{10, 20, 70, 50}));
    d.move(box, 5, -5);
    CHECK((d.bounds(box) == Box{15, 15, 75, 45}));
    d.place(box, {0, 0, 30, 60});
    CHECK((d.bounds(box) == Box{0, 0, 30, 60}));
    d.undo();
    d.undo();
    CHECK((d.bounds(box) == Box{10, 20, 70, 50}));
    d.redo();
    CHECK((d.bounds(box) == Box{15, 15, 75, 45}));
    // A change after an undo drops what was undone.
    const size_t round = d.add_ellipse(30, 20, 10, 10);
    CHECK(!d.can_redo());
    const Box circle = d.bounds(round);
    CHECK(std::fabs(circle[0] - 30) < 0.01 && std::fabs(circle[3] - 30) < 0.01);
    CHECK(d.objects().at(round).at("paths").at(0).at(0) == d.objects().at(round).at("paths").at(0).at(96));
    // The smaller shape inside the larger one is picked where they overlap.
    CHECK(d.at(35, 25, 1) == 1 && d.at(17, 17, 1) == 0 && d.at(75.5, 30, 1) == 0 && d.at(200, 200, 1) == -1);
    d.reorder(1, -1);
    CHECK(d.objects().at(0).at("name") == Json("Ellipse"));
    d.reorder(0, -1);
    d.remove(0);
    CHECK(d.objects().size() == 1 && d.objects().at(0).at("name") == Json("Rectangle"));
    // What is refused changes nothing, and leaves nothing to undo.
    const auto before = d.revision();
    CHECK(refused([&] { d.add_rectangle(0, 0, 0, 5); }) && refused([&] { d.add_rectangle(1990, 0, 50, 5); }) && refused([&] { d.add_polygon(0, 0, 5, 2); }) &&
          refused([&] { d.move(0, 5000, 0); }) && refused([&] { d.place(0, {5, 5, 5, 9}); }));
    CHECK(d.revision() == before);
    d.set("feed", 600);  // as it is
    CHECK(d.revision() == before);
    d.set("feed", 900);
    CHECK(d.number("feed") == 900 && d.revision() != before);
    d.undo();
    CHECK(d.number("feed") == 600);
}

void jobs() {
    Document d;
    d.add_rectangle(10, 10, 40, 20);
    d.add_rectangle(100, 10, 40, 20);
    Json request = d.project();
    CHECK(request.at("operations").size() == 2 && request.at("paths").size() == 2);
    CHECK(kerfkite::to_json(kerfkite::generate(request)).at("bounds") == Json::parse("[10, 10, 140, 30]"));
    d.set_output(1, false);
    CHECK(!d.output(1) && d.project().at("paths").size() == 1);
    d.set_output(1, true);
    CHECK(d.output(1) && !d.objects().at(1).contains("output"));
}

void files() {
    // What the editor does not know, it keeps.
    const char *text = R"({"format": "pi-cnc-studio/1", "settings": {"mode": "laser", "power": 800, "feed": 1200, "future": {"a": 1}, "paths": [[[0,0],[1,1]]],
        "operations": [1]}, "metadata": {"name": "Sign", "id": "x"}, "later": [1, 2],
        "extras": {"business": {"quantity": 3}, "designLayers": [
            {"id": "default", "name": "Default", "color": "#176a9a", "visible": true, "output": true, "settings": {}},
            {"id": "cut", "name": "Cut", "color": "#aa0000", "visible": false, "output": true, "settings": {"feed": 300}}]},
        "objects": [{"name": "a", "paths": [[[0,0],[10,0]]], "designLayerId": "cut", "gear": {"module": 1}},
                    {"name": "b", "paths": [[[0,5],[10,5]]], "powers": [[0.5, 1]], "operationSettings": {"power": 400, "mode": "laser"}}]})";
    Document d;
    d.load(text);
    CHECK(!d.modified() && !d.can_undo() && d.name() == "Sign");
    CHECK(d.color(0) == "#aa0000" && !d.visible(0) && d.visible(1) && d.at(5, 0, 1) == -1);
    const Json request = d.project();
    CHECK(request.at("operations").size() == 2);
    // The layer cut first comes first, whatever the order of the objects.
    CHECK(request.at("operations").at(0).at("path_powers") == Json::parse("[[200, 400]]"));
    CHECK(request.at("operations").at(1).at("feed") == Json(300) && request.at("operations").at(1).at("power") == Json(800));
    const Json saved = Json::parse(d.save()), given = Json::parse(text);
    CHECK(saved.at("later") == given.at("later") && saved.at("extras") == given.at("extras") && saved.at("metadata") == given.at("metadata"));
    CHECK(saved.at("objects") == given.at("objects") && saved.at("settings").at("future") == given.at("settings").at("future"));
    Document again;
    again.load(d.save());
    CHECK(again.project() == d.project());
    CHECK(refused([&] { d.place(0, {0, 0, 20, 0}); }));  // a gear is not stretched
    // What only this drawing remembers is saved with it, but is no step to undo and leaves the job as it is.
    const auto job = d.revision();
    d.keep_extra("placementSnap", Json::parse(R"({"grid": true})"));
    CHECK(d.revision() == job && d.modified() && !d.can_undo() && Json::parse(d.save()).at("extras").at("placementSnap").at("grid") == Json(true));
    d.add_rectangle(1, 1, 2, 2);
    d.keep_extra("placementSnap", Json());
    d.undo();
    CHECK(d.extra("placementSnap").is_null());
    d.redo();
    CHECK(d.extra("placementSnap").is_null() && d.objects().at(2).at("designLayerId") == Json("default"));
    d.undo();
    // New objects go on the active layer while there is one of that name.
    d.set_active_layer("cut");
    CHECK(d.objects().at(d.add_rectangle(1, 1, 2, 2)).at("designLayerId") == Json("cut"));
    d.set_active_layer("gone");
    CHECK(d.active_layer() == "default");
    d.undo();
    d.move(0, 1, 1);
    CHECK(d.bounds(0)[0] == 1);

    const std::string sound = d.save();
    for (const char *bad : {"", "[]", "{", R"({"format": "other", "objects": []})", R"({"format": "pi-cnc-studio/1"})",
                            R"({"format": "pi-cnc-studio/1", "objects": [{"paths": []}]})", R"({"format": "pi-cnc-studio/1", "objects": [{"name": "a", "paths": [[[0, 0]]]}]})",
                            R"({"format": "pi-cnc-studio/1", "objects": [{"name": "a", "paths": [[[0, 0], [3000, 0]]]}]})",
                            R"({"format": "pi-cnc-studio/1", "objects": [{"name": "a", "paths": [[[0, 0], [1, "x"]]]}]})",
                            R"({"format": "pi-cnc-studio/1", "objects": [{"name": "a", "paths": [[[0, 0], [1, 0]]], "depths": [[1, 1]]}]})",
                            R"({"format": "pi-cnc-studio/1", "objects": [], "settings": []})",
                            R"({"format": "pi-cnc-studio/1", "objects": [], "extras": {"designLayers": []}})",
                            R"({"format": "pi-cnc-studio/1", "objects": [], "extras": {"designLayers": [{"id": "x"}]}})"})
        CHECK(refused([&] { d.load(bad); }));
    CHECK(d.save() == sound);

    // Numbers written as text are numbers, as in the web editor's fields; what is none is refused by its name.
    const std::string open = R"({"format": "pi-cnc-studio/1", "objects": [{"name": "a", "paths": [[[0, 0], [10, 0]]], "powers": [[1, 0.5]],)";
    d.load(open + R"("operationSettings": {"power": "800"}}], "settings": {"mode": "laser", "power": null, "kerf": null, "feed": " 900 ", "crosshatch": true}})");
    CHECK(d.setting("power") == Json(1000) && d.setting("kerf") == Json(0.1) && d.setting("feed") == Json(900) && d.setting("crosshatch") == Json(1));
    CHECK(d.project().at("operations").at(0).at("path_powers") == Json::parse("[[800, 400]]"));
    d.load(open + R"("designLayerId": "default"}], "settings": {"mode": "laser"}, "extras": {"designLayers": [
        {"id": "default", "name": "Default", "color": "#176a9a", "visible": true, "output": true, "settings": {"power": "600"}}]}})");
    CHECK(d.project().at("operations").at(0).at("path_powers") == Json::parse("[[600, 300]]"));
    // No value in an object is none, for the core to refuse as it does in the web editor. It keeps nothing from being saved.
    d.load(open + R"("operationSettings": {"power": null}}], "settings": {"mode": "laser"}})");
    CHECK(d.project().at("operations").at(0).at("power").is_null() && !d.save().empty());
    const std::string readable = d.save();
    CHECK(refused([&] { d.load(open + R"("operationSettings": {"power": "full"}}], "settings": {"mode": "laser"}})"); }));
    CHECK(refused([&] { d.load(open + R"("designLayerId": "default"}], "settings": {"mode": "laser", "power": "full"}})"); }));
    CHECK(refused([&] { d.load(open + R"("designLayerId": "default"}], "settings": {"mode": "laser", "power": false}})"); }));
    CHECK(d.save() == readable);
    d.load(open + R"("operationSettings": {"power": ""}}], "settings": {"mode": "laser", "kerf": ""}})");
    CHECK(d.project().at("operations").at(0).at("power").is_null() && d.setting("kerf") == Json(0.1));

    // A job this editor would make differently is named, not made.
    d.load(R"({"format": "pi-cnc-studio/1", "objects": [], "extras": {"laserOrder": {"enabled": true}, "solidCAD": {"features": [{}]}}})");

    // What no job depends on is kept with the project: the revision a preview belongs to stays, undo leaves it, a save has it.
    d.load(text);
    d.move(0, 1, 1);
    const unsigned long long revision = d.revision();
    d.mark_saved();
    d.keep_extra("business", Json::parse(R"({"quantity": 5})"));
    CHECK(d.revision() == revision && d.modified());
    d.undo();
    CHECK(d.bounds(0)[0] == 0 && d.extra("business").at("quantity") == Json(5));
    d.keep_extra("business", Json());
    d.redo();
    CHECK(d.bounds(0)[0] == 1 && d.extra("business").is_null());
    d.keep_extra("cycleTime", Json::parse(R"({"rapid": [1, 2, 3]})"));
    CHECK(Json::parse(d.save()).at("extras").at("cycleTime").at("rapid").size() == 3);
    d.mark_saved();
    CHECK(!d.modified());
    // What is linked to the solid is moved without rounding its points: that would count as an edit of it.
    d.load(R"({"format": "pi-cnc-studio/1", "objects": [{"name": "a", "paths": [[[0, 0], [1.23456789, 0], [0, 1]]], "solidLink": {}}]})");
    d.move(0, 5, 0);
    CHECK(std::fabs(d.objects().at(0).at("paths").at(0).at(1).at(0).get<double>() - 6.23456789) < 1e-12);
}

}  // namespace

int main(int argc, char **argv) {
    if (argc == 2) {
        std::ifstream in(argv[1], std::ios::binary);
        std::stringstream text;
        text << in.rdbuf();
        Document d;
        d.load(text.str());
        std::puts(d.project().dump().c_str());
        return 0;
    }
    drawing();
    jobs();
    files();
    std::printf("%d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
