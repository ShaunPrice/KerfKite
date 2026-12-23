// A file sent to the inbox of a KerfKite receiver on another computer, where it is stored for review and never started.
#include <QBoxLayout>
#include <QCoreApplication>
#include <QFileInfo>
#include <QLineEdit>
#include <QUrl>

#include "../../form.hpp"
#include "../core/svg.hpp"
#include "common.hpp"
#include "kerfkite/errors.hpp"
#include "web_transfer.hpp"

namespace kerfkite {
namespace desktop {
namespace files {

namespace {

QString relay_program() {
#ifdef _WIN32
    const char *name = "/kerfkite-pendant-tls.exe";
#else
    const char *name = "/kerfkite-pendant-tls";
#endif
    return QCoreApplication::applicationDirPath() + name;
}

class Receiver : public QWidget {
public:
    explicit Receiver(Editor &editor) : editor_(editor), background_(this) {
        auto *form = new_form(this);
        add_row(form, "File type", kind_ = choice_field("transferType", {{"project", "Project"}, {"svg", "SVG geometry"}, {"gcode", "Previewed G-code"}}));
        add_row(form, "Receiver HTTPS URL", url_ = new QLineEdit);
        url_->setObjectName("receiverURL");
        url_->setPlaceholderText("https://your-pi:8443");
        add_row(form, "Upload token", token_ = new QLineEdit);
        token_->setObjectName("receiverToken");
        token_->setEchoMode(QLineEdit::Password);
        add_row(form, "Certificate file", certificate_ = new QLineEdit);
        certificate_->setObjectName("receiverCertificate");
        certificate_->setPlaceholderText("If it is not yet trusted");
        certificate_->setToolTip("The receiver's certificate (PEM), when this computer does not trust it already.");
        form->addRow(send_ = push("sendLocal", "Upload to the receiver", this, [this] { send(); }));
        const bool can = QFileInfo::exists(relay_program());
        send_->setEnabled(can);
        form->addRow(hint(can ? "The token is kept until this window closes and is not saved. Files are stored for review, never started."
                              : "Uploads need KerfKite's TLS relay (kerfkite-pendant-tls) beside this program, and it is not there. Export the file and copy it across instead."));
    }

private:
    server::Upload artifact() const {
        const Document &document = editor_.document();
        const QString kind = kind_->currentData().toString();
        Json file = Json::object();
        if (kind == "svg") {
            file["name"] = "design.svg";
            file["content"] = svg_text(document.objects(), document.number("width"), document.number("height"));
        } else if (kind == "gcode") {
            // As for Export G-code: a preview that is not to be run alone is not sent alone either.
            const auto *may = editor_.window()->findChild<QPushButton *>("export_gcode");
            if (!editor_.preview_current() || (may && !may->isEnabled())) throw ValueError("Generate a current preview first");
            std::string lines;
            for (const Json &line : editor_.preview().at("lines")) lines += line.get<std::string>() + "\n";
            file["name"] = "engraving.nc";
            file["content"] = std::move(lines);
        } else {
            std::string name;
            for (const char c : document.name()) name += (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '.' || c == '-' ? c : '_';
            while (!name.empty() && (name.front() == '_' || name.front() == '.')) name.erase(0, 1);
            file["name"] = (name.empty() ? "design" : name) + ".cncstudio.json";
            file["content"] = document.save();
        }
        return server::validate_upload(file);
    }
    void send() {
        try {
            const QUrl url(url_->text().trimmed(), QUrl::StrictMode);
            if (!url.isValid() || url.scheme() != "https" || url.host().isEmpty() || !url.userInfo().isEmpty() || url.hasQuery() || url.hasFragment() || (!url.path().isEmpty() && url.path() != "/"))
                throw ValueError("Enter an HTTPS receiver origin");
            if (token_->text().size() < 32) throw ValueError("Enter the receiver-generated upload token");
            const server::Upload upload = artifact();
            const QString origin = "https://" + url.authority();
            Json entry = Json::object();
            entry["url"] = text(origin);
            entry["token"] = text(token_->text());
            if (!certificate_->text().trimmed().isEmpty()) entry["ca_file"] = text(certificate_->text().trimmed());
            server::validate_destination(entry);
            if (!editor_.ask_yes("Upload \xE2\x80\x9C" + text(upload.name) + "\xE2\x80\x9D to " + origin + "? It is stored there for review. Nothing is started.")) return;
            send_->setEnabled(false);
            editor_.say("Uploading to " + origin + "…");
            background_.run([entry, upload, relay = text(relay_program())] { return server::send_to_receiver(entry, upload, relay); },
                            [this](const Json &receipt) {
                                send_->setEnabled(true);
                                if (receipt.contains("error")) return editor_.say(text(string_of(receipt, "error")), true);
                                editor_.say("The receiver stored the file for review \xC2\xB7 SHA-256 " + text(string_of(receipt, "sha256")));
                            });
        } catch (const std::exception &e) {
            editor_.say(e.what(), true);
        }
    }

    Editor &editor_;
    QComboBox *kind_;
    QLineEdit *url_, *token_, *certificate_;
    QPushButton *send_;
    Background background_;
};

}  // namespace

QWidget *receiver_panel(Editor &editor) { return new Receiver(editor); }

}  // namespace files
}  // namespace desktop
}  // namespace kerfkite
