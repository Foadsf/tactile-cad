// TactileCAD Studio Phase 3 Acceptance & Regression Suite (T1-T12, M1-M8)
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
#include <QProcess>
#include <QProcessEnvironment>
#include <QPushButton>
#include <QScrollArea>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <vector>

using namespace tcad_studio;

namespace {

constexpr double kPi = 3.14159265358979323846;

bool approx_rel(double actual, double expected, double tol = 0.0001) {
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

bool enter_via_keypad(QWidget* root, const QString& digits, QString* err = nullptr) {
    if (!click_button(root, "btnNum_C", err)) return false;
    for (QChar ch : digits) {
        QString key_name;
        if (ch == '.') key_name = "btnNum_Dot";
        else if (ch == '-') key_name = "btnNum_Sign";
        else key_name = QString("btnNum_%1").arg(ch);
        if (!click_button(root, key_name.toLatin1().constData(), err)) return false;
    }
    return click_button(root, "btnNum_OK", err);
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

void save_p3_shot(QMainWindow* win, const QString& filename) {
    if (qEnvironmentVariable("TCAD_SAVE_PHASE3_SHOTS") != "1") return;
    const QString env = qEnvironmentVariable("TCAD_TEST_OUT");
    const QString base = env.isEmpty() ? QCoreApplication::applicationDirPath() + "/test-output" : env;
    const QString dir = base + "/phase3_shots";
    QDir().mkpath(dir);
    pump_ready(35);
    win->grab().save(dir + "/" + filename);
}

// Exhaustive layout checker (T8, T9, T10, T11, M8):
// Checks panel clipping, panel-panel overlap, SIBLING control overlap inside every container,
// text clipping on every visible QPushButton, >=44px touch targets, and >=13px fonts.
bool verify_layout_exhaustive(QMainWindow* win, const QString& tag, QString& err_out, bool allow_popover_over_drawer = false) {
    const QRect win_rc = win->rect();
    const QStringList panel_names = {
        "topBar", "utilBar", "contextBar", "sketchBar", "statusPill",
        "sketchParamBar", "opPanel", "numpadPanel", "measurePanel",
        "inspectorDrawer", "viewcubeWrap", "emptyPartOverlay", "constraintBar",
        "linearPatternPanel", "circularPatternPanel", "mirrorPanel", "revolvePanel",
        "errorFrame"
    };
    std::vector<std::pair<QString, QRect>> panels;
    for (const auto& nm : panel_names) {
        auto* w = win->findChild<QWidget*>(nm);
        if (!w || !w->isVisible()) continue;
        const QPoint tl = w->mapTo(win, QPoint(0, 0));
        const QRect r(tl, w->size());
        if (r.left() < -1 || r.top() < -1 || r.right() > win_rc.right() + 2 || r.bottom() > win_rc.bottom() + 2) {
            err_out = QString("[%1] Panel %2 clipped outside window %3x%4: rect=(%5,%6 %7x%8)")
                          .arg(tag, nm).arg(win_rc.width()).arg(win_rc.height())
                          .arg(r.x()).arg(r.y()).arg(r.width()).arg(r.height());
            return false;
        }
        panels.push_back({nm, r});
    }
    for (size_t i = 0; i < panels.size(); ++i) {
        for (size_t j = i + 1; j < panels.size(); ++j) {
            if (allow_popover_over_drawer &&
                (panels[i].first == "errorFrame" || panels[j].first == "errorFrame")) continue;
            const QRect inter = panels[i].second.intersected(panels[j].second);
            if (inter.width() > 2 && inter.height() > 2) {
                err_out = QString("[%1] Panels %2 and %3 overlap by %4x%5")
                              .arg(tag, panels[i].first, panels[j].first)
                              .arg(inter.width()).arg(inter.height());
                return false;
            }
        }
    }

    // Check every visible popover stays inside window bounds
    for (const QString& pop : {"fileMenu", "examplesMenu", "studioMenu", "sketchMoreMenu"}) {
        auto* w = win->findChild<QWidget*>(pop);
        if (!w || !w->isVisible()) continue;
        const QPoint tl = w->mapTo(win, QPoint(0, 0));
        const QRect r(tl, w->size());
        if (r.left() < -1 || r.top() < -1 || r.right() > win_rc.right() + 2 || r.bottom() > win_rc.bottom() + 2) {
            err_out = QString("[%1] Popover %2 clipped outside window %3x%4: rect=(%5,%6 %7x%8)")
                          .arg(tag, pop).arg(win_rc.width()).arg(win_rc.height())
                          .arg(r.x()).arg(r.y()).arg(r.width()).arg(r.height());
            return false;
        }
    }

    // Check sibling overlap & text clipping among all visible buttons/edits inside each parent!
    std::map<QWidget*, std::vector<QWidget*>> by_parent;
    for (auto* btn : win->findChildren<QPushButton*>()) {
        if (!btn->isVisible()) continue;
        by_parent[btn->parentWidget()].push_back(btn);

        if (btn->width() < 44 || btn->height() < 44) {
            err_out = QString("[%1] Button %2 ('%3') below 44px target: %4x%5")
                          .arg(tag, btn->objectName(), btn->text()).arg(btn->width()).arg(btn->height());
            return false;
        }
        const QString txt = btn->text().trimmed();
        if (!txt.isEmpty()) {
            const QFontMetrics fm(btn->font());
            const int tw = fm.horizontalAdvance(txt);
            const int icon_w = btn->icon().isNull() ? 0 : (btn->iconSize().width() + 6);
            const int needed = std::max(tw + icon_w + 18, btn->sizeHint().width());
            if (needed > btn->width() + 1) {
                err_out = QString("[%1] Button %2 ('%3') text clipped: needed=%4px (sizeHint=%5px, text=%6px) > width=%7px")
                              .arg(tag, btn->objectName(), txt).arg(needed).arg(btn->sizeHint().width()).arg(tw).arg(btn->width());
                return false;
            }
        } else {
            if (btn->icon().isNull() || btn->accessibleName().trimmed().isEmpty() || btn->toolTip().trimmed().isEmpty()) {
                err_out = QString("[%1] Icon-only button %2 missing icon, tooltip, or accessibleName")
                              .arg(tag, btn->objectName());
                return false;
            }
        }
        const int fpx = btn->font().pixelSize() > 0 ? btn->font().pixelSize()
                                                    : static_cast<int>(std::round(btn->font().pointSizeF() * 96.0 / 72.0));
        if (fpx < 13) {
            err_out = QString("[%1] Button %2 font %3px < 13px").arg(tag, btn->objectName()).arg(fpx);
            return false;
        }
    }
    for (auto* ed : win->findChildren<QLineEdit*>()) {
        if (!ed->isVisible()) continue;
        by_parent[ed->parentWidget()].push_back(ed);
    }

    // Sibling overlap check inside EVERY container (catches T8 stacked constraints & T9 stacked file menu!)
    for (const auto& [parent, kids] : by_parent) {
        if (!parent) continue;
        for (size_t i = 0; i < kids.size(); ++i) {
            const QRect ri = kids[i]->geometry();
            for (size_t j = i + 1; j < kids.size(); ++j) {
                const QRect inter = ri.intersected(kids[j]->geometry());
                if (inter.width() > 2 && inter.height() > 2) {
                    err_out = QString("[%1] Siblings %2 and %3 inside %4 overlap by %5x%6")
                                  .arg(tag, kids[i]->objectName(), kids[j]->objectName(), parent->objectName())
                                  .arg(inter.width()).arg(inter.height());
                    return false;
                }
            }
        }
    }
    return true;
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

struct IsolatedEnv {
    QTemporaryDir td;
    IsolatedEnv() {
        qputenv("TCAD_AUTOSAVE_DIR", (td.path() + "/autosave").toUtf8());
        qputenv("TCAD_SETTINGS_DIR", (td.path() + "/settings").toUtf8());
    }
};

} // namespace

class Phase3Tests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        qputenv("QT_ENABLE_HIGHDPI_SCALING", "1");
    }

    void cleanupTestCase() {
        clear_test_file_dialog_queue();
        set_test_messagebox_auto_button(0);
    }

    // -----------------------------------------------------------------------
    // Part A: T1 - T12
    // -----------------------------------------------------------------------
    void T1_overlapping_loops_rect_and_circle_tab() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err;
        // Case 1: Rect 40x20 at (0,0) + Rect 10x30 at (15,5), extruded 5 -> 4750.00 mm3
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolRect", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchX", "0", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchY", "0", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchW", "40", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchH", "20", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolRect", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchX", "15", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchY", "5", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchW", "10", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchH", "30", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchExtrude", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "5", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        const auto m1 = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[T1] rect+rect vol=%1 mm3 (expected=4750.00), valid=%2, solids=%3")
                                 .arg(m1.volume_mm3, 0, 'f', 2).arg(m1.valid).arg(m1.solid_count);
        save_p3_shot(win.get(), "T1_overlap_rects.png");
        QVERIFY2(m1.valid && m1.solid_count >= 1, "T1 rect+rect did not produce valid closed solid");
        QVERIFY2(approx_rel(m1.volume_mm3, 4750.00), qPrintable(QString("T1 rect+rect vol=%1 != 4750.00").arg(m1.volume_mm3, 0, 'f', 2)));

