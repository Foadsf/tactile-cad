// TactileCAD Studio Acceptance Journeys J1-J13 (Qt Test)
// Drives the real Qt6 application widgets by objectName with real mouse/keyboard events.
// No internal modelling functions are called to perform any modelling step.

#include "studio_window_api.hpp"

#ifdef TCAD_HAS_OCCT
#include "tcad_occt.h"
#endif

#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFontMetrics>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMessageBox>
#include <QProcess>
#include <QProcessEnvironment>
#include <QPushButton>
#include <QSurfaceFormat>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include <cmath>
#include <iostream>
#include <memory>

using namespace tcad_studio;

namespace {

constexpr double kPi = 3.14159265358979323846;

QString repo_root() {
    // Expect tests to run from build/ or repo root
    QDir d(QCoreApplication::applicationDirPath());
    if (QFileInfo::exists(d.filePath("../audit_2027-01-01/DEFECTS.md"))) return d.absoluteFilePath("..");
    if (QFileInfo::exists(d.filePath("../../audit_2027-01-01/DEFECTS.md"))) return d.absoluteFilePath("../..");
    return QDir::currentPath();
}

QString audit_dir() {
    QDir d(QCoreApplication::applicationDirPath());
    if (QFileInfo::exists(d.filePath("../../audit_2027-01-01/DEFECTS.md"))) return d.absoluteFilePath("../../audit_2027-01-01");
    if (QFileInfo::exists(d.filePath("../audit_2027-01-01/DEFECTS.md"))) return d.absoluteFilePath("../audit_2027-01-01");
    return QDir(QDir::currentPath()).absoluteFilePath("../audit_2027-01-01");
}

QString shots_dir() {
    const QString s = audit_dir() + "/phase1_shots";
    QDir().mkpath(s);
    return s;
}

template <typename Pred>
bool wait_until(Pred&& pred, int timeout_ms = 2000, int step_ms = 12) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < timeout_ms) {
        QApplication::processEvents();
        if (pred()) return true;
        QTest::qWait(step_ms);
    }
    QApplication::processEvents();
    return pred();
}

void pump(int ms = 30) {
    QApplication::processEvents();
    QTest::qWait(ms);
    QApplication::processEvents();
}

QWidget* must_find(QMainWindow* win, const char* name) {
    return win->findChild<QWidget*>(QString::fromLatin1(name));
}

bool click_button(QMainWindow* win, const char* name, QString* err = nullptr) {
    QPushButton* btn = nullptr;
    const bool ready = wait_until([&]() {
        btn = win->findChild<QPushButton*>(QString::fromLatin1(name));
        return btn && btn->isVisible() && btn->isEnabled();
    }, 2000);
    if (!ready || !btn) {
        btn = win->findChild<QPushButton*>(QString::fromLatin1(name));
        QStringList vis_btns;
        for (auto* b : win->findChildren<QPushButton*>()) {
            if (b->isVisible()) vis_btns << b->objectName();
        }
        if (!btn) { if (err) *err = QString("Widget not found: %1 (visible: %2)").arg(name, vis_btns.join(",")); }
        else if (!btn->isVisible()) { if (err) *err = QString("Widget not visible: %1").arg(name); }
        else { if (err) *err = QString("Widget disabled: %1").arg(name); }
        return false;
    }
    QTest::mouseClick(btn, Qt::LeftButton);
    pump(25);
    return true;
}

bool type_into(QMainWindow* win, const char* name, const QString& text, QString* err = nullptr) {
    QLineEdit* ed = nullptr;
    const bool ready = wait_until([&]() {
        ed = win->findChild<QLineEdit*>(QString::fromLatin1(name));
        return ed && ed->isVisible() && ed->isEnabled();
    }, 2000);
    if (!ready || !ed) {
        ed = win->findChild<QLineEdit*>(QString::fromLatin1(name));
        if (!ed) { if (err) *err = QString("LineEdit not found: %1").arg(name); }
        else { if (err) *err = QString("LineEdit not visible: %1").arg(name); }
        return false;
    }
    ed->setFocus();
    QTest::keyClick(ed, Qt::Key_A, Qt::ControlModifier);
    QTest::keyClick(ed, Qt::Key_Backspace);
    QTest::keyClicks(ed, text);
    pump(15);
    return true;
}

bool click_viewport_world(QMainWindow* win, double x, double y, double z, QString* err = nullptr) {
    auto* vp = must_find(win, "cadViewport");
    if (!vp) { if (err) *err = "cadViewport not found"; return false; }
    auto pt = project_world_to_viewport(win, x, y, z);
    if (!pt) { if (err) *err = QString("World point (%1,%2,%3) did not project").arg(x).arg(y).arg(z); return false; }
    QTest::mouseMove(vp, *pt);
    QTest::mouseClick(vp, Qt::LeftButton, Qt::NoModifier, *pt);
    pump(45);
    return true;
}

bool click_viewport_sketch(QMainWindow* win, double u, double v, QString* err = nullptr) {
    auto* vp = must_find(win, "cadViewport");
    if (!vp) { if (err) *err = "cadViewport not found"; return false; }
    auto pt = project_sketch_to_viewport(win, u, v);
    if (!pt) { if (err) *err = QString("Sketch point (%1,%2) did not project").arg(u).arg(v); return false; }
    QTest::mouseMove(vp, *pt);
    QTest::mouseClick(vp, Qt::LeftButton, Qt::NoModifier, *pt);
    pump(35);
    return true;
}

void orbit_viewport(QMainWindow* win, QPoint from, QPoint to) {
    auto* vp = must_find(win, "cadViewport");
    if (!vp) return;
    QTest::mousePress(vp, Qt::LeftButton, Qt::NoModifier, from);
    pump(15);
    const int steps = 8;
    for (int i = 1; i <= steps; ++i) {
        const QPoint p(from.x() + (to.x() - from.x()) * i / steps,
                       from.y() + (to.y() - from.y()) * i / steps);
        QTest::mouseMove(vp, p);
        pump(10);
    }
    QTest::mouseRelease(vp, Qt::LeftButton, Qt::NoModifier, to);
    pump(40);
}

void save_shot(QMainWindow* win, const QString& filename) {
    pump(40);
    win->grab().save(shots_dir() + "/" + filename);
}

bool approx_rel(double actual, double expected, double tol = 0.0001) {
    if (expected == 0.0) return std::fabs(actual) < 1e-6;
    return std::fabs(actual - expected) / std::fabs(expected) <= tol;
}

