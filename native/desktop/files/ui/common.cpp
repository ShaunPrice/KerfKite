#include "common.hpp"

#include <QDateTime>
#include <QUuid>
#include <QWidget>

#include "kerfkite/errors.hpp"

namespace kerfkite {
namespace desktop {
namespace files {

void Background::run(std::function<Json()> work, std::function<void(const Json &)> done) {
    pool_.start([owner = owner_, work = std::move(work), done = std::move(done)] {
        Json answer;
        try {
            answer = work();
        } catch (const std::exception &e) {
            answer = Json::object();
            answer["error"] = std::string(e.what());
        }
        QMetaObject::invokeMethod(owner, [done, answer] { done(answer); }, Qt::QueuedConnection);
    });
}

void edit_within_file(Document &document, const std::function<void(Document::Parts &)> &change, const char *message) {
    Document trial = document.copy();
    trial.edit(change);
    if (trial.save().size() > 4000000) throw ValueError(message);
    document.edit(change);
}

std::vector<std::string> new_ids(const char *prefix, size_t count) {
    std::vector<std::string> out;
    for (size_t i = 0; i < count; ++i) out.push_back(prefix + text(QUuid::createUuid().toString(QUuid::Id128)));
    return out;
}

void add_row(QFormLayout *form, const QString &label, QWidget *field) {
    field->setAccessibleName(label);
    form->addRow(label, field);
}

QFormLayout *new_form(QWidget *owner) {
    auto *form = new QFormLayout(owner);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    return form;
}

std::string now_text() { return text(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)); }

}  // namespace files
}  // namespace desktop
}  // namespace kerfkite
