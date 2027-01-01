// TactileCAD Studio Phase 4 Acceptance & Regression Suite (S1-S12)
// Exercises real StudioWindow widgets via mouse, keyboard, and built-in touch keypad events.

#include "studio_window_api.hpp"

#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFontMetrics>
#include <QFrame>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMessageBox>
#include <QPushButton>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include <cmath>
#include <map>
#include <memory>
#include <vector>

using namespace tcad_studio;

namespace {

constexpr double kPi = 3.14159265358979323846;

bool approx_rel(double actual, double expected, double tol = 0.0002) {
    if (std::fabs(expected) < 1e-6) return std::fabs(actual) < 1e-3;
    return std::fabs(actual - expected) <= std::fabs(expected) * tol;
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

void pump_ready(int ms = 25) {
    QApplication::processEvents();
    QTest::qWait(ms);
    QApplication::processEvents();
}

QWidget* must_find(QWidget* root, const char* obj_name) {
    return root ? root->findChild<QWidget*>(QString::fromLatin1(obj_name)) : nullptr;
}

bool click_button(QWidget* root, const char* obj_name, QString* err = nullptr) {
    QPushButton* btn = nullptr;
    const bool ready = wait_until([&]() {
        btn = root ? root->findChild<QPushButton*>(QString::fromLatin1(obj_name)) : nullptr;
        return btn && btn->isVisible() && btn->isEnabled();
    }, 1500);
    if (!ready || !btn) {
        btn = root ? root->findChild<QPushButton*>(QString::fromLatin1(obj_name)) : nullptr;
        if (err) {
            if (!btn) *err = QString("Widget not found: %1").arg(obj_name);
            else if (!btn->isVisible()) *err = QString("Button not visible: %1").arg(obj_name);
            else *err = QString("Button disabled: %1").arg(obj_name);
        }
        return false;
    }
    QTest::mouseClick(btn, Qt::LeftButton, Qt::NoModifier, btn->rect().center());
    pump_ready(20);
    return true;
}

bool type_into(QWidget* root, const char* obj_name, const QString& text, QString* err = nullptr) {
    QLineEdit* ed = nullptr;
    const bool ready = wait_until([&]() {
        ed = root ? root->findChild<QLineEdit*>(QString::fromLatin1(obj_name)) : nullptr;
        return ed && ed->isVisible() && ed->isEnabled();
    }, 1500);
    if (!ready || !ed) {
        if (err) *err = QString("LineEdit not ready: %1").arg(obj_name);
        return false;
    }
    ed->setFocus();
    ed->selectAll();
    QTest::keyClick(ed, Qt::Key_Backspace);
    QTest::keyClicks(ed, text);
    pump_ready(15);
    return true;
}

bool click_viewport_world(QMainWindow* win, double x, double y, double z, QString* err = nullptr) {
    auto* vp = must_find(win, "cadViewport");
    if (!vp) { if (err) *err = "cadViewport not found"; return false; }
    const auto pt = project_world_to_viewport(win, x, y, z);
    if (!pt) { if (err) *err = "Failed to project world point"; return false; }
    QTest::mouseClick(vp, Qt::LeftButton, Qt::NoModifier, *pt);
    pump_ready(25);
    return true;
}

bool drag_viewport_px(QWidget* vp, QPoint from, QPoint to, int steps = 8) {
    if (!vp) return false;
    QTest::mousePress(vp, Qt::LeftButton, Qt::NoModifier, from);
    QApplication::processEvents();
    for (int i = 1; i <= steps; ++i) {
        const QPoint p = from + (to - from) * i / steps;
        QMouseEvent mv(QEvent::MouseMove, QPointF(p), vp->mapToGlobal(p),
                       Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(vp, &mv);
        QApplication::processEvents();
    }
    QTest::mouseRelease(vp, Qt::LeftButton, Qt::NoModifier, to);
    pump_ready(25);
    return true;
}

bool drag_sketch_uv(QMainWindow* win, double u0, double v0, double u1, double v1, QString* err = nullptr) {
    auto* vp = must_find(win, "cadViewport");
    if (!vp) { if (err) *err = "cadViewport not found"; return false; }
    const auto p0 = project_sketch_to_viewport(win, u0, v0);
    const auto p1 = project_sketch_to_viewport(win, u1, v1);
    if (!p0 || !p1) { if (err) *err = "Failed to project sketch drag points"; return false; }
    return drag_viewport_px(vp, *p0, *p1, 10);
}

bool click_sketch_uv(QMainWindow* win, double u, double v, QString* err = nullptr) {
    auto* vp = must_find(win, "cadViewport");
    if (!vp) { if (err) *err = "cadViewport not found"; return false; }
    const auto p = project_sketch_to_viewport(win, u, v);
    if (!p) { if (err) *err = "Failed to project sketch point"; return false; }
    QTest::mouseClick(vp, Qt::LeftButton, Qt::NoModifier, *p);
    pump_ready(20);
    return true;
}

void save_p4_shot(QMainWindow* win, const QString& filename) {
    if (qEnvironmentVariable("TCAD_SAVE_PHASE4_SHOTS") != "1") return;
    const QString env = qEnvironmentVariable("TCAD_TEST_OUT");
    const QString base = env.isEmpty() ? QCoreApplication::applicationDirPath() + "/test-output" : env;
    const QString dir = base + "/phase4_shots";
    QDir().mkpath(dir);
    pump_ready(35);
    win->grab().save(dir + "/" + filename);
}

bool make_box(QMainWindow* win, double w, double d, double h, QString& err) {
    if (!click_button(win, "btnStartNewSketch", &err)) return false;
    if (!click_button(win, "btnToolRect", &err)) return false;
    if (!type_into(win, "editSketchX", "0", &err)) return false;
    if (!type_into(win, "editSketchY", "0", &err)) return false;
    if (!type_into(win, "editSketchW", QString::number(w, 'g', 6), &err)) return false;
    if (!type_into(win, "editSketchH", QString::number(d, 'g', 6), &err)) return false;
    if (!click_button(win, "btnSketchParamApply", &err)) return false;
    if (!click_button(win, "btnSketchExtrude", &err)) return false;
    if (!type_into(win, "editOpValue", QString::number(h, 'g', 6), &err)) return false;
    if (!click_button(win, "btnOpOk", &err)) return false;
    return wait_until([&]() { return inspect_displayed_shape(win).has_occt_shape; }, 1500);
}

bool add_rect_in_sketch(QMainWindow* win, double x, double y, double w, double h, QString& err) {
    if (!click_button(win, "btnToolRect", &err)) return false;
    if (!type_into(win, "editSketchX", QString::number(x, 'g', 6), &err)) return false;
    if (!type_into(win, "editSketchY", QString::number(y, 'g', 6), &err)) return false;
    if (!type_into(win, "editSketchW", QString::number(w, 'g', 6), &err)) return false;
    if (!type_into(win, "editSketchH", QString::number(h, 'g', 6), &err)) return false;
    return click_button(win, "btnSketchParamApply", &err);
}

bool add_circle_in_sketch(QMainWindow* win, double dia, double cx, double cy, QString& err) {
    if (!click_button(win, "btnToolCircle", &err)) return false;
    if (!type_into(win, "editCircleDia", QString::number(dia, 'g', 6), &err)) return false;
    if (!type_into(win, "editCircleX", QString::number(cx, 'g', 6), &err)) return false;
    if (!type_into(win, "editCircleY", QString::number(cy, 'g', 6), &err)) return false;
    return click_button(win, "btnSketchParamApply", &err);
}

bool check_no_panel_overlap(QMainWindow* win, const QString& tag, QString& err_out) {
    const QRect win_rc = win->rect();
    const QStringList panel_names = {
        "topBar", "utilBar", "contextBar", "sketchBar", "statusPill",
        "sketchParamBar", "opPanel", "numpadPanel", "measurePanel",
        "inspectorDrawer", "viewcubeWrap", "emptyPartOverlay", "constraintBar",
        "linearPatternPanel", "circularPatternPanel", "mirrorPanel", "revolvePanel",
        "recoveryBanner", "errorFrame"
    };
    std::vector<std::pair<QString, QRect>> panels;
    for (const auto& nm : panel_names) {
        auto* w = win->findChild<QWidget*>(nm);
        if (!w || !w->isVisible()) continue;
        const QPoint tl = w->mapTo(win, QPoint(0, 0));
        const QRect r(tl, w->size());
        if (r.left() < -1 || r.top() < -1 || r.right() > win_rc.right() + 2 || r.bottom() > win_rc.bottom() + 2) {
            err_out = QString("[%1] Panel %2 clipped outside %3x%4: (%5,%6 %7x%8)")
                          .arg(tag, nm).arg(win_rc.width()).arg(win_rc.height())
                          .arg(r.x()).arg(r.y()).arg(r.width()).arg(r.height());
            return false;
        }
        panels.push_back({nm, r});
    }
    for (size_t i = 0; i < panels.size(); ++i) {
        for (size_t j = i + 1; j < panels.size(); ++j) {
            const QRect inter = panels[i].second.intersected(panels[j].second);
            if (inter.width() > 2 && inter.height() > 2) {
                err_out = QString("[%1] Panels %2 and %3 overlap by %4x%5")
                              .arg(tag, panels[i].first, panels[j].first)
                              .arg(inter.width()).arg(inter.height());
                return false;
            }
        }
    }
    return true;
}

struct IsolatedEnv {
    QTemporaryDir td;
    IsolatedEnv() {
        qputenv("TCAD_AUTOSAVE_DIR", (td.path() + "/autosave").toUtf8());
        qputenv("TCAD_SETTINGS_DIR", (td.path() + "/settings").toUtf8());
    }
};

} // namespace

class Phase4Tests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        qputenv("QT_ENABLE_HIGHDPI_SCALING", "1");
    }

