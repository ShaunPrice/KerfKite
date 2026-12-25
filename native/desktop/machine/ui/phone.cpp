#include <QApplication>
#include <QBoxLayout>
#include <QClipboard>
#include <QFormLayout>
#include <QImage>
#include <QLineEdit>
#include <algorithm>

#include "../../form.hpp"
#include "../../machine_view.hpp"
#include "../core/pendant.hpp"
#include "panels.hpp"

namespace kerfkite {
namespace desktop {

namespace {

// Black on white whatever the window's colours, with four modules of white round it, as scanners expect.
QPixmap picture_of(const std::vector<std::vector<bool>> &rows) {
    const int quiet = 4, size = static_cast<int>(rows.size()) + 2 * quiet, module = std::max(3, 240 / size);
    QImage image(size, size, QImage::Format_RGB32);
    image.fill(Qt::white);
    for (int y = 0; y < size - 2 * quiet; ++y)
        for (int x = 0; x < size - 2 * quiet; ++x)
            if (rows[static_cast<size_t>(y)][static_cast<size_t>(x)]) image.setPixel(x + quiet, y + quiet, qRgb(0, 0, 0));
    return QPixmap::fromImage(image.scaled(size * module, size * module, Qt::IgnoreAspectRatio, Qt::FastTransformation));
}

Json arm_data(const std::string &id) {
    Json data = Json::object();
    data["arm_id"] = id;
    return data;
}

}  // namespace

Phone::Phone(Editor &editor) : editor_(editor) {
    auto *column = new QVBoxLayout(this);
    column->addWidget(hint("Connect your phone over Wi-Fi, USB tethering or Bluetooth tethering. Use this computer's address on that connection. Each phone command goes "
                           "through this program, and ends with it."));
    column->addWidget(plaintext_ = new QCheckBox("Unencrypted pairing, for an older\nphone or a phone's browser"));
    plaintext_->setObjectName("phone-plaintext");
    plaintext_->setAccessibleName("Unencrypted pairing");
    plaintext_->setToolTip("For Pocket 0.4.1 and earlier or a phone browser");
    column->addWidget(enable_ = push("phone-enable", "Enable phone pairing", &editor, [this] { change("enable"); }));
    column->addWidget(fields_ = new QWidget);
    auto *form = new QVBoxLayout(fields_);
    form->setContentsMargins(0, 0, 0, 0);
    form->addWidget(new QLabel("This computer's address on the phone's network"));
    form->addWidget(host_ = choice_field("phone-host", {}));
    host_->setEditable(true);
    host_->setInsertPolicy(QComboBox::NoInsert);
    host_->setAccessibleName("This computer's address on the phone's network");
    form->addWidget(new QLabel("Private pairing link"));
    form->addWidget(link_ = new QLineEdit);
    link_->setObjectName("phone-link");
    link_->setReadOnly(true);
    link_->setAccessibleName("Private pairing link");
    form->addWidget(code_ = new QLabel);
    code_->setObjectName("phone-qr");
    code_->setAccessibleName("Pairing QR code for Pocket");
    form->addWidget(code_hint_ = hint("In Pocket 0.5.0 or later, open CNC pendant and choose Scan QR code. The code carries this session's pairing secret: keep it out of view of "
                                      "other cameras, and disable pairing to revoke it."));
    form->addWidget(copy_ = push("phone-copy", "Copy pairing link", &editor, [this] {
                        QApplication::clipboard()->setText(link_->text());
                        status_->setText("Link copied. Paste it into CNC pendant on your phone, or scan the QR code there.");
                    }));
    form->addWidget(disable_ = push("phone-disable", "Disable and revoke pairing", &editor, [this] { change("disable"); }));
    column->addWidget(status_ = hint(QString()));
    status_->setObjectName("phone-pair-status");
    column->addWidget(armed_ = push("armPhone", "Arm preview for phone start", &editor, [this] { arm(); }));
    column->addWidget(notice_ = hint(QString()));
    notice_->setObjectName("armNotice");
    connect(host_, &QComboBox::currentTextChanged, this, [this] { display(); });
    connect(&editor, &Editor::status_changed, this, [this] {
        const Json &status = editor_.status();
        armed_->setEnabled(allowed(status).run && !bool_of(status, "commanding") && editor_.preview_current());
    });
    connect(&editor, &Editor::preview_changed, this, [this] {
        ++preview_;
        cancel();
    });
    connect(&editor, &Editor::changed, this, [this] {
        if (arm_ && !same(false)) cancel();
    });
    connect(&timer_, &QTimer::timeout, this, [this] { check(); });
    display();
}

void Phone::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    change("status");
}

// ---- pairing

void Phone::change(const char *action) {
    if (busy_) return;
    busy_ = true;
    Json data = Json::object();
    data["action"] = action;
    if (std::string(action) == "enable" && !plaintext_->isHidden()) data["plaintext"] = plaintext_->isChecked();
    enable_->setEnabled(false);
    editor_.workstation().ask("POST", "/api/phone-monitor", std::move(data), [this](const Json &answer) {
        busy_ = false;
        enable_->setEnabled(true);
        if (answer.contains("error")) return status_->setText(text(string_of(answer, "error")));
        state_ = answer;
        plaintext_->setChecked(bool_of(state_, "plaintext"));
        // Every address of this computer, the likeliest first: the phone must be able to reach the one chosen.
        QString chosen = host_->currentText();
        const QSignalBlocker quiet(host_);
        host_->clear();
        if (state_.contains("hosts"))  // an assistant's window has none
            for (const Json &host : state_.at("hosts")) host_->addItem(text(host.get<std::string>()));
        host_->setCurrentText(chosen.isEmpty() && host_->count() ? host_->itemText(0) : chosen);
        display();
    });
}

void Phone::display() {
    const bool enabled = bool_of(state_, "enabled");
    enable_->setVisible(!enabled);
    plaintext_->setVisible(!enabled && bool_of(state_, "can_encrypt") && string_of(state_, "encryption") != "certificate");
    fields_->setVisible(enabled);
    const std::string link = machine::pairing_link(state_, text(host_->currentText()));
    link_->setText(text(link));
    link_->setCursorPosition(0);
    copy_->setEnabled(!link.empty());
    QPixmap code;
    try {
        if (!link.empty()) code = picture_of(machine::pairing_code(link));
    } catch (const std::exception &) {  // the link is there to be copied
    }
    code_->setPixmap(code);
    code_->setVisible(!code.isNull());
    code_hint_->setVisible(!code.isNull());
    status_->setText(!enabled                                       ? "Pairing is off."
                     : string_of(state_, "encryption") == "pinned" ? "Encrypted pairing enabled. Pocket 0.5.0 or later accepts only this session's certificate, identified in the "
                                                                     "link. A phone browser will warn about the certificate."
                     : string_of(state_, "scheme") == "https"      ? "HTTPS pairing enabled."
                                                                   : "Pairing uses HTTP: the link's secret and every command can be read on this network. Use a trusted local "
                                                                     "connection only.");
}

// ---- the job armed for a start from the phone

void Phone::note(const QString &text, bool error) {
    notice_->setText(text);
    if (error) editor_.say(text, true);
}

// Whether what was armed is still what the window shows; `whole` asks every part for the job again.
bool Phone::same(bool whole) const {
    if (!arm_ || arm_->preview != preview_ || !editor_.preview_current()) return false;
    if (!whole) return true;
    try {
        return editor_.request() == arm_->job && editor_.run_request() == arm_->run;
    } catch (const std::exception &) {
        return false;
    }
}

void Phone::arm() {
    auto *confirmed = editor_.window()->findChild<QCheckBox *>("confirmed");
    if (arming_) return editor_.say("An arm request is already in progress.", true);
    Json word;
    if (editor_.preview_current() && !cutter_agreed(editor_, editor_.preview(), word)) return;
    Arm next{std::string(), preview_, Json(), Json()};
    try {
        next.run = editor_.run_request();
        next.job = editor_.request();
        if (!confirmed || !confirmed->isChecked()) throw ValueError("Confirm setup first");
        // A phone start sends the previewed program as it is.
        if (bool_of(next.run, "leveled"))
            throw ValueError("A levelled job starts from this workstation: use Run job, or untick Follow the probed surface");
        if (next.run.contains("tile") && !next.run.at("tile").is_null()) throw ValueError("A tile of a larger job starts from this workstation: use Run job");
    } catch (const std::exception &e) {
        return editor_.say(e.what(), true);
    }
    cancel();
    arming_ = true;
    Json data = next.run;
    data["confirmed"] = true;
    data["phone_arm_challenge"] = true;
    if (!word.is_null()) data["cutter_confirmed"] = word;
    editor_.command(
        "/api/arm", std::move(data),
        [this, next, confirmed](const Json &answer) {
            arming_ = false;
            arm_ = next;
            arm_->id = string_of(answer, "arm_id");
            timer_.start(300);
            if (!same(true)) {
                cancel();
                return editor_.say("Design changed. Generate and arm a fresh preview.", true);
            }
            confirmed->setChecked(false);
            note("Preview armed. Keep this window open for phone Start.");
            editor_.say(notice_->text());
        },
        [this](const Json &) { arming_ = false; });
}

void Phone::cancel() {
    if (!arm_) return;
    const std::string id = arm_->id;
    arm_.reset();
    disarms_.insert(id);
    note("Preview invalidated. Confirming disarm…");
    send_disarm(id);
}

void Phone::send_disarm(const std::string &id) {
    if (!sending_.insert(id).second) return;
    timer_.start(300);
    editor_.workstation().ask("POST", "/api/disarm", arm_data(id), [this, id](const Json &answer) {
        sending_.erase(id);
        if (answer.contains("error")) {
            if (!arm_) note("Preview invalidated. Waiting to confirm disarm with the workstation.", true);
            return;
        }
        disarms_.erase(id);
        if (!arm_ && disarms_.empty()) note("Phone Start is disarmed.");
    });
}

// Keeps the arm alive, and answers the phone's Start: only for the very preview that was armed.
void Phone::check() {
    for (const std::string &id : disarms_) send_disarm(id);
    if (!arm_) {
        if (disarms_.empty()) timer_.stop();
        return;
    }
    if (checking_) return;
    if (!same(false)) return cancel();
    checking_ = true;
    const std::string id = arm_->id;
    const auto failed = [this] {
        cancel();
        note("Phone Start confirmation failed. Check controller status and rearm the preview.", true);
    };
    editor_.workstation().ask("POST", "/api/arm/check", arm_data(id), [this, id, failed](const Json &answer) {
        checking_ = false;
        if (!arm_ || arm_->id != id) return;
        if (answer.contains("error")) return failed();
        if (!bool_of(answer, "armed")) {
            arm_.reset();
            return note("This preview is no longer armed. Check controller status before arming again.");
        }
        const std::string challenge = string_of(answer, "challenge");
        if (challenge.empty()) return;
        if (!same(true)) return cancel();
        note("Phone Start requested. Confirming the current preview…");
        checking_ = true;
        Json data = arm_data(id);
        data["challenge"] = challenge;
        editor_.workstation().ask("POST", "/api/arm/confirm", std::move(data), [this, id, failed](const Json &answer) {
            checking_ = false;
            if (!arm_ || arm_->id != id) return;
            if (answer.contains("error")) return failed();
            note("Preview confirmed for this Start request. Check controller status.");
        });
    });
}

}  // namespace desktop
}  // namespace kerfkite
