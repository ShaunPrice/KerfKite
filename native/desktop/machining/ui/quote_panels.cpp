// The Quote tab: how long the program takes on this machine, what the work costs, and the printed quote and design.
#include <QDateTime>
#include <QFileDialog>
#include <QFileInfo>
#include <QPlainTextEdit>
#include <map>

#include "../core/quote.hpp"
#include "kerfkite/errors.hpp"
#include "panels.hpp"
#include "printing.hpp"

namespace kerfkite {
namespace desktop {
namespace machining {

namespace {

const char *const kAxes[] = {"X", "Y", "Z"};

// No job and no other panel depends on these: the preview, and what is shown of the drawing, stay as they are.
void keep_with_project(Editor &editor, const char *name, Json value) {
    editor.document().keep_extra(name, std::move(value));
    editor.window()->setWindowModified(editor.document().modified());
}

class Quote : public QWidget {
public:
    explicit Quote(Editor &editor) : editor_(editor) {
        auto *column = new QVBoxLayout(this);
        QFormLayout *form = narrow_form();
        column->addLayout(form);
        for (const auto &[name, key, label, first, most] : {std::tuple{"quoteCustomer", "customer", "Customer / reference", "", 160},
                                                            {"quoteNumber", "number", "Quote number", "", 60},
                                                            {"quoteCurrency", "currency", "Currency code", "AUD", 3}}) {
            QLineEdit *line = words_[key] = line_field(name, label, first, most);
            form->addRow(row_label(label), line);
            QObject::connect(line, &QLineEdit::editingFinished, this, [this] { keep(); });
        }
        for (const CostField &field : COST_FIELDS) {
            const QString label(field.label);
            Number *box = costs_[field.name] = new Number(("cost_" + std::string(field.name)).c_str(), label, 0, 1e9, field.first);
            form->addRow(row_label(label), box);
            QObject::connect(box, &QDoubleSpinBox::valueChanged, this, [this] { keep(); });
        }
        column->addWidget(push("costFromPreview", "Use current preview cutting time", &editor, [this] {
            attempt(editor_, [&] {
                if (!editor_.preview_current()) throw ValueError("Generate a current preview first");
                take_minutes(number_of(editor_.preview(), "cut_minutes"));
                editor_.say("Cutting time copied. Set travel/startup and production allowances before quoting.");
            });
        }));
        column->addWidget(push("calculateCost", "Calculate estimate", &editor, [this] { attempt(editor_, [&] { calculate(); }); }));
        result_ = new QLabel("Enter your costs and calculate.");
        result_->setObjectName("costResult");
        result_->setTextInteractionFlags(Qt::TextSelectableByMouse);
        result_->setStyleSheet("background:#eaf0f4;padding:8px;border-radius:4px");
        column->addWidget(result_);
        column->addWidget(row_label("Quote notes"));
        notes_ = new QPlainTextEdit;
        notes_->setObjectName("quoteNotes");
        notes_->setAccessibleName("Quote notes");
        notes_->setMaximumHeight(90);
        notes_->setTabChangesFocus(true);
        column->addWidget(notes_);
        QObject::connect(notes_, &QPlainTextEdit::textChanged, this, [this] { keep(); });
        auto *row = new QHBoxLayout;
        column->addLayout(row);
        row->addWidget(push("printQuote", QString("Print quote\xe2\x80\xa6"), &editor, [this] { output("quote.pdf", false, quote_pages()); }));
        row->addWidget(push("pdfQuote", QString("Save quote as PDF\xe2\x80\xa6"), &editor, [this] { output("quote.pdf", true, quote_pages()); }));
        column->addWidget(push("saveQuote", QString("Save quote as JSON\xe2\x80\xa6"), &editor,
                               [this] { save_as(editor_, "Save quote", "quote.json", "JSON (*.json)", [this] { return calculate().dump(); }); }));
        QFormLayout *print = narrow_form();
        column->addLayout(print);
        scale_ = narrow_choice("printScale", "Design print scale", {{"fit", "Fit on A4 landscape"}, {"actual", "1:1 tiled A4 landscape"}});
        print->addRow(row_label("Design print scale"), scale_);
        row = new QHBoxLayout;
        column->addLayout(row);
        row->addWidget(push("printDesign", QString("Print design\xe2\x80\xa6"), &editor, [this] { output("design.pdf", false, design_pages()); }));
        row->addWidget(push("pdfDesign", QString("Save design as PDF\xe2\x80\xa6"), &editor, [this] { output("design.pdf", true, design_pages()); }));
        column->addWidget(
            small_print("Estimates use your rates. Preview time excludes travel, acceleration, plunge and startup; enter allowances. Margin is profit as a "
                        "percentage of selling price. "
                        "Print 1:1 pages at 100% scale and verify the 50 mm reference."));
        QObject::connect(&editor, &Editor::document_replaced, this, [this] { show(); });
    }
    void take_minutes(double minutes, bool whole_cycle = false) {
        costs_["minutes"]->setValue(minutes);
        if (whole_cycle) costs_["timeFactor"]->setValue(1);
        keep();
    }

private:
    Json read() const {
        Json out = Json::object();
        for (const auto &each : costs_) out[each.first] = as_json(each.second->value());
        for (const auto &each : words_) out[each.first] = text(each.second->text());
        const std::string currency = text(words_.at("currency")->text().toUpper());
        if (currency.size() != 3 || currency.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ") != std::string::npos)
            throw ValueError("Enter a three-letter currency code");
        out["currency"] = currency;
        out["notes"] = text(notes_->toPlainText().left(2000));
        return out;
    }
    void keep() {
        if (showing_) return;
        attempt(editor_, [&] {
            const Json now = read();
            if (now == editor_.document().extra("business")) return;
            keep_with_project(editor_, "business", now);
            set_words(result_, "Inputs changed; calculate again.");
        });
    }
    void show() {
        showing_ = true;
        const Json kept = editor_.document().extra("business");
        for (const CostField &field : COST_FIELDS) costs_[field.name]->show_value(number_of(kept, field.name, field.first));
        for (auto &each : words_) each.second->setText(text(string_of(kept, each.first.c_str(), each.first == "currency" ? "AUD" : "")));
        notes_->setPlainText(text(string_of(kept, "notes")));
        set_words(result_, kept.is_null() ? "Enter your costs and calculate." : "Calculate this project's estimate.");
        showing_ = false;
    }
    QString project_name() const {
        const std::string name = editor_.document().name();
        return name.empty() ? "CNC design" : text(name);
    }
    Json calculate() {
        const Json input = read(), result = estimate(input);
        keep();
        const auto money = [&](const char *name) { return string_of(input, "currency") + " " + fixed(number_of(result, name), 2); };
        set_words(result_, text("Cost: " + money("cost") + "\nSelling price ex tax: " + money("subtotal") + "\nTax: " + money("tax") + "\nQuote total: " +
                                money("total") + "\nMachine time allowance: " + fixed(number_of(result, "estimatedMachineMinutes"), 1) + " min"));
        Json out = Json::object();
        out["format"] = "pi-cnc-quote/1";
        out["created"] = text(QDateTime::currentDateTimeUtc().toString("yyyy-MM-dd'T'HH:mm:ss.zzz'Z'"));
        out["project"] = text(project_name());
        out["input"] = input;
        out["result"] = result;
        return out;
    }
    std::function<Pages()> quote_pages() {
        return [this]() -> Pages {
            const Json quote = calculate();
            return [quote](QPagedPaintDevice &device) { print_quote(quote, device); };
        };
    }
    std::function<Pages()> design_pages() {
        return [this]() -> Pages {
            const bool actual = scale_->currentData().toString() == "actual";
            check_design(editor_.document(), actual);
            return [this, actual](QPagedPaintDevice &device) { print_design(editor_.document(), project_name(), actual, device); };
        };
    }
    void output(const QString &suggested, bool pdf, const std::function<Pages()> &pages) {
        attempt(editor_, [&] {
            const Pages ready = pages();
            const QString title = suggested.startsWith("quote") ? "Quote " + words_["number"]->text() : QString("Print design");
            if (!pdf) return to_printer(editor_.window(), title, ready);
            const QString file = QFileDialog::getSaveFileName(editor_.window(), "Save as PDF", suggested, "PDF (*.pdf)");
            if (file.isEmpty()) return;
            to_pdf(file, title, ready);
            editor_.say("Saved " + QFileInfo(file).fileName() + ".");
        });
    }

    Editor &editor_;
    std::map<std::string, Number *> costs_;
    std::map<std::string, QLineEdit *> words_;
    QPlainTextEdit *notes_;
    QLabel *result_;
    QComboBox *scale_;
    bool showing_ = false;
};

class CycleTime : public QWidget {
public:
    CycleTime(Editor &editor, Quote *quote) : editor_(editor), quote_(quote) {
        auto *column = new QVBoxLayout(this);
        column->addWidget(
            small_print("Set the machine's rapid rates and tool-tip start position. A measured sample can account for acceleration and controller overhead."));
        QFormLayout *form = narrow_form();
        column->addLayout(form);
        form->addRow(heading(QString("Axis rapid rates \xc2\xb7 mm/min")));
        for (int i = 0; i < 3; ++i) form->addRow(row_label(kAxes[i]), rapid_[i] = field("time-rapid", i, "rapid rate, mm/min", 1, 100000, 100));
        form->addRow(heading(QString("Starting position \xc2\xb7 work coordinates, mm")));
        for (int i = 0; i < 3; ++i) form->addRow(row_label(kAxes[i]), start_[i] = field("time-start", i, "starting position, mm", -10000, 10000, 1));
        column->addWidget(push("time-estimate", "Estimate current preview", &editor, [this] { attempt(editor_, [&] { show_time(); }); }));
        form = narrow_form();
        column->addLayout(form);
        measured_ = new Number("time-measured", "Measured duration of this preview, minutes", 0, 100000, 0);
        form->addRow(row_label(QString("Measured duration of this preview \xc2\xb7 minutes")), measured_);
        auto *row = new QHBoxLayout;
        column->addLayout(row);
        row->addWidget(push("time-calibrate", "Calibrate from sample", &editor, [this] { attempt(editor_, [&] { calibrate(); }); }));
        row->addWidget(push("time-reset", "Clear calibration", &editor, [this] {
            keep(Json());
            set_words(result_, "Calibration cleared.");
        }));
        result_ = small_print("");
        result_->setObjectName("time-result");
        result_->setTextInteractionFlags(Qt::TextSelectableByMouse);
        column->addWidget(result_);
        column->addWidget(push("time-quote", "Use cycle time in quote", &editor, [this] {
            attempt(editor_, [&] {
                quote_->take_minutes(to_places(show_time(), 5), true);
                editor_.say("Cycle time copied to the quote. The cut-time multiplier is now 1; your extra allowance is retained.");
            });
        }));
        QObject::connect(&editor, &Editor::document_replaced, this, [this] { show(); });
    }

private:
    Number *field(const std::string &name, int axis, const QString &label, double low, double high, double step) {
        auto *box = new Number((name + kAxes[axis]).c_str(), QString(kAxes[axis]) + " " + label, low, high, low, step);
        QObject::connect(box, &QDoubleSpinBox::valueChanged, this, [this] {
            if (showing_) return;
            keep(sample());
            set_words(result_, "Settings changed. Estimate the current preview again.");
        });
        return box;
    }
    static std::array<double, 3> values(Number *const (&boxes)[3]) { return {boxes[0]->value(), boxes[1]->value(), boxes[2]->value()}; }
    Json sample() const {
        const Json kept = editor_.document().extra("cycleTime"), *found = member(kept, "sample");
        return found ? *found : Json();
    }
    // The machine profile chosen on the Control tab.
    std::string profile() const {
        const auto *box = editor_.window()->findChild<QComboBox *>("profile");
        return box ? text(box->currentData().toString()) : std::string();
    }
    void keep(const Json &sample) {
        Json out = Json::object(), start = Json::array(), rapid = Json::array();
        for (int i = 0; i < 3; ++i) {
            start.push_back(as_json(start_[i]->value()));
            rapid.push_back(as_json(rapid_[i]->value()));
        }
        out["start"] = std::move(start);
        out["rapid"] = std::move(rapid);
        out["sample"] = sample;
        keep_with_project(editor_, "cycleTime", std::move(out));
    }
    Cycle current() const {
        if (!editor_.preview_current()) throw ValueError("Generate a current toolpath preview first.");
        const Json &settings = editor_.document().settings();
        return cycle_time(editor_.preview().at("lines"), values(rapid_), values(start_), string_of(settings, "protocol"), string_of(settings, "dwell_units"));
    }
    // The measured factor, when it was measured with this head, controller, machine and these rates; 0 when not.
    double factor() const {
        const Json kept = sample(), &settings = editor_.document().settings(), *rapid = member(kept, "rapid");
        if (string_of(kept, "mode") != string_of(settings, "mode") || string_of(kept, "protocol") != string_of(settings, "protocol") ||
            string_of(kept, "profile") != profile() || !rapid || *rapid != Json(values(rapid_)))
            return 0;
        return std::max(0.0, number_of(kept, "factor"));
    }
    double show_time() {
        const Cycle cycle = current();
        const double measured = factor(), total = (cycle.cut + cycle.travel) * (measured > 0 ? measured : 1) + cycle.dwell;
        const std::string dot = " min \xc2\xb7 ";
        set_words(result_, text(fixed(total, 2) + " min estimated \xc2\xb7 programmed feed " + fixed(cycle.cut, 2) + dot + "rapid " + fixed(cycle.travel, 2) +
                                dot + "dwell " + fixed(cycle.dwell, 2) + dot +
                                (measured > 0 ? "measured motion factor " + fixed(measured, 3) : "nominal rates, uncalibrated")));
        return total;
    }
    void calibrate() {
        const Cycle cycle = current();
        Json out = Json::object();
        out["factor"] = cycle_factor(cycle, measured_->value());
        out["minutes"] = as_json(measured_->value());
        out["cut"] = cycle.cut;
        out["travel"] = cycle.travel;
        out["dwell"] = cycle.dwell;
        out["profile"] = profile();
        out["mode"] = editor_.document().setting("mode");
        out["protocol"] = editor_.document().setting("protocol");
        out["rapid"] = Json(values(rapid_));
        keep(out);
        show_time();
    }
    void show() {
        showing_ = true;
        const Json kept = editor_.document().extra("cycleTime");
        const auto set = [&](Number *const(&boxes)[3], const char *name, const std::array<double, 3> &first) {
            const Json *given = member(kept, name);
            for (size_t i = 0; i < 3; ++i)
                boxes[i]->show_value(given && given->is_array() && i < given->size() && given->at(i).is_number() ? given->at(i).get<double>() : first[i]);
        };
        set(rapid_, "rapid", {2500, 2500, 400});
        set(start_, "start", {0, 0, 0});
        measured_->setValue(0);
        set_words(result_, "Generate a preview before estimating its cycle.");
        showing_ = false;
    }

    Editor &editor_;
    Quote *quote_;
    Number *rapid_[3], *start_[3], *measured_;
    QLabel *result_;
    bool showing_ = false;
};

}  // namespace

void add_quote_panels(Editor &editor) {
    auto *quote = new Quote(editor);
    editor.add_section(Tab::Quote, "Machine cycle time", new CycleTime(editor, quote));
    editor.add_section(Tab::Quote, "Cost estimate, quote and print", quote);
}

}  // namespace machining
}  // namespace desktop
}  // namespace kerfkite