// Helper: build J1 bracket exclusively via real widget events
bool build_j1_bracket(QMainWindow* win, QString& err) {
    // 1. Start from empty part -> New Sketch on XY
    if (!click_button(win, "btnStartNewSketch", &err)) return false;

    // 2. Rectangle 60 x 40
    if (!click_button(win, "btnToolRect", &err)) return false;
    if (!type_into(win, "editSketchW", "60", &err)) return false;
    if (!type_into(win, "editSketchH", "40", &err)) return false;
    if (!click_button(win, "btnSketchParamApply", &err)) return false;

    // 3. Extrude depth 10
    if (!click_button(win, "btnSketchExtrude", &err)) return false;
    if (!type_into(win, "editOpValue", "10", &err)) return false;
    if (!click_button(win, "btnOpOk", &err)) return false;

    const auto m1 = inspect_displayed_shape(win);
    if (!m1.has_occt_shape || !approx_rel(m1.volume_mm3, 24000.0)) {
        err = QString("After base extrude expected 24000.0 mm3, got %1 (occt=%2)").arg(m1.volume_mm3).arg(m1.has_occt_shape);
        return false;
    }

    // 4. Select top face and sketch two circles D=10 at (15,20) and (45,20)
    if (!click_viewport_world(win, 30.0, 20.0, 10.0, &err)) return false;
    if (!click_button(win, "btnCtxSketch", &err)) return false;

    // First circle: click on canvas to create undimensioned circle and check DOF == 3
    if (!click_button(win, "btnToolCircle", &err)) return false;
    if (!click_viewport_sketch(win, 15.0, 20.0, &err)) return false;
    if (!click_viewport_sketch(win, 20.0, 20.0, &err)) return false;
    if (auto* dof_lbl = win->findChild<QLabel*>("lblSketchDof")) {
        if (!dof_lbl->text().contains("3 DOF")) {
            err = QString("Undimensioned circle should report 3 DOF, got '%1'").arg(dof_lbl->text());
            return false;
        }
    } else {
        err = "lblSketchDof not found";
        return false;
    }
    // Type exact diameter 10 and center (15, 20)
    if (!type_into(win, "editCircleDia", "10", &err)) return false;
    if (!type_into(win, "editCircleX", "15", &err)) return false;
    if (!type_into(win, "editCircleY", "20", &err)) return false;
    if (!click_button(win, "btnSketchParamApply", &err)) return false;

    // Second circle: diameter 10 at (45, 20)
    if (!click_button(win, "btnToolCircle", &err)) return false;
    if (!type_into(win, "editCircleDia", "10", &err)) return false;
    if (!type_into(win, "editCircleX", "45", &err)) return false;
    if (!type_into(win, "editCircleY", "20", &err)) return false;
    if (!click_button(win, "btnSketchParamApply", &err)) return false;

    // 5. One Cut Through makes both holes
    if (!click_button(win, "btnSketchCut", &err)) return false;
    if (!click_button(win, "btnOpCutThrough", &err)) return false;
    if (!click_button(win, "btnOpOk", &err)) return false;

    const double exp_holes = 24000.0 - 2.0 * kPi * 25.0 * 10.0;
    const auto m2 = inspect_displayed_shape(win);
    if (!m2.has_occt_shape || !approx_rel(m2.volume_mm3, exp_holes)) {
        err = QString("After 2 through holes expected %1 mm3, got %2").arg(exp_holes, 0, 'f', 2).arg(m2.volume_mm3, 0, 'f', 2);
        return false;
    }

    // 6. Select all four vertical edges by touch (Multi-Select button, no Shift key!)
    if (!click_button(win, "btnCtxMultiSelect", &err)) return false;
    // Tap front-visible vertical edges
    if (!click_viewport_world(win, 60.0, 0.0, 5.0, &err)) return false;
    if (!click_viewport_world(win, 60.0, 40.0, 5.0, &err)) return false;
    if (!click_viewport_world(win, 0.0, 40.0, 5.0, &err)) return false;
    // Orbit around so the back edge (0,0,5) is front-and-center unobstructed, then tap it
    orbit_viewport(win, QPoint(920, 450), QPoint(520, 450));
    if (!click_viewport_world(win, 0.0, 0.0, 5.0, &err)) return false;

    // 7. Fillet R5
    if (!click_button(win, "btnCtxFillet", &err)) return false;
    if (!type_into(win, "editOpValue", "5", &err)) return false;
    if (!click_button(win, "btnOpOk", &err)) return false;

    return true;
}

} // namespace

class JourneyTests : public QObject {
    Q_OBJECT

private slots:
    void init() {
        clear_test_file_dialog_queue();
        set_test_messagebox_auto_button(0);
        reset_test_messagebox_count();
        // Isolate QSettings so test runs never touch the user's real recent-files list (R13)
        static QTemporaryDir g_settings_td;
        qputenv("TCAD_SETTINGS_DIR", (g_settings_td.path() + "/settings").toUtf8());
    }

