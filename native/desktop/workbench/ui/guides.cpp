// The help centre: the guides of docs/, compiled in, with their index and a search over all of them.
#include <QBoxLayout>
#include <QAbstractTextDocumentLayout>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QScrollBar>
#include <QSplitter>
#include <QStackedWidget>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextDocument>
#include <QTextTable>
#include <QTreeWidget>
#include <QUrl>
#include <algorithm>

#include "../../form.hpp"
#include "../core/finder.hpp"
#include "inside.hpp"

namespace kerfkite {
namespace desktop {

namespace {

const char *kFolder = ":/kerfkite/guides/", *kSource = "https://github.com/ShaunPrice/KerfKite/blob/main/";
// Guides for those who build or publish KerfKite come after those for its operators.
const QStringList kTechnical = {"BRANDING", "DEVELOPER", "INSTALLER-BUILDS", "LICENSING", "NATIVE", "NATIVE-README", "PERFORMANCE", "PLATFORMS", "POLYGON-KERNEL", "PRODUCT",
                                "RELEASE-REVIEW", "REQUEST-COVERAGE", "SBC", "SOLID-KERNEL", "STATUS", "SUPPLY-CHAIN"};
constexpr int kWidest = 660;  // pixels of a picture

class Page : public QTextBrowser {
public:
    Page() {
        setObjectName("guide_page");
        setAccessibleName("Guide");
        setOpenLinks(false);
    }
    void show_markdown(const QString &markdown) {
        // Made ready before it is shown, so that it is laid out once. The page still gives it its pictures.
        auto *made = new QTextDocument(this);
        made->setDocumentMargin(18);
        made->setDefaultFont(font());
        made->setMarkdown(markdown);
        const QColor shade = palette().color(QPalette::AlternateBase), edge = palette().color(QPalette::Mid);
        for (QTextFrame *frame : made->rootFrame()->childFrames())
            if (auto *table = qobject_cast<QTextTable *>(frame)) {
                QTextTableFormat format = table->format();
                format.setBorder(0);
                format.setCellPadding(6);
                format.setCellSpacing(0);
                table->setFormat(format);
                for (int row = 0; row < table->rows(); ++row)
                    for (int column = 0; column < table->columns(); ++column) {
                        QTextTableCell cell = table->cellAt(row, column);
                        QTextTableCellFormat ruled = cell.format().toTableCellFormat();
                        ruled.setBottomBorder(1);
                        ruled.setBottomBorderStyle(QTextFrameFormat::BorderStyle_Solid);
                        ruled.setBottomBorderBrush(edge);
                        if (row == 0) ruled.setBackground(shade);
                        cell.setFormat(ruled);
                    }
            }
        for (QTextBlock block = made->begin(); block.isValid(); block = block.next()) {
            QTextCursor at(block);
            if (block.blockFormat().hasProperty(QTextFormat::BlockCodeFence)) {
                QTextBlockFormat format = block.blockFormat();
                format.setBackground(shade);
                format.setLeftMargin(8);
                at.setBlockFormat(format);
            }
            for (auto part = block.begin(); !part.atEnd(); ++part) {
                if (!part.fragment().charFormat().isImageFormat()) continue;
                QTextImageFormat image = part.fragment().charFormat().toImageFormat();
                const QImage picture = loadResource(QTextDocument::ImageResource, QUrl(image.name())).value<QImage>();
                if (picture.isNull() || picture.width() <= kWidest) continue;
                image.setWidth(kWidest);
                image.setHeight(static_cast<double>(picture.height()) * kWidest / picture.width());
                at.setPosition(part.fragment().position());
                at.setPosition(part.fragment().position() + part.fragment().length(), QTextCursor::KeepAnchor);
                at.setCharFormat(image);
                break;  // the block's parts have changed
            }
        }
        QTextDocument *before = document()->parent() == this ? document() : nullptr;  // the first is not ours to delete
        setDocument(made);
        delete before;
        moveCursor(QTextCursor::Start);
        verticalScrollBar()->setValue(0);
    }
    void show_heading(int index) {
        for (QTextBlock block = document()->begin(); block.isValid(); block = block.next()) {
            if (block.blockFormat().headingLevel() == 0 || index-- > 0) continue;
            setTextCursor(QTextCursor(block));
            verticalScrollBar()->setValue(static_cast<int>(document()->documentLayout()->blockBoundingRect(block).top()) - 8);
            return;
        }
    }

protected:
    QVariant loadResource(int type, const QUrl &name) override {
        if (type != QTextDocument::ImageResource) return QVariant();
        return QImage(QString(kFolder) + "images/" + name.fileName());
    }
};

}  // namespace

class Guides : public Beside {
public:
    explicit Guides(Editor &editor) : Beside(editor, "help_window", "KerfKite help", {1060, 760}) {
        auto *column = new QVBoxLayout(this);
        auto *top = new QHBoxLayout;
        column->addLayout(top);
        search_ = new QLineEdit;
        search_->setObjectName("guide_search");
        search_->setPlaceholderText("Search all the guides");
        search_->setAccessibleName("Search all the guides");
        search_->setClearButtonEnabled(true);
        top->addWidget(back_ = push("guide_back", "Back", this, [this] { back(); }));
        top->addWidget(search_, 1);
        top->addWidget(push("guide_lessons", "Machining lessons", this, [this] { open_lessons(editor_); }));
        auto *split = new QSplitter;
        column->addWidget(split, 1);
        side_ = new QStackedWidget;
        index_ = new QTreeWidget;
        index_->setObjectName("guide_index");
        index_->setAccessibleName("Guides");
        index_->setHeaderHidden(true);
        side_->addWidget(index_);
        found_ = new QListWidget;
        found_->setObjectName("guide_results");
        found_->setAccessibleName("Search results");
        found_->setWordWrap(true);
        found_->setAlternatingRowColors(true);
        found_->setStyleSheet("QListWidget::item{padding:4px}");
        side_->addWidget(found_);
        page_ = new Page;
        split->addWidget(side_);
        split->addWidget(page_);
        split->setStretchFactor(1, 1);
        split->setSizes({290, 750});
        split->setChildrenCollapsible(false);
        back_->setEnabled(false);
        fill();
        QObject::connect(search_, &QLineEdit::textChanged, this, [this] { search(); });
        QObject::connect(search_, &QLineEdit::returnPressed, this, [this] {
            if (found_->count()) go(found_->item(0)->data(Qt::UserRole).toInt(), found_->item(0)->data(Qt::UserRole + 1).toInt());
        });
        QObject::connect(found_, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) { go(item->data(Qt::UserRole).toInt(), item->data(Qt::UserRole + 1).toInt()); });
        const auto chosen = [this](QTreeWidgetItem *item) {
            if (item->data(0, Qt::UserRole).isValid()) go(item->data(0, Qt::UserRole).toInt(), item->data(0, Qt::UserRole + 1).toInt());
        };
        QObject::connect(index_, &QTreeWidget::itemClicked, this, chosen);
        QObject::connect(index_, &QTreeWidget::itemActivated, this, chosen);
        QObject::connect(page_, &QTextBrowser::anchorClicked, this, [this](const QUrl &url) { follow(url); });
    }

