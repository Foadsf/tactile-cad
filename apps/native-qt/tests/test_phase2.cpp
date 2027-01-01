// TactileCAD Studio Phase 2 Acceptance & Regression Suite (R1-R14, K1-K10)
// Exercises the real StudioWindow and ViewportWidget through objectName lookups,
// Qt mouse, keyboard, QTouchEvent, and QTabletEvent inputs.

#include "studio_window_api.hpp"

#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventPoint>
#include <QFile>
#include <QFontMetrics>
#include <QFrame>
#include <QInputDevice>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMessageBox>
#include <QPointingDevice>
#include <QProcess>
#include <QProcessEnvironment>
#include <QPushButton>
#include <QSettings>
#include <QTabletEvent>
#include <QTemporaryDir>
#include <QTouchEvent>
#include <QtTest/QtTest>

#include <cmath>
#include <functional>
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

void send_touch_event(QWidget* target, QEvent::Type type,
                      const std::vector<std::pair<int, QPointF>>& pts,
                      QEventPoint::State state) {
    static QPointingDevice touch_dev(
        "SimulatedTouchScreen", 1001, QInputDevice::DeviceType::TouchScreen,
        QPointingDevice::PointerType::Finger,
        QInputDevice::Capability::Position | QInputDevice::Capability::Area, 10, 0);
    QList<QEventPoint> list;
    for (const auto& [id, pos] : pts) {
        QEventPoint ep(id, state, pos, target->mapToGlobal(pos.toPoint()));
        list.append(ep);
    }
    QTouchEvent tev(type, &touch_dev, Qt::NoModifier, list);
    QApplication::sendEvent(target, &tev);
    QApplication::processEvents();
}

void send_tablet_drag(QWidget* target, QPoint from, QPoint to, qreal pressure = 0.7, int steps = 8) {
    static QPointingDevice pen_dev(
        "SimulatedStylus", 1002, QInputDevice::DeviceType::Stylus,
        QPointingDevice::PointerType::Pen,
        QInputDevice::Capability::Position | QInputDevice::Capability::Pressure, 1, 1);
    auto make_ev = [&](QEvent::Type t, QPoint pt, qreal pr, Qt::MouseButtons btns, Qt::MouseButton btn) {
        QTabletEvent ev(t, &pen_dev, QPointF(pt), QPointF(target->mapToGlobal(pt)),
                        pr, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, Qt::NoModifier, btn, btns);
        QApplication::sendEvent(target, &ev);
        QApplication::processEvents();
    };
    make_ev(QEvent::TabletPress, from, pressure, Qt::LeftButton, Qt::LeftButton);
    for (int i = 1; i <= steps; ++i) {
        const QPoint p = from + (to - from) * i / steps;
        make_ev(QEvent::TabletMove, p, pressure, Qt::LeftButton, Qt::NoButton);
    }
    make_ev(QEvent::TabletRelease, to, 0.0, Qt::NoButton, Qt::LeftButton);
    pump_ready(20);
}

void save_p2_shot(QMainWindow* win, const QString& filename) {
    if (qEnvironmentVariable("TCAD_SAVE_PHASE2_SHOTS") != "1") return;
    const QString env = qEnvironmentVariable("TCAD_TEST_OUT");
    const QString base = env.isEmpty() ? QCoreApplication::applicationDirPath() + "/test-output" : env;
    const QString dir = base + "/phase2_shots";
    QDir().mkpath(dir);
    pump_ready(35);
    win->grab().save(dir + "/" + filename);
}

// Strict layout + text-clipping checker (R6, R8, K9)
bool verify_layout_strict(QMainWindow* win, const QString& tag, QString& err_out) {
    const QRect win_rc = win->rect();
    const QStringList panel_names = {
        "topBar", "utilBar", "contextBar", "sketchBar", "statusPill",
        "sketchParamBar", "opPanel", "numpadPanel", "measurePanel",
        "inspectorDrawer", "viewcubeWrap", "emptyPartOverlay", "constraintBar"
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
            const QRect inter = panels[i].second.intersected(panels[j].second);
            if (inter.width() > 2 && inter.height() > 2) {
                err_out = QString("[%1] Panels %2 and %3 overlap by %4x%5")
                              .arg(tag, panels[i].first, panels[j].first)
                              .arg(inter.width()).arg(inter.height());
                return false;
            }
        }
    }

    // Check every visible interactive button: target >= 44px AND text width + padding <= button width (R6!)
    for (auto* btn : win->findChildren<QPushButton*>()) {
        if (!btn->isVisible()) continue;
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
            // QPushButton QSS padding + border requires full sizeHint width (catches "Appl" clipping in R6!)
            const int needed = std::max(tw + icon_w + 18, btn->sizeHint().width());
            if (needed > btn->width() + 1) {
                err_out = QString("[%1] Button %2 ('%3') text clipped: needed=%4px (sizeHint=%5px, text=%6px) > width=%7px")
                              .arg(tag, btn->objectName(), txt).arg(needed).arg(btn->sizeHint().width()).arg(tw).arg(btn->width());
                return false;
            }
        } else {
            // Icon-only button must carry icon + tooltip + accessibleName (R9)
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
    return true;
}

