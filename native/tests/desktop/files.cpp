// Files in and out as an operator works them: SVG, LightBurn, cutter programs, PDF, circuit boards, the library and the
// recovery draft.
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QLineEdit>
#include <QScrollArea>
#include <QSpinBox>
#include <QToolButton>
#include <algorithm>

#include "../../desktop/files/ui/common.hpp"
#include "../../desktop/machining/ui/printing.hpp"
#include "bench.hpp"

#ifndef _WIN32
#include <sys/resource.h>

#include <csignal>
#endif

using namespace bench;

namespace {

// The repository's fixtures, wherever this is run from.
QString fixture(const char *name) { return source_file(QString("tests/pcb/") + name); }

struct Desk : Bench {
    Desk() : Bench(false) {}
    QString file(const char *name, const std::string &bytes) {
        const QString path = files.filePath(name);
        write_file(path, bytes);
        return path;
    }
    QString label(const char *name) { return find<QLabel>(name)->text(); }
    bool shows(const char *name, const char *part) {
        return until([&] { return window.findChild<QLabel *>(name)->text().contains(QString::fromUtf8(part)); });
    }
    void choose(const char *name, const char *value) {
        auto *box = find<QComboBox>(name);
        box->setCurrentIndex(box->findData(QString(value)));
        emit box->activated(box->currentIndex());
    }
    void type(const char *name, double value) { find<QDoubleSpinBox>(name)->setValue(value); }
    void tab(const char *name) {
        window.findChild<QToolButton *>(name)->click();
        QApplication::processEvents();
    }
    void look(const char *picture_name, const char *widget) {  // a picture with this widget in view
        QApplication::processEvents();
        for (auto *area : window.findChildren<QScrollArea *>())
            if (auto *found = area->findChild<QWidget *>(widget)) area->ensureWidgetVisible(found, 0, 0);
        QApplication::processEvents();
        picture(picture_name);
    }
    Json layer(size_t back = 1) {
        const Json rows = document().layers();
        return rows.at(rows.size() - back);
    }
    QTemporaryDir files;
};

// What a question about unsaved changes is answered with, once.
void answer_next(QMessageBox::StandardButton button) {
    auto *timer = new QTimer;
    QObject::connect(timer, &QTimer::timeout, [timer, button] {
        if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
            box->button(button)->click();
            timer->deleteLater();
        }
    });
    timer->start(2);
}

const char *kSvg = R"svg(<svg xmlns="http://www.w3.org/2000/svg" width="2in" height="25.4mm" viewBox="10 20 96 48">
 <defs><path id="two" d="M0 0 h12 v12 z m24 12 12 0 0 6"/></defs><g transform="translate(10,20)"><use href="#two" x="2" y="3"/>
 <g style="display:none"><path d="M1000 5000 1001 6000"/></g></g></svg>)svg";

