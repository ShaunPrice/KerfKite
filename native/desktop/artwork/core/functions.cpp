#include "../../functions.hpp"

#include <fstream>
#include <iterator>
#include <map>

#include "face.hpp"
#include "kerfkite/errors.hpp"
#include "labels.hpp"
#include "qr.hpp"
#include "raster.hpp"
#include "templates.hpp"
#include "text.hpp"
#include "trace.hpp"

namespace kerfkite {
namespace desktop {

namespace {

using namespace artwork;

// The arguments of a call; one that is not given is null.
const Json &at(const Json &arguments, size_t index) {
    static const Json none;
    return index < arguments.size() ? arguments.at(index) : none;
}
double number(const Json &arguments, size_t index, double fallback = 0) {
    const Json &value = at(arguments, index);
    return value.is_null() ? fallback : number_in(value);
}
std::string word(const Json &arguments, size_t index) { return at(arguments, index).is_string() ? at(arguments, index).get<std::string>() : std::string(); }
int whole(const Json &arguments, size_t index) {
    const double value = number(arguments, index);
    return value >= -1e6 && value <= 1e6 && value == static_cast<int>(value) ? static_cast<int>(value) : -1;
}

std::string file_bytes(const std::string &name) {
    std::ifstream in(name, std::ios::binary);
    if (!in) throw ValueError("The file could not be opened.");
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// The files are named by the caller, and read once: a font file, "" for the single-line face; the catalogue.
const Face *face_of(const std::string &file) {
    static std::map<std::string, std::shared_ptr<const Face>> read;
    if (file.empty()) return nullptr;
    auto &face = read[file];
    if (!face) face = truetype(file_bytes(file));
    return face.get();
}
const Catalogue &catalogue_of(const std::string &file) {
    static const Catalogue read(file_bytes(file));
    return read;
}

std::vector<uint8_t> bytes_of(const Json &values) {
    std::vector<uint8_t> out;
    for (const Json &value : values) out.push_back(static_cast<uint8_t>(value.get<int>()));
    return out;
}

Json rows_of(const std::vector<std::vector<bool>> &rows) {
    Json out = Json::array();
    for (const auto &row : rows) {
        Json line = Json::array();
        for (const bool dark : row) line.push_back(Json(dark));
        out.push_back(std::move(line));
    }
    return out;
}

Json symbol_json(const Symbol &symbol) {
    Json out = Json::object();
    out["rows"] = rows_of(symbol.rows);
    out["quietX"] = symbol.quiet_x;
    out["quietY"] = symbol.quiet_y;
    return out;
}

Symbol symbol_of(const Json &given) {
    Symbol out{{}, given.at("quietX").get<int>(), given.at("quietY").get<int>()};
    for (const Json &row : given.at("rows")) {
        out.rows.emplace_back();
        for (const Json &dark : row) out.rows.back().push_back(dark.get<bool>());
    }
    return out;
}

Baseline baseline_of(const Json &points) {
    Baseline out{};
    const Outlines given = outlines_of(Json::array({points}));
    if (given.at(0).size() != 4) throw ValueError("A cubic baseline needs four finite XY points");
    for (size_t i = 0; i < 4; ++i) out.points[i] = given[0][i];
    return out;
}

PowerMap map_of(const Json &given) { return {given.at("cols").get<int>(), given.at("rows").get<int>(), given.at("values").get<std::vector<double>>()}; }

Json scan_json(const Scan &scan) {
    Json out = Json::object();
    out["paths"] = to_json(scan.paths);
    out["powers"] = Json(scan.powers);
    return out;
}

std::string counted(const char *what) {
    static int count = 0;
    return what + std::to_string(++count);
}

}  // namespace

void add_artwork_functions(Functions &all) {
    // Lettering: settings, font file ("" for the single-line face), x, y.
    all["text.geometry"] = [](const Json &a) { return text_paths(at(a, 0), face_of(word(a, 1)), number(a, 2), number(a, 3)); };
    all["text.object"] = [](const Json &a) { return text_object(at(a, 0), face_of(word(a, 1)), number(a, 2), number(a, 3), number(a, 4), number(a, 5)); };
    all["text.letters"] = [](const Json &a) { return to_json(letters(word(a, 0), face_of(word(a, 1)), number(a, 2), number(a, 3))); };
    all["text.strokes"] = [](const Json &a) { return to_json(single_line(word(a, 0), number(a, 1), number(a, 2))); };
    all["text.baseline"] = [](const Json &a) {
        const Baseline line = baseline(number(a, 0), at(a, 1).is_null() ? Json::object() : at(a, 1));
        return to_json({Outline(line.points.begin(), line.points.end())}).at(0);
    };
    all["text.curveBounds"] = [](const Json &a) { return Json(baseline_of(at(a, 0)).box()); };
    all["text.warp"] = [](const Json &a) { return to_json(warped(outlines_of(at(a, 0)), at(a, 1).is_null() ? Json::object() : at(a, 1))); };

    all["labels.sequence"] = [](const Json &a) { return Json(sequence(word(a, 0), number(a, 1), number(a, 2), number(a, 3), number(a, 4))); };
    all["labels.code39"] = [](const Json &a) { return symbol_json(code39(word(a, 0))); };
    all["labels.qr"] = [](const Json &a) { return symbol_json(qr_symbol(word(a, 0))); };
    all["labels.engrave"] = [](const Json &a) {
        const Engraving made = engrave(symbol_of(at(a, 0)), number(a, 1), number(a, 2), number(a, 3), number(a, 4), number(a, 5), number(a, 6));
        Json out = Json::object();
        out["paths"] = to_json(made.paths);
        out["width"] = made.width;
        out["height"] = made.height;
        return out;
    };
    all["qr.modules"] = [](const Json &a) { return rows_of(qr_code(word(a, 0))); };

    all["raster.sourceRect"] = [](const Json &a) { return Json(source_part(number(a, 0), number(a, 1), at(a, 2))); };
    all["raster.scanSize"] = [](const Json &a) { return Json(scan_size(at(a, 0))); };
    all["raster.powerMap"] = [](const Json &a) {
        const PowerMap map = power_map(bytes_of(at(a, 0)), at(a, 1));
        Json out = Json::object();
        out["cols"] = map.columns;
        out["rows"] = map.rows;
        out["values"] = map.values;
        return out;
    };
    all["raster.scanPaths"] = [](const Json &a) { return scan_json(scan_lines(map_of(at(a, 0)), at(a, 1))); };
    all["raster.slicedPaths"] = [](const Json &a) { return scan_json(sliced_lines(map_of(at(a, 0)), at(a, 1))); };
    all["raster.materialGrid"] = [](const Json &a) { return material_grid(at(a, 0)); };
    all["raster.resample"] = [](const Json &a) {  // pixels, width, height, [x, y, width, height], columns, rows
        const auto part = at(a, 3).get<std::vector<double>>();
        const Pixels out = resampled({whole(a, 1), whole(a, 2), bytes_of(at(a, 0))}, {part.at(0), part.at(1), part.at(2), part.at(3)}, whole(a, 4), whole(a, 5));
        Json bytes = Json::array();
        for (const uint8_t byte : out.rgba) bytes.push_back(Json(static_cast<int>(byte)));
        return bytes;
    };

    all["trace.threshold"] = [](const Json &a) {
        const Mask mask = threshold_mask(bytes_of(at(a, 0)), whole(a, 1), whole(a, 2), number(a, 3, 128), at(a, 4) == Json(true));
        return Json(std::vector<int>(mask.begin(), mask.end()));
    };
    all["trace.contours"] = [](const Json &a) { return to_json(contours(bytes_of(at(a, 0)), whole(a, 1), whole(a, 2), number(a, 3, 4))); };
    all["trace.centerlines"] = [](const Json &a) { return to_json(centrelines(bytes_of(at(a, 0)), whole(a, 1), whole(a, 2), number(a, 3, 4))); };
    all["trace.mapPaths"] = [](const Json &a) { return to_json(placed(outlines_of(at(a, 0)), number(a, 1), number(a, 2), number(a, 3), number(a, 4), number(a, 5), number(a, 6))); };

    // The catalogue: the list of its templates, and the paths of the one at a place in it.
    all["templates.list"] = [](const Json &a) {
        Json out = Json::array();
        for (const Template &each : catalogue_of(word(a, 0)).templates()) out.push_back(Json::array({Json(each.id), Json(each.name), Json(each.category), Json(each.aspect)}));
        return out;
    };
    all["templates.paths"] = [](const Json &a) {
        const Catalogue &all = catalogue_of(word(a, 0));
        return to_json(all.paths(all.templates().at(static_cast<size_t>(whole(a, 1)))));
    };
    all["templates.normalize"] = [](const Json &a) { return to_json(normalised(outlines_of(at(a, 0)))); };
    all["library.validateTemplate"] = [](const Json &a) { return checked_template(at(a, 0)); };
    all["library.load"] = [](const Json &a) { return checked_library(at(a, 0), [] { return counted("custom-"); }); };
    all["library.import"] = [](const Json &a) {  // the file's text, the library, the catalogue
        size_t added = 0;
        return imported_library(word(a, 0), at(a, 1), catalogue_of(word(a, 2)).templates(), [] { return counted("imported-"); }, added);
    };
    all["library.insert"] = [](const Json &a) { return to_json(inserted(outlines_of(at(a, 0)), number(a, 1), number(a, 2), number(a, 3), number(a, 4), number(a, 5))); };
}

}  // namespace desktop
}  // namespace kerfkite