    void begin(const QString &guide, const QString &place) {
        bring();
        const int index = guide.isEmpty() && shown_ >= 0 ? shown_ : std::max(0, find(guide.isEmpty() ? "USER-GUIDE" : guide));
        go(index, place.isEmpty() ? 0 : heading(index, place));
    }

    // A link in a guide: another guide, a lesson, or a page of the project on the internet.
    void follow(const QUrl &url) {
        const QString file = url.fileName(), place = url.fragment();
        if (!url.scheme().isEmpty()) QDesktopServices::openUrl(url);
        else if (file.isEmpty()) go(shown_, heading(shown_, place));
        else if (file == "machining-lessons.html") open_lessons(editor_, place);
        else if (file == "materials-guide.html") go(find("MATERIALS"), 0);
        else if (const int guide = url.path().endsWith("native/README.md") ? find("NATIVE-README") : file.endsWith(".md") ? find(file.chopped(3)) : -1; guide >= 0) go(guide, heading(guide, place));
        else {
            // Relative to docs/, but for the README's.
            const QString from = guides_[static_cast<size_t>(shown_)].name == "README" ? "" : "docs/";
            QDesktopServices::openUrl(QUrl(kSource + QDir::cleanPath(from + url.path())));
        }
    }

    size_t count() const { return guides_.size(); }

protected:
    void changeEvent(QEvent *event) override {
        Beside::changeEvent(event);
        if (event->type() == QEvent::PaletteChange && shown_ >= 0) page_->show_markdown(guides_[static_cast<size_t>(shown_)].markdown);
    }

private:
    struct Guide {
        QString name, title, markdown;
    };