void svg() {
    Desk b;
    const Document &d = b.document();
    // Where the drawing goes: the fields of Add geometry in Design.
    const double box[] = {5, 6, 84, 36};
    const char *names[] = {"shapeX", "shapeY", "shapeW", "shapeH"};
    for (int i = 0; i < 4; ++i) {
        auto *field = b.window.findChild<QDoubleSpinBox *>(names[i]);
        if (!field) {
            field = new QDoubleSpinBox(&b.window);
            field->setObjectName(names[i]);
            field->setRange(0, 2000);
            field->hide();
        }
        field->setValue(box[i]);
    }
    const QString file = b.file("sample.svg", kSvg);
    b.choose("svgSizing", "physical");
    CHECK(b.editor().open_file(file) && b.says("SVG imported with 2 separate paths."));
    CHECK(d.objects().size() == 1 && b.canvas()->selected() == 0 && string_of(d.objects().at(0), "name") == "sample.svg");
    const double scale = 50.8 / 96;
    const Json &first = d.objects().at(0).at("paths").at(0);
    CHECK(first.size() == 4 && std::fabs(first.at(0).at(0).get<double>() - (5 + 2 * scale)) < 1e-9 && std::fabs(first.at(0).at(1).get<double>() - (6 + 25.4 - 3 * scale)) < 1e-9);
    // The gap between the two paths is not cut across.
    b.press("preview");
    CHECK(b.says("Preview ready"));
    for (const Json &s : b.editor().preview().at("segments")) CHECK(!(std::min(s.at(0).get<double>(), s.at(2).get<double>()) < 5 + 20 * scale && std::max(s.at(0).get<double>(), s.at(2).get<double>()) > 5 + 20 * scale));
    b.choose("svgSizing", "fit");
    CHECK(b.editor().open_file(file) && b.until([&] { return d.objects().size() == 2; }));
    CHECK((d.bounds(1) == Box{5, 6, 89, 42}));
    const Json before = d.objects();
    CHECK(b.editor().open_file(b.file("bad.svg", R"svg(<svg><path clip-path="url(#trim)" d="M0 0 L1 1"/></svg>)svg")) && b.says("expand clip-path to paths"));
    CHECK(b.editor().open_file(b.file("broken.svg", "<svg><path></svg>")) && b.says("invalid SVG document"));
    // An arc whose radius came out as next to nothing has no length that can be measured: the window hung for most of a minute.
    QElapsedTimer waited;
    waited.start();
    CHECK(b.editor().open_file(b.file("arc.svg", R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 600 600"><path d="M110 10A5 1e-308 30 1 0 120 20"/></svg>)svg")) &&
          b.says("curve length could not be measured") && waited.elapsed() < 10000);
    CHECK(d.objects() == before);
    CHECK(!b.editor().open_file(b.file("a.xyz", "")) && b.said().contains("not a kind of file"));
    b.tab("tab_images");
    b.picture("files-1-images");

    // Out as SVG and in again at its own size: the same drawing.
    const QString out = b.files.filePath("out.svg");
    files::write_svg(b.editor(), out);
    b.type("shapeX", 0);
    b.type("shapeY", 0);
    b.choose("svgSizing", "physical");
    CHECK(b.editor().open_file(out) && b.until([&] { return d.objects().size() == 3; }));
    CHECK(d.objects().at(2).at("paths").size() == 4 && std::fabs(d.bounds(2)[2] - 89) < 1e-9 && std::fabs(d.bounds(2)[1] - 6) < 1e-9);
    b.act("undo");
    CHECK(d.objects().size() == 2);
    b.act("load_example");
    CHECK(d.objects().size() == 2 && string_of(d.objects().at(0), "name") == "Workshop badge" && b.canvas()->selected() == 0);
    b.act("undo");
    CHECK(string_of(d.objects().at(0), "name") == "sample.svg");
}

void lightburn_and_programs() {
    Desk b;
    const Document &d = b.document();
    b.tab("tab_projects");
    b.press("import-example");
    CHECK(b.shows("import-summary", "1 objects") && d.objects().empty());
    CHECK(b.label("import-notes").contains("Output off"));
    b.look("files-2-import", "import-commit");
    b.press("import-commit");
    CHECK(b.label("import-status") == "Added 1 objects and 0 setups.");
    const Json layer = b.layer();
    CHECK(layer.at("settings") == Json::parse(R"({"operation":"line","feed":480,"power":350})") && layer.at("output") == Json(false));
    CHECK(string_of(d.objects().at(0), "designLayerId") == string_of(layer, "id") && string_of(d.settings(), "mode") == "laser");
    CHECK(d.project().at("operations").empty());
    b.editor().act([&] {
        Json rows = d.layers();
        rows.at(rows.size() - 1)["output"] = true;
        b.document().set_extra("designLayers", rows);
    });
    b.press("preview");
    CHECK(b.says("Preview ready"));
    const Json lines = b.editor().preview().at("lines");
    CHECK(std::any_of(lines.begin(), lines.end(), [](const Json &line) { return line.get<std::string>().find("S350") != std::string::npos; }));
    // A change of the settings of the import asks for another review.
    b.press("import-example");
    CHECK(b.shows("import-status", "Review ready"));
    b.type("import-max-s", 255);
    CHECK(!b.button("import-commit")->isVisible() && b.label("import-status").isEmpty());

    // A material library becomes set-ups of the project.
    CHECK(b.editor().open_file(b.file("woods.clb", R"(<LightBurnLibrary><Material name="Wood"><Entry Thickness="3" Desc="Score"><CutSetting type="Cut"><speed Value="10"/><maxPower Value="20"/></CutSetting></Entry></Material></LightBurnLibrary>)")));
    CHECK(b.shows("import-summary", "1 setups"));
    b.press("import-commit");
    CHECK(b.find<QComboBox>("import-setup")->count() == 1 && b.label("import-setup-info").contains("feed 600") && b.label("import-setup-info").contains("power 51"));
    b.press("import-use");
    CHECK(d.number("feed") == 600 && d.number("power") == 51 && b.said().contains("Workspace updated"));

    // A plotter file, a toolpath and a drawing.
    CHECK(b.editor().open_file(b.file("motif.plt", "IN;SP1;VS2;FS5;PU400,400;PD800,400,800,800,400,800,400,400;PU;SP2;PU600,600;CI80;PU;")));
    CHECK(b.shows("import-summary", "2 objects"));
    b.press("import-commit");
    CHECK(d.objects().size() == 3 && (d.bounds(1) == Box{10, 10, 20, 20}));
    CHECK(b.editor().open_file(b.file("part.nc", "G21 G90\nG0 X0 Y0\nG1 Z-1 F100\nG1 X10 F600\nG1 Y5\nG0 Z5\nM2\n")) && b.shows("import-summary", "part.nc"));
    CHECK(b.editor().open_file(b.file("bad.nc", "G21 G90\nG33 X1\n")) && b.says("ine 2") && !b.button("import-commit")->isVisible());
    b.choose("import-unit", "in");
    CHECK(b.editor().open_file(b.file("line.dxf", "0\nSECTION\n2\nENTITIES\n0\nLINE\n8\nCuts\n10\n1\n20\n1\n11\n2\n21\n1\n0\nENDSEC\n0\nEOF\n")) && b.shows("import-summary", "line.dxf"));
    b.press("import-commit");
    CHECK((d.bounds(d.objects().size() - 1) == Box{25.4, 25.4, 50.8, 25.4}) && string_of(b.layer(), "name") == "Cuts");
    CHECK(b.editor().open_file(b.file("mill.ini", "[TRAJ]\nLINEAR_UNITS = mm\n[AXIS_X]\nMIN_LIMIT = -10\nMAX_LIMIT = 390\n[AXIS_Y]\nMIN_LIMIT = 0\nMAX_LIMIT = 250\n")) && b.shows("import-summary", "1 setups"));
    b.press("import-commit");
    auto *setup = b.find<QComboBox>("import-setup");
    setup->setCurrentIndex(setup->count() - 1);
    b.press("import-use");
    CHECK(d.number("width") == 400 && d.number("height") == 250);

    // Saved and opened again, the imports are still there.
    const QString project = b.files.filePath("Imported parts.cncstudio.json");
    CHECK(b.window.save_to(project));
    const int setups = setup->count();
    b.act("new");
    CHECK(d.objects().empty() && !setup->isVisible());
    CHECK(b.editor().open_file(project) && setup->count() == setups && setup->isVisible());
    CHECK(b.find<QLineEdit>("projectName")->text() == "Imported parts" && !b.window.isWindowModified());
}

// Two pages: text alone, then a line and a curve.
std::string two_pages() {
    const auto stream = [](const std::string &content) { return "<</Length " + std::to_string(content.size()) + ">>stream\n" + content + "\nendstream"; };
    const std::string parts[] = {"<</Type/Catalog/Pages 2 0 R>>", "<</Type/Pages/Kids[3 0 R 4 0 R]/Count 2>>", "<</Type/Page/Parent 2 0 R/MediaBox[0 0 144 180]/Contents 5 0 R>>",
                                 "<</Type/Page/Parent 2 0 R/MediaBox[0 0 144 180]/Contents 6 0 R>>", stream("BT (Label) Tj ET"),
                                 stream("q 2 0 0 2 18 18 cm 0 0 m 36 0 l S Q\n18 36 m 30 72 52 72 68 36 c S")};
    std::string out = "%PDF-1.4\n", table = "0000000000 65535 f \n";
    for (int i = 0; i < 6; ++i) {
        const std::string at = std::to_string(out.size());
        table += std::string(10 - at.size(), '0') + at + " 00000 n \n";
        out += std::to_string(i + 1) + " 0 obj\n" + parts[i] + "\nendobj\n";
    }
    return out + "xref\n0 7\n" + table + "trailer<</Size 7/Root 1 0 R>>\nstartxref\n" + std::to_string(out.size()) + "\n%%EOF\n";
}

// A stored (not compressed) archive of one file.
std::string archive(const std::string &name, const std::string &bytes) {
    uint32_t crc = 0xFFFFFFFF;
    for (const char c : bytes) {
        crc ^= static_cast<unsigned char>(c);
        for (int k = 0; k < 8; ++k) crc = crc >> 1 ^ (crc & 1 ? 0xEDB88320u : 0);
    }
    crc = ~crc;
    const auto word = [](uint32_t v, int size) {
        std::string out;
        for (int i = 0; i < size; ++i) out += static_cast<char>(v >> 8 * i & 255);
        return out;
    };
    const uint32_t size = static_cast<uint32_t>(bytes.size()), length = static_cast<uint32_t>(name.size());
    const std::string common = word(20, 2) + word(0, 2) + word(0, 2) + word(0, 4) + word(crc, 4) + word(size, 4) + word(size, 4) + word(length, 2) + word(0, 2);
    const std::string local = "PK\3\4" + common + name + bytes, central = "PK\1\2" + word(20, 2) + common + word(0, 2) + word(0, 2) + word(0, 2) + word(0, 4) + word(0, 4) + name;
    return local + central + "PK\5\6" + word(0, 4) + word(1, 2) + word(1, 2) + word(static_cast<uint32_t>(central.size()), 4) + word(static_cast<uint32_t>(local.size()), 4) + word(0, 2);
}

void pdf_and_bundle() {
    Desk b;
    const Document &d = b.document();
    CHECK(b.editor().open_file(b.file("Workshop curves.pdf", two_pages())));
    CHECK(b.shows("import-pdf-size", "Page 1 of 2") && !b.button("import-commit")->isEnabled() && b.label("import-notes").contains("text objects omitted"));
    CHECK(b.label("import-pdf-size").contains("50.8") && b.label("import-status").contains("No supported paths"));
    b.find<QSpinBox>("import-pdf-page")->setValue(2);
    CHECK(b.shows("import-pdf-size", "Page 2 of 2") && b.shows("import-summary", "2 objects"));
    b.look("files-3-pdf", "import-commit");
    b.press("import-commit");
    CHECK(d.objects().size() == 2 && d.project().at("operations").empty() && string_of(b.layer(), "name") == "PDF page 2");
    CHECK(b.editor().open_file(b.file("not.pdf", "hello")) && b.until([&] { return b.said().contains("PDF"); }));

    CHECK(b.editor().open_file(b.file("shop.lbzip", archive("lasers/shop.lbdev", R"({"DeviceList":[{"Width":410,"Height":400,"DisplayName":"Shop laser"}]})"))));
    CHECK(b.shows("import-status", "1 supported members"));
    b.press("import-read-member");
    CHECK(b.shows("import-summary", "1 setups"));
    b.press("import-commit");
    CHECK(b.label("import-setup-info").contains(QString::fromUtf8("410 \xC3\x97 400 mm")));
}

void board() {
    Desk b;
    const Document &d = b.document();
    b.tab("tab_projects");
    b.editor().show_section("Circuit board");
    const auto field = [&](const char *name) { return b.find<QLineEdit>(name); };
    b.press("pcb-review");
    CHECK(b.says("Choose a copper layer, a board outline or a drill file"));
    // Dropped files go to the field they belong in.
    for (const char *name : {"board_top.gbr", "board_outline.gbr", "board_drill.drl"}) CHECK(b.editor().open_file(fixture(name)));
    CHECK(field("pcb-copper")->text().endsWith("board_top.gbr") && field("pcb-outline")->text().endsWith("board_outline.gbr") && field("pcb-drill")->text().endsWith("board_drill.drl"));

    // A tool that cuts 0.3 mm wide cannot pass beside the track between two pads.
    b.choose("pcb-kind", "width");
    b.type("pcb-width", .3);
    b.press("pcb-review");
    CHECK(b.shows("pcb-status", "The cutter cannot reach 2 places, marked in red."));
    CHECK(b.label("pcb-warnings").contains("smallest gap is 0.295 mm") && b.label("pcb-summary").contains("9 flashes, 10 lines, 0 arcs, 1 regions"));
    CHECK(b.label("pcb-warnings").contains("does not state its number format") && b.label("pcb-format-read").contains("3.3 digits (from the default)"));
    CHECK(b.find<QSpinBox>("pcb-integer")->isVisible());  // the format opened by itself
    b.canvas()->fit_box({0, 0, 50, 40});
    QApplication::processEvents();
    b.look("files-4-board", "pcb-status");
    const QImage drawn = b.canvas()->grab().toImage();
    const auto red = [&](double x, double y) {
        for (int dx = -14; dx <= 14; ++dx)
            for (int dy = -14; dy <= 14; ++dy) {
                const QPointF at = b.canvas()->to_screen(x, y) + QPointF(dx, dy);
                if (drawn.rect().contains(at.toPoint()) && QColor(drawn.pixel(at.toPoint())).red() > 180 && QColor(drawn.pixel(at.toPoint())).green() < 80) return true;
            }
        return false;
    };
    CHECK(red(26, 25) && red(26.54, 25) && !red(10, 10));

    b.find<QSpinBox>("pcb-integer")->setValue(2);
    b.find<QSpinBox>("pcb-decimal")->setValue(4);
    CHECK(!b.button("pcb-commit")->isVisible());  // the review was of other settings
    b.press("pcb-review");
    CHECK(b.says("The holes do not fit the work area") && !b.button("pcb-commit")->isVisible());
    b.find<QSpinBox>("pcb-integer")->setValue(3);
    b.find<QSpinBox>("pcb-decimal")->setValue(3);
    // A 30 degree V-bit with a 0.1 mm tip, 0.1 mm deep, passes everywhere.
    b.choose("pcb-kind", "v");
    CHECK(std::fabs(b.find<QDoubleSpinBox>("pcb-width")->value() - .15359) < 1e-9 && b.find<QDoubleSpinBox>("pcb-width")->isReadOnly());
    b.type("pcb-passes", 2);
    b.press("pcb-review");
    CHECK(b.shows("pcb-status", "Review ready: 5 objects for 5 tools.") && b.label("pcb-format-read").contains("(from the request)"));
    b.press("pcb-commit");
    CHECK(b.label("pcb-status").contains("Added 5 objects in 5 stages") && d.objects().size() == 5 && d.project().at("operations").empty());
    CHECK(d.extra("pcbBoards").at(0).at("offset") == Json::parse("[-95,115]") && !bool_of(b.editor().status(), "connected"));

    // The isolation is one stage; its preview goes to the engraving depth.
    const auto stage = [&](const char *name) {
        QApplication::processEvents();
        for (QPushButton *button : b.window.findChildren<QPushButton *>())
            if (button->objectName().startsWith("stage_") && button->isVisible() && button->text().startsWith(QString::fromUtf8(name))) return button;
        ++failed;
        return b.button("preview");
    };
    stage("PCB top \xC2\xB7 isolation")->click();
    CHECK(b.said().contains("isolation is the job") && d.project().at("operations").size() == 1);
    b.editor().act([&] { b.document().set("plunge", 60); });
    b.press("preview");
    CHECK(b.says("Preview ready"));
    for (const Json &line : b.editor().preview().at("lines")) {
        const std::string text = line.get<std::string>();
        CHECK(text.compare(0, 4, "G1 Z") != 0 || text == "G1 Z-0.100 F60.0");
    }
    stage("PCB top \xC2\xB7 drill 0.8 mm")->click();
    b.press("preview");
    CHECK(b.until([&] { return b.said().contains("Preview ready"); }) && b.editor().preview().at("drill_holes").size() == 4);
    b.press("pcb-all-stages");
    CHECK(d.project().at("operations").size() == 5);
    b.press("preview");
    CHECK(b.says("Tool identity or geometry differs between operations"));  // five tools are no one job
    b.press("generateToolPlan");
    CHECK(b.says("Prepared 5 independent stage files and 4 manual tool changes"));
    b.look("files-5-stages", "pcb-forget");

    // The underside registers with the top.
    field("pcb-copper")->setText(fixture("board_bottom.gbr"));
    field("pcb-outline")->clear();
    field("pcb-drill")->clear();
    b.choose("pcb-side", "bottom");
    CHECK(b.find<QCheckBox>("pcb-register")->isChecked() && !b.find<QDoubleSpinBox>("pcb-corner-x")->isEnabled());
    b.press("pcb-review");
    CHECK(b.shows("pcb-summary", "Placed mirrored about X25, with offset X-95 Y115") && b.label("pcb-warnings").contains("The underside is mirrored about X25.000"));
    b.press("pcb-commit");
    CHECK(d.extra("pcbBoards").size() == 2 && string_of(b.layer(), "name") == "PCB underside \xC2\xB7 isolation" && d.extra("pcbBoards").at(1).at("mirror_x") == Json(25));
    b.press("pcb-forget");
    CHECK(d.extra("pcbBoards").is_null() && d.objects().size() == 6 && !b.button("pcb-forget")->isVisible());
}

void library() {
    Desk b;
    const Document &d = b.document();
    b.tab("tab_projects");
    auto *name = b.find<QLineEdit>("projectName"), *search = b.find<QLineEdit>("projectSearch");
    auto *list = b.find<QListWidget>("projectList");
    const auto rename = [&](const char *to) {
        name->setText(to);
        emit name->textEdited(to);
    };
    const auto saved = [&](const char *button, const char *as) {
        b.press(button);
        CHECK(b.shows("projectLibraryStatus", (std::string("Saved \xE2\x80\x9C") + as + "\xE2\x80\x9D").c_str()));
    };
    b.press("rectangle");
    b.press("preview");
    CHECK(b.says("Preview ready"));
    rename("Badge");
    CHECK(d.name() == "Badge" && b.editor().preview_current());  // a name is no part of the job
    for (int i = 0; i < 8; ++i) {
        b.editor().act([&] { b.document().set("feed", 100 + i); });
        saved("projectSaveLibrary", "Badge");
        b.find<QLabel>("projectLibraryStatus")->clear();
    }
    CHECK(!b.window.isWindowModified() && list->count() == 1);
    list->setCurrentRow(0);
    auto *revisions = b.find<QComboBox>("projectRevisions");
    CHECK(revisions->count() == 6);  // and what the box is for
    saved("projectDuplicate", "Badge copy");
    CHECK(list->count() == 2 && name->text() == "Badge copy" && string_of(d.metadata(), "id") != "");
    b.picture("files-6-library");

    // A quote written while the project is being saved is not in that save.
    b.press("projectSaveLibrary");
    b.editor().act([&] { b.document().keep_extra("business", Json::parse(R"({"quantity": 5})")); });
    CHECK(b.shows("projectLibraryStatus", "Saved \xE2\x80\x9C" "Badge copy") && b.window.isWindowModified());
    saved("projectSaveLibrary", "Badge copy");
    CHECK(b.until([&] { return !b.window.isWindowModified(); }));

    // Found by name, opened, and an earlier save opened.
    b.press("projectNew");
    CHECK(d.objects().empty() && name->text().isEmpty());
    search->setText("nothing");
    CHECK(list->count() == 1 && !b.button("projectOpen")->isEnabled());
    search->setText("COPY");
    CHECK(list->count() == 1 && list->item(0)->text().startsWith("Badge copy"));
    search->clear();
    for (int i = 0; i < list->count(); ++i)
        if (!list->item(i)->text().startsWith("Badge copy")) list->setCurrentRow(i);
    b.press("projectOpen");
    CHECK(b.says("Opened \xE2\x80\x9C" "Badge") && d.number("feed") == 107 && !b.window.isWindowModified() && b.editor().file().isEmpty());
    emit revisions->activated(3);
    CHECK(b.until([&] { return b.said().contains("as saved"); }) && d.number("feed") == 104);
    // Unsaved changes are asked about.
    b.editor().act([&] { b.document().set("feed", 55); });
    answer_next(QMessageBox::Cancel);
    b.press("projectOpen");
    b.until([] { return false; }, 200);
    CHECK(d.number("feed") == 55);
    answer_next(QMessageBox::Discard);
    b.press("projectOpen");
    CHECK(b.until([&] { return d.number("feed") == 107; }));

    // A project file that is open is not taken as saved by a save in the library.
    const QString file = b.files.filePath("part.cncstudio.json");
    CHECK(b.window.save_to(file));
    b.editor().act([&] { b.document().set("feed", 60); });
    saved("projectSaveLibrary", "Badge");
    CHECK(b.window.isWindowModified() && b.editor().file() == file);
    CHECK(b.window.save_to(file));

    b.press("projectDelete");  // the bench says Yes
    CHECK(b.shows("projectLibraryStatus", "Deleted") && list->count() == 1);

    // The list is made again from the saves when it is lost.
    QFile::remove(b.folder.filePath("library.json"));
    Workstation other(false);
    MainWindow again(other, b.folder.path());
    auto *rows = again.findChild<QListWidget *>("projectList");
    CHECK(b.until([&] { return rows->count() == 1 && rows->item(0)->text().startsWith("Badge copy"); }));
}

void recovery() {
    QTemporaryDir folder, copy;
    const auto said = [](MainWindow &window) { return window.statusBar()->currentMessage(); };
    const auto wait = [](const std::function<bool()> &done, int most = 15000) {
        QElapsedTimer timer;
        timer.start();
        while (!done() && timer.elapsed() < most) QApplication::processEvents(QEventLoop::AllEvents, 5), QThread::msleep(1);
        return done();
    };
    const auto keep = [&] {  // the folder as a crash leaves it
        for (const QString &name : QDir(folder.path()).entryList(QDir::Files)) {
            QFile::remove(copy.filePath(name));
            QFile::copy(folder.filePath(name), copy.filePath(name));
        }
    };
    Workstation workstation(false);
    {
        MainWindow window(workstation, folder.path());
        window.show();
        wait([&] { return window.findChild<QLabel *>("projectLibraryStatus")->text().contains("ready"); });
        window.findChild<QPushButton *>("rectangle")->click();
        QElapsedTimer timer;
        timer.start();
        CHECK(!QFile::exists(folder.filePath("recovery-draft.json")));
        CHECK(wait([&] { return window.findChild<QLabel *>("projectLibraryStatus")->text().contains("Recovery draft saved"); }) && timer.elapsed() > 1000);
        keep();
        window.document().mark_saved();
        window.close();
    }
    {   // After an end as it should be, the draft can be had but is not announced.
        MainWindow window(workstation, folder.path());
        CHECK(wait([&] { return window.findChild<QLabel *>("projectLibraryStatus")->text().contains("A recovery draft is available from"); }));
        CHECK(!said(window).contains("recovery draft") && window.document().objects().empty());
    }
    {   // After a crash it is announced, and nothing is replaced by itself.
        MainWindow window(workstation, copy.path());
        window.show();
        CHECK(wait([&] { return said(window).contains("closed before the last changes were saved"); }) && window.document().objects().empty());
        window.findChild<QPushButton *>("projectRecover")->click();
        CHECK(window.document().objects().size() == 1 && said(window).contains("Recovered the draft from") && window.isWindowModified());
        window.document().mark_saved();
    }
    keep();
    // A crash and then new work: the old draft is not written over, it goes to the library.
    QFile::remove(copy.filePath("recovery-state.json"));
    {
        MainWindow window(workstation, copy.path());
        window.show();
        CHECK(wait([&] { return said(window).contains("closed before"); }));
        window.findChild<QPushButton *>("ellipse")->click();
        auto *list = window.findChild<QListWidget *>("projectList");
        CHECK(wait([&] { return list->count() == 1 && list->item(0)->text().startsWith("Untitled project (recovered)"); }));
        window.document().mark_saved();
    }
    {   // A log-out or a signal ends the program with the window as it is: what was in it was left by nobody.
        QTemporaryDir other;
        for (const bool closed : {false, true}) {
            {
                MainWindow window(workstation, other.path());
                window.show();
                window.findChild<QPushButton *>("ellipse")->click();
                CHECK(wait([&] { return window.findChild<QLabel *>("projectLibraryStatus")->text().contains("Recovery draft saved"); }));
                if (closed) answer_next(QMessageBox::Discard), window.close();
            }
            MainWindow window(workstation, other.path());
            window.show();
            CHECK(wait([&] { return window.findChild<QLabel *>("projectLibraryStatus")->text().contains("A recovery draft is available from"); }));
            CHECK(said(window).contains("closed before the last changes were saved") == !closed);
        }
    }
    // Nor when the first draft of the new work could not be written.
    keep();
    QFile::remove(copy.filePath("recovery-state.json"));
    {
        MainWindow window(workstation, copy.path());
        window.show();
        CHECK(wait([&] { return window.findChild<QLabel *>("projectLibraryStatus")->text().contains("A recovery draft is available from"); }));
        auto *list = window.findChild<QListWidget *>("projectList");
        const int before = list->count();
        window.findChild<QPushButton *>("ellipse")->click();
        window.editor().act([&] { window.document().set_extra("notes", Json(std::string(4100000, 'x'))); });
        CHECK(wait([&] { return window.findChild<QLabel *>("projectLibraryStatus")->text().contains("4 MB"); }));
        window.editor().act([&] { window.document().set_extra("notes", Json()); });
        CHECK(wait([&] { return list->count() == before + 1; }));
        window.document().mark_saved();
    }
    // A damaged draft is said to be missing, and kept beside.
    write_file(copy.filePath("recovery-draft.json"), "{\"docu");
    MainWindow window(workstation, copy.path());
    window.show();
    wait([&] { return window.findChild<QLabel *>("projectLibraryStatus")->text().contains("available"); });
    window.findChild<QPushButton *>("projectRecover")->click();
    CHECK(said(window).contains("No recovery draft") && QFile::exists(copy.filePath("recovery-draft.json.damaged")));
}

void opening_and_uploading() {
    Desk b;
    // A project that opens but does not machine as it is.
    const QString file = b.file("pocket.cncstudio.json", R"({"format":"pi-cnc-studio/1","settings":{"operation":"pocket","mode":"router"},"objects":[{"name":"open","paths":[[[0,0],[9,9]]]}]})");
    CHECK(b.editor().open_file(file) && b.says("Its machining settings need attention before a preview"));
    CHECK(b.document().objects().size() == 1);

    // An upload is refused before anything is sent when it could not be right.
    b.tab("tab_projects");
    b.editor().show_section("Upload to a receiver");
    if (!b.button("sendLocal")->isEnabled()) return;  // built without the relay
    const auto field = [&](const char *name, const char *value) { b.find<QLineEdit>(name)->setText(value); };
    field("receiverURL", "http://shop.local:8443");
    b.press("sendLocal");
    CHECK(b.said() == "Enter an HTTPS receiver origin");
    field("receiverURL", "https://name:word@shop.local/");
    b.press("sendLocal");
    CHECK(b.said() == "Enter an HTTPS receiver origin");
    field("receiverURL", "https://127.0.0.1:9");
    b.press("sendLocal");
    CHECK(b.said() == "Enter the receiver-generated upload token");
    field("receiverToken", "0123456789abcdef0123456789abcdef");
    b.choose("transferType", "gcode");
    b.press("sendLocal");
    CHECK(b.said() == "Generate a current preview first");
    b.choose("transferType", "svg");
    b.press("sendLocal");
    CHECK(b.until([&] { return b.button("sendLocal")->isEnabled(); }, 30000) && !b.said().contains("stored the file") && !b.said().startsWith("Uploading"));
    std::printf("upload to nobody: %s\n", b.said().toUtf8().constData());
    b.look("files-7-upload", "sendLocal");
}

// No room for the file: the save says so in the system's words, the old file stays, and the project is still to be saved.
// A small file is written in one go and a large one in parts: neither may end cut short in the old one's place.
void no_room() {
#ifndef _WIN32
    Desk b;
    const QString file = b.files.filePath("part.cncstudio.json"), code = b.files.filePath("part.nc");
    struct rlimit before;
    getrlimit(RLIMIT_FSIZE, &before);
    const auto handler = std::signal(SIGXFSZ, SIG_IGN);
    const auto room = [&](rlim_t bytes) {
        struct rlimit now = before;
        now.rlim_cur = bytes;
        setrlimit(RLIMIT_FSIZE, &now);
    };
    b.press("rectangle");
    b.press("preview");
    CHECK(b.says("Preview ready") && b.window.save_to(file) && b.window.export_to(code));
    const std::string project = read_file(file), program = read_file(code);
    for (const char *shape : {"rectangle", "ellipse"}) {
        b.press(shape);
        b.press("preview");
        CHECK(b.says("Preview ready"));
        for (const rlim_t bytes : {rlim_t(0), rlim_t(200)}) {
            room(bytes);
            CHECK(!b.window.save_to(file) && b.said().startsWith("The file could not be saved: ") && !b.said().contains("Unknown error"));
            CHECK(!b.window.export_to(code));
            room(before.rlim_cur);
            CHECK(read_file(file) == project && read_file(code) == program && b.window.isWindowModified());
        }
    }
    room(200);
    bool refused = false;
    try {
        machining::to_pdf(b.files.filePath("design.pdf"), "design", [&](QPagedPaintDevice &device) { machining::print_design(b.document(), "part", false, device); });
    } catch (const std::exception &) {
        refused = true;
    }
    CHECK(refused && !QFile::exists(b.files.filePath("design.pdf")));
    b.press("projectSaveLibrary");
    CHECK(b.shows("projectLibraryStatus", "Storage on this computer is unavailable") && !b.find<QLabel>("projectLibraryStatus")->text().contains("Unknown error"));
    room(before.rlim_cur);
    std::signal(SIGXFSZ, handler);
    CHECK(b.window.save_to(file) && !b.window.isWindowModified());
#endif
}

}  // namespace

void test_files() {
    svg();
    lightburn_and_programs();
    pdf_and_bundle();
    board();
    library();
    recovery();
    opening_and_uploading();
    no_room();
}