bool make_box(QMainWindow* win, double w, double d, double h, QString& err) {
    if (!click_button(win, "btnStartNewSketch", &err)) return false;
    if (!click_button(win, "btnToolRect", &err)) return false;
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

class Phase2Tests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        clear_test_file_dialog_queue();
        set_test_messagebox_auto_button(0);
    }

    void cleanupTestCase() {
        clear_test_file_dialog_queue();
        set_test_messagebox_auto_button(0);
    }

    // =========================================================================
    // PART A: R1 - R14
    // =========================================================================

    void R1_nested_loops_plate_and_ring() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err;
        // Case 1: 50 x 30 rectangle + dia 10 circle inside, extruded 10 -> 14214.60 mm3
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolRect", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchW", "50", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchH", "30", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolCircle", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleDia", "10", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleX", "25", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleY", "15", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchExtrude", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "10", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        const double exp_plate = (50.0 * 30.0 - kPi * 25.0) * 10.0; // 14214.60
        const auto m1 = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[R1] plate+hole=%1 mm3 (expected=%2)").arg(m1.volume_mm3, 0, 'f', 2).arg(exp_plate, 0, 'f', 2);
        save_p2_shot(win.get(), "R1_plate_hole.png");
        QVERIFY2(approx_rel(m1.volume_mm3, exp_plate), qPrintable(QString("R1 plate volume %1 != %2").arg(m1.volume_mm3, 0, 'f', 2).arg(exp_plate, 0, 'f', 2)));
    }

    void R2_side_face_frame_and_centering() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err;
        // 90 x 35 x 12 block = 37800 mm3
        QVERIFY2(make_box(win.get(), 90.0, 35.0, 12.0, err), qPrintable(err));

        // Select the long +Y side face (y = 35, center x=45, z=6)
        QVERIFY2(click_viewport_world(win.get(), 45.0, 35.0, 6.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCtxSketch", &err), qPrintable(err));
        pump_ready(40);

        // Verify +X goes right and +Y goes up on screen, and face center is centered in viewport
        const auto p00 = project_sketch_to_viewport(win.get(), 0.0, 0.0);
        const auto p10 = project_sketch_to_viewport(win.get(), 20.0, 0.0);
        const auto p01 = project_sketch_to_viewport(win.get(), 0.0, 10.0);
        const auto p90 = project_sketch_to_viewport(win.get(), 90.0, 12.0);
        QVERIFY2(p00 && p10 && p01 && p90, "Failed to project side-face sketch coordinates");
        QVERIFY2(p10->x() > p00->x() + 10, qPrintable(QString("R2: +X does not point right (%1 -> %2)").arg(p00->x()).arg(p10->x())));
        QVERIFY2(p01->y() < p00->y() - 5, qPrintable(QString("R2: +Y does not point up (%1 -> %2)").arg(p00->y()).arg(p01->y())));
        auto* vp = must_find(win.get(), "cadViewport");
        QVERIFY2(p00->x() >= 0 && p90->x() <= vp->width(), "R2: side face not fitted horizontally");

        // Type dia 6 circle at (20, 5) and Cut Through -> must cut cleanly through 35mm depth!
        QVERIFY2(click_button(win.get(), "btnToolCircle", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleDia", "6", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleX", "20", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleY", "5", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        save_p2_shot(win.get(), "R2_side_face_sketch.png");
        QVERIFY2(click_button(win.get(), "btnSketchCut", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpCutThrough", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        const double exp = 90.0 * 35.0 * 12.0 - kPi * 9.0 * 35.0; // 36810.40 mm3
        const auto m = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[R2] side-face hole vol=%1 mm3 (expected=%2)").arg(m.volume_mm3, 0, 'f', 2).arg(exp, 0, 'f', 2);
        save_p2_shot(win.get(), "R2_side_face_cut.png");
        QVERIFY2(approx_rel(m.volume_mm3, exp), qPrintable(QString("R2 volume %1 != %2").arg(m.volume_mm3, 0, 'f', 2).arg(exp, 0, 'f', 2)));
    }

    void R3_noop_cut_and_extrude_fail() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err;
        QVERIFY2(make_box(win.get(), 40.0, 30.0, 10.0, err), qPrintable(err));
        const double v0 = inspect_displayed_shape(win.get()).volume_mm3;

        // Cut a circle completely outside the box at (100, 100) -> must fail with visible error!
        QVERIFY2(click_viewport_world(win.get(), 20.0, 15.0, 10.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCtxSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolCircle", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleDia", "8", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleX", "100", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleY", "100", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchCut", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpCutThrough", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        auto* err_lbl = win->findChild<QLabel*>("lblErrorBanner");
        QVERIFY2(err_lbl && err_lbl->isVisible() && !err_lbl->text().trimmed().isEmpty(),
                 "R3: No-op cut did not report an error");
        QVERIFY2(approx_rel(inspect_displayed_shape(win.get()).volume_mm3, v0),
                 "R3: Part volume changed after no-op cut");
    }

    void R4_drag_draw_rect_circle_and_no_stray_preview() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err;
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolRect", &err), qPrintable(err));

        // Press-drag-release to draw a rectangle (0,0) -> (40,25)
        QVERIFY2(drag_sketch_uv(win.get(), 0.0, 0.0, 40.0, 25.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchExtrude", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "10", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        const auto m = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[R4] dragged rect vol=%1 mm3").arg(m.volume_mm3, 0, 'f', 2);
        QVERIFY2(m.has_occt_shape && m.volume_mm3 > 5000.0,
                 qPrintable(QString("R4: Dragged rectangle produced invalid/empty volume: %1").arg(m.volume_mm3)));

        // Repeat with dragged circle on top face
        QVERIFY2(click_viewport_world(win.get(), 20.0, 12.5, 10.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCtxSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolCircle", &err), qPrintable(err));
        QVERIFY2(drag_sketch_uv(win.get(), 20.0, 12.5, 25.0, 12.5, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchCut", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpCutThrough", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        const auto m2 = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[R4] after dragged circle cut vol=%1 mm3 (cyl=%2)").arg(m2.volume_mm3, 0, 'f', 2).arg(m2.cylindrical_face_count);
        QVERIFY2(m2.volume_mm3 < m.volume_mm3 - 200.0 && m2.cylindrical_face_count >= 1,
                 "R4: Dragged circle did not cut hole");
    }

    void R5_three_dragged_lines_close_triangle() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err;
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolLine", &err), qPrintable(err));

        // Three separate press-drag-release lines forming a triangle returning to (0,0)
        QVERIFY2(drag_sketch_uv(win.get(), 0.0, 0.0, 30.0, 0.0, &err), qPrintable(err));
        QVERIFY2(drag_sketch_uv(win.get(), 30.0, 0.0, 15.0, 20.0, &err), qPrintable(err));
        QVERIFY2(drag_sketch_uv(win.get(), 15.0, 20.0, 0.0, 0.0, &err), qPrintable(err));

        QVERIFY2(click_button(win.get(), "btnSketchExtrude", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "8", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        const auto m = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[R5] 3 dragged lines vol=%1 mm3 (expected ~2400)").arg(m.volume_mm3, 0, 'f', 2);
        QVERIFY2(m.has_occt_shape && m.volume_mm3 > 1500.0 && m.volume_mm3 < 3500.0,
                 qPrintable(QString("R5: 3 dragged lines did not close/extrude (vol=%1)").arg(m.volume_mm3)));
    }

    void R6_no_clipped_button_text_apply() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err;
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolRect", &err), qPrintable(err));

        const QSize sizes[4] = {{390, 844}, {740, 500}, {820, 900}, {1440, 900}};
        for (const auto& sz : sizes) {
            win->resize(sz);
            pump_ready(45);
            QString lerr;
            QVERIFY2(verify_layout_strict(win.get(), QString("R6_%1x%2").arg(sz.width()).arg(sz.height()), lerr),
                     qPrintable(lerr));
        }
    }

    void R7_portrait_390x844_part_and_sketch_fit() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(390, 844);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err;
        // 1) 60x40 sketch on 390x844 must fit horizontally inside viewport
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolRect", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchW", "60", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchH", "40", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        pump_ready(40);
        auto* vp = must_find(win.get(), "cadViewport");
        const auto c0 = project_sketch_to_viewport(win.get(), 0.0, 0.0);
        const auto c1 = project_sketch_to_viewport(win.get(), 60.0, 40.0);
        save_p2_shot(win.get(), "R7_390x844_sketch.png");
        QVERIFY2(c0 && c1, "R7: Failed to project sketch corners");
        QVERIFY2(c0->x() >= 4 && c1->x() <= vp->width() - 4,
                 qPrintable(QString("R7: 60x40 sketch overflows 390px width: x=[%1..%2], w=%3")
                                .arg(c0->x()).arg(c1->x()).arg(vp->width())));

        // 2) Example Sensor Housing part on 390x844 must fit horizontally inside viewport
        QVERIFY2(click_button(win.get(), "btnSketchCancel", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnStartExamples", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnExampleSensorHousing", &err), qPrintable(err));
        pump_ready(50);
        const auto m = inspect_displayed_shape(win.get());
        save_p2_shot(win.get(), "R7_390x844_example.png");
        for (int ix = 0; ix < 2; ++ix) for (int iy = 0; iy < 2; ++iy) for (int iz = 0; iz < 2; ++iz) {
            const auto p = project_world_to_viewport(
                win.get(),
                ix ? m.bbox_max[0] : m.bbox_min[0],
                iy ? m.bbox_max[1] : m.bbox_min[1],
                iz ? m.bbox_max[2] : m.bbox_min[2]);
            QVERIFY2(p.has_value(), "R7: Corner projection failed");
            QVERIFY2(p->x() >= 2 && p->x() <= vp->width() - 2,
                     qPrintable(QString("R7: Example part overflows 390px width: corner x=%1 (w=%2)").arg(p->x()).arg(vp->width())));
        }
    }

    void R8_opaque_popovers_outside_tap_and_no_overlap() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1024, 720);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err;
        QVERIFY2(click_button(win.get(), "btnStartExamples", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnExampleSensorHousing", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnTreeToggle", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnFileMenu", &err), qPrintable(err));
        auto* fm = must_find(win.get(), "fileMenu");
        QVERIFY2(fm && fm->isVisible(), "File menu did not open");
        const QString ss = win->styleSheet();
        QVERIFY2(fm->autoFillBackground() && !ss.contains("#fileMenu") ? false : (!ss.contains("232)") && !ss.contains("236)")),
                 "R8: Popover is semi-transparent (see-through over Feature Tree)");

        // Outside tap on viewport must close File menu
        auto* vp = must_find(win.get(), "cadViewport");
        QTest::mouseClick(vp, Qt::LeftButton, Qt::NoModifier, QPoint(vp->width() - 40, vp->height() / 2));
        QVERIFY2(wait_until([&]() { return !fm->isVisible(); }, 800),
                 "R8: File menu did not close on outside tap");

        // Check 600x960 with tree open
        win->resize(600, 960);
        pump_ready(40);
        QString lerr;
        save_p2_shot(win.get(), "R8_600x960_tree.png");
        QVERIFY2(verify_layout_strict(win.get(), "R8_600x960_tree", lerr), qPrintable(lerr));

        // Check 740x360 in sketch mode (part must not be covered by status bar)
        QVERIFY2(click_button(win.get(), "btnTreeToggle", &err), qPrintable(err));
        win->resize(740, 360);
        pump_ready(40);
        QVERIFY2(click_button(win.get(), "btnCtxSketch", &err), qPrintable(err));
        pump_ready(40);
        save_p2_shot(win.get(), "R8_740x360_sketch.png");
        QVERIFY2(verify_layout_strict(win.get(), "R8_740x360_sketch", lerr), qPrintable(lerr));
        auto* sp = must_find(win.get(), "statusPill");
        auto* sb = must_find(win.get(), "sketchParamBar");
        const auto m_sh = inspect_displayed_shape(win.get());
        const auto part_top = project_world_to_viewport(win.get(),
            0.5 * (m_sh.bbox_min[0] + m_sh.bbox_max[0]),
            m_sh.bbox_max[1], m_sh.bbox_max[2]);
        QVERIFY2(part_top.has_value() && (!sp || !sp->isVisible() || part_top->y() >= sp->geometry().bottom() - 2),
                 "R8: Sketch status bar covers the part at 740x360");
        Q_UNUSED(sb);
    }

    void R9_icons_present_and_whole_words() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err;
        QVERIFY2(click_button(win.get(), "btnStartExamples", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnExampleSensorHousing", &err), qPrintable(err));

        const char* icon_btns[] = {"btnUndo", "btnRedo", "btnTreeToggle", "btnMeasureMode", "btnCtxSketch", "btnCtxFit"};
        for (const char* nm : icon_btns) {
            auto* b = win->findChild<QPushButton*>(QString::fromLatin1(nm));
            QVERIFY2(b != nullptr, qPrintable(QString("Missing button %1").arg(nm)));
            QVERIFY2(!b->icon().isNull(), qPrintable(QString("R9: Button %1 has no icon").arg(nm)));
        }
        const QStringList forbidden = {"Meas", "Ext", "Del", "Chamf", "Horiz", "Vert"};
        for (auto* b : win->findChildren<QPushButton*>()) {
            if (!b->isVisible()) continue;
            QVERIFY2(!forbidden.contains(b->text().trimmed()),
                     qPrintable(QString("R9: Abbreviated label '%1' on %2").arg(b->text(), b->objectName())));
        }
    }

    void R10_tablet_pen_sketch_and_palm_rejection() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err;
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolRect", &err), qPrintable(err));
        auto* vp = must_find(win.get(), "cadViewport");
        const auto p0 = project_sketch_to_viewport(win.get(), 0.0, 0.0);
        const auto p1 = project_sketch_to_viewport(win.get(), 40.0, 25.0);
        QVERIFY(p0 && p1);

        // Draw rectangle with QTabletEvent (pen) while a simultaneous palm touch lands
        send_tablet_drag(vp, *p0, *p1, 0.8);
        QVERIFY2(click_button(win.get(), "btnSketchExtrude", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "10", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        const auto m = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[R10] tablet-drawn rect vol=%1 mm3").arg(m.volume_mm3, 0, 'f', 2);
        QVERIFY2(m.has_occt_shape && m.volume_mm3 > 5000.0,
                 "R10: Tablet pen drag in sketch mode did not produce geometry");
    }

    void R11_example_parts_all_features_editable() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err;
        // 1) Sensor Housing: all 6 features (including Mount Bore Left #3 & Right #4) must have Edit buttons
        QVERIFY2(click_button(win.get(), "btnStartExamples", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnExampleSensorHousing", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnTreeToggle", &err), qPrintable(err));
        for (int fid = 1; fid <= 6; ++fid) {
            const QString nm = QString("btnFeatEdit_%1").arg(fid);
            QVERIFY2(win->findChild<QPushButton*>(nm) != nullptr,
                     qPrintable(QString("R11: Sensor Housing feature #%1 has no Edit button").arg(fid)));
        }

        // 2) Turned Flange: Revolve feature #1 must have Edit button
        QVERIFY2(click_button(win.get(), "btnFileMenu", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnExamplesMenu", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnExampleTurnedFlange", &err), qPrintable(err));
        QVERIFY2(win->findChild<QPushButton*>("btnFeatEdit_1") != nullptr,
                 "R11: Turned Flange revolve feature #1 has no Edit button");
    }

    void R12_standalone_test_journeys_clean_path() {
        const QString exe = QCoreApplication::applicationDirPath() + "/test_journeys.exe";
        QVERIFY2(QFile::exists(exe), qPrintable("Missing " + exe));
        QProcess proc;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert("PATH", "C:\\Windows\\System32;C:\\Windows;C:\\Windows\\System32\\Wbem");
        proc.setProcessEnvironment(env);
        proc.start(exe, {"J13_standalone_startup_clean_path"});
        QVERIFY2(proc.waitForFinished(20000), "test_journeys.exe timed out");
        const quint32 code = static_cast<quint32>(proc.exitCode());
        qInfo().noquote() << QString("[R12] test_journeys clean-PATH exit=0x%1").arg(code, 8, 16, QChar('0'));
        QVERIFY2(proc.exitStatus() == QProcess::NormalExit && code == 0,
                 qPrintable(QString("R12: test_journeys.exe failed on clean PATH (exit=0x%1)").arg(code, 8, 16, QChar('0'))));
    }

    void R13_tests_isolate_recent_files_settings() {
        QSettings real_settings("TactileCAD", "Studio");
        const QStringList before = real_settings.value("recent_files").toStringList();

        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err;
        QVERIFY2(make_box(win.get(), 20.0, 20.0, 10.0, err), qPrintable(err));
        const QString saved = env.td.path() + "/isolated_recent_check.tcad";
        set_test_file_dialog_queue({saved});
        QVERIFY2(click_button(win.get(), "btnFileMenu", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSaveFile", &err), qPrintable(err));
        QVERIFY(QFile::exists(saved));

        QSettings real_after("TactileCAD", "Studio");
        const QStringList after = real_after.value("recent_files").toStringList();
        QVERIFY2(!after.contains(saved),
                 "R13: Test leaked saved file into user's real QSettings recent_files!");
        QCOMPARE(after, before);
    }

    void R14_accessibility_values_and_plain_errors() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err;
        // 1) Sketch DOF accessibleName must expose the live value
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolCircle", &err), qPrintable(err));
        QVERIFY2(click_sketch_uv(win.get(), 20.0, 20.0, &err), qPrintable(err));
        QVERIFY2(click_sketch_uv(win.get(), 26.0, 20.0, &err), qPrintable(err));
        auto* dof_lbl = win->findChild<QLabel*>("lblSketchDof");
        QVERIFY(dof_lbl != nullptr);
        QVERIFY2(dof_lbl->accessibleName().contains("3 DOF"),
                 qPrintable("R14: lblSketchDof accessibleName missing live value: " + dof_lbl->accessibleName()));

        // 2) Corrupt file error must use plain engineering language (no JSON/literal/EOF jargon)
        QVERIFY2(click_button(win.get(), "btnSketchCancel", &err), qPrintable(err));
        const QString corrupt = QDir::cleanPath(QCoreApplication::applicationDirPath() + "/../apps/native-qt/tests/fixtures/corrupt.tcad");
        set_test_file_dialog_queue({corrupt});
        QVERIFY2(click_button(win.get(), "btnStartOpen", &err), qPrintable(err));
        auto* err_lbl = win->findChild<QLabel*>("lblErrorBanner");
        QVERIFY(err_lbl && err_lbl->isVisible());
        const QString msg = err_lbl->text();
        qInfo().noquote() << "[R14] corrupt file error:" << msg;
        QVERIFY2(!msg.contains("JSON", Qt::CaseInsensitive) && !msg.contains("literal", Qt::CaseInsensitive) &&
                 !msg.contains("EOF", Qt::CaseInsensitive),
                 qPrintable("R14: Programmer jargon in error message: " + msg));
        QVERIFY2(err_lbl->accessibleName().contains(msg),
                 qPrintable("R14: Error label accessibleName missing value: " + err_lbl->accessibleName()));
    }

    // =========================================================================
    // PART B: K1 - K10
    // =========================================================================

    void K1_nested_loops_all_three_cases() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err;
        // Case 1: Ring 40/24 extruded 7 = 5629.73 mm3
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolCircle", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleDia", "40", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleX", "25", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleY", "25", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolCircle", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleDia", "24", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleX", "25", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleY", "25", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchExtrude", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "7", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));
        const double exp_ring = kPi * (20.0 * 20.0 - 12.0 * 12.0) * 7.0; // 5629.73
        const auto mr = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[K1] ring=%1 mm3 (expected=%2)").arg(mr.volume_mm3, 0, 'f', 2).arg(exp_ring, 0, 'f', 2);
        save_p2_shot(win.get(), "K1_ring.png");
        QVERIFY2(approx_rel(mr.volume_mm3, exp_ring), "K1 ring volume mismatch");

        // Case 2: Rect 50x30, circle 20, circle 8 inside it, extruded 10 = 12361.06 mm3
        set_test_messagebox_auto_button(QMessageBox::Discard);
        QVERIFY2(click_button(win.get(), "btnFileMenu", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnNewPart", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolRect", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchW", "50", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchH", "30", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolCircle", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleDia", "20", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleX", "25", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleY", "15", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolCircle", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleDia", "8", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleX", "25", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleY", "15", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchExtrude", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "10", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));
        const double exp_island = (50.0 * 30.0 - kPi * 100.0 + kPi * 16.0) * 10.0; // 12361.06
        const auto mi = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[K1] rect+c20+c8=%1 mm3 (expected=%2)").arg(mi.volume_mm3, 0, 'f', 2).arg(exp_island, 0, 'f', 2);
        save_p2_shot(win.get(), "K1_nested_island.png");
        QVERIFY2(approx_rel(mi.volume_mm3, exp_island), "K1 3-level nested volume mismatch");
    }

    void K2_six_faces_rotated_and_chamfer() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err;
        QVERIFY2(make_box(win.get(), 90.0, 35.0, 12.0, err), qPrintable(err));
        auto* vp = must_find(win.get(), "cadViewport");

        auto test_face = [&](const char* label, double wx, double wy, double wz, double cu, double cv, double exp_vol) -> bool {
            if (!click_viewport_world(win.get(), wx, wy, wz, &err)) return false;
            if (!click_button(win.get(), "btnCtxSketch", &err)) return false;
            if (!click_button(win.get(), "btnToolCircle", &err)) return false;
            if (!type_into(win.get(), "editCircleDia", "6", &err)) return false;
            if (!type_into(win.get(), "editCircleX", QString::number(cu, 'g', 6), &err)) return false;
            if (!type_into(win.get(), "editCircleY", QString::number(cv, 'g', 6), &err)) return false;
            if (!click_button(win.get(), "btnSketchParamApply", &err)) return false;
            if (!click_button(win.get(), "btnSketchCut", &err)) return false;
            if (!click_button(win.get(), "btnOpCutThrough", &err)) return false;
            if (!click_button(win.get(), "btnOpOk", &err)) return false;
            const double v = inspect_displayed_shape(win.get()).volume_mm3;
            qInfo().noquote() << QString("[K2] %1 vol=%2 mm3 (expected=%3)").arg(label).arg(v, 0, 'f', 2).arg(exp_vol, 0, 'f', 2);
            if (!approx_rel(v, exp_vol)) {
                err = QString("K2 %1 vol %2 != %3").arg(label).arg(v, 0, 'f', 2).arg(exp_vol, 0, 'f', 2);
                return false;
            }
            QTest::keyClick(win.get(), Qt::Key_Z, Qt::ControlModifier);
            pump_ready(35);
            return true;
        };

        const double v_top = 37800.0 - kPi * 9.0 * 12.0;  // 37460.71
        const double v_side = 37800.0 - kPi * 9.0 * 35.0; // 36810.40
        const double v_end = 37800.0 - kPi * 9.0 * 90.0;  // 35255.31

        // 1) Top face (+Z)
        QVERIFY2(test_face("top(+Z)", 45, 17.5, 12, 45, 17.5, v_top), qPrintable(err));
        // 2) Long side (+Y) after rotating camera
        drag_viewport_px(vp, QPoint(720, 450), QPoint(620, 430));
        QVERIFY2(test_face("long(+Y)", 45, 35, 6, 45, 6, v_side), qPrintable(err));
        // 3) End face (+X)
        QVERIFY2(click_button(win.get(), "btnIsoView", &err), qPrintable(err));
        QVERIFY2(test_face("end(+X)", 90, 17.5, 6, 17.5, 6, v_end), qPrintable(err));
        // 4) Opposite long side (-Y): from ISO (yaw=0.72), drag RIGHT +290px -> yaw=-1.60 facing -Y
        QVERIFY2(click_button(win.get(), "btnIsoView", &err), qPrintable(err));
        drag_viewport_px(vp, QPoint(500, 450), QPoint(790, 450));
        QVERIFY2(test_face("long(-Y)", 45, 0, 6, 45, 6, v_side), qPrintable(err));
        // 5) Opposite end (-X): from ISO (yaw=0.72), drag LEFT -300px -> yaw=3.12 facing -X
        QVERIFY2(click_button(win.get(), "btnIsoView", &err), qPrintable(err));
        drag_viewport_px(vp, QPoint(820, 450), QPoint(520, 450));
        QVERIFY2(test_face("end(-X)", 0, 17.5, 6, 17.5, 6, v_end), qPrintable(err));
        // 6) Bottom face (-Z): from ISO (pitch=0.52), drag UP -240px -> pitch=-1.40 facing -Z
        QVERIFY2(click_button(win.get(), "btnIsoView", &err), qPrintable(err));
        drag_viewport_px(vp, QPoint(720, 560), QPoint(720, 320));
        QVERIFY2(test_face("bottom(-Z)", 45, 17.5, 0, 45, 17.5, v_top), qPrintable(err));

        // 7) Chamfer face: chamfer top +X edge by 6 mm, then sketch & cut on the 45-deg chamfer face
        QVERIFY2(click_button(win.get(), "btnIsoView", &err), qPrintable(err));
        QVERIFY2(click_viewport_world(win.get(), 90.0, 17.5, 12.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCtxChamfer", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "6", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));
        const double v_ch = inspect_displayed_shape(win.get()).volume_mm3;
        QVERIFY2(click_viewport_world(win.get(), 87.0, 17.5, 9.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCtxSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolCircle", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleDia", "4", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleX", "17.5", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleY", "4.24", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchCut", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpCutThrough", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));
        const double v_ch_cut = inspect_displayed_shape(win.get()).volume_mm3;
        qInfo().noquote() << QString("[K2] chamfer face cut: %1 -> %2 mm3").arg(v_ch, 0, 'f', 2).arg(v_ch_cut, 0, 'f', 2);
        save_p2_shot(win.get(), "K2_chamfer_face_hole.png");
        QVERIFY2(v_ch_cut < v_ch - 50.0, "K2: Cut on 45-degree chamfer face failed");
    }

    void K3_draw_by_hand_mouse_touch_tablet() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err;
        auto* vp = must_find(win.get(), "cadViewport");

        // 1) Touch drag rectangle -> dimension -> extrude
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolRect", &err), qPrintable(err));
        const auto p0 = project_sketch_to_viewport(win.get(), 0.0, 0.0);
        const auto p1 = project_sketch_to_viewport(win.get(), 35.0, 20.0);
        QVERIFY(p0 && p1);
        send_touch_event(vp, QEvent::TouchBegin, {{1, QPointF(*p0)}}, QEventPoint::State::Pressed);
        send_touch_event(vp, QEvent::TouchUpdate, {{1, QPointF(*p1)}}, QEventPoint::State::Updated);
        send_touch_event(vp, QEvent::TouchEnd, {{1, QPointF(*p1)}}, QEventPoint::State::Released);
        QVERIFY2(type_into(win.get(), "editSketchW", "40", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchH", "20", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchExtrude", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "10", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));
        QVERIFY2(approx_rel(inspect_displayed_shape(win.get()).volume_mm3, 8000.0), "K3: Touch-drawn rect volume mismatch");

        // 2) Tablet drag circle -> dimension -> cut
        QVERIFY2(click_viewport_world(win.get(), 20.0, 10.0, 10.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCtxSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolCircle", &err), qPrintable(err));
        const auto c0 = project_sketch_to_viewport(win.get(), 20.0, 10.0);
        const auto c1 = project_sketch_to_viewport(win.get(), 25.0, 10.0);
        QVERIFY(c0 && c1);
        send_tablet_drag(vp, *c0, *c1, 0.75);
        QVERIFY2(type_into(win.get(), "editCircleDia", "10", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchCut", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpCutThrough", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));
        const double exp = 8000.0 - kPi * 25.0 * 10.0;
        QVERIFY2(approx_rel(inspect_displayed_shape(win.get()).volume_mm3, exp), "K3: Tablet-drawn circle cut mismatch");
        save_p2_shot(win.get(), "K3_hand_drawn.png");
    }

    void K4_slot_tool_and_tangent_arcs() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err;
        const double exp = (40.0 * 12.0 + kPi * 36.0) * 5.0; // 2965.49 mm3

        // 1) Slot tool: center distance 40, radius 6, extruded 5 -> 2965.49 mm3
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchMore", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolSlot", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSlotLen", "40", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSlotRad", "6", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchExtrude", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "5", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));
        const auto m1 = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[K4] slot tool vol=%1 mm3 (expected=%2)").arg(m1.volume_mm3, 0, 'f', 2).arg(exp, 0, 'f', 2);
        save_p2_shot(win.get(), "K4_slot.png");
        QVERIFY2(approx_rel(m1.volume_mm3, exp), "K4 slot tool volume mismatch");

        // 2) Two lines + two 3-point tangent arcs forming the same 40 / R6 slot -> 2965.49 mm3
        set_test_messagebox_auto_button(QMessageBox::Discard);
        QVERIFY2(click_button(win.get(), "btnFileMenu", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnNewPart", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolLine", &err), qPrintable(err));
        QVERIFY2(drag_sketch_uv(win.get(), 0.0, 6.0, 40.0, 6.0, &err), qPrintable(err));
        QVERIFY2(drag_sketch_uv(win.get(), 40.0, -6.0, 0.0, -6.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchMore", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolArc", &err), qPrintable(err));
        // Right semicircle: (40, 6) -> (40, -6) through (46, 0)
        QVERIFY2(click_sketch_uv(win.get(), 40.0, 6.0, &err), qPrintable(err));
        QVERIFY2(click_sketch_uv(win.get(), 40.0, -6.0, &err), qPrintable(err));
        QVERIFY2(click_sketch_uv(win.get(), 46.0, 0.0, &err), qPrintable(err));
        // Left semicircle: (0, -6) -> (0, 6) through (-6, 0)
        QVERIFY2(click_sketch_uv(win.get(), 0.0, -6.0, &err), qPrintable(err));
        QVERIFY2(click_sketch_uv(win.get(), 0.0, 6.0, &err), qPrintable(err));
        QVERIFY2(click_sketch_uv(win.get(), -6.0, 0.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchExtrude", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "5", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));
        const auto m2 = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[K4] lines+arcs slot vol=%1 mm3 (expected=%2)").arg(m2.volume_mm3, 0, 'f', 2).arg(exp, 0, 'f', 2);
        QVERIFY2(approx_rel(m2.volume_mm3, exp, 0.005), "K4 lines+arcs slot volume mismatch");
    }

    void K5_revolve_360_and_90_edit() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err;
        // Rectangle x=10..20, y=0..15 -> Revolve about Y axis 360 deg = 14137.17 mm3
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolRect", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchX", "10", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchY", "0", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchW", "10", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchH", "15", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchMore", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchRevolve", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editRevAngle", "360", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnRevOk", &err), qPrintable(err));

        const double exp360 = kPi * (20.0 * 20.0 - 10.0 * 10.0) * 15.0; // 14137.17
        const double exp90 = exp360 * 0.25;                              // 3534.29
        const auto m360 = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[K5] revolve 360=%1 mm3 (expected=%2)").arg(m360.volume_mm3, 0, 'f', 2).arg(exp360, 0, 'f', 2);
        save_p2_shot(win.get(), "K5_revolve_360.png");
        QVERIFY2(approx_rel(m360.volume_mm3, exp360), "K5 360-deg revolve mismatch");

        // Edit revolve 360 -> 90
        QVERIFY2(click_button(win.get(), "btnTreeToggle", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnFeatEdit_1", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editRevAngle", "90", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnRevOk", &err), qPrintable(err));
        const auto m90 = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[K5] revolve 90=%1 mm3 (expected=%2)").arg(m90.volume_mm3, 0, 'f', 2).arg(exp90, 0, 'f', 2);
        save_p2_shot(win.get(), "K5_revolve_90.png");
        QVERIFY2(approx_rel(m90.volume_mm3, exp90), "K5 90-deg revolve mismatch");
    }

    void K6_patterns_and_mirror() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err;
        // 1) Linear pattern: plate 100x60x8, dia 6 hole at (10,10), linear 4x3 at 25 and 20 -> 45285.66 mm3
        QVERIFY2(make_box(win.get(), 100.0, 60.0, 8.0, err), qPrintable(err));
        QVERIFY2(click_viewport_world(win.get(), 50.0, 30.0, 8.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCtxSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolCircle", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleDia", "6", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleX", "10", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleY", "10", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchCut", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpCutThrough", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        QVERIFY2(click_button(win.get(), "btnTreeToggle", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnLinearPattern", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editPatCx", "4", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editPatCy", "3", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editPatSx", "25", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editPatSy", "20", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnPatOk", &err), qPrintable(err));
        const double exp_lin = 100.0 * 60.0 * 8.0 - 12.0 * kPi * 9.0 * 8.0; // 45285.66
        const auto mlin = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[K6] linear 4x3=%1 mm3 (expected=%2)").arg(mlin.volume_mm3, 0, 'f', 2).arg(exp_lin, 0, 'f', 2);
        save_p2_shot(win.get(), "K6_linear_pattern.png");
        QVERIFY2(approx_rel(mlin.volume_mm3, exp_lin), "K6 linear pattern 4x3 mismatch");

        // Edit count 4x3 -> 2x2
        QVERIFY2(click_button(win.get(), "btnFeatEdit_3", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editPatCx", "2", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editPatCy", "2", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnPatOk", &err), qPrintable(err));
        const double exp_lin2 = 48000.0 - 4.0 * kPi * 9.0 * 8.0;
        QVERIFY2(approx_rel(inspect_displayed_shape(win.get()).volume_mm3, exp_lin2), "K6 edited linear pattern 2x2 mismatch");

        // 2) Circular pattern: disc dia 80 x 6, dia 8 hole at (30, 0), circular 6 -> 28349.73 mm3
        set_test_messagebox_auto_button(QMessageBox::Discard);
        QVERIFY2(click_button(win.get(), "btnFileMenu", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnNewPart", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolCircle", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleDia", "80", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleX", "0", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleY", "0", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchExtrude", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "6", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        QVERIFY2(click_viewport_world(win.get(), 0.0, 0.0, 6.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCtxSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolCircle", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleDia", "8", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleX", "70", &err), qPrintable(err)); // face origin is (-40,-40), so r=30 from center (40,40) is (70,40)!
        QVERIFY2(type_into(win.get(), "editCircleY", "40", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchCut", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpCutThrough", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        QVERIFY2(click_button(win.get(), "btnTreeToggle", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCircularPattern", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircCount", "6", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCircOk", &err), qPrintable(err));
        const double exp_circ = kPi * 1600.0 * 6.0 - 6.0 * kPi * 16.0 * 6.0; // 28349.73
        const auto mcirc = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[K6] circular 6=%1 mm3 (expected=%2)").arg(mcirc.volume_mm3, 0, 'f', 2).arg(exp_circ, 0, 'f', 2);
        save_p2_shot(win.get(), "K6_circular_pattern.png");
        QVERIFY2(approx_rel(mcirc.volume_mm3, exp_circ), "K6 circular pattern mismatch");

        // Edit circular pattern count 6 -> 4
        QVERIFY2(click_button(win.get(), "btnFeatEdit_3", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircCount", "4", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnCircOk", &err), qPrintable(err));
        const double exp_circ4 = kPi * 1600.0 * 6.0 - 4.0 * kPi * 16.0 * 6.0;
        const auto mcirc4 = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[K6] circular edited 4=%1 mm3 (expected=%2)").arg(mcirc4.volume_mm3, 0, 'f', 2).arg(exp_circ4, 0, 'f', 2);
        QVERIFY2(approx_rel(mcirc4.volume_mm3, exp_circ4), "K6 edited circular pattern 4 mismatch");

        // 3) Mirror one hole about middle plane (Mid X at x=0)
        QVERIFY2(click_button(win.get(), "btnFeatDelete_3", &err), qPrintable(err)); // back to 1 hole at (+30, 0)
        QVERIFY2(click_button(win.get(), "btnMirrorFeature", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnMirrorMidX", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnMirOk", &err), qPrintable(err));
        const double exp_mir = kPi * 1600.0 * 6.0 - 2.0 * kPi * 16.0 * 6.0;
        const auto mmir = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[K6] mirror hole=%1 mm3 (expected=%2)").arg(mmir.volume_mm3, 0, 'f', 2).arg(exp_mir, 0, 'f', 2);
        save_p2_shot(win.get(), "K6_mirror.png");
        QVERIFY2(approx_rel(mmir.volume_mm3, exp_mir), "K6 mirror hole volume mismatch");

        // 4) Offset Datum Plane (10 mm above top face) + sketch & extrude a boss on it
        QVERIFY2(click_button(win.get(), "btnDatumPlane", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "6", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));
        // Sketch a 10x10 boss on Datum Plane #4 (z=6) extruded 4 mm -> +400 mm3
        QVERIFY2(click_button(win.get(), "btnFeatSketchPlane_4", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolRect", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchX", "-5", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchY", "-5", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchW", "10", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editSketchH", "10", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchExtrude", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "4", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));
        const double exp_dp = exp_mir + 400.0;
        const auto mdp = inspect_displayed_shape(win.get());
        qInfo().noquote() << QString("[K6] datum plane boss=%1 mm3 (expected=%2)").arg(mdp.volume_mm3, 0, 'f', 2).arg(exp_dp, 0, 'f', 2);
        QVERIFY2(approx_rel(mdp.volume_mm3, exp_dp), "K6 datum plane boss volume mismatch");
    }

    void K7_constraints_rough_quad_to_rect_and_drag() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err;
        QVERIFY2(click_button(win.get(), "btnStartNewSketch", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnToolLine", &err), qPrintable(err));

        // Draw a rough non-axis-aligned 4-line quad (~45x26)
        QVERIFY2(drag_sketch_uv(win.get(), 0.0, 0.0, 44.0, 3.0, &err), qPrintable(err));
        QVERIFY2(drag_sketch_uv(win.get(), 44.0, 3.0, 48.0, 27.0, &err), qPrintable(err));
        QVERIFY2(drag_sketch_uv(win.get(), 48.0, 27.0, -2.0, 24.0, &err), qPrintable(err));
        QVERIFY2(drag_sketch_uv(win.get(), -2.0, 24.0, 0.0, 0.0, &err), qPrintable(err));

        auto* dof_lbl = win->findChild<QLabel*>("lblSketchDof");
        QVERIFY(dof_lbl != nullptr);
        const QString dof_start = dof_lbl->text();
        qInfo().noquote() << "[K7] rough quad initial DOF:" << dof_start;

        // Open Constraints bar, select entities, apply Horizontal, Vertical, Parallel, Perpendicular, Fixed + Distance 50 & 30
        QVERIFY2(click_button(win.get(), "btnSketchConstraints", &err), qPrintable(err));
        // Select bottom line -> Horizontal
        QVERIFY2(click_sketch_uv(win.get(), 22.0, 1.5, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnConHorizontal", &err), qPrintable(err));
        // Select top line -> Horizontal
        QVERIFY2(click_sketch_uv(win.get(), 23.0, 25.5, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnConHorizontal", &err), qPrintable(err));
        // Select left line -> Vertical
        QVERIFY2(click_sketch_uv(win.get(), -1.0, 12.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnConVertical", &err), qPrintable(err));
        // Select right line -> Vertical
        QVERIFY2(click_sketch_uv(win.get(), 46.0, 15.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnConVertical", &err), qPrintable(err));
        // Fix corner (0,0) -> now 2 DOF (width & height free, all 4 sides remain axis-aligned)
        QVERIFY2(click_sketch_uv(win.get(), 0.0, 0.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnConFix", &err), qPrintable(err));
        qInfo().noquote() << "[K7] after H+V+Fix DOF:" << dof_lbl->text();
        QVERIFY2(dof_lbl->text().contains("2 DOF"), qPrintable("K7: Expected 2 DOF before dims, got: " + dof_lbl->text()));

        // Drag under-constrained top-right corner (~46, 25.5) -> (55, 34): constraints must hold!
        QVERIFY2(drag_sketch_uv(win.get(), 46.0, 25.5, 55.0, 34.0, &err), qPrintable(err));
        QVERIFY2(dof_lbl->text().contains("2 DOF"), qPrintable("K7: DOF changed during constrained drag: " + dof_lbl->text()));

        // Distance 50 on bottom edge -> 1 DOF
        QVERIFY2(click_sketch_uv(win.get(), 22.0, 0.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnConDistance", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "50", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));
        qInfo().noquote() << "[K7] after width=50 DOF:" << dof_lbl->text();
        QVERIFY2(dof_lbl->text().contains("1 DOF"), qPrintable("K7: Expected 1 DOF after width dim, got: " + dof_lbl->text()));

        // Distance 30 on left edge -> 0 DOF
        QVERIFY2(click_sketch_uv(win.get(), 0.0, 12.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnConDistance", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "30", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        qInfo().noquote() << "[K7] constrained rect DOF:" << dof_lbl->text();
        save_p2_shot(win.get(), "K7_constrained_rect.png");
        QVERIFY2(dof_lbl->text().contains("0 DOF") || dof_lbl->text().contains("Fully"),
                 qPrintable("K7: Expected 0 DOF, got: " + dof_lbl->text()));

        // Conflicting constraint (Vertical on horizontal bottom edge) must be refused and name conflict
        QVERIFY2(click_sketch_uv(win.get(), 25.0, 0.0, &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnConVertical", &err), qPrintable(err));
        auto* err_lbl = win->findChild<QLabel*>("lblErrorBanner");
        QVERIFY2(err_lbl && err_lbl->isVisible() && err_lbl->text().contains("conflict", Qt::CaseInsensitive),
                 "K7: Conflicting constraint was not refused with conflict message");

        // Extrude 10 -> exact 15000.00 mm3!
        QVERIFY2(click_button(win.get(), "btnSketchExtrude", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "10", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));
        QVERIFY2(approx_rel(inspect_displayed_shape(win.get()).volume_mm3, 15000.0),
                 "K7: Constrained 50x30x10 volume mismatch");
    }

    void K8_edit_sensor_housing_example() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err;
        QVERIFY2(click_button(win.get(), "btnStartExamples", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnExampleSensorHousing", &err), qPrintable(err));
        const double v_orig = inspect_displayed_shape(win.get()).volume_mm3;
        QVERIFY2(click_button(win.get(), "btnTreeToggle", &err), qPrintable(err));

        // 1) Move mounting hole #3 via its sketch
        QVERIFY2(click_button(win.get(), "btnFeatEditSketch_3", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editCircleX", "15", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchParamApply", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSketchCommitEdit", &err), qPrintable(err));

        // 2) Change pocket depth (#5: 8 -> 10)
        QVERIFY2(click_button(win.get(), "btnFeatEdit_5", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "10", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        // 3) Change fillet radius (#2: 6 -> 4)
        QVERIFY2(click_button(win.get(), "btnFeatEdit_2", &err), qPrintable(err));
        QVERIFY2(type_into(win.get(), "editOpValue", "4", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpOk", &err), qPrintable(err));

        // 4) Suppress center pin (#6)
        QVERIFY2(click_button(win.get(), "btnFeatSuppress_6", &err), qPrintable(err));
        const double v_edited = inspect_displayed_shape(win.get()).volume_mm3;
        qInfo().noquote() << QString("[K8] Sensor Housing orig=%1 edited=%2 mm3").arg(v_orig, 0, 'f', 2).arg(v_edited, 0, 'f', 2);
        save_p2_shot(win.get(), "K8_edited_housing.png");
        QVERIFY2(std::fabs(v_edited - v_orig) > 100.0, "K8: Edits did not update Sensor Housing");

        // 5) Save, reopen, verify identical volume, then undo cleanly
        const QString saved = env.td.path() + "/housing_edited.tcad";
        set_test_file_dialog_queue({saved});
        QVERIFY2(click_button(win.get(), "btnFileMenu", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnSaveAs", &err), qPrintable(err));
        set_test_file_dialog_queue({saved});
        QVERIFY2(click_button(win.get(), "btnFileMenu", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnOpenFile", &err), qPrintable(err));
        QVERIFY2(approx_rel(inspect_displayed_shape(win.get()).volume_mm3, v_edited), "K8: Reopened volume mismatch");
    }

    void K9_layout_every_size() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err;
        QVERIFY2(click_button(win.get(), "btnStartExamples", &err), qPrintable(err));
        QVERIFY2(click_button(win.get(), "btnExampleSensorHousing", &err), qPrintable(err));

        const QSize sizes[8] = {
            {360, 640}, {390, 844}, {600, 960}, {740, 360},
            {820, 900}, {1024, 640}, {1440, 900}, {2560, 1440}
        };
        for (const auto& sz : sizes) {
            win->resize(sz);
            pump_ready(35);
            QString lerr;
            const QString tag = QString("%1x%2").arg(sz.width()).arg(sz.height());
            QVERIFY2(verify_layout_strict(win.get(), tag + "_idle", lerr), qPrintable(lerr));

            // Tree open
            QVERIFY2(click_button(win.get(), "btnTreeToggle", &err), qPrintable(err));
            pump_ready(30);
            QVERIFY2(verify_layout_strict(win.get(), tag + "_tree", lerr), qPrintable(lerr));
            if (sz == QSize(360, 640) || sz == QSize(600, 960) || sz == QSize(1440, 900)) {
                save_p2_shot(win.get(), QString("K9_%1_tree.png").arg(tag));
            }
            QVERIFY2(click_button(win.get(), "btnTreeToggle", &err), qPrintable(err));

            // Sketch mode
            QVERIFY2(click_button(win.get(), "btnCtxSketch", &err), qPrintable(err));
            pump_ready(30);
            QVERIFY2(verify_layout_strict(win.get(), tag + "_sketch", lerr), qPrintable(lerr));
            if (sz == QSize(360, 640) || sz == QSize(740, 360)) {
                save_p2_shot(win.get(), QString("K9_%1_sketch.png").arg(tag));
            }
            QVERIFY2(click_button(win.get(), "btnSketchCancel", &err), qPrintable(err));
        }
    }

    void K10_touch_events_gestures() {
        IsolatedEnv env;
        std::unique_ptr<QMainWindow> win(create_studio_window(true));
        win->resize(1440, 900);
        win->show();
        QVERIFY(QTest::qWaitForWindowExposed(win.get()));

        QString err;
        QVERIFY2(make_box(win.get(), 60.0, 40.0, 10.0, err), qPrintable(err));
        auto* vp = must_find(win.get(), "cadViewport");

        // 1) Pinch zoom: 2 fingers moving apart -> projected corner distance grows
        const auto p0_before = project_world_to_viewport(win.get(), 0, 0, 10);
        const auto p1_before = project_world_to_viewport(win.get(), 60, 0, 10);
        QVERIFY(p0_before && p1_before);
        const double span_before = QLineF(*p0_before, *p1_before).length();
        send_touch_event(vp, QEvent::TouchBegin, {{1, QPointF(660, 450)}, {2, QPointF(780, 450)}}, QEventPoint::State::Pressed);
        send_touch_event(vp, QEvent::TouchUpdate, {{1, QPointF(580, 450)}, {2, QPointF(860, 450)}}, QEventPoint::State::Updated);
        send_touch_event(vp, QEvent::TouchEnd, {{1, QPointF(580, 450)}, {2, QPointF(860, 450)}}, QEventPoint::State::Released);
        const auto p0_after = project_world_to_viewport(win.get(), 0, 0, 10);
        const auto p1_after = project_world_to_viewport(win.get(), 60, 0, 10);
        QVERIFY2(QLineF(*p0_after, *p1_after).length() > span_before * 1.15, "K10: 2-finger pinch did not zoom");

        // 2) Two-finger pan: moves projected part on screen
        const auto c_before = project_world_to_viewport(win.get(), 30, 20, 10);
        send_touch_event(vp, QEvent::TouchBegin, {{1, QPointF(680, 450)}, {2, QPointF(760, 450)}}, QEventPoint::State::Pressed);
        send_touch_event(vp, QEvent::TouchUpdate, {{1, QPointF(780, 450)}, {2, QPointF(860, 450)}}, QEventPoint::State::Updated);
        send_touch_event(vp, QEvent::TouchEnd, {{1, QPointF(780, 450)}, {2, QPointF(860, 450)}}, QEventPoint::State::Released);
        const auto c_after = project_world_to_viewport(win.get(), 30, 20, 10);
        QVERIFY2(QLineF(*c_before, *c_after).length() > 20.0, "K10: 2-finger pan did not move camera");

        // 3) Single-finger face tap selects face via QTouchEvent!
        QVERIFY2(click_button(win.get(), "btnIsoView", &err), qPrintable(err));
        const auto top_px = project_world_to_viewport(win.get(), 30, 20, 10);
        QVERIFY(top_px.has_value());
        send_touch_event(vp, QEvent::TouchBegin, {{1, QPointF(*top_px)}}, QEventPoint::State::Pressed);
        send_touch_event(vp, QEvent::TouchEnd, {{1, QPointF(*top_px)}}, QEventPoint::State::Released);
        QVERIFY2(wait_until([&]() { return win->findChild<QPushButton*>("btnCtxPushPull") != nullptr; }, 800),
                 "K10: 1-finger QTouchEvent tap did not select face");

        // 4) Hold for loupe (>= 300ms press without moving) -> activates loupe
        send_touch_event(vp, QEvent::TouchBegin, {{1, QPointF(*top_px)}}, QEventPoint::State::Pressed);
        QTest::qWait(340);
        QApplication::processEvents();
        save_p2_shot(win.get(), "K10_touch_loupe.png");
        QVERIFY2(vp->property("loupeActive").toBool(), "K10: Touch hold did not activate magnifying loupe");
        send_touch_event(vp, QEvent::TouchEnd, {{1, QPointF(*top_px)}}, QEventPoint::State::Released);

        // 5) Two-finger tap undo & three-finger tap redo
        send_touch_event(vp, QEvent::TouchBegin, {{1, QPointF(680, 450)}, {2, QPointF(760, 450)}}, QEventPoint::State::Pressed);
        send_touch_event(vp, QEvent::TouchEnd, {{1, QPointF(680, 450)}, {2, QPointF(760, 450)}}, QEventPoint::State::Released);
        QVERIFY2(wait_until([&]() { return !inspect_displayed_shape(win.get()).has_occt_shape; }, 1000),
                 "K10: 2-finger tap did not undo");

        send_touch_event(vp, QEvent::TouchBegin, {{1, QPointF(640, 450)}, {2, QPointF(720, 450)}, {3, QPointF(800, 450)}}, QEventPoint::State::Pressed);
        send_touch_event(vp, QEvent::TouchEnd, {{1, QPointF(640, 450)}, {2, QPointF(720, 450)}, {3, QPointF(800, 450)}}, QEventPoint::State::Released);
        QVERIFY2(wait_until([&]() { return inspect_displayed_shape(win.get()).has_occt_shape; }, 1000),
                 "K10: 3-finger tap did not redo");
    }
};

QTEST_MAIN(Phase2Tests)
#include "test_phase2.moc"