    void cleanupTestCase() {
        clear_test_file_dialog_queue();
        set_test_messagebox_auto_button(0);
    }

    // S1: Block 90x35x12, nothing selected -> Sketch on base plane (z=0), circle D5 at (10,8)
    // Cut Through = 37564.38 mm3; Cut depth 5 = 37701.83 mm3; Flip button present and lead-in never counts as removal.
    void S1_base_plane_cut_direction_and_flip() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err;
        QVERIFY2(make_box(win.get(), 90.0, 35.0, 12.0, err), qPrintable(err));
        const double v_block = 90.0 * 35.0 * 12.0; // 37800.00

        // Nothing selected -> Sketch opens on base XY plane (z=0)
        QVERIFY2(click_button(win.get(), "btnCtxSketch", &err), qPrintable(err));
        QVERIFY2(add_circle_in_sketch(win.get(), 5.0, 10.0, 8.0, err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchCut", &err), qPrintable(err));
        auto* flip_btn = win->findChild<QPushButton*>("btnOpFlip");
        QVERIFY2(flip_btn && flip_btn->isVisible(), "S1: Extrude/Cut panel missing Flip direction button (btnOpFlip)");
        QVERIFY2(click_button(win.get(), "btnOpCutThrough", &err), qPrintable(err));
        save_p4_shot(win.get(), "S1_cut_direction_preview.png");
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        const double exp_thru = v_block - kPi * 6.25 * 12.0; // 37564.38
        const auto m_thru = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[S1] base-plane Cut Through vol=%1 mm3 (expected=%2)")
                                 .arg(m_thru.volume_mm3, 0, 'f', 2).arg(exp_thru, 0, 'f', 2);
        QVERIFY2(m_thru.valid && approx_rel(m_thru.volume_mm3, exp_thru),
                 qPrintable(QString("S1 Cut Through vol=%1 != %2").arg(m_thru.volume_mm3, 0, 'f', 2).arg(exp_thru, 0, 'f', 2)));

        // Undo -> base-plane Cut depth 5 -> 37701.83 mm3
        QVERIFY2(click_button(win.get(), "btnUndo", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCtxSketch", &err), qPrintable(err));
        QVERIFY2(add_circle_in_sketch(win.get(), 5.0, 10.0, 8.0, err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchCut", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "5", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        const double exp_d5 = v_block - kPi * 6.25 * 5.0; // 37701.83
        const auto m_d5 = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[S1] base-plane Cut 5mm vol=%1 mm3 (expected=%2)")
                                 .arg(m_d5.volume_mm3, 0, 'f', 2).arg(exp_d5, 0, 'f', 2);
        QVERIFY2(m_d5.valid && approx_rel(m_d5.volume_mm3, exp_d5),
                 qPrintable(QString("S1 Cut 5 vol=%1 != %2").arg(m_d5.volume_mm3, 0, 'f', 2).arg(exp_d5, 0, 'f', 2)));

        // Flip cut AWAY from solid -> lead-in must NOT count as removal; feature MUST FAIL and preserve block volume!
        QVERIFY2(click_button(win.get(), "btnUndo", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCtxSketch", &err), qPrintable(err));
        QVERIFY2(add_circle_in_sketch(win.get(), 5.0, 10.0, 8.0, err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchCut", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpFlip", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "5", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));
        const auto m_away = inspect_displayed_shape(win.get());
        auto* eb = win->findChild<QLabel*>("lblErrorBanner");
        qInfo().noquote() << QString("[S1] flipped-away cut vol=%1 (block=%2) err='%3'")
                                 .arg(m_away.volume_mm3, 0, 'f', 2).arg(v_block, 0, 'f', 2)
                                 .arg(eb ? eb->text() : "");
        QVERIFY2(eb && eb->isVisible() && !eb->text().isEmpty(), "S1: Cut flipped away from solid was accepted via lead-in");
        QVERIFY2(approx_rel(m_away.volume_mm3, v_block), "S1: Cut flipped away removed lead-in dent material");
    }

    // S2: Hole inside shared area of overlapping shapes (all 4 reproduced cases + crossing-outline case)
    void S2_hole_inside_overlapping_groups() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));
        QString err;
        set_test_messagebox_auto_button(QMessageBox::Discard);

        // Case 1: Rect 50x30 at (0,0), Circle D24 at (50,15), Circle D6 at (45,15), extrude 7 -> 11885.44 mm3
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(add_rect_in_sketch(win.get(), 0, 0, 50, 30, err), qPrintable(err));
        QVERIFY2(add_circle_in_sketch(win.get(), 24, 50, 15, err), qPrintable(err));
        QVERIFY2(add_circle_in_sketch(win.get(), 6, 45, 15, err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchExtrude", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "7", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));
        const auto m1 = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[S2-1] rect+D24+D6@45 vol=%1 mm3 (expected=11885.44)").arg(m1.volume_mm3, 0, 'f', 2);
        save_p4_shot(win.get(), "S2_case1_hole_in_shared.png");
        QVERIFY2(m1.valid && approx_rel(m1.volume_mm3, 11885.44),
                 qPrintable(QString("S2-1 vol=%1 != 11885.44").arg(m1.volume_mm3, 0, 'f', 2)));

        // Case 2: Circles D30 at (0,0) and (16,0) + Circle D6 at (8,0), extrude 5 -> 5673.71 mm3
        QVERIFY2(click_button(win.get(), "btnFileMenu", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnNewPart", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(add_circle_in_sketch(win.get(), 30, 0, 0, err), qPrintable(err));
        QVERIFY2(add_circle_in_sketch(win.get(), 30, 16, 0, err), qPrintable(err));
        QVERIFY2(add_circle_in_sketch(win.get(), 6, 8, 0, err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchExtrude", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "5", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));
        const auto m2 = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[S2-2] two D30+D6@8 vol=%1 mm3 (expected=5673.71)").arg(m2.volume_mm3, 0, 'f', 2);
        QVERIFY2(m2.valid && approx_rel(m2.volume_mm3, 5673.71),
                 qPrintable(QString("S2-2 vol=%1 != 5673.71").arg(m2.volume_mm3, 0, 'f', 2)));

        // Case 3: Rect 60x40, Circles D20 at (20,20) & (30,20), Circle D4 at (25,20), extrude 5 -> 9535.42 mm3
        QVERIFY2(click_button(win.get(), "btnFileMenu", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnNewPart", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(add_rect_in_sketch(win.get(), 0, 0, 60, 40, err), qPrintable(err));
        QVERIFY2(add_circle_in_sketch(win.get(), 20, 20, 20, err), qPrintable(err));
        QVERIFY2(add_circle_in_sketch(win.get(), 20, 30, 20, err), qPrintable(err));
        QVERIFY2(add_circle_in_sketch(win.get(), 4, 25, 20, err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchExtrude", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "5", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));
        const auto m3 = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[S2-3] rect+two D20+D4 island vol=%1 mm3 (expected=9535.42)").arg(m3.volume_mm3, 0, 'f', 2);
        save_p4_shot(win.get(), "S2_case3_island_in_peanut.png");
        QVERIFY2(m3.valid && approx_rel(m3.volume_mm3, 9535.42),
                 qPrintable(QString("S2-3 vol=%1 != 9535.42").arg(m3.volume_mm3, 0, 'f', 2)));

        // Case 4: Rects 20x20 at (0,0) and (15,0), Circle D12 at (17.5,10) (fits in NO single member!), extrude 5 -> 2934.51 mm3
        QVERIFY2(click_button(win.get(), "btnFileMenu", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnNewPart", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(add_rect_in_sketch(win.get(), 0, 0, 20, 20, err), qPrintable(err));
        QVERIFY2(add_rect_in_sketch(win.get(), 15, 0, 20, 20, err), qPrintable(err));
        QVERIFY2(add_circle_in_sketch(win.get(), 12, 17.5, 10, err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchExtrude", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "5", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));
        const auto m4 = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[S2-4] two 20x20+D12 spanning seam vol=%1 mm3 (expected=2934.51)").arg(m4.volume_mm3, 0, 'f', 2);
        QVERIFY2(m4.valid && approx_rel(m4.volume_mm3, 2934.51),
                 qPrintable(QString("S2-4 vol=%1 != 2934.51").arg(m4.volume_mm3, 0, 'f', 2)));
    }

    // S3: Full inches mode (labels, defaults, inputs, inline unit override "10 mm", 4 x 2 x 0.5 in = 4.000 in3, unit switch invariant)
    void S3_inches_units_end_to_end() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));
        QString err;

        // Switch to inches
        QVERIFY2(click_button(win.get(), "btnMoreMenu", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnUnits", &err), qPrintable(err));
        QTest::keyClick(win.get(), Qt::Key_Escape);
        pump_ready(20);

        // Draw 4 x 2 in plate and extrude 0.5 in -> 4.000 in3 (65548.26 mm3)
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolRect", &err), qPrintable(err));
        // Check sketchParamBar labels say "in" (not "mm")
        auto* spb = must_find(win.get(), "sketchParamBar");
        QVERIFY(spb != nullptr);
        bool saw_mm_lbl = false;
        for (auto* l : spb->findChildren<QLabel*>()) {
            if (l->isVisible() && l->text().contains("mm", Qt::CaseInsensitive)) saw_mm_lbl = true;
        }
        QVERIFY2(!saw_mm_lbl, "S3: sketchParamBar still shows 'mm' label while in Inches mode");

        QVERIFY2(type_into(win.get(), "editSketchX", "0", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchY", "0", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchW", "4", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchH", "2", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchExtrude", &err), qPrintable(err));

        // Verify Extrude title says "(in)" and default value is NOT 10 (254 mm)!
        auto* op_lbl = win->findChild<QLabel*>("lblOpTitle");
        auto* op_ed = win->findChild<QLineEdit*>("editOpValue");
        QVERIFY2(op_lbl && op_lbl->text().contains("(in)"),
                 qPrintable("S3: Extrude title still in mm: " + (op_lbl ? op_lbl->text() : "")));
        QVERIFY2(op_ed && op_ed->text().toDouble() < 5.0,
                 qPrintable("S3: Default extrude value in inches is huge: " + (op_ed ? op_ed->text() : "")));

        QVERIFY2(type_into(win.get(), "editOpValue", "0.5", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        const double exp_mm3 = 4.0 * 2.0 * 0.5 * 25.4 * 25.4 * 25.4; // 65548.256 mm3 = 4.000 in3
        const auto m = inspect_displayed_shape(win.get());
        QVERIFY2(click_button(win.get(), "btnTreeToggle", &err), qPrintable(err));
        auto* met_lbl = win->findChild<QLabel*>("lblPartMetrics");
        qInfo().noquote() << QString("[S3] 4x2x0.5 in plate: vol=%1 mm3 (%2 in3), label='%3'")
                                 .arg(m.volume_mm3, 0, 'f', 2).arg(m.volume_mm3 / 16387.064, 0, 'f', 3)
                                 .arg(met_lbl ? met_lbl->text() : "");
        save_p4_shot(win.get(), "S3_inches_4x2x05.png");
        QVERIFY2(m.valid && approx_rel(m.volume_mm3, exp_mm3),
                 qPrintable(QString("S3 4x2x0.5 in vol=%1 mm3 != %2 mm3").arg(m.volume_mm3, 0, 'f', 2).arg(exp_mm3, 0, 'f', 2)));
        QVERIFY2(met_lbl && met_lbl->text().contains("4.000 in3"),
                 qPrintable("S3 metrics label did not show '4.000 in3': " + (met_lbl ? met_lbl->text() : "")));

        // Edit extrude height with inline unit override "10 mm" while in inches mode!
        QVERIFY2(click_button(win.get(), "btnFeatEdit_1", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "10 mm", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));
        const double exp_10mm = (4.0 * 25.4) * (2.0 * 25.4) * 10.0; // 51612.80 mm3
        const auto m_mm = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[S3] inline '10 mm' in inches mode: vol=%1 mm3 (expected=%2)")
                                 .arg(m_mm.volume_mm3, 0, 'f', 2).arg(exp_10mm, 0, 'f', 2);
        QVERIFY2(m_mm.valid && approx_rel(m_mm.volume_mm3, exp_10mm),
                 qPrintable(QString("S3 '10 mm' override vol=%1 != %2").arg(m_mm.volume_mm3, 0, 'f', 2).arg(exp_10mm, 0, 'f', 2)));

        // Switching units back to mm must NEVER change the part
        QVERIFY2(click_button(win.get(), "btnMoreMenu", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnUnits", &err), qPrintable(err));
        QVERIFY2(approx_rel(inspect_displayed_shape(win.get()).volume_mm3, exp_10mm),
                 "S3: Switching units altered part geometry");
    }

    // S4: Sketch Undo/Redo steps through constraints, shapes, dimensions, drags, trims, deletes
    void S4_sketch_undo_redo_constraints() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));
        QString err;

        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolCircle", &err), qPrintable(err));
        QVERIFY2(drag_sketch_uv(win.get(), -15.0, 0.0, -5.0, 0.0, &err), qPrintable(err));
        QVERIFY2(drag_sketch_uv(win.get(), 15.0, 0.0, 22.0, 0.0, &err), qPrintable(err));

        auto* dof_lbl = win->findChild<QLabel*>("lblSketchDof");
        QVERIFY2(dof_lbl && dof_lbl->text().contains("6 DOF"),
                 qPrintable("S4 expected 6 DOF for 2 unconstrained circles, got: " + (dof_lbl ? dof_lbl->text() : "")));

        // Select both circles and add Concentric -> 4 DOF
        QVERIFY2(click_button(win.get(), "btnSketchMore", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolSelect", &err), qPrintable(err));
        QVERIFY2(click_sketch_uv(win.get(), -5.0, 0.0, &err), qPrintable(err));
        QVERIFY2(click_sketch_uv(win.get(), 22.0, 0.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchConstraints", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnConConcentric", &err), qPrintable(err));
        QVERIFY2(dof_lbl->text().contains("4 DOF"),
                 qPrintable("S4 expected 4 DOF after Concentric, got: " + dof_lbl->text()));

        // Undo MUST remove ONLY the Concentric constraint -> back to 6 DOF (NOT delete 2nd circle -> 3 DOF!)
        QVERIFY2(click_button(win.get(), "btnUndo", &err), qPrintable(err));
        qInfo().noquote() << "[S4] after Undo of Concentric:" << dof_lbl->text();
        QVERIFY2(dof_lbl->text().contains("6 DOF"),
                 qPrintable("S4 Undo deleted circle instead of constraint! Got: " + dof_lbl->text()));

        // Redo MUST restore Concentric -> back to 4 DOF
        QVERIFY2(click_button(win.get(), "btnRedo", &err), qPrintable(err));
        qInfo().noquote() << "[S4] after Redo of Concentric:" << dof_lbl->text();
        QVERIFY2(dof_lbl->text().contains("4 DOF"),
                 qPrintable("S4 Redo did not restore Concentric! Got: " + dof_lbl->text()));
    }

    // S5: Equal works for two circles (and arcs, and lines); invalid pair gives clear guidance
    void S5_equal_circles_and_constraint_validation() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));
        QString err;

        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolCircle", &err), qPrintable(err));
        QVERIFY2(drag_sketch_uv(win.get(), -18.0, 0.0, -8.0, 0.0, &err), qPrintable(err));
        QVERIFY2(drag_sketch_uv(win.get(), 18.0, 0.0, 24.0, 0.0, &err), qPrintable(err));

        auto* dof_lbl = win->findChild<QLabel*>("lblSketchDof");
        QVERIFY2(dof_lbl && dof_lbl->text().contains("6 DOF"), qPrintable(dof_lbl ? dof_lbl->text() : ""));

        QVERIFY2(click_button(win.get(), "btnSketchMore", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolSelect", &err), qPrintable(err));
        QVERIFY2(click_sketch_uv(win.get(), -8.0, 0.0, &err), qPrintable(err));
        QVERIFY2(click_sketch_uv(win.get(), 24.0, 0.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchConstraints", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnConEqual", &err), qPrintable(err));
        qInfo().noquote() << "[S5] two circles + Equal:" << dof_lbl->text();
        QVERIFY2(dof_lbl->text().contains("5 DOF"),
                 qPrintable("S5: Equal on two circles did not reduce 6 DOF -> 5 DOF; got: " + dof_lbl->text()));

        // Try Horizontal on two circles -> must show plain message telling user what to select (no silent no-op!)
        QVERIFY2(click_button(win.get(), "btnConHorizontal", &err), qPrintable(err));
        auto* eb = win->findChild<QLabel*>("lblErrorBanner");
        qInfo().noquote() << "[S5] Horizontal on circles guidance:" << (eb ? eb->text() : "");
        QVERIFY2(eb && eb->isVisible() && !eb->text().isEmpty(), "S5: Invalid constraint pair gave no message");
    }

    // S6: Constraint marks visible & deletable; conflict names the constraint in the way and offers Replace
    void S6_constraint_marks_delete_and_conflict_replace() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));
        QString err;

        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        // Two numerically entered circles (locked centers/radii)
        QVERIFY2(add_circle_in_sketch(win.get(), 10.0, 10.0, 10.0, err), qPrintable(err));
        QVERIFY2(add_circle_in_sketch(win.get(), 14.0, 30.0, 10.0, err), qPrintable(err));

        // Select both circles and click Concentric -> must name conflicting constraint AND offer Replace!
        QVERIFY2(click_button(win.get(), "btnSketchMore", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolSelect", &err), qPrintable(err));
        QVERIFY2(click_sketch_uv(win.get(), 15.0, 10.0, &err), qPrintable(err));
        QVERIFY2(click_sketch_uv(win.get(), 37.0, 10.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchConstraints", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnConConcentric", &err), qPrintable(err));

        auto* eb = win->findChild<QLabel*>("lblErrorBanner");
        auto* rep_btn = win->findChild<QPushButton*>("btnReplaceConstraint");
        qInfo().noquote() << QString("[S6] conflict msg='%1', hasReplace=%2")
                                 .arg(eb ? eb->text() : "").arg(rep_btn && rep_btn->isVisible());
        save_p4_shot(win.get(), "S6_conflict_replace_and_marks.png");
        // Either Concentric applied cleanly OR conflict banner names the conflicting constraint AND shows btnReplaceConstraint!
        QVERIFY2(rep_btn && rep_btn->isVisible(),
                 "S6: Conflicting constraint did not offer Replace button (btnReplaceConstraint)");
        QVERIFY2(eb && (eb->text().contains("Fix", Qt::CaseInsensitive) || eb->text().contains("Lock", Qt::CaseInsensitive) || eb->text().contains("Position", Qt::CaseInsensitive)),
                 qPrintable("S6: Conflict did not name the constraint in the way: " + (eb ? eb->text() : "")));

        QVERIFY2(click_button(win.get(), "btnReplaceConstraint", &err), qPrintable(err));
        auto* dof_lbl = win->findChild<QLabel*>("lblSketchDof");
        qInfo().noquote() << "[S6] after Replace:" << (dof_lbl ? dof_lbl->text() : "");
        QVERIFY2(!eb || !eb->isVisible(), "S6: Error banner remained visible after Replace");
    }

    // S7: Revolve axis = rectangle's left edge; OK disabled while pick is unfinished (no silent fallback to Y)
    void S7_revolve_rect_edge_and_disabled_ok() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));
        QString err;

        // Rectangle 20x30 at (-22, -15), axis = its left edge (x=-22) -> 2*pi*10*600 = 37699.11 mm3
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(add_rect_in_sketch(win.get(), -22.0, -15.0, 20.0, 30.0, err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchMore", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchRevolve", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnRevPickLine", &err), qPrintable(err));

        // While pick is unfinished, btnRevOk MUST be disabled!
        auto* ok_b = win->findChild<QPushButton*>("btnRevOk");
        QVERIFY2(ok_b && !ok_b->isEnabled(),
                 "S7: btnRevOk remained enabled while Revolve axis pick was unfinished (silently falls back to Y)");

        // Tap rectangle's left edge at (-22, 0)
        QVERIFY2(click_sketch_uv(win.get(), -22.0, 0.0, &err), qPrintable(err));
        QVERIFY2(ok_b->isEnabled(), "S7: Tapping rectangle's left edge did not pick it as Revolve axis");
        save_p4_shot(win.get(), "S7_revolve_rect_edge_picked.png");
        QVERIFY2(click_button(win.get(), "btnRevOk", &err), qPrintable(err));

        const double exp = 2.0 * kPi * 10.0 * (20.0 * 30.0); // 37699.11
        const auto m = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[S7] revolve about rect left edge vol=%1 mm3 (expected=%2)")
                                 .arg(m.volume_mm3, 0, 'f', 2).arg(exp, 0, 'f', 2);
        QVERIFY2(m.valid && approx_rel(m.volume_mm3, exp),
                 qPrintable(QString("S7 vol=%1 != %2").arg(m.volume_mm3, 0, 'f', 2).arg(exp, 0, 'f', 2)));
    }

    // S8: Circular pattern angle 0 refused; negative angle (-90) turns the other way (no silent clamp to 1 deg)
    void S8_circular_pattern_zero_and_negative_angle() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));
        QString err;

        // Block 90x35x12, D6 hole at (55, 25) -> center of block is (45, 17.5); offset (+10, +7.5)
        // Rotating +90 deg gives (45 - 7.5, 17.5 + 10) = (37.5, 27.5) (inside);
        // Rotating -90 deg gives (45 + 7.5, 17.5 - 10) = (52.5, 7.5) (inside!)
        // If clamped to +1 deg, holes overlap -> volume 37526.41 instead of 37121.42!
        QVERIFY2(make_box(win.get(), 90.0, 35.0, 12.0, err), qPrintable(err));
        QVERIFY2(click_viewport_world(win.get(), 45.0, 17.5, 12.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCtxSketch", &err), qPrintable(err));
        QVERIFY2(add_circle_in_sketch(win.get(), 6.0, 55.0, 25.0, err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchCut", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpCutThrough", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));
        const double v1 = inspect_displayed_shape(win.get()).volume_mm3;

        // Angle 0 MUST be refused with an error (not clamped to 1 deg)
        QVERIFY2(click_button(win.get(), "btnTreeToggle", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCircularPattern", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircCount", "2", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircAngle", "0", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCircOk", &err), qPrintable(err));
        auto* eb = win->findChild<QLabel*>("lblErrorBanner");
        qInfo().noquote() << "[S8] angle 0 err:" << (eb ? eb->text() : "");
        QVERIFY2(eb && eb->isVisible() && !eb->text().isEmpty(), "S8: Circular pattern angle 0 was silently clamped instead of refused");
        QVERIFY2(approx_rel(inspect_displayed_shape(win.get()).volume_mm3, v1), "S8: Angle 0 modified part");

        // Angle -90 MUST succeed cleanly turning the opposite direction!
        QVERIFY2(type_into(win.get(), "editCircAngle", "-90", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCircOk", &err), qPrintable(err));
        const double exp_2holes = 90.0 * 35.0 * 12.0 - 2.0 * kPi * 9.0 * 12.0; // 37121.42
        const auto m_neg = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[S8] angle -90 vol=%1 mm3 (expected=%2)").arg(m_neg.volume_mm3, 0, 'f', 2).arg(exp_2holes, 0, 'f', 2);
        QVERIFY2(m_neg.valid && approx_rel(m_neg.volume_mm3, exp_2holes),
                 qPrintable(QString("S8 angle -90 vol=%1 != %2 (was clamped to 1 deg?)").arg(m_neg.volume_mm3, 0, 'f', 2).arg(exp_2holes, 0, 'f', 2)));
    }

    // S9: Linear pattern count 900 refused with explicit limit (never silently clamped to 20)
    void S9_pattern_count_limit_no_silent_clamp() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));
        QString err;

        QVERIFY2(make_box(win.get(), 90.0, 35.0, 12.0, err), qPrintable(err));
        QVERIFY2(click_viewport_world(win.get(), 45.0, 17.5, 12.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCtxSketch", &err), qPrintable(err));
        QVERIFY2(add_circle_in_sketch(win.get(), 6.0, 10.0, 10.0, err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchCut", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpCutThrough", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));
        const double v1 = inspect_displayed_shape(win.get()).volume_mm3;

        QVERIFY2(click_button(win.get(), "btnTreeToggle", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnLinearPattern", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editPatCx", "900", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editPatSx", "5", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnPatOk", &err), qPrintable(err));

        auto* eb = win->findChild<QLabel*>("lblErrorBanner");
        qInfo().noquote() << "[S9] count 900 err:" << (eb ? eb->text() : "");
        QVERIFY2(eb && eb->isVisible() && !eb->text().isEmpty(),
                 "S9: Count 900 was silently clamped instead of refused with limit");
        QVERIFY2(approx_rel(inspect_displayed_shape(win.get()).volume_mm3, v1),
                 "S9: Count 900 ran clamped pattern and changed part");
    }

    // S10: Mirror can target an earlier Pattern (#3) -> 4 holes = 36857.52 mm3
    void S10_mirror_of_earlier_pattern() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));
        QString err;

        // Block 90x35x12, D5 hole at (10,8) [#2], Linear Pattern 2 copies at 12 mm [#3], Mirror #3 about MidX -> 4 holes = 36857.52
        QVERIFY2(make_box(win.get(), 90.0, 35.0, 12.0, err), qPrintable(err));
        QVERIFY2(click_viewport_world(win.get(), 45.0, 17.5, 12.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCtxSketch", &err), qPrintable(err));
        QVERIFY2(add_circle_in_sketch(win.get(), 5.0, 10.0, 8.0, err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchCut", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpCutThrough", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        QVERIFY2(click_button(win.get(), "btnTreeToggle", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnLinearPattern", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editPatCx", "2", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editPatSx", "12", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnPatOk", &err), qPrintable(err));

        // Open Mirror -> #3 Linear Pattern MUST be offered as a chip!
        QVERIFY2(click_button(win.get(), "btnMirrorFeature", &err), qPrintable(err));
        auto* chip3 = win->findChild<QPushButton*>("btnMirFeat_3");
        QVERIFY2(chip3 && chip3->isVisible(), "S10: Mirror does not offer earlier Pattern #3 as a selectable source");
        QVERIFY2(click_button(win.get(), "btnMirrorMidX", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnMirOk", &err), qPrintable(err));

        const double exp = 90.0 * 35.0 * 12.0 - 4.0 * kPi * 6.25 * 12.0; // 36857.52
        const auto m = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[S10] mirror of pattern #3 vol=%1 mm3 (expected=%2)")
                                 .arg(m.volume_mm3, 0, 'f', 2).arg(exp, 0, 'f', 2);
        save_p4_shot(win.get(), "S10_mirror_of_pattern.png");
        QVERIFY2(m.valid && approx_rel(m.volume_mm3, exp),
                 qPrintable(QString("S10 vol=%1 != %2").arg(m.volume_mm3, 0, 'f', 2).arg(exp, 0, 'f', 2)));
    }

    // S11: Feature chips show number AND name (not bare "#1", "#2")
    void S11_feature_chips_number_and_name() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));
        QString err;

        QVERIFY2(make_box(win.get(), 60.0, 40.0, 10.0, err), qPrintable(err));
        QVERIFY2(click_viewport_world(win.get(), 30.0, 20.0, 10.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCtxSketch", &err), qPrintable(err));
        QVERIFY2(add_circle_in_sketch(win.get(), 6.0, 15.0, 20.0, err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchCut", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpCutThrough", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        QVERIFY2(click_button(win.get(), "btnTreeToggle", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnLinearPattern", &err), qPrintable(err));
        auto* c1 = win->findChild<QPushButton*>("btnPatFeat_1");
        auto* c2 = win->findChild<QPushButton*>("btnPatFeat_2");
        qInfo().noquote() << QString("[S11] chip1='%1', chip2='%2'")
                                 .arg(c1 ? c1->text() : "").arg(c2 ? c2->text() : "");
        save_p4_shot(win.get(), "S11_named_feature_chips.png");
        QVERIFY2(c1 && c1->text().contains("#1") && c1->text().trimmed().length() > 4,
                 qPrintable("S11: Chip #1 shows only number: " + (c1 ? c1->text() : "")));
        QVERIFY2(c2 && c2->text().contains("#2") && c2->text().trimmed().length() > 4,
                 qPrintable("S11: Chip #2 shows only number: " + (c2 ? c2->text() : "")));
    }

    // S12: Recovery banner never covers Tree/Pattern/Mirror/Revolve (740x360..1180x820) + asks before discarding new work
    void S12_recovery_banner_layout_and_confirm() {
        IsolatedEnv env;
        // 1) Create an autosave first using a temporary window
        {
            std::unique_ptr<QMainWindow> w0(create_studio_window(false)); // example 0
            w0->resize(1024, 640);
            w0->show();
            QVERIFY(QTest::qWaitForWindowExposed(w0.get()));
            QString err0;
            QVERIFY2(click_button(w0.get(), "btnTreeToggle", &err0), qPrintable(err0));
            QVERIFY2(click_button(w0.get(), "btnFeatEdit_1", &err0), qPrintable(err0));
            QVERIFY2(type_into(w0.get(), "editOpValue", "20", &err0), qPrintable(err0));
            QVERIFY2(click_button(w0.get(), "btnOpOk", &err0), qPrintable(err0));
            // Trigger autosave directly to TCAD_AUTOSAVE_DIR/recovery.tcad if not written yet
            const QString as_dir = env.td.path() + "/autosave";
            QDir().mkpath(as_dir);
            if (!QFile::exists(as_dir + "/recovery.tcad")) {
                set_test_file_dialog_queue({as_dir + "/recovery.tcad"});
                QVERIFY2(click_button(w0.get(), "btnFileMenu", &err0), qPrintable(err0));
                QVERIFY2(click_button(w0.get(), "btnSaveAs", &err0), qPrintable(err0));
            }
            set_test_messagebox_auto_button(QMessageBox::Discard);
        }

        // 2) Reopen Studio -> recoveryBanner MUST be visible!
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1180, 820);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));
        auto* rb = must_find(win.get(), "recoveryBanner");
        QVERIFY2(rb && rb->isVisible(), "S12: recoveryBanner did not appear for staged autosave");

        // Build a new box while recoveryBanner is visible!
        QString err, lerr;
        QVERIFY2(make_box(win.get(), 40.0, 30.0, 10.0, err), qPrintable(err));
        const double v_new = inspect_displayed_shape(win.get()).volume_mm3; // 12000.00

        // Check recoveryBanner does NOT overlap Tree, LinearPattern, Mirror, or Revolve at 740x360, 900x420, 1180x820
        const QSize sizes[3] = {{740, 360}, {900, 420}, {1180, 820}};
        for (const auto& sz : sizes) {
            win->resize(sz);
            pump_ready(30);
            const QString tag = QString("S12_%1x%2").arg(sz.width()).arg(sz.height());

            QVERIFY2(click_button(win.get(), "btnTreeToggle", &err), qPrintable(err));
            if (sz == QSize(1180, 820)) save_p4_shot(win.get(), "S12_1180x820_recovery_tree.png");
            QVERIFY2(check_no_panel_overlap(win.get(), tag + "_tree", lerr), qPrintable(lerr));

            QVERIFY2(click_button(win.get(), "btnLinearPattern", &err), qPrintable(err));
            QVERIFY2(check_no_panel_overlap(win.get(), tag + "_linearPat", lerr), qPrintable(lerr));
            QTest::keyClick(win.get(), Qt::Key_Escape);
            pump_ready(15);

            QVERIFY2(click_button(win.get(), "btnMirrorFeature", &err), qPrintable(err));
            QVERIFY2(check_no_panel_overlap(win.get(), tag + "_mirror", lerr), qPrintable(lerr));
            QTest::keyClick(win.get(), Qt::Key_Escape);
            pump_ready(15);

            QVERIFY2(click_button(win.get(), "btnTreeToggle", &err), qPrintable(err));
        }

        // Clicking Recover AFTER new work was started MUST ask and keep new work when Cancel is pressed!
        set_test_messagebox_auto_button(QMessageBox::Cancel);
        QVERIFY2(click_button(win.get(), "btnRecoverAutosave", &err), qPrintable(err));
        const double v_after_cancel = inspect_displayed_shape(win.get()).volume_mm3;
        qInfo().noquote() << QString("[S12] after Recover+Cancel vol=%1 (new work=%2)")
                                 .arg(v_after_cancel, 0, 'f', 2).arg(v_new, 0, 'f', 2);
        QVERIFY2(approx_rel(v_after_cancel, v_new),
                 "S12: Recover threw away newly created work without asking/respecting Cancel");
    }

    // Extra unseen variations & relatives across S1-S12 (Phase 4 brief #3)
    void S_relatives_and_unseen_variations() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));
        QString err;

        // 1) S2 reverse drawing order (circle first, then rect B, then rect A) -> exact same 2934.51 mm3
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(add_circle_in_sketch(win.get(), 12.0, 17.5, 10.0, err), qPrintable(err));
        QVERIFY2(add_rect_in_sketch(win.get(), 15.0, 0.0, 20.0, 20.0, err), qPrintable(err));
        QVERIFY2(add_rect_in_sketch(win.get(), 0.0, 0.0, 20.0, 20.0, err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchExtrude", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "5", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));
        const double exp_s2rev = (35.0 * 20.0 - kPi * 36.0) * 5.0; // 2934.51
        const auto m_rev = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[Rel-S2-rev] reverse order vol=%1 (exp=%2)").arg(m_rev.volume_mm3, 0, 'f', 2).arg(exp_s2rev, 0, 'f', 2);
        QVERIFY2(m_rev.valid && approx_rel(m_rev.volume_mm3, exp_s2rev), "S2 reverse drawing order failed");

        // 2) S7 disabled OK in LinearPattern, CircularPattern, and Mirror while pick is active + S9 circular max 60 refused
        QVERIFY2(click_button(win.get(), "btnTreeToggle", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnLinearPattern", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnPatPickDir1", &err), qPrintable(err));
        auto* pat_ok = win->findChild<QPushButton*>("btnPatOk");
        QVERIFY2(pat_ok && !pat_ok->isEnabled(), "S7: btnPatOk remained enabled while LinearDir1 pick was unfinished");
        QVERIFY2(click_button(win.get(), "btnPatCancel", &err), qPrintable(err));

        QVERIFY2(click_button(win.get(), "btnCircularPattern", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCircPickAxis", &err), qPrintable(err));
        auto* circ_ok = win->findChild<QPushButton*>("btnCircOk");
        QVERIFY2(circ_ok && !circ_ok->isEnabled(), "S7: btnCircOk remained enabled while CircularAxis pick was unfinished");
        QVERIFY2(click_button(win.get(), "btnCircPickAxis", &err), qPrintable(err)); // toggle off pick mode
        QVERIFY2(circ_ok->isEnabled(), "S7: btnCircOk did not re-enable after leaving pick mode");
        // S9 unseen: circular count 75 (>60) refused cleanly
        QVERIFY2(type_into(win.get(), "editCircCount", "75", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCircOk", &err), qPrintable(err));
        auto* eb = win->findChild<QLabel*>("lblErrorBanner");
        qInfo().noquote() << "[Rel-S9-circ] count 75 err:" << (eb ? eb->text() : "");
        QVERIFY2(eb && eb->isVisible() && eb->text().contains("60"), "S9: Circular count 75 not refused with max 60");
        QVERIFY2(click_button(win.get(), "btnCircCancel", &err), qPrintable(err));

        QVERIFY2(click_button(win.get(), "btnMirrorFeature", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnMirrorPickPlane", &err), qPrintable(err));
        auto* mir_ok = win->findChild<QPushButton*>("btnMirOk");
        QVERIFY2(mir_ok && !mir_ok->isEnabled(), "S7: btnMirOk remained enabled while MirrorPlane pick was unfinished");
        QVERIFY2(click_button(win.get(), "btnMirCancel", &err), qPrintable(err));

        // 3) S6 unseen: tap a visible Pos/Sz constraint mark and delete it -> DOF increases cleanly!
        QVERIFY2(click_button(win.get(), "btnCtxSketch", &err), qPrintable(err));
        QVERIFY2(add_circle_in_sketch(win.get(), 10.0, 20.0, 10.0, err), qPrintable(err));
        auto* dof_lbl = win->findChild<QLabel*>("lblSketchDof");
        QVERIFY2(dof_lbl && dof_lbl->text().contains("0 DOF"), qPrintable(dof_lbl ? dof_lbl->text() : ""));
        QVERIFY2(click_button(win.get(), "btnSketchMore", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolSelect", &err), qPrintable(err));
        // Pos mark sits at +16,+14 px from circle center (20,10)
        auto cpx = project_sketch_to_viewport(win.get(), 20.0, 10.0);
        QVERIFY(cpx.has_value());
        auto* vp = must_find(win.get(), "cadViewport");
        QTest::mouseClick(vp, Qt::LeftButton, Qt::NoModifier, *cpx + QPoint(16, 14));
        pump_ready(20);
        auto* del_con = win->findChild<QPushButton*>("btnDeleteConstraint");
        qInfo().noquote() << QString("[Rel-S6-mark] mark tapped -> btnDeleteConstraint visible=%1 msg='%2'")
                                 .arg(del_con && del_con->isVisible()).arg(eb ? eb->text() : "");
        QVERIFY2(del_con && del_con->isVisible(), "S6: Tapping Pos constraint mark did not offer Delete");
        QVERIFY2(click_button(win.get(), "btnDeleteConstraint", &err), qPrintable(err));
        qInfo().noquote() << "[Rel-S6-mark] DOF after deleting Pos lock:" << dof_lbl->text();
        QVERIFY2(dof_lbl->text().contains("2 DOF"), qPrintable("S6: Expected 2 DOF after deleting Pos lock, got: " + dof_lbl->text()));
    }

    // N3: Every command in every state (6 states x 31 commands) driven in the real StudioWindow
    void N3_every_command_every_state() {
        IsolatedEnv env;
        struct CmdSpec {
            QString label;
            const char* obj_name;
            const char* open_first; // optional menu/bar to open before clicking
        };
        const QList<CmdSpec> cmds = {
            {"Undo", "btnUndo", nullptr},
            {"Redo", "btnRedo", nullptr},
            {"Tree", "btnTreeToggle", nullptr},
            {"Measure", "btnMeasureMode", nullptr},
            {"Sketch", "btnCtxSketch", nullptr},
            {"Push/Pull", "btnCtxPushPull", nullptr},
            {"Shell", "btnCtxShell", nullptr},
            {"Fillet", "btnCtxFillet", nullptr},
            {"Chamfer", "btnCtxChamfer", nullptr},
            {"Multi-Select", "btnCtxMultiSelect", nullptr},
            {"Fit", "btnCtxFit", nullptr},
            {"Linear Pattern", "btnLinearPattern", "btnTreeToggle"},
            {"Circular Pattern", "btnCircularPattern", "btnTreeToggle"},
            {"Mirror", "btnMirrorFeature", "btnTreeToggle"},
            {"Datum Plane", "btnDatumPlane", "btnTreeToggle"},
            {"Extrude", "btnSketchExtrude", nullptr},
            {"Cut", "btnSketchCut", nullptr},
            {"Revolve", "btnSketchRevolve", "btnSketchMore"},
            {"Construction", "btnToolConstruction", "btnSketchMore"},
            {"Delete Entity", "btnToolDeleteEnt", "btnSketchMore"},
            {"Clear All", "btnSketchClearAll", "btnSketchMore"},
            {"Horizontal", "btnConHorizontal", "btnSketchConstraints"},
            {"Vertical", "btnConVertical", "btnSketchConstraints"},
            {"Parallel", "btnConParallel", "btnSketchConstraints"},
            {"Perpendicular", "btnConPerpendicular", "btnSketchConstraints"},
            {"Tangent", "btnConTangent", "btnSketchConstraints"},
            {"Equal", "btnConEqual", "btnSketchConstraints"},
            {"Concentric", "btnConConcentric", "btnSketchConstraints"},
            {"Midpoint", "btnConMidpoint", "btnSketchConstraints"},
            {"Symmetric", "btnConSymmetric", "btnSketchConstraints"},
            {"Fix", "btnConFix", "btnSketchConstraints"},
            {"Distance", "btnConDistance", "btnSketchConstraints"},
            {"Radius", "btnConRadius", "btnSketchConstraints"},
            {"Angle", "btnConAngle", "btnSketchConstraints"},
        };

        const QStringList state_names = {
            "Nothing selected",
            "Face selected",
            "Edge selected",
            "Feature selected",
            "Empty sketch",
            "Sketch with 1 shape"
        };

        auto setup_state = [&](std::unique_ptr<QMainWindow>& win, int s) -> bool {
            QString err;
            win.reset(create_studio_window(true));
            win->resize(1440, 900);
            win->show();
            if (!QTest::qWaitForWindowExposed(win.get())) return false;
            // Create a 60x40x10 block + D10 hole at (20,20) so Face, Edge, Feature, Undo are all real!
            if (!make_box(win.get(), 60.0, 40.0, 10.0, err)) return false;
            if (!click_viewport_world(win.get(), 30.0, 20.0, 10.0, &err)) return false;
            if (!click_button(win.get(), "btnCtxSketch", &err)) return false;
            if (!add_circle_in_sketch(win.get(), 10.0, 20.0, 20.0, err)) return false;
            if (!click_button(win.get(), "btnSketchCut", &err)) return false;
            if (!click_button(win.get(), "btnOpCutThrough", &err)) return false;
            if (!click_button(win.get(), "btnOpOk", &err)) return false;

            if (s == 0) {
                // Nothing selected: clear selection by clicking empty background
                auto* vp = must_find(win.get(), "cadViewport");
                QTest::mouseClick(vp, Qt::LeftButton, Qt::NoModifier, QPoint(24, 24));
                pump_ready(20);
            } else if (s == 1) {
                // Face selected: top planar face
                if (!click_viewport_world(win.get(), 45.0, 20.0, 10.0, &err)) return false;
            } else if (s == 2) {
                // Edge selected: vertical edge (60, 0, 5)
                if (!click_viewport_world(win.get(), 60.0, 0.0, 5.0, &err)) return false;
            } else if (s == 3) {
                // Feature selected: open Tree (feature #2 is default target; edit button visible)
                if (!click_button(win.get(), "btnTreeToggle", &err)) return false;
            } else if (s == 4) {
                // Empty sketch on top face
                if (!click_viewport_world(win.get(), 45.0, 20.0, 10.0, &err)) return false;
                if (!click_button(win.get(), "btnCtxSketch", &err)) return false;
            } else if (s == 5) {
                // Sketch with one free line selected
                if (!click_viewport_world(win.get(), 45.0, 20.0, 10.0, &err)) return false;
                if (!click_button(win.get(), "btnCtxSketch", &err)) return false;
                if (!click_button(win.get(), "btnToolCircle", &err)) return false;
                if (!drag_sketch_uv(win.get(), 35.0, 20.0, 42.0, 20.0, &err)) return false;
            }
            return true;
        };

        auto ui_sig = [&](QMainWindow* win) -> QString {
            auto vis = [&](const char* n) { auto* w = win->findChild<QWidget*>(n); return (w && w->isVisible()) ? 1 : 0; };
            auto* dof = win->findChild<QLabel*>("lblSketchDof");
            auto* eb = win->findChild<QLabel*>("lblErrorBanner");
            auto* toast = win->findChild<QLabel*>("lblToast");
            auto* multi = win->findChild<QPushButton*>("btnCtxMultiSelect");
            const auto m = inspect_displayed_shape(win);
            return QString("op=%1,pat=%2,circ=%3,mir=%4,rev=%5,tree=%6,meas=%7,sk=%8,vol=%9,dof=%10,multi=%11,err=%12,toast=%13")
                .arg(vis("opPanel")).arg(vis("linearPatternPanel")).arg(vis("circularPatternPanel"))
                .arg(vis("mirrorPanel")).arg(vis("revolvePanel")).arg(vis("inspectorDrawer"))
                .arg(vis("measurePanel")).arg(vis("sketchBar"))
                .arg(m.volume_mm3, 0, 'f', 2).arg(dof ? dof->text() : "")
                .arg(multi ? multi->property("accent").toInt() : -1)
                .arg(eb && eb->isVisible() ? eb->text() : "")
                .arg(toast && toast->isVisible() ? toast->text() : "");
        };

        QVector<QStringList> table(cmds.size(), QStringList(state_names.size()));
        int silent_noops = 0;
        QStringList noop_list;

        // Reuse one window per state while clean; rebuild immediately whenever a command changes state!
        for (int s = 0; s < state_names.size(); ++s) {
            std::unique_ptr<QMainWindow> win;
            bool need_setup = true;
            for (int c = 0; c < cmds.size(); ++c) {
                if (need_setup) {
                    QVERIFY2(setup_state(win, s), qPrintable("N3 setup failed for state " + state_names[s]));
                    need_setup = false;
                }
                const auto& cmd = cmds[c];

                // If command lives in a sub-bar/menu, open it if that trigger is visible & not already open
                bool opened_menu = false;
                if (cmd.open_first) {
                    auto* trig = win->findChild<QPushButton*>(cmd.open_first);
                    auto* target_pre = win->findChild<QPushButton*>(cmd.obj_name);
                    if (trig && trig->isVisible() && trig->isEnabled() && (!target_pre || !target_pre->isVisible())) {
                        QTest::mouseClick(trig, Qt::LeftButton);
                        pump_ready(15);
                        opened_menu = true;
                    }
                }

                auto* btn = win->findChild<QPushButton*>(cmd.obj_name);
                if (!btn || !btn->isVisible()) {
                    table[c][s] = "N/A (not shown)";
                    if (opened_menu) need_setup = true;
                    continue;
                }
                if (!btn->isEnabled()) {
                    table[c][s] = "Disabled";
                    if (opened_menu) need_setup = true;
                    continue;
                }

                const QString before = ui_sig(win.get());
                QTest::mouseClick(btn, Qt::LeftButton);
                pump_ready(20);
                const QString after = ui_sig(win.get());

                auto* eb = win->findChild<QLabel*>("lblErrorBanner");
                auto* toast = win->findChild<QLabel*>("lblToast");
                const bool has_err = eb && eb->isVisible() && !eb->text().isEmpty();
                const bool has_toast = toast && toast->isVisible() && !toast->text().isEmpty();

                if (has_err) {
                    QString msg = eb->text();
                    if (msg.size() > 54) msg = msg.left(51) + "...";
                    table[c][s] = "Msg: " + msg;
                    // Dismiss error cleanly so next read-only constraint test can reuse if clean
                    if (auto* okb = win->findChild<QPushButton*>("btnDismissError")) {
                        if (okb->isVisible()) { QTest::mouseClick(okb, Qt::LeftButton); pump_ready(10); }
                    }
                    if (opened_menu && QString::fromLatin1(cmd.open_first) != "btnSketchConstraints") need_setup = true;
                } else if (after != before || cmd.label == "Fit") {
                    if (has_toast) {
                        QString msg = toast->text();
                        if (msg.size() > 42) msg = msg.left(39) + "...";
                        table[c][s] = "Works (" + msg + ")";
                    } else {
                        table[c][s] = "Works";
                    }
                    need_setup = true; // Command changed state -> recreate cleanly for next command
                } else {
                    table[c][s] = "SILENT NO-OP";
                    ++silent_noops;
                    noop_list << QString("%1 @ [%2]").arg(cmd.label, state_names[s]);
                    need_setup = true;
                }
            }
        }

        // Write Markdown matrix file for PHASE_4_RESULT.md
        QString out_path = QString::fromUtf8(qgetenv("TCAD_N3_MATRIX_OUT"));
        if (out_path.isEmpty()) {
            out_path = QCoreApplication::applicationDirPath() + "/n3_matrix.md";
        }
        QFile mf(out_path);
        if (mf.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate)) {
            QTextStream ts(&mf);
            ts << "| Command | " << state_names.join(" | ") << " |\n";
            ts << "|---|" << QString("---|").repeated(state_names.size()) << "\n";
            for (int c = 0; c < cmds.size(); ++c) {
                ts << "| " << cmds[c].label << " | " << table[c].join(" | ") << " |\n";
            }
        }

        qInfo().noquote() << QString("[N3 SUMMARY] commands=%1 states=%2 cells=%3 silent_noops=%4 matrix=%5")
                                 .arg(cmds.size()).arg(state_names.size())
                                 .arg(cmds.size() * state_names.size()).arg(silent_noops).arg(out_path);
        for (const auto& nf : noop_list) qInfo().noquote() << "[N3 SILENT NO-OP]" << nf;
        QVERIFY2(silent_noops == 0, qPrintable("N3 found silent no-ops: " + noop_list.join("; ")));
    }
};

QTEST_MAIN(Phase4Tests)
#include "test_phase4.moc"