    int find(const QString &name) const {
        for (size_t i = 0; i < guides_.size(); ++i)
            if (guides_[i].name.compare(name, Qt::CaseInsensitive) == 0) return static_cast<int>(i);
        return -1;
    }
    int heading(int guide, const QString &place) const {
        const auto &all = headings_[static_cast<size_t>(guide)];
        for (size_t i = 0; i < all.size(); ++i)
            if (all[i].anchor == text(place)) return static_cast<int>(i);
        return 0;
    }

    void fill() {
        for (const QString &file : QDir(kFolder).entryList({"*.md"}, QDir::Files, QDir::Name)) {
            QFile in(kFolder + file);
            if (!in.open(QIODevice::ReadOnly)) continue;
            Guide guide{file.chopped(3), QString(), QString::fromUtf8(in.readAll())};
            const auto found = workbench::headings(text(guide.markdown));
            guide.title = found.empty() ? guide.name : text(found.front().title);
            guides_.push_back(std::move(guide));
        }
        std::stable_sort(guides_.begin(), guides_.end(), [](const Guide &a, const Guide &b) {
            const auto place = [](const Guide &g) { return g.name == "USER-GUIDE" ? 0 : g.name == "README" ? 1 : kTechnical.contains(g.name) ? 3 : 2; };
            return place(a) != place(b) ? place(a) < place(b) : a.title.localeAwareCompare(b.title) < 0;
        });
        auto *use = new QTreeWidgetItem(index_, {"Using KerfKite"}), *technical = new QTreeWidgetItem(index_, {"Technical notes"});
        for (size_t i = 0; i < guides_.size(); ++i) {
            headings_.push_back(workbench::headings(text(guides_[i].markdown)));
            auto *item = new QTreeWidgetItem(kTechnical.contains(guides_[i].name) ? technical : use, {guides_[i].title});
            item->setData(0, Qt::UserRole, static_cast<int>(i));
            item->setData(0, Qt::UserRole + 1, 0);
            for (size_t h = 1; h < headings_[i].size(); ++h) {
                if (headings_[i][h].level > 2) continue;
                auto *part = new QTreeWidgetItem(item, {text(headings_[i][h].title)});
                part->setData(0, Qt::UserRole, static_cast<int>(i));
                part->setData(0, Qt::UserRole + 1, static_cast<int>(h));
            }
        }
        use->setExpanded(true);
    }

    void search() {
        const QString query = search_->text().trimmed();
        found_->clear();
        for (const workbench::Found &hit : workbench::search_guides(headings_, text(query))) {
            const QString title = text(headings_[hit.guide][hit.heading].title), guide = guides_[hit.guide].title;
            auto *item = new QListWidgetItem((title == guide ? guide : guide + " › " + title) + "\n" + text(hit.excerpt), found_);
            item->setData(Qt::UserRole, static_cast<int>(hit.guide));
            item->setData(Qt::UserRole + 1, static_cast<int>(hit.heading));
        }
        if (!query.isEmpty() && !found_->count()) {
            auto *none = new QListWidgetItem("Nothing in the guides matches this search.", found_);
            none->setFlags(Qt::NoItemFlags);
        }
        side_->setCurrentIndex(query.isEmpty() ? 0 : 1);
    }

    void go(int guide, int place, bool forward = true) {
        if (guide < 0 || guide >= static_cast<int>(guides_.size())) return;
        if (forward && shown_ >= 0) been_.push_back({shown_, page_->verticalScrollBar()->value()});
        back_->setEnabled(!been_.empty());
        if (guide != shown_) {
            shown_ = guide;
            page_->show_markdown(guides_[static_cast<size_t>(guide)].markdown);
            setWindowTitle(guides_[static_cast<size_t>(guide)].title + " - KerfKite help");
        }
        page_->show_heading(place);
    }
    void back() {
        if (been_.empty()) return;
        const auto [guide, at] = been_.back();
        been_.pop_back();
        go(guide, 0, false);
        page_->verticalScrollBar()->setValue(at);
    }

    std::vector<Guide> guides_;
    std::vector<std::vector<workbench::Heading>> headings_;
    std::vector<std::pair<int, int>> been_;
    int shown_ = -1;
    QLineEdit *search_;
    QStackedWidget *side_;
    QTreeWidget *index_;
    QListWidget *found_;
    Page *page_;
    QPushButton *back_;
};

void open_guide(Editor &editor, const QString &guide, const QString &place) {
    Inside &in = inside(editor);
    if (!in.guides) in.guides = new Guides(editor);
    in.guides->begin(guide, place);
}

void add_guides(Editor &editor) {
    editor.add_action("Help", "help_centre", "&Help centre", QKeySequence::HelpContents, [&editor] { open_guide(editor); });
}

}  // namespace desktop
}  // namespace kerfkite
