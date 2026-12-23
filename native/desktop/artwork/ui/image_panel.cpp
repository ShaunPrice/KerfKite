#include "image_panel.hpp"

#include <QBoxLayout>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QTimer>
#include <cmath>

#include "../../form.hpp"
#include "../core/trace.hpp"
#include "kerfkite/errors.hpp"

namespace kerfkite {
namespace desktop {
namespace artwork {

namespace {

const char *const kPictures = "Images (*.png *.jpg *.jpeg *.webp *.bmp)";
const char *const kEdges[] = {"Left", "Top", "Right", "Bottom"};

std::string lowered(std::string word) {
    word[0] = static_cast<char>(word[0] - 'A' + 'a');
    return word;
}

QLabel *heading(const QString &words) {
    auto *made = new QLabel(words);
    made->setStyleSheet("font-weight:bold;margin-top:6px");
    return made;
}

}  // namespace

// ---- laser images --------------------------------------------------------------------------------------------

RasterPanel::RasterPanel(Editor &editor) : editor_(editor), soon_(new QTimer(this)) {
    setObjectName("rasterPanel");
    auto *column = new QVBoxLayout(this);
    column->setContentsMargins(4, 0, 4, 4);
    column->addWidget(push("rasterFile", "Choose an image…", this, [this] {
        const QString file = ask_open(editor_, "Choose an image", kPictures);
        if (file.isEmpty()) return;
        try {
            load(file);
        } catch (const std::exception &e) {
            editor_.say(e.what(), true);
        }
    }));
    column->addWidget(file_ = hint("No image chosen."));
    file_->setObjectName("rasterFileName");
    auto *fields = new Fields;
    column->addWidget(fields);
    fields->add("Processing", style_ = choice_field("rasterStyle", {{"gray", "Grayscale power"}, {"threshold", "Threshold"}, {"dither", "Floyd–Steinberg dither"}, {"sliced", "3D engraving · depth slices"}}));
    number(*fields, "Interval", "Pixel interval", .5, .05, 10, 3, .05, "mm");
    number(*fields, "Overscan", "Overscan", 3, 0, 50, 2, 1, "mm");
    column->addWidget(invert_ = new QCheckBox("Invert"));
    invert_->setObjectName("rasterInvert");
    auto *slicing = new QWidget;
    auto *sliced = new QVBoxLayout(slicing);
    sliced->setContentsMargins(0, 0, 0, 0);
    sliced->addWidget(fields = new Fields);
    number(*fields, "Slices", "Depth slices", 6, 2, 64, 0, 1);
    sliced->addWidget(hint("White receives zero exposures. Black receives one exposure per slice at the selected layer power. Use a coupon to measure the depth each exposure removes."));
    sliced->addWidget(push("rasterDome", "Try stepped relief sample", this, [this] { sample_dome(); }));
    column->addWidget(slices_ = slicing);
    column->addWidget(heading("Image adjustments"));
    column->addWidget(fields = new Fields);
    number(*fields, "Brightness", "Brightness", 0, -100, 100, 1, 5, "%");
    number(*fields, "Contrast", "Contrast", 0, -100, 100, 1, 5, "%");
    number(*fields, "Gamma", "Gamma", 1, .1, 5, 2, .1);
    number(*fields, "Threshold", "Threshold", 50, 0, 100, 1, 5, "%");
    column->addWidget(heading("Crop and mask"));
    column->addWidget(hint("Crop from each source edge. The remaining area fills the destination rectangle."));
    column->addWidget(fields = new Fields);
    for (const char *edge : kEdges) number(*fields, (std::string("Crop") + edge).c_str(), QString(edge) + " crop", 0, 0, 99.99, 2, 1, "%");
    fields->add("Mask", mask_ = choice_field("rasterMask", {{"none", "Image alpha"}, {"ellipse", "Ellipse"}, {"selection", "Selected artwork · closed contours"}}));
    column->addWidget(heading("Placement"));
    column->addWidget(fields = new Fields);
    number(*fields, "X", "X", 10, 0, 2000, 2, 1, "mm");
    number(*fields, "Y", "Y", 10, 0, 2000, 2, 1, "mm");
    number(*fields, "W", "Width", 40, .01, 2000, 2, 1, "mm");
    number(*fields, "H", "Height", 30, .01, 2000, 2, 1, "mm");
    column->addWidget(push("rasterSample", "Try tonal wedge", this, [this] { sample_wedge(); }));
    column->addWidget(push("rasterRestore", "Recall selected raster settings", this, [this] { recall(); }));
    column->addWidget(proof_ = new Proof("rasterTonePreview", "Predicted image power. Black is maximum power.", 145));
    column->addWidget(status_ = hint(QString()));
    status_->setObjectName("rasterToneStatus");
    column->addWidget(push("addRaster", "Create raster paths", this, [this] { add(); }));
    // While a value is still being changed the picture waits for it.
    soon_->setSingleShot(true);
    soon_->setInterval(60);
    connect(soon_, &QTimer::timeout, this, [this] { refresh(); });
    const auto later = [this] { soon_->start(); };
    for (const auto &each : numbers_) connect(each.second, &QDoubleSpinBox::valueChanged, this, later);
    for (QComboBox *box : {style_, mask_}) connect(box, &QComboBox::currentIndexChanged, this, later);
    connect(invert_, &QCheckBox::toggled, this, later);
    connect(style_, &QComboBox::currentIndexChanged, this, [this] { slices_->setVisible(style_->currentData() == "sliced"); });
    connect(&editor, &Editor::selection_changed, this, [this, later] {
        if (mask_->currentData() == "selection") later();
    });
    slices_->hide();
    refresh();
}

QDoubleSpinBox *RasterPanel::number(Fields &fields, const char *name, const QString &label, double value, double low, double high, int decimals, double step, const char *unit) {
    QDoubleSpinBox *box = numbers_[name] = number_field((std::string("raster") + name).c_str(), low, high, value, decimals, step, unit);
    fields.add(label, box);
    return box;
}

Json RasterPanel::options() const {
    Json out = Json::object();
    const std::pair<const char *, const char *> members[] = {{"x", "X"}, {"y", "Y"}, {"width", "W"}, {"height", "H"}, {"interval", "Interval"}, {"overscan", "Overscan"},
                                                             {"brightness", "Brightness"}, {"contrast", "Contrast"}, {"gamma", "Gamma"}, {"slices", "Slices"}, {"threshold", "Threshold"}};
    for (const auto &[member, field] : members) out[member] = numbers_.at(field)->value();
    out["style"] = text(style_->currentData().toString());
    out["mask"] = text(mask_->currentData().toString());
    out["invert"] = invert_->isChecked();
    out["crop"] = Json::object();
    for (const char *edge : kEdges) out["crop"][lowered(edge)] = numbers_.at(std::string("Crop") + edge)->value();
    return out;
}

// The powers of the image as the fields are now; the options are those it was made with.
PowerMap RasterPanel::prepared(Json &given) {
    if (!image_.width) throw ValueError("Choose an image or try the tonal wedge.");
    given = options();
    const auto [columns, rows] = scan_size(given);
    if (given.at("mask") == Json("selection")) given["contours"] = editor_.selected() < 0 ? Json() : editor_.document().objects().at(static_cast<size_t>(editor_.selected())).at("paths");
    const auto part = source_part(image_.width, image_.height, given.at("crop"));
    if (sampled_.width != columns || sampled_.height != rows || sampled_part_ != part) {
        sampled_ = resampled(image_, part, columns, rows);
        sampled_part_ = part;
    }
    return power_map(sampled_.rgba, given);
}

void RasterPanel::refresh() {
    try {
        Json given;
        const PowerMap map = prepared(given);
        const bool sliced = given.at("style") == Json("sliced");
        const double slices = given.at("slices").get<double>();
        QImage tones(map.columns, map.rows, QImage::Format_Grayscale8);
        for (int y = 0; y < map.rows; ++y)
            for (int x = 0; x < map.columns; ++x) {
                double power = map.values[static_cast<size_t>(y) * static_cast<size_t>(map.columns) + static_cast<size_t>(x)];
                if (sliced) power = std::floor(power * slices + .5) / slices;
                tones.scanLine(y)[x] = static_cast<uchar>(std::max(0.0, std::min(255.0, std::floor((1 - power) * 255 + .5))));
            }
        proof_->show_image(tones);
        status_->setText(name_ + " · " + QString::number(map.columns) + " × " + QString::number(map.rows) + " samples. " +
                         (sliced ? "Black receives " + QString::number(slices) + " exposures." : "Black is maximum power."));
    } catch (const std::exception &e) {
        proof_->clear();
        status_->setText(e.what());
    }
}

void RasterPanel::load(const QString &file) { show_image(read_image(file), QFileInfo(file).fileName()); }

void RasterPanel::show_image(const QImage &image, const QString &name) {
    image_ = pixels_of(image);
    sampled_ = Pixels();
    name_ = name;
    file_->setText(name + " · " + QString::number(image.width()) + " × " + QString::number(image.height()) + " pixels");
    refresh();
}

void RasterPanel::sample_wedge() {
    QImage wedge(160, 80, QImage::Format_RGBA8888);
    for (int y = 0; y < 80; ++y)
        for (int x = 0; x < 160; ++x) {
            const int tone = static_cast<int>((x + .5) / 160 * 255 + .5);
            wedge.setPixelColor(x, y, x >= 68 && x < 92 && y >= 28 && y < 52 ? QColor(0, 0, 0, 0) : QColor(tone, tone, tone));
        }
    show_image(wedge, "Tonal wedge");
}

void RasterPanel::sample_dome() {
    QImage dome(96, 96, QImage::Format_RGBA8888);
    for (int y = 0; y < 96; ++y)
        for (int x = 0; x < 96; ++x) {
            const int tone = static_cast<int>(255 * std::min(1.0, std::hypot((x - 47.5) / 46, (y - 47.5) / 46)) + .5);
            dome.setPixelColor(x, y, QColor(tone, tone, tone));
        }
    show_image(dome, "Radial depth map");
}

void RasterPanel::add() {
    bool sliced = false;
    double slices = 0;
    const bool done = editor_.act([&] {
        const Document &document = editor_.document();
        Json given;
        const PowerMap map = prepared(given);
        sliced = given.at("style") == Json("sliced");
        slices = given.at("slices").get<double>();
        const Scan scan = sliced ? sliced_lines(map, given) : scan_lines(map, given);
        Json object = Json::object();
        object["name"] = text((sliced ? "Depth engraving · " : "Raster · ") + name_);
        object["paths"] = to_json(scan.paths);
        object["powers"] = Json(scan.powers);
        check_room(editor_, {object}, "Result exceeds the project path or vertex limit.");
        const auto of = [&](const char *name) { return given.at(name).get<double>(); };
        if (of("x") - of("overscan") < 0 || of("y") < 0 || of("x") + of("width") + of("overscan") > document.number("width") || of("y") + of("height") > document.number("height"))
            throw ValueError("Raster and overscan must fit within the work area.");
        if (document.objects().size() >= 100) throw ValueError("Studio supports up to 100 ordered operations per job.");
        given.erase("contours");
        object["rasterRecipe"] = given;
        Json settings = Json::parse(R"({"mode":"laser","operation":"line","laser_pattern":"continuous","lead_shape":"straight","lead_in":0,"lead_out":0,"ramp_in":0,
            "ramp_out":0,"start_power":100,"end_power":100})");
        settings["feed"] = document.setting("feed");
        settings["power"] = document.setting("power");
        settings["passes"] = sliced ? Json(1) : document.setting("passes");
        object["operationSettings"] = std::move(settings);
        add_objects(editor_, {std::move(object)}, true);
    });
    if (done)
        editor_.say(sliced ? "Depth engraving added · " + QString::number(slices) + " exposure levels. Generate a preview to inspect the passes."
                           : "Raster added with saved laser settings. Preview the scanlines before export.");
}

void RasterPanel::recall() {
    const int index = editor_.selected();
    const Json object = index < 0 ? Json::object() : editor_.document().objects().at(static_cast<size_t>(index));
    if (!object.contains("rasterRecipe") || !object.at("rasterRecipe").is_object()) return editor_.say("Select a raster created with the image workshop.", true);
    const Json &recipe = object.at("rasterRecipe");
    const std::pair<const char *, const char *> members[] = {{"x", "X"}, {"y", "Y"}, {"width", "W"}, {"height", "H"}, {"interval", "Interval"}, {"overscan", "Overscan"},
                                                             {"brightness", "Brightness"}, {"contrast", "Contrast"}, {"gamma", "Gamma"}, {"threshold", "Threshold"}};
    for (const auto &[member, field] : members) numbers_[field]->setValue(number_of(recipe, member, numbers_[field]->value()));
    numbers_["Slices"]->setValue(number_of(recipe, "slices", 6));
    style_->setCurrentIndex(std::max(0, style_->findData(text(string_of(recipe, "style")))));
    mask_->setCurrentIndex(std::max(0, mask_->findData(text(string_of(recipe, "mask")))));
    invert_->setChecked(bool_of(recipe, "invert"));
    const Json crop = recipe.contains("crop") ? recipe.at("crop") : Json::object();
    for (const char *edge : kEdges) numbers_[std::string("Crop") + edge]->setValue(number_of(crop, lowered(edge).c_str()));
    refresh();
    editor_.say("Processing settings restored. Choose the source image and select any artwork mask to create a new raster.");
}

// ---- the material test ---------------------------------------------------------------------------------------

MaterialPanel::MaterialPanel(Editor &editor) : editor_(editor) {
    setObjectName("materialPanel");
    auto *column = new QVBoxLayout(this);
    column->setContentsMargins(4, 0, 4, 4);
    column->addWidget(hint("Power increases to the right; speed increases upwards. Cells use the controller S scale given below."));
    auto *fields = new Fields;
    column->addWidget(fields);
    const struct {
        const char *name, *label;
        double value, low, high;
        int decimals;
        const char *unit;
    } all[] = {{"GridX", "Grid X", 10, 0, 2000, 2, "mm"}, {"GridY", "Grid Y", 10, 0, 2000, 2, "mm"}, {"FeedMin", "Lowest feed", 600, 1, 10000, 1, "mm/min"},
               {"FeedMax", "Highest feed", 1200, 1, 10000, 1, "mm/min"}, {"PowerMin", "Lowest power", 10, .01, 100, 2, "%"}, {"PowerMax", "Highest power", 30, .01, 100, 2, "%"},
               {"GridRows", "Feed steps", 3, 2, 10, 0, ""}, {"GridCols", "Power steps", 3, 2, 10, 0, ""}, {"CellSize", "Cell size", 6, 1, 100, 2, "mm"},
               {"Gap", "Gap", 2, .1, 100, 2, "mm"}, {"MaxS", "Full-scale S", 1000, 1, 100000, 0, ""}, {"Hatch", "Hatch interval", .5, .05, 10, 3, "mm"}};
    for (const auto &each : all)
        fields->add(each.label, numbers_[each.name] = number_field((std::string("material") + each.name).c_str(), each.low, each.high, each.value, each.decimals, 1, each.unit));
    fields->add("Cell pattern", pattern_ = choice_field("materialPattern", {{"outline", "Square outline"}, {"hatch", "Hatched patch"}}));
    column->addWidget(push("materialGridAdd", "Insert test grid", this, [this] { insert(); }));
}

void MaterialPanel::insert() {
    size_t count = 0;
    const bool done = editor_.act([&] {
        Json options = Json::object();
        const std::pair<const char *, const char *> members[] = {{"x", "GridX"}, {"y", "GridY"}, {"rows", "GridRows"}, {"cols", "GridCols"}, {"size", "CellSize"}, {"gap", "Gap"},
                                                                 {"feedMin", "FeedMin"}, {"feedMax", "FeedMax"}, {"powerMin", "PowerMin"}, {"powerMax", "PowerMax"}, {"maxS", "MaxS"}, {"interval", "Hatch"}};
        for (const auto &[member, field] : members) options[member] = numbers_[field]->value();
        options["pattern"] = text(pattern_->currentData().toString());
        options["bedWidth"] = editor_.document().number("width");
        options["bedHeight"] = editor_.document().number("height");
        const Json cells = material_grid(options);
        count = cells.size();
        if (editor_.document().objects().size() + count > 100) throw ValueError("This grid would exceed the 100-operation job limit.");
        add_objects(editor_, std::vector<Json>(cells.begin(), cells.end()), true);
    });
    if (done) editor_.say(QString::number(count) + " material test cells added. Each object lists its feed and power. Preview before exporting.");
}

// ---- tracing -------------------------------------------------------------------------------------------------

TracePanel::TracePanel(Editor &editor) : editor_(editor) {
    setObjectName("cameraTracePanel");
    auto *column = new QVBoxLayout(this);
    column->setContentsMargins(4, 0, 4, 4);
    column->addWidget(hint("Choose shape outlines or stroke centrelines. Centrelines use pixel skeletonization, split at junctions, and keep open strokes open. "
                           "Use Camera bed registration to place a trace from measured landmarks."));
    column->addWidget(push("traceImage", "Choose an image…", this, [this] {
        const QString file = ask_open(editor_, "Choose an image", kPictures);
        if (file.isEmpty()) return;
        try {
            load(file);
        } catch (const std::exception &e) {
            status_->setText(e.what());
        }
    }));
    camera_box_ = new QWidget;
    auto *camera = new QVBoxLayout(camera_box_);
    camera->setContentsMargins(0, 0, 0, 0);
    auto *choosing = new QHBoxLayout;
    camera->addLayout(choosing);
    choosing->addWidget(camera_choice_ = choice_field("traceCameraChoice", {{"", "The usual camera"}}), 1);
    camera_choice_->setAccessibleName("Camera");
    choosing->addWidget(push("traceCameraFind", "Find cameras", this, [this] {
        list_cameras();
        if (!camera_on_) status_->setText(camera_choice_->count() > 1 ? "Choose a camera and open it." : "No camera was found.");
    }));
    auto *buttons = new QGridLayout;
    camera->addLayout(buttons);
    buttons->addWidget(camera_open_ = push("traceCamera", "Open camera", this, [this] { open_camera(); }), 0, 0);
    buttons->addWidget(camera_capture_ = push("traceCapture", "Capture frame", this, [this] { capture(); }), 0, 1);
    buttons->addWidget(camera_stop_ = push("traceStop", "Stop camera", this, [this] { stop_camera("Camera stopped."); }), 1, 0, 1, 2);
    camera->addWidget(video_ = new Proof("traceVideo", "Live picture of the camera", 220));
    camera->addWidget(hint("The live picture stays in this window: it is not stored or sent. Capture frame freezes one picture and releases the camera."));
    column->addWidget(camera_box_);
    column->addWidget(camera_hint_ = hint("This build of KerfKite does not open cameras itself. Take the picture with the computer's or phone's own camera program and choose its file above, or get a "
                                          "network camera's picture under Camera bed registration."));
    camera_hint_->setObjectName("traceCameraHint");
    video_->hide();
    camera_capture_->setEnabled(false);
    camera_stop_->setEnabled(false);
    connect(camera_choice_, &QComboBox::currentIndexChanged, this, [this] {
        if (camera_on_) stop_camera("Another camera is chosen. Open it to see its picture.");
    });
    use_camera(system_camera(this));
    auto *fields = new QFormLayout;
    fields->setRowWrapPolicy(QFormLayout::WrapLongRows);
    column->addLayout(fields);
    const auto field = [&](const QString &label, QWidget *widget) {
        widget->setAccessibleName(label);
        fields->addRow(label, widget);
    };
    field("Trace mode", mode_ = choice_field("traceMode", {{"outline", "Closed shape outlines"}, {"centerline", "Stroke centrelines"}}));
    field("Threshold, 0–255", threshold_ = number_field("traceThreshold", 0, 255, 128, 0, 5));
    least_ = number_field("traceArea", 0, 1000, 4, 1, 1);
    fields->addRow(least_label_ = new QLabel("Minimum feature · pixels²"), least_);
    least_->setAccessibleName(least_label_->text());
    field("Image width", width_ = number_field("traceWidth", .1, 2000, 100, 2, 1, "mm"));
    field("Image height", height_ = number_field("traceHeight", .1, 2000, 75, 2, 1, "mm"));
    column->addWidget(light_ = new QCheckBox("Trace light shapes instead"));
    light_->setObjectName("traceInvert");
    column->addWidget(hint("Dimensions map the entire image rectangle to millimetres. Set both explicitly; changing their ratio stretches the trace. Filtering removes small holes in outline mode or "
                           "short branches in centreline mode. Input is reduced to at most 384 pixels per side; collinear vertices are simplified without smoothing. Inspect pixel-scale branches and "
                           "endpoints before machining."));
    column->addWidget(push("tracePreview", "Preview trace", this, [this] { preview(); }));
    column->addWidget(add_ = push("traceAdd", "Add preview to project", this, [this] { add(); }));
    column->addWidget(proof_ = new Proof("traceCanvas", "Traced vector contour preview", 220));
    column->addWidget(status_ = hint("Choose an image or capture a camera frame."));
    status_->setObjectName("traceMessage");
    for (QDoubleSpinBox *box : {threshold_, least_, width_, height_}) connect(box, &QDoubleSpinBox::valueChanged, this, [this] { stale(); });
    connect(light_, &QCheckBox::toggled, this, [this] { stale(); });
    connect(mode_, &QComboBox::currentIndexChanged, this, [this] {
        least_label_->setText(mode_->currentData() == "centerline" ? "Minimum stroke length · pixels" : "Minimum feature · pixels²");
        least_->setAccessibleName(least_label_->text());
        stale();
    });
    add_->setEnabled(false);
}

// What was traced belongs to the settings it was traced with.
void TracePanel::stale() {
    traced_.clear();
    add_->setEnabled(false);
    emit trace_changed();
}

void TracePanel::load(const QString &file) { show_image(read_image(file), QFileInfo(file).fileName()); }

void TracePanel::show_image(const QImage &image, const QString &name) {
    stop_camera();
    if (image.width() < 1 || image.height() < 1) throw ValueError("The image could not be read.");
    const double scale = std::min(1.0, static_cast<double>(kTraceSide) / std::max(image.width(), image.height()));
    const int width = std::max(1, static_cast<int>(image.width() * scale + .5)), height = std::max(1, static_cast<int>(image.height() * scale + .5));
    source_ = on_white(resampled(pixels_of(image), {0, 0, static_cast<double>(image.width()), static_cast<double>(image.height())}, width, height));
    name_ = name;
    stale();
    emit source_changed();
    proof_->show_image(image_of(source_));
    status_->setText(QString("Loaded %1 × %2 pixels. Set physical dimensions, then preview.").arg(width).arg(height));
}

// ---- the camera

void TracePanel::use_camera(CameraFeed *camera) {
    stop_camera();
    delete camera_;
    camera_ = camera;
    camera_box_->setVisible(camera_);
    camera_hint_->setVisible(!camera_);
    if (!camera_) return;
    camera_->setParent(this);
    connect(camera_, &CameraFeed::frame, this, [this](const QImage &picture) {
        if (!camera_on_) return;
        if (frame_.isNull()) {
            video_->show();
            camera_capture_->setEnabled(true);
            status_->setText("Camera open. Capture freezes one image and releases the camera.");
        }
        frame_ = picture;
        video_->show_image(picture);
    });
    connect(camera_, &CameraFeed::failed, this, [this](const QString &why) {
        if (!camera_on_) return;
        stop_camera("Camera unavailable or permission denied. " + why);
        editor_.say(status_->text(), true);
    });
}

void TracePanel::list_cameras() {
    if (editor_.workstation().alone()) return;
    const QVariant chosen = camera_choice_->currentData();
    const QSignalBlocker quiet(camera_choice_);
    while (camera_choice_->count() > 1) camera_choice_->removeItem(1);
    for (const CameraFeed::Name &each : camera_->cameras()) camera_choice_->addItem(each.name, QString::fromLatin1(each.id.toHex()));
    camera_choice_->setCurrentIndex(std::max(0, camera_choice_->findData(chosen)));
}

void TracePanel::open_camera() {
    if (!camera_) return;
    stop_camera();
    if (editor_.workstation().alone()) return status_->setText("No camera is opened in an assistant's window.");
    list_cameras();
    camera_on_ = true;
    camera_open_->setEnabled(false);
    camera_stop_->setEnabled(true);
    status_->setText("Waiting for the camera…");
    camera_->open(QByteArray::fromHex(camera_choice_->currentData().toString().toLatin1()));
}

void TracePanel::capture() {
    const QImage picture = frame_;
    stop_camera();
    try {
        if (picture.isNull()) throw ValueError("Wait for a camera frame");
        show_image(picture, "Camera capture");
    } catch (const std::exception &e) {
        status_->setText(e.what());
    }
}

void TracePanel::stop_camera(const QString &said) {
    if (camera_on_) camera_->close();
    camera_on_ = false;
    frame_ = QImage();
    video_->clear();
    video_->hide();
    camera_open_->setEnabled(true);
    camera_capture_->setEnabled(false);
    camera_stop_->setEnabled(false);
    if (!said.isEmpty()) status_->setText(said);
}

// Folded away, behind another tab, minimised or closed: nobody sees the picture any more.
void TracePanel::hideEvent(QHideEvent *event) {
    if (camera_on_) stop_camera("Camera stopped.");
    QWidget::hideEvent(event);
}

void TracePanel::preview() {
    stale();
    try {
        if (!source_.width) throw ValueError("Choose an image or capture a frame first");
        const Mask mask = threshold_mask(source_.rgba, source_.width, source_.height, threshold_->value(), light_->isChecked());
        centre_ = mode_->currentData() == "centerline";
        Outlines found = centre_ ? centrelines(mask, source_.width, source_.height, least_->value()) : contours(mask, source_.width, source_.height, least_->value());
        if (found.empty()) throw ValueError("No paths found. Adjust threshold, inversion or minimum feature setting.");
        size_ = {width_->value(), height_->value()};
        traced_ = std::move(found);
        size_t points = 0;
        for (const Outline &path : traced_) points += path.size();
        QImage faint = image_of(source_).convertToFormat(QImage::Format_RGB888);
        for (int y = 0; y < faint.height(); ++y)
            for (int x = 0; x < faint.width() * 3; ++x) faint.scanLine(y)[x] = static_cast<uchar>(255 - (255 - faint.scanLine(y)[x]) / 4);
        proof_->show_image(faint);
        proof_->show_over(drawn(traced_));
        add_->setEnabled(true);
        emit trace_changed();
        status_->setText(QString("%1 %2 · %3 vertices · %4 × %5 mm image area. Inspect before adding.")
                             .arg(traced_.size())
                             .arg(centre_ ? "centreline strokes" : "closed contours")
                             .arg(points)
                             .arg(size_[0])
                             .arg(size_[1]));
    } catch (const std::exception &e) {
        status_->setText(e.what());
    }
}

void TracePanel::add() {
    const bool done = editor_.act([this] {
        if (traced_.empty()) throw ValueError("Preview the trace first");
        const Frame place = frame(editor_);
        const Outlines paths = placed(traced_, source_.width, source_.height, size_[0], size_[1], place.x, place.y);
        check_in_bed(editor_, paths);
        Json object = Json::object();
        object["name"] = text((centre_ ? "Image centrelines · " : "Image contours · ") + name_);
        object["paths"] = to_json(paths);
        add_objects(editor_, {std::move(object)});
    });
    if (done)
        editor_.say("Added editable trace geometry at the design X/Y placement. Open centrelines need a line engraving operation. Inspect before generating a job.");
}

}  // namespace artwork
}  // namespace desktop
}  // namespace kerfkite
