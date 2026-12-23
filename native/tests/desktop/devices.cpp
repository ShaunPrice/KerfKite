// What comes from outside the window: Escape from anywhere while a job runs, a gamepad and a camera, both stood in for.
#include <QDialog>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>

#include "bench.hpp"

using namespace bench;

namespace {

void key(QWidget *to, int key, Qt::KeyboardModifiers with = Qt::NoModifier) {
    QKeyEvent event(QEvent::KeyPress, key, with);
    QApplication::sendEvent(to, &event);
}

void rest(Bench &b, int milliseconds) {
    b.until([] { return false; }, milliseconds);
}

// ---- Escape -------------------------------------------------------------------------------------------------------

void escape_from_anywhere() {
    Bench b(false);
    b.press("connect");
    CHECK(b.until([&] { return b.state().contains("Idle"); }));
    b.press("rectangle");
    b.find<QDoubleSpinBox>("feed")->setValue(60);
    b.editor().show_section("Operation");
    const auto run = [&] {
        b.press("preview");
        CHECK(b.says("Preview ready"));
        b.find<QCheckBox>("confirmed")->setChecked(true);
        CHECK(b.until([&] { return b.button("run")->isEnabled(); }));
        b.press("run");
        CHECK(b.until([&] { return bool_of(b.editor().status(), "active"); }));
    };
    int stops = 0;
    QObject::connect(b.button("stop"), &QPushButton::pressed, &b.window, [&] { ++stops; });
    const auto stopped = [&](int times) { return stops == times && b.until([&] { return !bool_of(b.editor().status(), "active") && b.state().contains("Idle"); }); };
    // A dialog that knows nothing of the machine, modal or not: the machine stops first, and what was typed stays.
    for (const bool modal : {false, true}) {
        run();
        stops = 0;
        QDialog dialog(&b.window);
        auto *field = new QLineEdit("typed", &dialog);
        dialog.setModal(modal);
        dialog.show();
        key(field, Qt::Key_Escape);
        CHECK(stopped(1) && dialog.isVisible());
        key(field, Qt::Key_Escape);
        CHECK(stops == 1 && !dialog.isVisible());
    }
    // A menu that is open closes, and the machine stops.
    run();
    stops = 0;
    QMenu menu(&b.window);
    menu.addAction("Entry");
    menu.popup(QPoint(10, 10));
    key(&menu, Qt::Key_Escape);
    CHECK(stopped(1) && !menu.isVisible());
    // A field of the window, and a tool of the drawing, which ends too.
    run();
    stops = 0;
    key(b.find<QDoubleSpinBox>("feed"), Qt::Key_Escape);
    CHECK(stopped(1));
    run();
    stops = 0;
    b.press("placeTabs");
    CHECK(b.until([&] { return b.canvas()->tool() != nullptr; }));
    key(b.canvas(), Qt::Key_Escape);
    CHECK(!b.canvas()->tool() && stopped(1));
    // With nothing running it is only the key it always was.
    stops = 0;
    key(b.canvas(), Qt::Key_Escape);
    CHECK(stops == 0);
    b.workstation.close();
}

}  // namespace

void test_devices() {
    escape_from_anywhere();
}