    void J1_bracket_from_nothing() {
        QTemporaryDir td;
        qputenv("TCAD_AUTOSAVE_DIR", td.path().toUtf8());
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));
        pump(60);

        QVERIFY2(win->windowTitle().contains("TactileCAD"), "Window title must contain TactileCAD");
        QVERIFY2(must_find(win.get(), "btnStartNewSketch") != nullptr, "Missing first-run New Sketch button (D1)");
        QVERIFY2(must_find(win.get(), "btnStartOpen") != nullptr, "Missing first-run Open button");
        QVERIFY2(must_find(win.get(), "btnStartExamples") != nullptr, "Missing first-run Examples button");

        QString err;
        QVERIFY2(build_j1_bracket(win.get(), err), qPrintable(err));

        const double expected = (2400.0 - (4.0 - kPi) * 25.0) * 10.0 - 2.0 * kPi * 25.0 * 10.0; // 22214.60 mm3
        const auto m = inspect_displayed_shape(win.get());
        save_shot(win.get(), "J1_bracket.png");
        qInfo().noquote() << QString("[J1] volume=%1 mm3 (expected=%2 mm3)").arg(m.volume_mm3, 0, 'f', 2).arg(expected, 0, 'f', 2);
        QVERIFY2(m.has_occt_shape && m.valid, "Displayed shape is not a valid OCCT solid");
        QVERIFY2(approx_rel(m.volume_mm3, expected),
                 qPrintable(QString("J1 volume %1 != %2").arg(m.volume_mm3, 0, 'f', 2).arg(expected, 0, 'f', 2)));
    }

    void J2_triangle_and_open_profile() {
        QTemporaryDir td;
        qputenv("TCAD_AUTOSAVE_DIR", td.path().toUtf8());
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));
        pump(60);

        QString err;
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolLine", &err), qPrintable(err));

        // Draw two lines (open profile): (0,0) -> (30,0) -> (15,20)
        QVERIFY2(click_viewport_sketch(win.get(), 0.0, 0.0, &err), qPrintable(err));
        QVERIFY2(click_viewport_sketch(win.get(), 30.0, 0.0, &err), qPrintable(err));
        QVERIFY2(click_viewport_sketch(win.get(), 15.0, 20.0, &err), qPrintable(err));

        // Attempt to extrude open profile -> must be refused and gap shown
        auto* btn_ext = win->findChild<QPushButton*>("btnSketchExtrude");
        QVERIFY2(btn_ext != nullptr, "btnSketchExtrude missing");
        if (btn_ext->isEnabled()) {
            QTest::mouseClick(btn_ext, Qt::LeftButton);
            pump(40);
        }
        auto* err_lbl = win->findChild<QLabel*>("lblSketchGap");
        QVERIFY2(err_lbl != nullptr && err_lbl->isVisible() && err_lbl->text().contains("Open", Qt::CaseInsensitive),
                 "Open profile gap indicator not visible (J2)");
        save_shot(win.get(), "J2_open_gap.png");
        QVERIFY2(inspect_displayed_shape(win.get()).volume_mm3 < 1e-3, "Open profile must not extrude");

        // Close triangle by snapping 3rd line back to (0,0) (click slightly offset by 0.4 mm to test snap)
        QVERIFY2(click_viewport_sketch(win.get(), 0.4, 0.3, &err), qPrintable(err));

        QVERIFY2(click_button(win.get(), "btnSketchExtrude", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "8", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        const auto m = inspect_displayed_shape(win.get());
        save_shot(win.get(), "J2_triangle.png");
        qInfo().noquote() << QString("[J2] volume=%1 mm3 (expected=2400.00 mm3)").arg(m.volume_mm3, 0, 'f', 2);
        QVERIFY2(m.has_occt_shape && m.valid, "Triangle extrude did not produce valid OCCT solid (A1)");
        QVERIFY2(approx_rel(m.volume_mm3, 2400.0),
                 qPrintable(QString("J2 volume %1 != 2400.00").arg(m.volume_mm3, 0, 'f', 2)));
    }

    void J3_true_circle_pocket() {
        QTemporaryDir td;
        qputenv("TCAD_AUTOSAVE_DIR", td.path().toUtf8());
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));
        pump(60);

        QString err;
        // Base block 40 x 40 x 15 = 24000 mm3
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolRect", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchW", "40", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchH", "40", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchExtrude", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "15", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        const double v0 = inspect_displayed_shape(win.get()).volume_mm3;
        QVERIFY2(approx_rel(v0, 24000.0), "Base block volume mismatch");

        // Circular pocket diameter 12, depth 5 on top face
        QVERIFY2(click_viewport_world(win.get(), 20.0, 20.0, 15.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCtxSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolCircle", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleDia", "12", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleX", "20", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleY", "20", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchCut", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpCutBlind", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "5", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        const auto m = inspect_displayed_shape(win.get());
        const double removed = v0 - m.volume_mm3;
        const double exp_removed = kPi * 36.0 * 5.0; // 565.4867 mm3
        save_shot(win.get(), "J3_circle_pocket.png");
        qInfo().noquote() << QString("[J3] removed=%1 mm3 (expected=%2 mm3), cyl_faces=%3")
            .arg(removed, 0, 'f', 2).arg(exp_removed, 0, 'f', 2).arg(m.cylindrical_face_count);
        QVERIFY2(m.has_occt_shape && m.valid, "Invalid OCCT solid after circular pocket");
        QVERIFY2(approx_rel(removed, exp_removed),
                 qPrintable(QString("J3 removed %1 != %2 (B5 rounded square?)").arg(removed, 0, 'f', 2).arg(exp_removed, 0, 'f', 2)));
        QVERIFY2(m.cylindrical_face_count == 1,
                 qPrintable(QString("Expected 1 cylindrical face, got %1").arg(m.cylindrical_face_count)));
    }

    void J4_change_your_mind() {
        QTemporaryDir td;
        qputenv("TCAD_AUTOSAVE_DIR", td.path().toUtf8());
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));
        pump(60);

        QString err;
        QVERIFY2(build_j1_bracket(win.get(), err), qPrintable(err));

        // Open Feature Tree
        QVERIFY2(click_button(win.get(), "btnTreeToggle", &err), qPrintable(err));

        // Edit Extrude #1 depth: 10 -> 14
        QVERIFY2(click_button(win.get(), "btnFeatEdit_1", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "14", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        const double exp_h14 = (2400.0 - (4.0 - kPi) * 25.0) * 14.0 - 2.0 * kPi * 25.0 * 14.0;
        const auto m_h14 = inspect_displayed_shape(win.get());
        QVERIFY2(approx_rel(m_h14.volume_mm3, exp_h14),
                 qPrintable(QString("After depth 10->14 expected %1, got %2").arg(exp_h14, 0, 'f', 2).arg(m_h14.volume_mm3, 0, 'f', 2)));

        // Edit Sketch #1 width: 60 -> 70
        QVERIFY2(click_button(win.get(), "btnFeatEditSketch_1", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchW", "70", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchCommitEdit", &err), qPrintable(err));

        const double exp_w70 = (2800.0 - (4.0 - kPi) * 25.0) * 14.0 - 2.0 * kPi * 25.0 * 14.0; // 36700.44 mm3
        const auto m_w70 = inspect_displayed_shape(win.get());
        save_shot(win.get(), "J4_edited_bracket.png");
        qInfo().noquote() << QString("[J4] volume=%1 mm3 (expected=%2 mm3)").arg(m_w70.volume_mm3, 0, 'f', 2).arg(exp_w70, 0, 'f', 2);
        QVERIFY2(m_w70.has_occt_shape && m_w70.valid, "Invalid shape after sketch edit");
        QVERIFY2(approx_rel(m_w70.volume_mm3, exp_w70),
                 qPrintable(QString("J4 volume %1 != %2").arg(m_w70.volume_mm3, 0, 'f', 2).arg(exp_w70, 0, 'f', 2)));

        // Delete fillet (feature #3), undo, redo
        QVERIFY2(click_button(win.get(), "btnFeatDelete_3", &err), qPrintable(err));
        const double exp_nofil = 2800.0 * 14.0 - 2.0 * kPi * 25.0 * 14.0;
        QVERIFY2(approx_rel(inspect_displayed_shape(win.get()).volume_mm3, exp_nofil), "Delete fillet volume mismatch");

        QTest::keyClick(win.get(), Qt::Key_Z, Qt::ControlModifier);
        pump(50);
        QVERIFY2(approx_rel(inspect_displayed_shape(win.get()).volume_mm3, exp_w70), "Undo delete fillet failed");

        QTest::keyClick(win.get(), Qt::Key_Y, Qt::ControlModifier);
        pump(50);
        QVERIFY2(approx_rel(inspect_displayed_shape(win.get()).volume_mm3, exp_nofil), "Redo delete fillet failed");
    }

    void J5_push_pull_three_faces() {
        QTemporaryDir td;
        qputenv("TCAD_AUTOSAVE_DIR", td.path().toUtf8());
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));
        pump(60);

        QString err;
        // 60 x 40 x 12 block + 20 x 20 x 5 blind pocket centered at (30,20) => corners (20,10)-(40,30)
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolRect", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchW", "60", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchH", "40", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchExtrude", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "12", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        QVERIFY2(click_viewport_world(win.get(), 30.0, 20.0, 12.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCtxSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolRect", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchX", "20", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchY", "10", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchW", "20", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchH", "20", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchCut", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpCutBlind", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "5", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        QVERIFY2(approx_rel(inspect_displayed_shape(win.get()).volume_mm3, 26800.0), "Setup block+pocket mismatch");

        // 1) Top face pull +3 => 26800 + (2400-400)*3 = 32800
        QVERIFY2(click_viewport_world(win.get(), 10.0, 10.0, 12.0, &err), qPrintable(err));
        auto h_top = inspect_active_handle(win.get());
        QVERIFY2(h_top.visible && std::fabs(h_top.base_world[2] - 12.0) < 0.2 && h_top.normal_world[2] > 0.99,
                 "Handle does not sit on top face");
        QVERIFY2(click_button(win.get(), "btnCtxPushPull", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "3", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));
        QVERIFY2(approx_rel(inspect_displayed_shape(win.get()).volume_mm3, 32800.0), "Top face pull mismatch");

        // 2) Pocket floor push -2 (deeper by 2) => 32800 - 400*2 = 32000
        // Drag down to increase pitch so the 8mm-deep pocket floor is unobstructed
        orbit_viewport(win.get(), QPoint(720, 340), QPoint(720, 460));
        QVERIFY2(click_viewport_world(win.get(), 30.0, 20.0, 7.0, &err), qPrintable(err));
        auto h_flr = inspect_active_handle(win.get());
        QVERIFY2(h_flr.visible && std::fabs(h_flr.base_world[2] - 7.0) < 0.2 && h_flr.normal_world[2] > 0.99,
                 "Handle does not sit on pocket floor");
        QVERIFY2(click_button(win.get(), "btnCtxPushPull", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "-2", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));
        QVERIFY2(approx_rel(inspect_displayed_shape(win.get()).volume_mm3, 32000.0), "Pocket floor push mismatch");

        // 3) Side face (+X at x=60) pull +5 => 32000 + 40*15*5 = 35000
        orbit_viewport(win.get(), QPoint(720, 460), QPoint(720, 350));
        QVERIFY2(click_viewport_world(win.get(), 60.0, 20.0, 7.5, &err), qPrintable(err));
        auto h_side = inspect_active_handle(win.get());
        QVERIFY2(h_side.visible && std::fabs(h_side.base_world[0] - 60.0) < 0.2 && h_side.normal_world[0] > 0.99,
                 "Handle does not sit on +X side face (E7)");
        QVERIFY2(click_button(win.get(), "btnCtxPushPull", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "5", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));
        const auto m_end = inspect_displayed_shape(win.get());
        save_shot(win.get(), "J5_pushpull.png");
        qInfo().noquote() << QString("[J5] final volume=%1 mm3 (expected=35000.00 mm3), xmax=%2, zmax=%3")
            .arg(m_end.volume_mm3, 0, 'f', 2).arg(m_end.bbox_max[0], 0, 'f', 2).arg(m_end.bbox_max[2], 0, 'f', 2);
        QVERIFY2(approx_rel(m_end.volume_mm3, 35000.0), "Side face pull mismatch (B1)");
        // 4) Also test dragging the 3D push/pull handle directly on the +X side face
        QVERIFY2(click_viewport_world(win.get(), 65.0, 20.0, 7.5, &err), qPrintable(err));
        auto h_drag = inspect_active_handle(win.get());
        QVERIFY2(h_drag.visible, "Handle not visible before drag test");
        {
            auto* vp = must_find(win.get(), "cadViewport");
            const QPoint start = h_drag.tip_px;
            const QPoint dir = h_drag.tip_px - h_drag.base_px;
            const QPoint end = start + dir; // drag outward along handle normal
            QTest::mousePress(vp, Qt::LeftButton, Qt::NoModifier, start);
            pump(20);
            for (int i = 1; i <= 6; ++i) {
                QTest::mouseMove(vp, QPoint(start.x() + dir.x() * i / 6, start.y() + dir.y() * i / 6));
                pump(15);
            }
            QTest::mouseRelease(vp, Qt::LeftButton, Qt::NoModifier, end);
            pump(50);
        }
        const auto m_dragged = inspect_displayed_shape(win.get());
        QVERIFY2(m_dragged.volume_mm3 > m_end.volume_mm3 + 500.0 && std::fabs(m_dragged.bbox_max[2] - 15.0) < 0.05,
                 "Dragging side-face handle did not pull only the side face");
        qInfo().noquote() << QString("[J5] after handle drag: vol=%1 mm3, xmax=%2").arg(m_dragged.volume_mm3, 0, 'f', 2).arg(m_dragged.bbox_max[0], 0, 'f', 2);
    }

    void J6_selected_edges_fillet_chamfer_refusal() {
        QTemporaryDir td;
        qputenv("TCAD_AUTOSAVE_DIR", td.path().toUtf8());
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));
        pump(60);

        QString err;
        // 40 x 30 x 12 box = 14400 mm3
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolRect", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchW", "40", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchH", "30", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchExtrude", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "12", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        // Select ONLY ONE vertical edge (40, 0, 6) and fillet R5
        QVERIFY2(click_viewport_world(win.get(), 40.0, 0.0, 6.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCtxFillet", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "5", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        const double exp_fil = 14400.0 - (1.0 - kPi / 4.0) * 25.0 * 12.0; // 14335.62 mm3
        const auto mf = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[J6] single-edge fillet=%1 mm3 (expected=%2 mm3)").arg(mf.volume_mm3, 0, 'f', 2).arg(exp_fil, 0, 'f', 2);
        QVERIFY2(approx_rel(mf.volume_mm3, exp_fil), "Single-edge fillet volume mismatch (B3)");

        // Undo and repeat as chamfer C5
        QTest::keyClick(win.get(), Qt::Key_Z, Qt::ControlModifier);
        pump(50);
        QVERIFY2(click_viewport_world(win.get(), 40.0, 0.0, 6.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCtxChamfer", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "5", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        const double exp_ch = 14400.0 - 0.5 * 25.0 * 12.0; // 14250.00 mm3
        const auto mc = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[J6] single-edge chamfer=%1 mm3 (expected=%2 mm3)").arg(mc.volume_mm3, 0, 'f', 2).arg(exp_ch, 0, 'f', 2);
        QVERIFY2(approx_rel(mc.volume_mm3, exp_ch), "Single-edge chamfer volume mismatch");

        // Now request an oversized fillet R35 on another edge (> 30mm width!) -> must refuse with reason and leave part unchanged
        QVERIFY2(click_viewport_world(win.get(), 40.0, 30.0, 6.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCtxFillet", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "35", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        auto* err_banner = win->findChild<QLabel*>("lblErrorBanner");
        save_shot(win.get(), "J6_selected_edge.png");
        QVERIFY2(err_banner != nullptr && err_banner->isVisible() && !err_banner->text().isEmpty(),
                 "Oversized fillet was not refused with visible reason");
        QVERIFY2(approx_rel(inspect_displayed_shape(win.get()).volume_mm3, exp_ch),
                 "Oversized fillet modified the part instead of keeping last valid shape");
    }

    void J7_shell_current_part() {
        QTemporaryDir td;
        qputenv("TCAD_AUTOSAVE_DIR", td.path().toUtf8());
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));
        pump(60);

        QString err;
        // 50 x 30 x 20 box (distinct from 60x40x20 demo!)
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolRect", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchW", "50", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchH", "30", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchExtrude", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "20", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        // Select top face and shell wall = 2.5
        QVERIFY2(click_viewport_world(win.get(), 25.0, 15.0, 20.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCtxShell", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "2.5", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        const double expected = 50.0 * 30.0 * 20.0 - 45.0 * 25.0 * 17.5; // 10312.50 mm3
        const auto m = inspect_displayed_shape(win.get());
        save_shot(win.get(), "J7_shell.png");
        qInfo().noquote() << QString("[J7] shell volume=%1 mm3 (expected=%2 mm3), size=%3x%4x%5")
            .arg(m.volume_mm3, 0, 'f', 2).arg(expected, 0, 'f', 2)
            .arg(m.bbox_max[0] - m.bbox_min[0], 0, 'f', 1)
            .arg(m.bbox_max[1] - m.bbox_min[1], 0, 'f', 1)
            .arg(m.bbox_max[2] - m.bbox_min[2], 0, 'f', 1);
        QVERIFY2(m.has_occt_shape && m.valid, "Shell did not produce valid OCCT solid");
        QVERIFY2(std::fabs((m.bbox_max[0] - m.bbox_min[0]) - 50.0) < 0.1, "Part was replaced instead of shelled (A3)");
        QVERIFY2(approx_rel(m.volume_mm3, expected),
                 qPrintable(QString("J7 volume %1 != %2").arg(m.volume_mm3, 0, 'f', 2).arg(expected, 0, 'f', 2)));
    }

    void J8_measure_by_touch() {
        QTemporaryDir td;
        qputenv("TCAD_AUTOSAVE_DIR", td.path().toUtf8());
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));
        pump(60);

        QString err;
        QVERIFY2(build_j1_bracket(win.get(), err), qPrintable(err));

        // Snap back to ISO view so inner cylindrical hole walls are clearly visible
        QVERIFY2(click_button(win.get(), "btnIsoView", &err), qPrintable(err));

        // Enter Measure mode by button (no keyboard Shift!)
        QVERIFY2(click_button(win.get(), "btnMeasureMode", &err), qPrintable(err));
        auto* mlbl = win->findChild<QLabel*>("lblMeasureResult");
        QVERIFY2(mlbl != nullptr, "lblMeasureResult missing (B7)");

        // 1) Tap hole 1 visible inner wall (diameter 10.000 mm)
        // Orbit slightly steeper so the entire cylindrical wall of both Ø10 holes is wide open
        orbit_viewport(win.get(), QPoint(720, 360), QPoint(720, 440));
        QVERIFY2(click_viewport_world(win.get(), 15.0 - 4.0, 20.0 - 3.0, 5.0, &err), qPrintable(err));
        QVERIFY2(mlbl->text().contains("10.000"), qPrintable("Expected hole diameter 10.000, got: " + mlbl->text()));

        // 2) Tap hole 2 visible inner wall (NO Shift!) -> center-to-center 30.000 mm
        QVERIFY2(click_viewport_world(win.get(), 45.0 - 4.0, 20.0 - 3.0, 5.0, &err), qPrintable(err));
        save_shot(win.get(), "J8_measure.png");
        qInfo().noquote() << "[J8] hole-to-hole measure:" << mlbl->text();
        QVERIFY2(mlbl->text().contains("30.000"), qPrintable("Expected 30.000 mm between holes, got: " + mlbl->text()));

        // 3) Edge length: clear measure and tap straight top edge along y=40 (x from 5 to 55 => length 50.000 mm)
        QVERIFY2(click_button(win.get(), "btnMeasureClear", &err), qPrintable(err));
        QVERIFY2(click_viewport_world(win.get(), 30.0, 40.0, 10.0, &err), qPrintable(err));
        QVERIFY2(mlbl->text().contains("50.000"), qPrintable("Expected edge length 50.000 mm, got: " + mlbl->text()));

        // 4) Face-to-face angle: return to ISO so side faces are wide open, tap top face (z=10) and +Y side face (y=40) -> 90.00 deg
        QVERIFY2(click_button(win.get(), "btnIsoView", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnMeasureClear", &err), qPrintable(err));
        QVERIFY2(click_viewport_world(win.get(), 30.0, 20.0, 10.0, &err), qPrintable(err));
        QVERIFY2(click_viewport_world(win.get(), 30.0, 40.0, 5.0, &err), qPrintable(err));
        QVERIFY2(mlbl->text().contains("90.0"), qPrintable("Expected 90.0 deg angle, got: " + mlbl->text()));

        // 5) Face-to-face parallel distance: top face and bottom face -> 10.000 mm
        QVERIFY2(click_button(win.get(), "btnMeasureClear", &err), qPrintable(err));
        QVERIFY2(click_viewport_world(win.get(), 30.0, 20.0, 10.0, &err), qPrintable(err));
        orbit_viewport(win.get(), QPoint(720, 450), QPoint(720, 180));
        QVERIFY2(click_viewport_world(win.get(), 30.0, 20.0, 0.0, &err), qPrintable(err));
        QVERIFY2(mlbl->text().contains("10.000"), qPrintable("Expected face-to-face 10.000 mm, got: " + mlbl->text()));
    }

    void J9_files_dirty_autosave_corrupt() {
        QTemporaryDir td;
        qputenv("TCAD_AUTOSAVE_DIR", (td.path() + "/autosave").toUtf8());
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));
        pump(60);

        QString err;
        // Build 30 x 20 x 10 = 6000 mm3
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolRect", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchW", "30", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchH", "20", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchExtrude", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "10", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        // Modified marker must appear
        QVERIFY2(win->windowTitle().contains("*"), "Modified marker '*' missing from window title (A6)");

        // Save As
        const QString saved_path = td.path() + "/test_part.tcad";
        set_test_file_dialog_queue({saved_path});
        QVERIFY2(click_button(win.get(), "btnFileMenu", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSaveAs", &err), qPrintable(err));
        QVERIFY2(QFileInfo::exists(saved_path), "Saved .tcad file does not exist");
        QVERIFY2(!win->windowTitle().contains("*"), "Modified marker should clear after Save As");

        // Modify again and test Save (Ctrl+S) without prompting path
        QVERIFY2(click_button(win.get(), "btnTreeToggle", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnFeatEdit_1", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "12", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));
        QVERIFY2(win->windowTitle().contains("*"), "Modified marker missing after edit");

        QTest::keyClick(win.get(), Qt::Key_S, Qt::ControlModifier);
        pump(50);
        QVERIFY2(!win->windowTitle().contains("*"), "Ctrl+S did not clear modified marker");
        const double v_saved = inspect_displayed_shape(win.get()).volume_mm3;
        QVERIFY2(approx_rel(v_saved, 7200.0), "Saved edited volume mismatch");

        // Modify once more -> test unsaved prompt on New (Cancel preserves part)
        QVERIFY2(click_button(win.get(), "btnFeatEdit_1", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "15", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));
        QVERIFY2(approx_rel(inspect_displayed_shape(win.get()).volume_mm3, 9000.0), "Second edit mismatch");

        reset_test_messagebox_count();
        set_test_messagebox_auto_button(QMessageBox::Cancel);
        QTest::keyClick(win.get(), Qt::Key_N, Qt::ControlModifier);
        pump(40);
        QVERIFY2(last_test_messagebox_count() > 0, "Unsaved-changes prompt did not fire on Ctrl+N (A6)");
        QVERIFY2(approx_rel(inspect_displayed_shape(win.get()).volume_mm3, 9000.0), "Cancel on prompt still cleared part");

        // Wait for autosave file to be written, then simulate fresh launch recovery
        pump(2200);
        {
            std::unique_ptr<QMainWindow> win2(create_studio_window(true));
            win2->resize(1280, 800);
            win2->show();
            QVERIFY(QTest::qWaitForWindowExposed(win2.get()));
            pump(60);
            QVERIFY2(click_button(win2.get(), "btnRecoverAutosave", &err), qPrintable("Autosave recovery missing: " + err));
            QVERIFY2(approx_rel(inspect_displayed_shape(win2.get()).volume_mm3, 9000.0), "Recovered autosave volume mismatch");
            set_test_messagebox_auto_button(QMessageBox::Discard);
            win2->close();
        }

        // Open saved file (Discard current unsaved edits)
        set_test_messagebox_auto_button(QMessageBox::Discard);
        set_test_file_dialog_queue({saved_path});
        QTest::keyClick(win.get(), Qt::Key_O, Qt::ControlModifier);
        pump(60);
        QVERIFY2(approx_rel(inspect_displayed_shape(win.get()).volume_mm3, 7200.0), "Reopened .tcad volume mismatch");

        // Corrupt files must give a clear error and leave current part (7200 mm3) untouched!
        const QString empty_path = td.path() + "/empty.tcad";
        { QFile f(empty_path); QVERIFY(f.open(QIODevice::WriteOnly)); }

        const QString trunc_path = td.path() + "/truncated_zip.tcad";
        {
            QFile src(saved_path); QVERIFY(src.open(QIODevice::ReadOnly));
            const QByteArray raw = src.read(80);
            QFile dst(trunc_path); QVERIFY(dst.open(QIODevice::WriteOnly)); dst.write(raw);
        }

        const QString corrupt_path = audit_dir() + "/corrupt.tcad";
        for (const QString& bad : {corrupt_path, empty_path, trunc_path}) {
            set_test_file_dialog_queue({bad});
            QVERIFY2(click_button(win.get(), "btnFileMenu", &err), qPrintable(err));
            QVERIFY2(click_button(win.get(), "btnOpenFile", &err), qPrintable(err));
            auto* eb = win->findChild<QLabel*>("lblErrorBanner");
            QVERIFY2(eb != nullptr && eb->isVisible() && !eb->text().isEmpty(),
                     qPrintable("No error message shown for corrupt file: " + bad));
            QVERIFY2(approx_rel(inspect_displayed_shape(win.get()).volume_mm3, 7200.0),
                     qPrintable("Corrupt file modified current part: " + bad));
        }
    }

    void J10_step_import_and_export() {
        QTemporaryDir td;
        qputenv("TCAD_AUTOSAVE_DIR", (td.path() + "/autosave").toUtf8());
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));
        pump(60);

        const QString ref_step = audit_dir() + "/ref_box.step";
        QVERIFY2(QFileInfo::exists(ref_step), qPrintable("ref_box.step missing at " + ref_step));

        QString err;
        set_test_file_dialog_queue({ref_step});
        QVERIFY2(click_button(win.get(), "btnFileMenu", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnImportStep", &err), qPrintable(err));

        const auto m_imp = inspect_displayed_shape(win.get());
        QVERIFY2(m_imp.has_occt_shape && m_imp.valid && m_imp.volume_mm3 > 100.0,
                 "Import of ref_box.step failed (D5)");

        // Cut a diameter-8 through hole on the flat inner floor of ref_box.step (a hollow shelled box)
        const double cx = 0.5 * (m_imp.bbox_min[0] + m_imp.bbox_max[0]);
        const double cy = 0.5 * (m_imp.bbox_min[1] + m_imp.bbox_max[1]);
        const double zfloor = m_imp.bbox_min[2] + 2.5;
        orbit_viewport(win.get(), QPoint(720, 320), QPoint(720, 450));
        QVERIFY2(click_viewport_world(win.get(), cx, cy, zfloor, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCtxSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolCircle", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleDia", "8", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleX", QString::number(cx, 'f', 2), &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleY", QString::number(cy, 'f', 2), &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchCut", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpCutThrough", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        const auto m_cut = inspect_displayed_shape(win.get());
        save_shot(win.get(), "J10_step_import_cut.png");
        QVERIFY2(m_cut.valid && m_cut.volume_mm3 < m_imp.volume_mm3 - 10.0,
                 "Cutting hole in imported STEP failed (D6)");

        // Save, New, Reopen -> both features remain
        const QString step_proj = td.path() + "/step_with_hole.tcad";
        set_test_file_dialog_queue({step_proj});
        QVERIFY2(click_button(win.get(), "btnFileMenu", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSaveAs", &err), qPrintable(err));

        set_test_messagebox_auto_button(QMessageBox::Discard);
        QTest::keyClick(win.get(), Qt::Key_N, Qt::ControlModifier);
        pump(40);
        set_test_file_dialog_queue({step_proj});
        QTest::keyClick(win.get(), Qt::Key_O, Qt::ControlModifier);
        pump(60);
        const auto m_reopen = inspect_displayed_shape(win.get());
        QVERIFY2(approx_rel(m_reopen.volume_mm3, m_cut.volume_mm3),
                 "Reopened STEP+hole .tcad volume mismatch");

        // Now build J1, export STEP, read back with OCCT
        set_test_messagebox_auto_button(QMessageBox::Discard);
        QTest::keyClick(win.get(), Qt::Key_N, Qt::ControlModifier);
        pump(40);
        QVERIFY2(build_j1_bracket(win.get(), err), qPrintable(err));
        const QString j1_step = td.path() + "/j1_bracket.step";
        set_test_file_dialog_queue({j1_step});
        QVERIFY2(click_button(win.get(), "btnFileMenu", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnExportStep", &err), qPrintable(err));
        QVERIFY2(QFileInfo::exists(j1_step), "Exported J1 STEP file missing");

#ifdef TCAD_HAS_OCCT
        tcad_occt_report_t rep{};
        const int32_t rc = tcad_occt_verify_step_file(j1_step.toStdString().c_str(), 0.05, &rep, nullptr);
        const double expected = (2400.0 - (4.0 - kPi) * 25.0) * 10.0 - 2.0 * kPi * 25.0 * 10.0;
        qInfo().noquote() << QString("[J10] J1 STEP readback: rc=%1 solids=%2 valid=%3 vol=%4 mm3")
            .arg(rc).arg(rep.solid_count).arg(rep.shape_valid_analyzer).arg(rep.volume_mm3, 0, 'f', 2);
        QVERIFY2(rc == 0 && rep.solid_count == 1 && rep.shape_valid_analyzer == 1,
                 "Exported J1 STEP is not one valid solid");
        QVERIFY2(approx_rel(rep.volume_mm3, expected), "Exported J1 STEP volume mismatch");
#endif
    }

    void J11_layout_invariants() {
        QTemporaryDir td;
        qputenv("TCAD_AUTOSAVE_DIR", (td.path() + "/autosave").toUtf8());
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));
        pump(60);

        QString err;
        // Build a simple part so face selection / tree / numpad all have geometry
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolRect", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchW", "60", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchH", "40", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchExtrude", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "15", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        const std::vector<QSize> sizes = {{390, 844}, {844, 390}, {820, 900}, {1440, 900}};
        const QStringList hud_panel_names = {
            "topBar", "utilBar", "contextBar", "sketchBar", "sketchParamBar",
            "opPanel", "inspectorDrawer", "numpadPanel", "measurePanel", "viewcubeWrap", "statusPill"
        };

        auto check_layout = [&](const QString& tag) -> bool {
            pump(45);
            const QRect win_rect = win->rect();

            // 1. Check no two visible top-level HUD panels overlap and none exceed window bounds
            std::vector<std::pair<QString, QRect>> panels;
            for (const auto& pn : hud_panel_names) {
                if (auto* w = win->findChild<QWidget*>(pn)) {
                    if (!w->isVisible()) continue;
                    const QRect r(w->mapTo(win.get(), QPoint(0, 0)), w->size());
                    if (!win_rect.contains(r)) {
                        err = QString("[%1] Panel %2 (%3,%4 %5x%6) clipped outside %7x%8")
                            .arg(tag, pn).arg(r.x()).arg(r.y()).arg(r.width()).arg(r.height())
                            .arg(win_rect.width()).arg(win_rect.height());
                        return false;
                    }
                    for (const auto& [other_n, other_r] : panels) {
                        if (r.intersects(other_r)) {
                            err = QString("[%1] Panel %2 overlaps %3").arg(tag, pn, other_n);
                            return false;
                        }
                    }
                    panels.emplace_back(pn, r);
                }
            }

            // 2. Check every visible QPushButton has >= 44px target height (and >=44px width), body font >= 13px, not clipped
            for (auto* btn : win->findChildren<QPushButton*>()) {
                if (!btn->isVisible()) continue;
                const QRect r(btn->mapTo(win.get(), QPoint(0, 0)), btn->size());
                if (!win_rect.contains(r)) {
                    err = QString("[%1] Button %2 clipped outside window").arg(tag, btn->objectName());
                    return false;
                }
                if (btn->height() < 44 || btn->width() < 44) {
                    err = QString("[%1] Button %2 (%3) target %4x%5 < 44px (E9)")
                        .arg(tag, btn->objectName(), btn->text()).arg(btn->width()).arg(btn->height());
                    return false;
                }
                const QString btxt = btn->text().trimmed();
                if (!btxt.isEmpty()) {
                    const QFontMetrics fm(btn->font());
                    const int iw = btn->icon().isNull() ? 0 : (btn->iconSize().width() + 6);
                    const int need = std::max(fm.horizontalAdvance(btxt) + iw + 18, btn->sizeHint().width());
                    if (need > btn->width() + 1) {
                        err = QString("[%1] Button %2 ('%3') text clipped: needed=%4px > width=%5px (R6)")
                            .arg(tag, btn->objectName(), btxt).arg(need).arg(btn->width());
                        return false;
                    }
                }
                const int px = btn->fontInfo().pixelSize();
                if (px > 0 && px < 13) {
                    err = QString("[%1] Button %2 font %3px < 13px (E9)").arg(tag, btn->objectName()).arg(px);
                    return false;
                }
            }
            for (auto* lbl : win->findChildren<QLabel*>()) {
                if (!lbl->isVisible() || lbl->text().isEmpty()) continue;
                const int px = lbl->fontInfo().pixelSize();
                if (px > 0 && px < 13) {
                    err = QString("[%1] Label %2 font %3px < 13px (E9)").arg(tag, lbl->objectName()).arg(px);
                    return false;
                }
            }
            return true;
        };

        for (const QSize& sz : sizes) {
            win->resize(sz);
            pump(50);
            const QString sz_tag = QString("%1x%2").arg(sz.width()).arg(sz.height());

            // State 1: idle
            QVERIFY2(check_layout(sz_tag + "_idle"), qPrintable(err));

            // State 2: face selected
            QVERIFY2(click_viewport_world(win.get(), 30.0, 20.0, 15.0, &err), qPrintable(err));
            QVERIFY2(check_layout(sz_tag + "_face"), qPrintable(err));

            // State 3: sketching (verify extra tools behind More)
            QVERIFY2(click_button(win.get(), "btnCtxSketch", &err), qPrintable(err));
            QVERIFY2(must_find(win.get(), "btnSketchMore") != nullptr && must_find(win.get(), "btnSketchMore")->isVisible(),
                     "btnSketchMore missing in sketch mode");
            QVERIFY2(check_layout(sz_tag + "_sketch"), qPrintable(err));
            if (sz == QSize(390, 844) || sz == QSize(844, 390)) save_shot(win.get(), "J11_" + sz_tag + "_sketch.png");
            QTest::keyClick(win.get(), Qt::Key_Escape);
            pump(40);

            // State 4: tree open (verify part refits inside free canvas)
            QVERIFY2(click_button(win.get(), "btnTreeToggle", &err), qPrintable(err));
            QVERIFY2(check_layout(sz_tag + "_tree"), qPrintable(err));
            if (auto* tree = must_find(win.get(), "inspectorDrawer")) {
                const QRect tr(tree->mapTo(win.get(), QPoint(0, 0)), tree->size());
                if (auto cp = project_world_to_viewport(win.get(), 30.0, 20.0, 7.5)) {
                    QVERIFY2(!tr.contains(*cp), qPrintable(sz_tag + " part center covered by Feature Tree (E4)"));
                }
            }
            if (sz == QSize(1440, 900) || sz == QSize(820, 900)) save_shot(win.get(), "J11_" + sz_tag + "_tree.png");
            QVERIFY2(click_button(win.get(), "btnTreeToggle", &err), qPrintable(err));

            // State 5: numpad open
            QVERIFY2(click_viewport_world(win.get(), 30.0, 20.0, 15.0, &err), qPrintable(err));
            QVERIFY2(click_button(win.get(), "btnCtxPushPull", &err), qPrintable(err));
            if (auto* np_btn = win->findChild<QPushButton*>("btnOpenNumpad")) {
                if (np_btn->isVisible()) { QTest::mouseClick(np_btn, Qt::LeftButton); pump(40); }
            }
            QVERIFY2(check_layout(sz_tag + "_numpad"), qPrintable(err));
            if (sz == QSize(390, 844) || sz == QSize(820, 900)) save_shot(win.get(), "J11_" + sz_tag + "_numpad.png");
            QTest::keyClick(win.get(), Qt::Key_Escape);
            pump(40);
            QTest::keyClick(win.get(), Qt::Key_Escape);
            pump(40);
        }
    }

    void J12_recover_orbit_esc_shortcuts() {
        QTemporaryDir td;
        qputenv("TCAD_AUTOSAVE_DIR", (td.path() + "/autosave").toUtf8());
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));
        pump(60);

        QString err;
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolRect", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchW", "50", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchH", "40", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchExtrude", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "10", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        // Tap top face, then immediately orbit starting from the exact same point (E1)
        auto pt = project_world_to_viewport(win.get(), 25.0, 20.0, 10.0);
        QVERIFY(pt.has_value());
        auto* vp = must_find(win.get(), "cadViewport");
        QTest::mouseClick(vp, Qt::LeftButton, Qt::NoModifier, *pt);
        pump(40);
        orbit_viewport(win.get(), *pt, QPoint(pt->x() + 140, pt->y() - 60));
        pump(50);

        QVERIFY2(must_find(win.get(), "topBar")->isVisible(), "topBar vanished after tap+orbit (E1)");
        QVERIFY2(must_find(win.get(), "utilBar")->isVisible(), "utilBar vanished after tap+orbit (E1)");
        QVERIFY2(must_find(win.get(), "contextBar")->isVisible(), "contextBar vanished after tap+orbit (E1)");

        // Esc leaves Sketch mode
        QVERIFY2(click_viewport_world(win.get(), 25.0, 20.0, 10.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCtxSketch", &err), qPrintable(err));
        QVERIFY(must_find(win.get(), "sketchBar")->isVisible());
        QTest::keyClick(win.get(), Qt::Key_Escape);
        pump(40);
        QVERIFY2(!must_find(win.get(), "sketchBar")->isVisible(), "Esc did not exit sketch mode (D7)");

        // Visible Cancel leaves Sketch mode too
        QVERIFY2(click_viewport_world(win.get(), 25.0, 20.0, 10.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCtxSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchCancel", &err), qPrintable(err));
        QVERIFY2(!must_find(win.get(), "sketchBar")->isVisible(), "Cancel button did not exit sketch mode");

        // Ctrl+Z / Ctrl+Y
        QTest::keyClick(win.get(), Qt::Key_Z, Qt::ControlModifier);
        pump(40);
        QVERIFY2(inspect_displayed_shape(win.get()).volume_mm3 < 1e-3, "Ctrl+Z did not undo extrude (D7)");
        QTest::keyClick(win.get(), Qt::Key_Y, Qt::ControlModifier);
        pump(40);
        QVERIFY2(approx_rel(inspect_displayed_shape(win.get()).volume_mm3, 20000.0), "Ctrl+Y did not redo extrude (D7)");
    }

    void J13_standalone_startup_clean_path() {
        const QString exe = QCoreApplication::applicationDirPath() + "/tcad-studio.exe";
        QVERIFY2(QFileInfo::exists(exe), qPrintable("tcad-studio.exe missing at " + exe));

        QProcess proc;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        // Strip MSYS2/UCRT64/Qt paths so only normal Windows system PATH remains (reproduces Explorer / fresh PowerShell)
        env.insert("PATH", "C:\\Windows\\System32;C:\\Windows;C:\\Windows\\System32\\Wbem");
        proc.setProcessEnvironment(env);
        proc.start(exe, {"--self-check-startup"});
        QVERIFY2(proc.waitForStarted(5000), "Failed to start tcad-studio.exe");
        QVERIFY2(proc.waitForFinished(15000), "tcad-studio.exe hung during startup check");
        const int code = proc.exitCode();
        qInfo().noquote() << QString("[J13] exitCode=0x%1 stdout=%2")
            .arg(static_cast<quint32>(code), 8, 16, QChar('0'))
            .arg(QString::fromUtf8(proc.readAllStandardOutput()).trimmed());
        QVERIFY2(proc.exitStatus() == QProcess::NormalExit && code == 0,
                 qPrintable(QString("tcad-studio.exe failed with clean PATH: exit=0x%1 (F1)")
                            .arg(static_cast<quint32>(code), 8, 16, QChar('0'))));
    }
};

QTEST_MAIN(JourneyTests)
#include "test_journeys.moc"