        // Case 2: Circle D60 at (0,0) + Rect 20x10 at (25,-5), extruded 6 -> 17872.97 mm3
        set_test_messagebox_auto_button(QMessageBox::Discard);
        QVERIFY2(click_button(win.get(), "btnFileMenu", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnNewPart", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolCircle", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleDia", "60", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleX", "0", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleY", "0", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolRect", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchX", "25", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchY", "-5", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchW", "20", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchH", "10", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchExtrude", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "6", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        const auto m2 = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[T1] disc+tab vol=%1 mm3 (expected=17872.97), valid=%2, solids=%3, planar=%4")
                                 .arg(m2.volume_mm3, 0, 'f', 2).arg(m2.valid).arg(m2.solid_count).arg(m2.planar_face_count);
        save_p3_shot(win.get(), "T1_disc_and_tab.png");
        QVERIFY2(m2.valid && m2.solid_count == 1 && m2.planar_face_count >= 5, "T1 disc+tab is not a valid closed solid with top/bottom caps");
        QVERIFY2(approx_rel(m2.volume_mm3, 17872.97), qPrintable(QString("T1 disc+tab vol=%1 != 17872.97").arg(m2.volume_mm3, 0, 'f', 2)));
    }

    void T2_closed_solid_validation_on_every_feature() {
        // Verify T1b cannot slip through as a hollow open shell (planar caps >= 5, solid_count == 1, valid == true)
        // AND verify self-intersecting bowtie sketch is rejected (previous solid preserved, error shown)
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err;
        // Build a valid base box first
        QVERIFY2(make_box(win.get(), 40.0, 20.0, 10.0, err), qPrintable(err));
        const double v0 = inspect_displayed_shape(win.get()).volume_mm3;
        // Draw an asymmetric self-intersecting bowtie (non-zero signed area!) on top face and try to extrude it -> must FAIL!
        QVERIFY2(click_viewport_world(win.get(), 20.0, 10.0, 10.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCtxSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolLine", &err), qPrintable(err));
        QVERIFY2(drag_sketch_uv(win.get(), 2.0, 2.0, 34.0, 18.0, &err), qPrintable(err));
        QVERIFY2(drag_sketch_uv(win.get(), 34.0, 18.0, 34.0, 2.0, &err), qPrintable(err));
        QVERIFY2(drag_sketch_uv(win.get(), 34.0, 2.0, 2.0, 10.0, &err), qPrintable(err));
        QVERIFY2(drag_sketch_uv(win.get(), 2.0, 10.0, 2.0, 2.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchExtrude", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "5", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));
        auto* err_lbl = win->findChild<QLabel*>("lblErrorBanner");
        const auto m = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[T2] asym bowtie err='%1' valid=%2 vol=%3").arg(err_lbl ? err_lbl->text() : "").arg(m.valid).arg(m.volume_mm3, 0, 'f', 2);
        QVERIFY2(err_lbl && err_lbl->isVisible() && !err_lbl->text().isEmpty(), "T2: Self-intersecting sketch was not rejected with error");
        QVERIFY2(m.valid && approx_rel(m.volume_mm3, v0), "T2: Failed feature corrupted previous valid solid");
    }

    void T3_two_edge_closed_loops() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err;
        // Half disc: 1 line (0,0)-(40,0) + 1 arc (40,0)-(0,0) through (20,20), extruded 5 -> 0.5*pi*400*5 = 3141.59 mm3
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolLine", &err), qPrintable(err));
        QVERIFY2(drag_sketch_uv(win.get(), 0.0, 0.0, 40.0, 0.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchMore", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolArc", &err), qPrintable(err));
        QVERIFY2(click_sketch_uv(win.get(), 40.0, 0.0, &err), qPrintable(err));
        QVERIFY2(click_sketch_uv(win.get(), 0.0, 0.0, &err), qPrintable(err));
        QVERIFY2(click_sketch_uv(win.get(), 20.0, 20.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchExtrude", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "5", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        const double exp_half = 0.5 * kPi * 20.0 * 20.0 * 5.0; // 3141.59
        const auto m1 = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[T3/M2] line+arc half-disc vol=%1 mm3 (expected=%2)").arg(m1.volume_mm3, 0, 'f', 2).arg(exp_half, 0, 'f', 2);
        save_p3_shot(win.get(), "M2_half_disc.png");
        QVERIFY2(m1.valid && approx_rel(m1.volume_mm3, exp_half, 0.002), "T3: Line + Arc 2-edge loop extrude failed");

        // Arc + Arc 2-edge closed disc: top semicircle + bottom semicircle of R15, extruded 4 -> pi*225*4 = 2827.43 mm3
        set_test_messagebox_auto_button(QMessageBox::Discard);
        QVERIFY2(click_button(win.get(), "btnFileMenu", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnNewPart", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchMore", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolArc", &err), qPrintable(err));
        QVERIFY2(click_sketch_uv(win.get(), -15.0, 0.0, &err), qPrintable(err));
        QVERIFY2(click_sketch_uv(win.get(), 15.0, 0.0, &err), qPrintable(err));
        QVERIFY2(click_sketch_uv(win.get(), 0.0, 15.0, &err), qPrintable(err));
        QVERIFY2(click_sketch_uv(win.get(), 15.0, 0.0, &err), qPrintable(err));
        QVERIFY2(click_sketch_uv(win.get(), -15.0, 0.0, &err), qPrintable(err));
        QVERIFY2(click_sketch_uv(win.get(), 0.0, -15.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchExtrude", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "4", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));
        const double exp_2arc = kPi * 15.0 * 15.0 * 4.0; // 2827.43
        const auto m2 = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[T3] arc+arc vol=%1 mm3 (expected=%2)").arg(m2.volume_mm3, 0, 'f', 2).arg(exp_2arc, 0, 'f', 2);
        QVERIFY2(m2.valid && approx_rel(m2.volume_mm3, exp_2arc, 0.002), "T3: Arc + Arc 2-edge loop extrude failed");
    }

    void T4_pattern_and_mirror_noop_fail_and_partial_miss() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err;
        // Block 90x35x12 with a D6 hole near x=80 on top face; pattern spacing 100 along +X -> copies miss completely -> MUST FAIL!
        QVERIFY2(make_box(win.get(), 90.0, 35.0, 12.0, err), qPrintable(err));
        QVERIFY2(click_viewport_world(win.get(), 45.0, 17.5, 12.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCtxSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolCircle", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleDia", "6", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleX", "80", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleY", "17.5", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchCut", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpCutThrough", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));
        const double v_after_hole = inspect_displayed_shape(win.get()).volume_mm3;

        QVERIFY2(click_button(win.get(), "btnTreeToggle", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnLinearPattern", &err), qPrintable(err));
        // Support both Phase 3 touch panel (editPatSx + btnPatOk) and Phase 2 fallback (editOpValue + btnOpOk) for baseline run!
        if (win->findChild<QLineEdit*>("editPatSx")) {
            QVERIFY2(type_into(win.get(), "editPatCx", "3", &err), qPrintable(err));
            QVERIFY2(type_into(win.get(), "editPatSx", "50", &err), qPrintable(err));
            QVERIFY2(click_button(win.get(), "btnPatOk", &err), qPrintable(err));
        } else {
            QVERIFY2(type_into(win.get(), "editOpValue", "3,1,50,0", &err), qPrintable(err));
            QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));
        }
        auto* err_lbl = win->findChild<QLabel*>("lblErrorBanner");
        qInfo().noquote() << "[T4] all-miss pattern err:" << (err_lbl ? err_lbl->text() : "");
        QVERIFY2(err_lbl && err_lbl->isVisible() && !err_lbl->text().isEmpty(),
                 "T4: Pattern whose copies all miss the part was accepted without failing");
        QVERIFY2(approx_rel(inspect_displayed_shape(win.get()).volume_mm3, v_after_hole), "T4: Failed pattern changed volume");

        // Mirror about YZ (x=0) for hole at x=80 -> lands at x=-80 (outside [0..90]) -> MUST FAIL!
        QVERIFY2(click_button(win.get(), "btnFeatDelete_3", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnMirrorFeature", &err), qPrintable(err));
        if (win->findChild<QPushButton*>("btnMirrorYZ")) {
            QVERIFY2(click_button(win.get(), "btnMirrorYZ", &err), qPrintable(err));
            QVERIFY2(click_button(win.get(), "btnMirOk", &err), qPrintable(err));
        } else {
            QVERIFY2(type_into(win.get(), "editOpValue", "YZ", &err), qPrintable(err));
            QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));
        }
        qInfo().noquote() << "[T4] missed mirror err:" << (err_lbl ? err_lbl->text() : "");
        QVERIFY2(err_lbl && err_lbl->isVisible() && !err_lbl->text().isEmpty(),
                 "T4: Mirrored hole outside the part was accepted without failing");
    }

    void T5_no_free_text_mirror_plane() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err;
        QVERIFY2(make_box(win.get(), 60.0, 40.0, 10.0, err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnTreeToggle", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnMirrorFeature", &err), qPrintable(err));
        // Mirror must use structured touch buttons (mirrorPanel + btnMirrorMidX), NOT a free-text QLineEdit!
        auto* mp = win->findChild<QWidget*>("mirrorPanel");
        auto* midx = win->findChild<QPushButton*>("btnMirrorMidX");
        auto* op_ed = win->findChild<QLineEdit*>("editOpValue");
        QVERIFY2(mp && mp->isVisible() && midx && midx->isVisible(),
                 "T5: Mirror does not open structured touch plane selector (still free-text)");
        QVERIFY2(!op_ed || !op_ed->isVisible(), "T5: Free-text editOpValue should not be visible for Mirror");
    }

    void T6_revolve_crossing_axis_plain_error() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err;
        // Rectangle x=-5..10, y=0..15 crosses Y axis (x=0)!
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolRect", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchX", "-5", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchY", "0", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchW", "15", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchH", "15", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchMore", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchRevolve", &err), qPrintable(err));
        if (win->findChild<QPushButton*>("btnRevOk")) {
            QVERIFY2(click_button(win.get(), "btnRevOk", &err), qPrintable(err));
        } else {
            QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));
        }
        auto* err_lbl = win->findChild<QLabel*>("lblErrorBanner");
        const QString msg = err_lbl ? err_lbl->text() : "";
        qInfo().noquote() << "[T6] revolve crossing axis error:" << msg;
        QVERIFY2(err_lbl && err_lbl->isVisible() && !msg.isEmpty(), "T6: Missing error for revolve crossing axis");
        QVERIFY2(!msg.contains("BRep_API", Qt::CaseInsensitive) && !msg.contains("command not done", Qt::CaseInsensitive) && !msg.contains("StdFail", Qt::CaseInsensitive),
                 qPrintable("T6: Raw kernel message leaked to UI: " + msg));
        QVERIFY2(msg.contains("axis", Qt::CaseInsensitive), qPrintable("T6: Error does not explain axis crossing: " + msg));
    }

    void T7_fillet_top_edge_then_shell_top_face() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err;
        // 50x30x20 box -> fillet top +X edge R3 -> shell open on top face at 2 mm
        QVERIFY2(make_box(win.get(), 50.0, 30.0, 20.0, err), qPrintable(err));
        QVERIFY2(click_viewport_world(win.get(), 50.0, 15.0, 20.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCtxFillet", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "3", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));
        const double v_fil = inspect_displayed_shape(win.get()).volume_mm3;

        // Click top face (away from the R3 fillet, at x=20, y=15, z=20) -> Shell 2 mm
        QVERIFY2(click_viewport_world(win.get(), 20.0, 15.0, 20.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCtxShell", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "2", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        const auto msh = inspect_displayed_shape(win.get());
        auto* err_lbl = win->findChild<QLabel*>("lblErrorBanner");
        const QString msg = (err_lbl && err_lbl->isVisible()) ? err_lbl->text() : "";
        qInfo().noquote() << QString("[T7] top-edge R3 + shell 2mm: v_fil=%1 -> v_sh=%2 valid=%3 err='%4'")
                                 .arg(v_fil, 0, 'f', 2).arg(msh.volume_mm3, 0, 'f', 2).arg(msh.valid).arg(msg);
        save_p3_shot(win.get(), "T7_fillet_top_then_shell.png");
        // Either Shell succeeds cleanly with hollowed valid solid (vol < v_fil - 5000),
        // OR if kernel genuinely cannot, message MUST NOT falsely blame "wall thickness" and MUST name tangent fillet + way out!
        const bool succeeded = msh.valid && (msh.volume_mm3 < v_fil - 5000.0) && msg.isEmpty();
        const bool honest_diag = !msg.isEmpty() && !msg.contains("wall thickness", Qt::CaseInsensitive) &&
                                 (msg.contains("fillet", Qt::CaseInsensitive) || msg.contains("tangent", Qt::CaseInsensitive));
        QVERIFY2(succeeded || honest_diag, qPrintable("T7 failed with misleading message: " + msg));
    }

    void T8_constraint_bar_390x844_no_overlap_no_clip() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(390, 844);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err;
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchConstraints", &err), qPrintable(err));
        pump_ready(35);
        save_p3_shot(win.get(), "T8_390x844_constraints.png");
        QString lerr;
        QVERIFY2(verify_layout_exhaustive(win.get(), "T8_390x844_constraints", lerr), qPrintable(lerr));
    }

    void T9_file_menu_740x360_no_stacking() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(740, 360);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err;
        QVERIFY2(click_button(win.get(), "btnFileMenu", &err), qPrintable(err));
        pump_ready(35);
        save_p3_shot(win.get(), "T9_740x360_file_menu.png");
        QString lerr;
        QVERIFY2(verify_layout_exhaustive(win.get(), "T9_740x360_file_menu", lerr), qPrintable(lerr));
    }

    void T10_all_panels_menus_banners_layout() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(740, 360);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err, lerr;
        QVERIFY2(click_button(win.get(), "btnStartExamples", &err), qPrintable(err));
        QVERIFY2(verify_layout_exhaustive(win.get(), "T10_740x360_examples", lerr), qPrintable(lerr));
        QVERIFY2(click_button(win.get(), "btnExampleSensorHousing", &err), qPrintable(err));

        // File menu, Settings menu, Measure panel, Op + Numpad, Sketch + More + Constraints
        QVERIFY2(click_button(win.get(), "btnFileMenu", &err), qPrintable(err));
        QVERIFY2(verify_layout_exhaustive(win.get(), "T10_740x360_fileMenu", lerr), qPrintable(lerr));
        QTest::keyClick(win.get(), Qt::Key_Escape);
        pump_ready(20);

        QVERIFY2(click_button(win.get(), "btnMoreMenu", &err), qPrintable(err));
        QVERIFY2(verify_layout_exhaustive(win.get(), "T10_740x360_settings", lerr), qPrintable(lerr));
        QTest::keyClick(win.get(), Qt::Key_Escape);
        pump_ready(20);

        QVERIFY2(click_button(win.get(), "btnMeasureMode", &err), qPrintable(err));
        QVERIFY2(verify_layout_exhaustive(win.get(), "T10_740x360_measure", lerr), qPrintable(lerr));
        QVERIFY2(click_button(win.get(), "btnMeasureClose", &err), qPrintable(err));

        QVERIFY2(click_button(win.get(), "btnCtxSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchMore", &err), qPrintable(err));
        QVERIFY2(verify_layout_exhaustive(win.get(), "T10_740x360_sketch_more", lerr), qPrintable(lerr));
        QTest::keyClick(win.get(), Qt::Key_Escape);
        pump_ready(20);

        QVERIFY2(click_button(win.get(), "btnSketchConstraints", &err), qPrintable(err));
        QVERIFY2(verify_layout_exhaustive(win.get(), "T10_740x360_constraints", lerr), qPrintable(lerr));
    }

    void T11_cli_example_first_frame_util_bar() {
        // Reproduces exact startup sequence of main.cpp with --example 0 at 500, 1180, and 1440 wide!
        IsolatedEnv env;
        const QSize sizes[3] = {{500, 800}, {1180, 820}, {1440, 900}};
        for (const auto& sz : sizes) {
            std::unique_ptr<QMainWindow> win(create_studio_window(false)); // loads example 0 before show()
            win->resize(sz);
            win->show();
            QVERIFY(QTest::qWaitForWindowExposed(win.get()));
            pump_ready(35);
            auto* ub = win->findChild<QWidget*>("utilBar");
            QVERIFY(ub && ub->isVisible());
            qInfo().noquote() << QString("[T11] %1x%2 utilBar=%3x%4")
                                     .arg(sz.width()).arg(sz.height()).arg(ub->width()).arg(ub->height());
            if (sz == QSize(1180, 820)) save_p3_shot(win.get(), "T11_1180x820_example0.png");
            QVERIFY2(ub->width() >= 180, qPrintable(QString("T11: utilBar is a thin sliver (%1px) at %2x%3").arg(ub->width()).arg(sz.width()).arg(sz.height())));
            QString lerr;
            QVERIFY2(verify_layout_exhaustive(win.get(), QString("T11_%1x%2").arg(sz.width()).arg(sz.height()), lerr), qPrintable(lerr));
        }
    }

    void T12_arc_and_trim_param_bar() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err;
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        // Arc tool must show editArcRad (useful field), NOT an empty box with lone Apply
        QVERIFY2(click_button(win.get(), "btnSketchMore", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolArc", &err), qPrintable(err));
        auto* arc_ed = win->findChild<QLineEdit*>("editArcRad");
        QVERIFY2(arc_ed && arc_ed->isVisible(), "T12: Arc tool shows empty param box instead of arc radius field");

        // Trim tool must hide sketchParamBar completely (no empty box with lone Apply!)
        QVERIFY2(click_button(win.get(), "btnSketchMore", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolTrim", &err), qPrintable(err));
        auto* spb = win->findChild<QWidget*>("sketchParamBar");
        QVERIFY2(!spb || !spb->isVisible(), "T12: Trim tool still shows empty sketchParamBar with lone Apply button");
    }

    // -----------------------------------------------------------------------
    // Part B: M1 - M8
    // -----------------------------------------------------------------------
    void M1_overlap_both_orders_cut_and_three_loops() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err;
        // 1) Reversed drawing order of T1a: 10x30 at (15,5) FIRST, then 40x20 at (0,0) -> 4750.00 mm3
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolRect", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchX", "15", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchY", "5", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchW", "10", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchH", "30", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolRect", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchX", "0", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchY", "0", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchW", "40", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchH", "20", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchExtrude", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "5", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));
        const auto m_rev1 = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[M1] reversed rect+rect=%1 mm3 (expected=4750.00)").arg(m_rev1.volume_mm3, 0, 'f', 2);
        QVERIFY2(m_rev1.valid && approx_rel(m_rev1.volume_mm3, 4750.00), "M1 reversed rect+rect mismatch");

        // 2) Reversed drawing order of T1b: Rect 20x10 at (25,-5) FIRST, then Circle D60 at (0,0) -> 17872.97 mm3
        set_test_messagebox_auto_button(QMessageBox::Discard);
        QVERIFY2(click_button(win.get(), "btnFileMenu", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnNewPart", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolRect", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchX", "25", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchY", "-5", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchW", "20", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchH", "10", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolCircle", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleDia", "60", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleX", "0", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleY", "0", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchExtrude", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "6", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));
        const auto m_rev2 = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[M1] reversed disc+tab=%1 mm3 (expected=17872.97)").arg(m_rev2.volume_mm3, 0, 'f', 2);
        QVERIFY2(m_rev2.valid && approx_rel(m_rev2.volume_mm3, 17872.97), "M1 reversed disc+tab mismatch");

        // 3) Overlapping pair as a Cut: 50x45x10 block minus (40x20 at (5,5) + 10x30 at (20,10)) depth 5 -> 22500 - 4750 = 17750.00
        QVERIFY2(click_button(win.get(), "btnFileMenu", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnNewPart", &err), qPrintable(err));
        QVERIFY2(make_box(win.get(), 50.0, 45.0, 10.0, err), qPrintable(err));
        QVERIFY2(click_viewport_world(win.get(), 25.0, 22.5, 10.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCtxSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolRect", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchX", "5", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchY", "5", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchW", "40", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchH", "20", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolRect", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchX", "20", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchY", "10", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchW", "10", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchH", "30", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchCut", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "5", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));
        const auto m_cut = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[M1] overlap cut=%1 mm3 (expected=17750.00)").arg(m_cut.volume_mm3, 0, 'f', 2);
        QVERIFY2(m_cut.valid && approx_rel(m_cut.volume_mm3, 17750.00), "M1 overlap cut mismatch");

        // 4) Three loops: two overlapping rects (40x20 at (0,0) + 10x30 at (15,5) -> 950 mm2) + true hole circle D8 at (8,10) -> (950 - 16*pi)*5 = 4498.67 mm3
        QVERIFY2(click_button(win.get(), "btnFileMenu", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnNewPart", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolRect", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchX", "0", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchY", "0", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchW", "40", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchH", "20", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolRect", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchX", "15", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchY", "5", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchW", "10", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchH", "30", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolCircle", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleDia", "8", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleX", "8", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleY", "10", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchExtrude", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "5", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));
        const double exp_3loop = (950.0 - kPi * 16.0) * 5.0; // 4498.67
        const auto m_3 = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[M1] 3-loop overlap+hole=%1 mm3 (expected=%2)").arg(m_3.volume_mm3, 0, 'f', 2).arg(exp_3loop, 0, 'f', 2);
        save_p3_shot(win.get(), "M1_three_loops.png");
        QVERIFY2(m_3.valid && approx_rel(m_3.volume_mm3, exp_3loop), "M1 3-loop overlap+hole mismatch");
    }

    void M2_half_disc_line_and_arc() {
        // Explicit M2 journey: line 40 + arc R20, extruded 5 = 3141.59 mm3 (using built-in keypad!)
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err;
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolLine", &err), qPrintable(err));
        QVERIFY2(drag_sketch_uv(win.get(), 0.0, 0.0, 40.0, 0.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchMore", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolArc", &err), qPrintable(err));
        QVERIFY2(click_sketch_uv(win.get(), 40.0, 0.0, &err), qPrintable(err));
        QVERIFY2(click_sketch_uv(win.get(), 0.0, 0.0, &err), qPrintable(err));
        QVERIFY2(click_sketch_uv(win.get(), 20.0, 20.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchExtrude", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpenNumpad", &err), qPrintable(err));
        QVERIFY2(enter_via_keypad(win.get(), "5", &err), qPrintable(err));

        const double exp = 0.5 * kPi * 20.0 * 20.0 * 5.0; // 3141.59
        const auto m = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[M2] half-disc vol=%1 mm3 (expected=%2)").arg(m.volume_mm3, 0, 'f', 2).arg(exp, 0, 'f', 2);
        QVERIFY2(m.valid && approx_rel(m.volume_mm3, exp, 0.002), "M2 half-disc volume mismatch");
    }

    void M3_side_face_pattern_along_tapped_edge() {
        // Block 90x35x12, D4 hole on long side (+Y), 3 copies at 20 mm along tapped long edge -> 36480.53 mm3
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err;
        QVERIFY2(make_box(win.get(), 90.0, 35.0, 12.0, err), qPrintable(err));
        // Rotate slightly so +Y long side face is clearly visible
        auto* vp = must_find(win.get(), "cadViewport");
        drag_viewport_px(vp, QPoint(720, 450), QPoint(620, 430));
        QVERIFY2(click_viewport_world(win.get(), 45.0, 35.0, 6.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCtxSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolCircle", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleDia", "4", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleX", "25", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleY", "6", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchCut", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpCutThrough", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        // Open Linear Pattern touch panel, tap long top-front edge for direction, set 3 copies via stepper, spacing 20 via keypad!
        QVERIFY2(click_button(win.get(), "btnTreeToggle", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnLinearPattern", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnPatPickDir1", &err), qPrintable(err));
        // Tap long edge along X at (45, 35, 12)
        QVERIFY2(click_viewport_world(win.get(), 45.0, 35.0, 12.0, &err), qPrintable(err));
        // Default count=2 -> tap '+' once -> 3 copies!
        QVERIFY2(click_button(win.get(), "btnPatCxPlus", &err), qPrintable(err));
        // Spacing 20 via built-in touch keypad!
        QVERIFY2(click_button(win.get(), "btnPatSxKeypad", &err), qPrintable(err));
        QVERIFY2(enter_via_keypad(win.get(), "20", &err), qPrintable(err));
        save_p3_shot(win.get(), "M3_side_pattern_preview.png");
        QVERIFY2(click_button(win.get(), "btnPatOk", &err), qPrintable(err));

        const double exp = 90.0 * 35.0 * 12.0 - 3.0 * kPi * 4.0 * 35.0; // 36480.53
        const auto m = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[M3] side-face 3x pattern vol=%1 mm3 (expected=%2)").arg(m.volume_mm3, 0, 'f', 2).arg(exp, 0, 'f', 2);
        save_p3_shot(win.get(), "M3_side_face_pattern.png");
        QVERIFY2(m.valid && approx_rel(m.volume_mm3, exp), "M3 side-face pattern volume mismatch");
    }

    void M4_circular_pattern_about_round_face() {
        // Disc D60 at (0,0) + tab 20x10 at (25,-5), extruded 6 (17872.97)
        // D4 hole at (25, 0) -> on top face, face origin is (-30, -30), so disc center is (30, 30), r=25 above center is (30, 55)!
        // 6 copies about disc's own round cylindrical face -> 17872.97 - 6*pi*4*6 = 17420.58 mm3
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err;
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolCircle", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleDia", "60", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleX", "0", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleY", "0", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolRect", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchX", "25", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchY", "-5", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchW", "20", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchH", "10", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchExtrude", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "6", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        // Cut D4 hole at radius 25 above disc center: world (0, 25, 6) -> sketch uv (30, 55) on top face!
        QVERIFY2(click_viewport_world(win.get(), 0.0, 0.0, 6.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCtxSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolCircle", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleDia", "4", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleX", "30", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleY", "55", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchCut", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpCutThrough", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        // Circular Pattern: tap Pick Axis -> tap disc's cylindrical outer wall at (0, 30, 3) -> 6 copies -> OK!
        QVERIFY2(click_button(win.get(), "btnTreeToggle", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCircularPattern", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCircPickAxis", &err), qPrintable(err));
        QVERIFY2(click_viewport_world(win.get(), 0.0, 30.0, 3.0, &err), qPrintable(err));
        // Default count = 6; apply!
        QVERIFY2(click_button(win.get(), "btnCircOk", &err), qPrintable(err));

        const double exp = 17872.97 - 6.0 * kPi * 4.0 * 6.0; // 17420.58
        const auto m = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[M4] circular about round face vol=%1 mm3 (expected=%2)").arg(m.volume_mm3, 0, 'f', 2).arg(exp, 0, 'f', 2);
        save_p3_shot(win.get(), "M4_circular_round_axis.png");
        QVERIFY2(m.valid && approx_rel(m.volume_mm3, exp), "M4 circular pattern about round face mismatch");
    }

    void M5_mirror_middle_x_then_edit_to_middle_y() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err;
        // Block 90x35x12 at origin, D5 hole at (10,8)
        QVERIFY2(make_box(win.get(), 90.0, 35.0, 12.0, err), qPrintable(err));
        QVERIFY2(click_viewport_world(win.get(), 45.0, 17.5, 12.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCtxSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolCircle", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleDia", "5", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleX", "10", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleY", "8", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchCut", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpCutThrough", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        QVERIFY2(click_button(win.get(), "btnTreeToggle", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnMirrorFeature", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnMirrorMidX", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnMirOk", &err), qPrintable(err));
        const double exp = 90.0 * 35.0 * 12.0 - 2.0 * kPi * 6.25 * 12.0; // 37328.76
        const auto m1 = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[M5] mirror MidX vol=%1 mm3 (expected=%2)").arg(m1.volume_mm3, 0, 'f', 2).arg(exp, 0, 'f', 2);
        save_p3_shot(win.get(), "M5_mirror_midx.png");
        QVERIFY2(m1.valid && approx_rel(m1.volume_mm3, exp), "M5 mirror MidX mismatch");

        // Edit Mirror feature #3 -> switch to Mid Y!
        QVERIFY2(click_button(win.get(), "btnFeatEdit_3", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnMirrorMidY", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnMirOk", &err), qPrintable(err));
        const auto m2 = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[M5] mirror edited MidY vol=%1 mm3 (expected=%2)").arg(m2.volume_mm3, 0, 'f', 2).arg(exp, 0, 'f', 2);
        save_p3_shot(win.get(), "M5_mirror_midy.png");
        QVERIFY2(m2.valid && approx_rel(m2.volume_mm3, exp), "M5 mirror MidY mismatch");
    }

    void M6_revolve_cut_groove() {
        // Cylinder D40 x H20 (25132.74 mm3), revolve-cut groove 2 mm deep (r=18..20) and 4 mm wide (z=8..12) -> 24177.70 mm3
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err;
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolCircle", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleDia", "40", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleX", "0", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleY", "0", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchExtrude", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "20", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        // Sketch on XZ plane (u=X, v=Z): groove rectangle x=18..22 (2mm into R20), y=8..12 (4mm tall)
        QVERIFY2(click_button(win.get(), "btnCtxSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchMore", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnPlaneXZ", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolRect", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchX", "18", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchY", "8", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchW", "4", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchH", "4", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));

        // Revolve Cut 360 deg about Y (sketch v-axis = world Z = cylinder axis!)
        QVERIFY2(click_button(win.get(), "btnSketchMore", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchRevolve", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnRevCut", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnRevOk", &err), qPrintable(err));

        const double exp = kPi * 400.0 * 20.0 - kPi * (400.0 - 324.0) * 4.0; // 24177.70
        const auto m = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[M6] groove revolve-cut vol=%1 mm3 (expected=%2)").arg(m.volume_mm3, 0, 'f', 2).arg(exp, 0, 'f', 2);
        save_p3_shot(win.get(), "M6_groove.png");
        QVERIFY2(m.valid && approx_rel(m.volume_mm3, exp), "M6 groove revolve-cut mismatch");
    }

    void M7_pattern_two_features_and_edit_pocket() {
        // Plate 100x40x12, through hole D6 at (15,20) [feat 2] + blind pocket 8x8 depth 4 at (15,10) [feat 3]
        // Linear pattern targeting BOTH feat 2 and feat 3: 3 copies at 30 mm along X
        // Then edit pocket depth 4 -> 7 -> all 3 pocket copies deepen!
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err;
        QVERIFY2(make_box(win.get(), 100.0, 40.0, 12.0, err), qPrintable(err));

        // Feature 2: D6 through hole at (15, 28)
        QVERIFY2(click_viewport_world(win.get(), 50.0, 20.0, 12.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCtxSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolCircle", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleDia", "6", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleX", "15", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleY", "28", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchCut", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpCutThrough", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        // Feature 3: 8x8 blind pocket depth 4 at (11, 8)
        QVERIFY2(click_viewport_world(win.get(), 50.0, 20.0, 12.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCtxSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolRect", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchX", "11", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchY", "8", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchW", "8", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchH", "8", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchCut", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "4", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        // Open Linear Pattern: select BOTH feature 2 and feature 3!
        QVERIFY2(click_button(win.get(), "btnTreeToggle", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnLinearPattern", &err), qPrintable(err));
        // Feature 3 is selected by default; tap feature 2 chip to include it too!
        QVERIFY2(click_button(win.get(), "btnPatFeat_2", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnPatCxPlus", &err), qPrintable(err)); // 2 -> 3
        QVERIFY2(type_into(win.get(), "editPatSx", "30", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnPatOk", &err), qPrintable(err));

        const double exp1 = 100.0 * 40.0 * 12.0 - 3.0 * kPi * 9.0 * 12.0 - 3.0 * 64.0 * 4.0;
        const auto m1 = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[M7] 2-feat pattern vol=%1 mm3 (expected=%2)").arg(m1.volume_mm3, 0, 'f', 2).arg(exp1, 0, 'f', 2);
        QVERIFY2(m1.valid && approx_rel(m1.volume_mm3, exp1), "M7 2-feature pattern volume mismatch");

        // Edit pocket #3 depth 4 -> 7 -> all 3 copies follow!
        QVERIFY2(click_button(win.get(), "btnFeatEdit_3", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "7", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        const double exp2 = 100.0 * 40.0 * 12.0 - 3.0 * kPi * 9.0 * 12.0 - 3.0 * 64.0 * 7.0;
        const auto m2 = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[M7] after pocket edit 4->7 vol=%1 mm3 (expected=%2)").arg(m2.volume_mm3, 0, 'f', 2).arg(exp2, 0, 'f', 2);
        save_p3_shot(win.get(), "M7_multi_feature_pattern.png");
        QVERIFY2(m2.valid && approx_rel(m2.volume_mm3, exp2), "M7 edited pocket did not propagate to all pattern copies");
    }

    void M8_every_panel_every_size() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err, lerr;
        QVERIFY2(click_button(win.get(), "btnStartExamples", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnExampleSensorHousing", &err), qPrintable(err));

        const QSize sizes[11] = {
            {360, 640}, {390, 844}, {500, 800}, {600, 960},
            {740, 360}, {820, 900}, {900, 420}, {1024, 640},
            {1180, 820}, {1440, 900}, {2560, 1440}
        };
        for (const auto& sz : sizes) {
            win->resize(sz);
            pump_ready(30);
            const QString tag = QString("%1x%2").arg(sz.width()).arg(sz.height());

            // 1) Idle
            QVERIFY2(verify_layout_exhaustive(win.get(), tag + "_idle", lerr), qPrintable(lerr));

            // 2) File Menu
            QVERIFY2(click_button(win.get(), "btnFileMenu", &err), qPrintable(err));
            QVERIFY2(verify_layout_exhaustive(win.get(), tag + "_fileMenu", lerr), qPrintable(lerr));
            QTest::keyClick(win.get(), Qt::Key_Escape);
            pump_ready(15);

            // 3) Settings Menu
            QVERIFY2(click_button(win.get(), "btnMoreMenu", &err), qPrintable(err));
            QVERIFY2(verify_layout_exhaustive(win.get(), tag + "_studioMenu", lerr), qPrintable(lerr));
            QTest::keyClick(win.get(), Qt::Key_Escape);
            pump_ready(15);

            // 4) Feature Tree + Linear Pattern panel + Mirror panel
            QVERIFY2(click_button(win.get(), "btnTreeToggle", &err), qPrintable(err));
            QVERIFY2(verify_layout_exhaustive(win.get(), tag + "_tree", lerr), qPrintable(lerr));
            if (sz == QSize(500, 800) || sz == QSize(900, 420)) {
                save_p3_shot(win.get(), QString("M8_%1_tree.png").arg(tag));
            }

            if (win->findChild<QPushButton*>("btnLinearPattern")) {
                QVERIFY2(click_button(win.get(), "btnLinearPattern", &err), qPrintable(err));
                QVERIFY2(verify_layout_exhaustive(win.get(), tag + "_linearPat", lerr), qPrintable(lerr));
                if (sz == QSize(1180, 820) || sz == QSize(500, 800)) {
                    save_p3_shot(win.get(), QString("M8_%1_linearPat.png").arg(tag));
                }
                QTest::keyClick(win.get(), Qt::Key_Escape);
                pump_ready(15);
            }
            if (win->findChild<QPushButton*>("btnMirrorFeature")) {
                QVERIFY2(click_button(win.get(), "btnMirrorFeature", &err), qPrintable(err));
                QVERIFY2(verify_layout_exhaustive(win.get(), tag + "_mirror", lerr), qPrintable(lerr));
                QTest::keyClick(win.get(), Qt::Key_Escape);
                pump_ready(15);
            }
            QVERIFY2(click_button(win.get(), "btnTreeToggle", &err), qPrintable(err));

            // 5) Measure panel
            if (auto* mb = win->findChild<QPushButton*>("btnMeasureMode"); mb && mb->isVisible()) {
                QVERIFY2(click_button(win.get(), "btnMeasureMode", &err), qPrintable(err));
                QVERIFY2(verify_layout_exhaustive(win.get(), tag + "_measure", lerr), qPrintable(lerr));
                QVERIFY2(click_button(win.get(), "btnMeasureClose", &err), qPrintable(err));
            }

            // 6) Sketch mode + More menu + Constraints bar + Error banner (extrude empty sketch)
            QVERIFY2(click_button(win.get(), "btnCtxSketch", &err), qPrintable(err));
            QVERIFY2(verify_layout_exhaustive(win.get(), tag + "_sketch", lerr), qPrintable(lerr));
            QVERIFY2(click_button(win.get(), "btnSketchMore", &err), qPrintable(err));
            QVERIFY2(verify_layout_exhaustive(win.get(), tag + "_sketchMore", lerr), qPrintable(lerr));
            QTest::keyClick(win.get(), Qt::Key_Escape);
            pump_ready(15);
            QVERIFY2(click_button(win.get(), "btnSketchConstraints", &err), qPrintable(err));
            QVERIFY2(verify_layout_exhaustive(win.get(), tag + "_constraints", lerr), qPrintable(lerr));
            if (sz == QSize(390, 844) || sz == QSize(900, 420)) {
                save_p3_shot(win.get(), QString("M8_%1_constraints.png").arg(tag));
            }
            QVERIFY2(click_button(win.get(), "btnSketchExtrude", &err), qPrintable(err)); // triggers error banner
            QVERIFY2(verify_layout_exhaustive(win.get(), tag + "_errorBanner", lerr, true), qPrintable(lerr));
            QVERIFY2(click_button(win.get(), "btnDismissError", &err), qPrintable(err));
            QVERIFY2(click_button(win.get(), "btnSketchCancel", &err), qPrintable(err));
        }
    }

    void M9_relatives_and_unseen_variations() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));
        QString err;

        // 1) T1 relative: Touching adjacent rectangles (20x20 at (0,0) + 20x10 at (20,5)) extruded 5 -> 3000.00 mm3
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolRect", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchX", "0", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchY", "0", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchW", "20", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchH", "20", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolRect", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchX", "20", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchY", "5", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchW", "20", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchH", "10", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchExtrude", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "5", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));
        const auto m_touch = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[Rel/T1] touching rects vol=%1 mm3 (expected=3000.00) valid=%2").arg(m_touch.volume_mm3, 0, 'f', 2).arg(m_touch.valid);
        QVERIFY2(m_touch.valid && approx_rel(m_touch.volume_mm3, 3000.00), "Touching loops extrude mismatch");

        // 2) T1 relative: Overlapping rectangles in Revolve 360 about Y -> 2*pi*(100*15 + 100*20 - 25*17.5) = 19242.26 mm3
        set_test_messagebox_auto_button(QMessageBox::Discard);
        QVERIFY2(click_button(win.get(), "btnFileMenu", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnNewPart", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolRect", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchX", "10", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchY", "0", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchW", "10", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchH", "10", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolRect", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchX", "15", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchY", "5", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchW", "10", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchH", "10", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchMore", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchRevolve", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnRevOk", &err), qPrintable(err));
        const double exp_rev_ov = 2.0 * kPi * (100.0 * 15.0 + 100.0 * 20.0 - 25.0 * 17.5); // 19242.26
        const auto m_rov = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[Rel/T1] overlap revolve vol=%1 mm3 (expected=%2) valid=%3").arg(m_rov.volume_mm3, 0, 'f', 2).arg(exp_rev_ov, 0, 'f', 2).arg(m_rov.valid);
        QVERIFY2(m_rov.valid && approx_rel(m_rov.volume_mm3, exp_rev_ov), "Overlapping loops revolve mismatch");

        // 3) Part B relative: Revolve about a picked custom sketch line at x=5 (rect x=15..25, y=0..10 -> r=10..20, h=10 -> 9424.78 mm3)
        QVERIFY2(click_button(win.get(), "btnFileMenu", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnNewPart", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolLine", &err), qPrintable(err));
        QVERIFY2(drag_sketch_uv(win.get(), 5.0, -5.0, 5.0, 15.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolRect", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchX", "15", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchY", "0", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchW", "10", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchH", "10", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchMore", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchRevolve", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnRevPickLine", &err), qPrintable(err));
        QVERIFY2(click_sketch_uv(win.get(), 5.0, 5.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnRevOk", &err), qPrintable(err));
        const double exp_pickline = kPi * (400.0 - 100.0) * 10.0; // 9424.78
        const auto m_pl = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[Rel/PartB] revolve picked line vol=%1 mm3 (expected=%2) valid=%3").arg(m_pl.volume_mm3, 0, 'f', 2).arg(exp_pickline, 0, 'f', 2).arg(m_pl.valid);
        QVERIFY2(m_pl.valid && approx_rel(m_pl.volume_mm3, exp_pickline, 0.01), "Revolve about picked sketch line mismatch");

        // 4) T4 relative: Partial-miss linear pattern warning + contextBar Linear tool on selected feature face
        QVERIFY2(click_button(win.get(), "btnFileMenu", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnNewPart", &err), qPrintable(err));
        QVERIFY2(make_box(win.get(), 90.0, 35.0, 12.0, err), qPrintable(err));
        QVERIFY2(click_viewport_world(win.get(), 45.0, 17.5, 12.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCtxSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolCircle", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleDia", "6", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleX", "50", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleY", "17.5", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchCut", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpCutThrough", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));
        // Tap top face -> verify btnCtxLinear is offered on contextBar when a feature face is selected!
        QVERIFY2(click_viewport_world(win.get(), 20.0, 17.5, 12.0, &err), qPrintable(err));
        auto* ctx_lin = win->findChild<QPushButton*>("btnCtxLinear");
        QVERIFY2(ctx_lin && ctx_lin->isVisible(), "Part B: Context bar did not offer Linear Pattern when feature face selected");
        QVERIFY2(click_button(win.get(), "btnCtxClear", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnTreeToggle", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnLinearPattern", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editPatCx", "4", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editPatSx", "25", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnPatOk", &err), qPrintable(err));
        const double exp_partmiss = 90.0 * 35.0 * 12.0 - 2.0 * kPi * 9.0 * 12.0; // 37121.42
        const auto m_pm = inspect_displayed_shape(win.get());
        QString warn_found;
        for (auto* l : win->findChildren<QLabel*>()) {
            if (l->text().contains("missed the part", Qt::CaseInsensitive)) { warn_found = l->text(); break; }
        }
        qInfo().noquote() << QString("[Rel/T4] partial-miss vol=%1 mm3 (expected=%2) warn='%3'").arg(m_pm.volume_mm3, 0, 'f', 2).arg(exp_partmiss, 0, 'f', 2).arg(warn_found);
        QVERIFY2(m_pm.valid && approx_rel(m_pm.volume_mm3, exp_partmiss), "Partial-miss pattern volume mismatch");
        QVERIFY2(warn_found.contains("2") && warn_found.contains("missed", Qt::CaseInsensitive), "Partial-miss warning missing missed count");

        // 5) T7 relative: Top-edge fillet R8 + Shell 1 mm AND Shell 2 mm on 50x30x20 box
        for (const double wall : {1.0, 2.0}) {
            QVERIFY2(click_button(win.get(), "btnFileMenu", &err), qPrintable(err));
            QVERIFY2(click_button(win.get(), "btnNewPart", &err), qPrintable(err));
            QVERIFY2(make_box(win.get(), 50.0, 30.0, 20.0, err), qPrintable(err));
            QVERIFY2(click_viewport_world(win.get(), 50.0, 15.0, 20.0, &err), qPrintable(err));
            QVERIFY2(click_button(win.get(), "btnCtxFillet", &err), qPrintable(err));
            QVERIFY2(type_into(win.get(), "editOpValue", "8", &err), qPrintable(err));
            QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));
            const double vf = inspect_displayed_shape(win.get()).volume_mm3;
            QVERIFY2(click_viewport_world(win.get(), 15.0, 15.0, 20.0, &err), qPrintable(err));
            QVERIFY2(click_button(win.get(), "btnCtxShell", &err), qPrintable(err));
            QVERIFY2(type_into(win.get(), "editOpValue", QString::number(wall, 'g', 4), &err), qPrintable(err));
            QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));
            const auto ms = inspect_displayed_shape(win.get());
            auto* eb = win->findChild<QLabel*>("lblErrorBanner");
            const QString msg = (eb && eb->isVisible()) ? eb->text() : "";
            qInfo().noquote() << QString("[Rel/T7] top-edge R8 + shell %1mm: v_fil=%2 -> v_sh=%3 valid=%4 err='%5'")
                                     .arg(wall, 0, 'f', 1).arg(vf, 0, 'f', 2).arg(ms.volume_mm3, 0, 'f', 2).arg(ms.valid).arg(msg);
            const bool ok = (ms.valid && ms.volume_mm3 < vf - 4000.0 && msg.isEmpty()) ||
                            (!msg.isEmpty() && !msg.contains("wall thickness", Qt::CaseInsensitive) && msg.contains("fillet", Qt::CaseInsensitive));
            QVERIFY2(ok, qPrintable(QString("T7 R8 + shell %1mm failed: %2").arg(wall).arg(msg)));
        }
    }
};

QTEST_MAIN(Phase3Tests)
#include "test_phase3.moc"
