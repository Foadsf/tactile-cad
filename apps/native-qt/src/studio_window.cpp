#include "studio_window.hpp"

#include <QApplication>
#include <QCloseEvent>
#include <QCoreApplication>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QFontMetrics>
#include <QIcon>
#include <QKeyEvent>
#include <QMessageBox>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSettings>
#include <QStandardPaths>

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <memory>
#include <sstream>

namespace tcad_studio {

namespace {

constexpr double kPi = 3.14159265358979323846;

// Test hooks for non-blocking automated UI verification
QStringList g_test_file_queue;
int g_test_msgbox_btn = 0;
int g_test_msgbox_count = 0;

QString next_file_path_or_dialog(QWidget* parent, bool save, const QString& title, const QString& def_name, const QString& filter) {
    if (!g_test_file_queue.isEmpty()) {
        return g_test_file_queue.takeFirst();
    }
    return save
        ? QFileDialog::getSaveFileName(parent, title, def_name, filter)
        : QFileDialog::getOpenFileName(parent, title, def_name, filter);
}

int ask_unsaved_dialog(QWidget* parent, const QString& doc_name) {
    ++g_test_msgbox_count;
    if (g_test_msgbox_btn != 0) return g_test_msgbox_btn;
    QMessageBox box(parent);
    box.setObjectName("unsavedPrompt");
    box.setWindowTitle("Unsaved Changes");
    box.setText(QString("Save changes to \"%1\" before continuing?").arg(doc_name));
    box.setStandardButtons(QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
    box.setDefaultButton(QMessageBox::Save);
    return box.exec();
}

struct ExprEval {
    const std::string& s;
    std::size_t pos{0};
    bool ok{true};
    void skip() { while (pos < s.size() && s[pos] == ' ') ++pos; }
    double expr() {
        double v = term();
        while (ok) {
            skip();
            if (pos < s.size() && s[pos] == '+') { ++pos; v += term(); }
            else if (pos < s.size() && s[pos] == '-') { ++pos; v -= term(); }
            else break;
        }
        return v;
    }
    double term() {
        double v = factor();
        while (ok) {
            skip();
            if (pos < s.size() && s[pos] == '*') { ++pos; v *= factor(); }
            else if (pos < s.size() && s[pos] == '/') {
                ++pos;
                const double d = factor();
                if (std::fabs(d) < 1e-12) { ok = false; return 0.0; }
                v /= d;
            } else break;
        }
        return v;
    }
    double factor() {
        skip();
        if (pos < s.size() && s[pos] == '-') { ++pos; return -factor(); }
        if (pos < s.size() && s[pos] == '+') { ++pos; return factor(); }
        const std::size_t st = pos;
        bool dot = false;
        while (pos < s.size() && ((s[pos] >= '0' && s[pos] <= '9') || (s[pos] == '.' && !dot))) {
            if (s[pos] == '.') dot = true;
            ++pos;
        }
        if (pos == st) { ok = false; return 0.0; }
        return std::stod(s.substr(st, pos - st));
    }
};

std::optional<double> parse_number_expr(const QString& q) {
    const std::string s = q.trimmed().toStdString();
    if (s.empty()) return std::nullopt;
    ExprEval ev{s};
    const double val = ev.expr();
    ev.skip();
    if (!ev.ok || ev.pos != s.size() || !std::isfinite(val)) return std::nullopt;
    return val;
}

QIcon load_cad_icon(const QString& filename) {
    if (filename.isEmpty()) return {};
    const QString app_dir = QCoreApplication::applicationDirPath();
    const QStringList candidates = {
        app_dir + "/assets/icons/" + filename,
        app_dir + "/../assets/icons/" + filename,
        QStringLiteral("assets/icons/") + filename,
    };
    for (const auto& p : candidates) {
        if (QFileInfo::exists(p)) {
            QIcon ic(p);
            if (!ic.isNull()) return ic;
        }
    }
    return {};
}

std::unique_ptr<QSettings> make_studio_settings() {
    const QByteArray env_dir = qgetenv("TCAD_SETTINGS_DIR");
    if (!env_dir.isEmpty()) {
        const QString dir = QString::fromUtf8(env_dir);
        QDir().mkpath(dir);
        return std::make_unique<QSettings>(dir + "/studio.ini", QSettings::IniFormat);
    }
    return std::make_unique<QSettings>("TactileCAD", "Studio");
}

void set_label_accessible(QLabel* l, const QString& field_name, const QString& value) {
    if (!l) return;
    l->setText(value);
    l->setAccessibleName(value.isEmpty() ? field_name : (field_name + ": " + value));
}

void apply_btn_mode(QPushButton* b, const QString& full_text, bool icon_only) {
    if (!b) return;
    if (icon_only && !b->icon().isNull()) {
        b->setText("");
        b->setIconSize(QSize(22, 22));
        b->setMinimumSize(44, 44);
    } else {
        b->setText(full_text);
        if (!b->icon().isNull()) b->setIconSize(QSize(18, 18));
        const QFontMetrics fm(b->font());
        const int iw = b->icon().isNull() ? 0 : (b->iconSize().width() + 6);
        const int need_w = std::max(44, fm.horizontalAdvance(full_text) + iw + 22);
        b->setMinimumSize(need_w, 44);
    }
}

QPushButton* make_btn(const QString& text, const char* obj_name, const QString& acc_name, QWidget* parent, const QString& icon_file = QString()) {
    auto* b = new QPushButton(text, parent);
    b->setObjectName(QString::fromLatin1(obj_name));
    b->setAccessibleName(acc_name);
    b->setToolTip(acc_name);
    QFont f = b->font();
    f.setPixelSize(13);
    f.setWeight(QFont::DemiBold);
    b->setFont(f);
    if (!icon_file.isEmpty()) {
        const QIcon ic = load_cad_icon(icon_file);
        if (!ic.isNull()) {
            b->setIcon(ic);
            b->setIconSize(QSize(18, 18));
        }
    }
    const QFontMetrics fm(f);
    const int iw = b->icon().isNull() ? 0 : (b->iconSize().width() + 6);
    const int need_w = text.isEmpty() ? 44 : std::max(44, fm.horizontalAdvance(text) + iw + 22);
    b->setMinimumSize(need_w, 44);
    return b;
}

QLineEdit* make_edit(const QString& init, const char* obj_name, const QString& acc_name, QWidget* parent, int min_w = 64) {
    auto* e = new QLineEdit(init, parent);
    e->setObjectName(QString::fromLatin1(obj_name));
    e->setAccessibleName(acc_name);
    e->setMinimumSize(min_w, 44);
    QFont f = e->font();
    f.setPixelSize(13);
    e->setFont(f);
    return e;
}

QLabel* make_lbl(const QString& text, const char* obj_name, QWidget* parent, bool bold = false) {
    auto* l = new QLabel(text, parent);
    if (obj_name && obj_name[0]) l->setObjectName(QString::fromLatin1(obj_name));
    QFont f = l->font();
    f.setPixelSize(bold ? 14 : 13);
    if (bold) f.setBold(true);
    l->setFont(f);
    return l;
}

} // namespace

// ---------------------------------------------------------------------------
// StudioWindow
// ---------------------------------------------------------------------------
StudioWindow::StudioWindow(bool start_empty) {
    QFont base_font("Segoe UI");
    base_font.setPixelSize(13);
    setFont(base_font);
    const QIcon app_ic = load_cad_icon("tactilecad_logo_64.png");
    if (!app_ic.isNull()) setWindowIcon(app_ic);

    // Configure autosave directory (isolated via TCAD_AUTOSAVE_DIR in tests)
    const QByteArray env_as = qgetenv("TCAD_AUTOSAVE_DIR");
    if (!env_as.isEmpty()) {
        session_.set_autosave_dir(QString::fromUtf8(env_as).toStdString());
    } else {
        const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/autosave";
        session_.set_autosave_dir(dir.toStdString());
    }

    viewport_ = new CadViewportWidget(this);
    setCentralWidget(viewport_);

    build_ui();
    apply_theme();

    // Wire viewport callbacks
    viewport_->on_camera_changed = [this]() {
        if (viewcube_) {
            viewcube_->yaw = viewport_->yaw;
            viewcube_->pitch = viewport_->pitch;
            viewcube_->update();
        }
    };
    viewport_->on_pick = [this](std::uint32_t pid, QPointF pt, bool shift) {
        handle_viewport_pick(pid, pt, shift);
    };
    viewport_->on_sketch_click = [this](tcad::Vec2 uv) {
        handle_sketch_canvas_click(uv);
    };
    viewport_->on_sketch_dim_tap = [this](std::uint32_t con_id) {
        handle_sketch_dim_tap(con_id);
    };
    viewport_->on_sketch_con_mark_tap = [this](const SketchConstraintMark& mk) {
        handle_sketch_con_mark_tap(mk);
    };
#ifdef TCAD_HAS_OCCT
    session_.set_progress_callback([this](int step, int total, const std::string& label) -> bool {
        if (total >= 6 && progress_frame_ && lbl_progress_) {
            if (step >= total) {
                progress_frame_->setVisible(false);
            } else {
                lbl_progress_->setText(QString("%1 (%2/%3)").arg(QString::fromStdString(label)).arg(step).arg(total));
                progress_frame_->setVisible(true);
                progress_frame_->raise();
                const int w = std::max(320, viewport_->width());
                const int pw = std::min(w - 16, 420);
                progress_frame_->setGeometry((w - pw) / 2, 72, pw, 52);
            }
            QCoreApplication::processEvents();
        }
        return !rebuild_cancel_requested_;
    });
#endif
    viewport_->on_sketch_drag_commit = [this](tcad::Vec2 a, tcad::Vec2 b) {
        handle_sketch_drag_commit(a, b);
    };
    viewport_->on_sketch_live_drag = [this](tcad::Vec2 uv, bool finished) {
        handle_sketch_live_drag(uv, finished);
    };
    viewport_->on_outside_tap = [this]() {
        close_popovers();
    };
    viewport_->on_resized = [this]() {
        update_hud_layout();
    };
    viewport_->on_multi_finger_tap = [this](int fingers) {
        if (viewport_->sketch_mode) {
            if (fingers == 2) sketch_undo();
            else if (fingers == 3) sketch_redo();
            return;
        }
        if (fingers == 2 && session_.undo()) { sync_viewport_from_session(false); show_toast("Undo"); }
        else if (fingers == 3 && session_.redo()) { sync_viewport_from_session(false); show_toast("Redo"); }
    };
    viewport_->on_double_tap = [this](bool) {
        snap_standard_view("ISO");
    };
    viewport_->on_handle_drag = [this](double delta_mm, bool finished) {
        if (selected_refs_.size() != 1) return;
        const double snapped = std::round(delta_mm * 2.0) / 2.0;
        if (std::fabs(snapped) >= 0.5) {
            if (drag_pushpull_fid_ == 0) {
                drag_pushpull_fid_ = session_.add_push_pull(selected_refs_[0], snapped);
            } else {
                std::string err;
                session_.edit_feature_value(drag_pushpull_fid_, snapped, err);
            }
            sync_viewport_from_session(false);
            schedule_autosave();
        }
        if (finished) {
            drag_pushpull_fid_ = 0;
        }
    };

    toast_timer_.setSingleShot(true);
    connect(&toast_timer_, &QTimer::timeout, this, [this]() { lbl_toast_->setVisible(false); });

    autosave_timer_.setSingleShot(true);
    connect(&autosave_timer_, &QTimer::timeout, this, [this]() { session_.write_autosave(); });

    const bool has_rec = session_.has_autosave();
    if (!start_empty) {
        session_.load_example(0);
    }
    sync_viewport_from_session(true);
    if (has_rec && recovery_banner_) {
        recovery_banner_->setVisible(true);
        recovery_banner_->raise();
    }
    update_window_title();
    update_hud_layout();
}

StudioWindow::~StudioWindow() = default;

void StudioWindow::build_ui() {
    // 1. Top Identity & File Capsule
    top_bar_ = new QFrame(viewport_);
    top_bar_->setObjectName("topBar");
    top_bar_->setAccessibleName("Top Bar");
    auto* tbl = new QHBoxLayout(top_bar_);
    tbl->setContentsMargins(4, 4, 8, 4);
    tbl->setSpacing(6);

    btn_file_menu_ = make_btn("File", "btnFileMenu", "File", top_bar_, "icon_file.svg");
    connect(btn_file_menu_, &QPushButton::clicked, this, [this]() {
        const bool show = !file_menu_->isVisible();
        close_popovers();
        if (show) refresh_recent_files_ui();
        file_menu_->setVisible(show);
        update_hud_layout();
    });
    tbl->addWidget(btn_file_menu_);

    lbl_doc_title_ = make_lbl("Untitled", "lblDocTitle", top_bar_, true);
    set_label_accessible(lbl_doc_title_, "Document Title", "Untitled");
    tbl->addWidget(lbl_doc_title_, 1);

    // 2. Utility Capsule (Undo, Redo, Tree, Measure, Settings)
    util_bar_ = new QFrame(viewport_);
    util_bar_->setObjectName("utilBar");
    util_bar_->setAccessibleName("Utility Bar");
    auto* ubl = new QHBoxLayout(util_bar_);
    ubl->setContentsMargins(4, 4, 4, 4);
    ubl->setSpacing(4);

    btn_undo_ = make_btn("Undo", "btnUndo", "Undo", util_bar_, "icon_undo_128.png");
    connect(btn_undo_, &QPushButton::clicked, this, [this]() {
        if (viewport_->sketch_mode) {
            sketch_undo();
            return;
        }
        if (session_.undo()) { sync_viewport_from_session(false); schedule_autosave(); show_toast("Undo"); }
        else show_toast("Nothing to undo");
    });
    btn_redo_ = make_btn("Redo", "btnRedo", "Redo", util_bar_, "icon_redo_128.png");
    connect(btn_redo_, &QPushButton::clicked, this, [this]() {
        if (viewport_->sketch_mode) {
            sketch_redo();
            return;
        }
        if (session_.redo()) { sync_viewport_from_session(false); schedule_autosave(); show_toast("Redo"); }
        else show_toast("Nothing to redo");
    });
    btn_tree_toggle_ = make_btn("Tree", "btnTreeToggle", "Feature Tree", util_bar_, "icon_tree_128.png");
    connect(btn_tree_toggle_, &QPushButton::clicked, this, [this]() {
        close_popovers();
        tree_open_ = !tree_open_;
        update_hud_layout();
    });
    btn_measure_mode_ = make_btn("Measure", "btnMeasureMode", "Measure", util_bar_, "icon_measure.svg");
    connect(btn_measure_mode_, &QPushButton::clicked, this, [this]() {
        close_popovers();
        toggle_measure_mode(!measure_mode_);
    });
    btn_more_menu_ = make_btn("", "btnMoreMenu", "Settings", util_bar_, "icon_settings.svg");
    connect(btn_more_menu_, &QPushButton::clicked, this, [this]() {
        const bool show = !studio_menu_->isVisible();
        close_popovers();
        studio_menu_->setVisible(show);
        update_hud_layout();
    });

    ubl->addWidget(btn_undo_);
    ubl->addWidget(btn_redo_);
    ubl->addWidget(btn_tree_toggle_);
    ubl->addWidget(btn_measure_mode_);
    ubl->addWidget(btn_more_menu_);

    // 3. File Menu Popover (Opaque, scrollable, 2-col on short landscape so buttons NEVER stack: R8 & T9)
    file_menu_ = new QFrame(viewport_);
    file_menu_->setObjectName("fileMenu");
    file_menu_->setAccessibleName("File Menu");
    file_menu_->setAutoFillBackground(true);
    auto* fm_outer = new QVBoxLayout(file_menu_);
    fm_outer->setContentsMargins(6, 6, 6, 6);
    fm_outer->setSpacing(0);
    auto* fm_scroll = new QScrollArea(file_menu_);
    fm_scroll->setWidgetResizable(true);
    fm_scroll->setFrameShape(QFrame::NoFrame);
    fm_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* fm_inner = new QWidget(fm_scroll);
    fm_inner->setObjectName("fileMenuContent");
    auto* fml = new QVBoxLayout(fm_inner);
    fml->setContentsMargins(2, 2, 2, 2);
    fml->setSpacing(4);
    file_menu_grid_ = new QGridLayout();
    file_menu_grid_->setContentsMargins(0, 0, 0, 0);
    file_menu_grid_->setSpacing(4);
    fml->addLayout(file_menu_grid_);

    auto add_fm = [&](const QString& label, const char* oname, auto fn) {
        auto* b = make_btn(label, oname, label, fm_inner);
        b->setMinimumWidth(160);
        connect(b, &QPushButton::clicked, this, [this, fn]() {
            file_menu_->setVisible(false);
            fn();
        });
        const int idx = static_cast<int>(file_menu_btns_.size());
        file_menu_grid_->addWidget(b, idx, 0);
        file_menu_btns_.push_back(b);
        return b;
    };
    add_fm("New Part", "btnNewPart", [this]() { action_new_part(); });
    add_fm("Open...", "btnOpenFile", [this]() { action_open_file(); });
    add_fm("Save", "btnSaveFile", [this]() { action_save_file(); });
    add_fm("Save As...", "btnSaveAs", [this]() { action_save_as(); });
    add_fm("Import STEP...", "btnImportStep", [this]() { action_import_step(); });
    add_fm("Export STEP...", "btnExportStep", [this]() { action_export_step(); });
    add_fm("Export STL...", "btnExportStl", [this]() { action_export_stl(); });
    add_fm("Export 3MF...", "btnExport3mf", [this]() { action_export_3mf(); });
    add_fm("Examples...", "btnExamplesMenu", [this]() {
        examples_menu_->setVisible(true);
        update_hud_layout();
    });

    auto* rec_lbl = make_lbl("Recent Files", "lblRecentHeader", fm_inner, true);
    fml->addWidget(rec_lbl);
    auto* rec_box = new QWidget(fm_inner);
    rec_box->setObjectName("recentFilesBox");
    recent_files_layout_ = new QVBoxLayout(rec_box);
    recent_files_layout_->setContentsMargins(0, 0, 0, 0);
    recent_files_layout_->setSpacing(4);
    fml->addWidget(rec_box);
    fm_scroll->setWidget(fm_inner);
    fm_outer->addWidget(fm_scroll);
    file_menu_->setVisible(false);

    // 4. Examples Picker Popover (Opaque & scrollable: R8 & T10)
    examples_menu_ = new QFrame(viewport_);
    examples_menu_->setObjectName("examplesMenu");
    examples_menu_->setAccessibleName("Examples Menu");
    examples_menu_->setAutoFillBackground(true);
    auto* em_outer = new QVBoxLayout(examples_menu_);
    em_outer->setContentsMargins(6, 6, 6, 6);
    auto* em_scroll = new QScrollArea(examples_menu_);
    em_scroll->setWidgetResizable(true);
    em_scroll->setFrameShape(QFrame::NoFrame);
    em_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* em_inner = new QWidget(em_scroll);
    auto* eml = new QVBoxLayout(em_inner);
    eml->setContentsMargins(4, 4, 4, 4);
    eml->setSpacing(6);
    eml->addWidget(make_lbl("Example Parts", "lblExamplesHeader", em_inner, true));
    auto add_ex = [&](const QString& label, const char* oname, int idx) {
        auto* b = make_btn(label, oname, label, em_inner);
        b->setMinimumWidth(190);
        connect(b, &QPushButton::clicked, this, [this, idx]() {
            examples_menu_->setVisible(false);
            action_load_example(idx);
        });
        eml->addWidget(b);
    };
    add_ex("Sensor Housing", "btnExampleSensorHousing", 0);
    add_ex("Turned Flange", "btnExampleTurnedFlange", 1);
    add_ex("Shelled Enclosure", "btnExampleShelledEnclosure", 2);
    auto* btn_ex_close = make_btn("Cancel", "btnExamplesCancel", "Cancel", em_inner);
    connect(btn_ex_close, &QPushButton::clicked, this, [this]() { examples_menu_->setVisible(false); });
    eml->addWidget(btn_ex_close);
    em_scroll->setWidget(em_inner);
    em_outer->addWidget(em_scroll);
    examples_menu_->setVisible(false);

    // 5. Settings Popover (Opaque & scrollable: R8 & T10)
    studio_menu_ = new QFrame(viewport_);
    studio_menu_->setObjectName("studioMenu");
    studio_menu_->setAccessibleName("Settings Menu");
    studio_menu_->setAutoFillBackground(true);
    auto* sm_outer = new QVBoxLayout(studio_menu_);
    sm_outer->setContentsMargins(6, 6, 6, 6);
    auto* sm_scroll = new QScrollArea(studio_menu_);
    sm_scroll->setWidgetResizable(true);
    sm_scroll->setFrameShape(QFrame::NoFrame);
    sm_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* sm_inner = new QWidget(sm_scroll);
    auto* sml = new QVBoxLayout(sm_inner);
    sml->setContentsMargins(4, 4, 4, 4);
    sml->setSpacing(6);
    btn_theme_ = make_btn("Theme: Light", "btnTheme", "Toggle Theme", sm_inner);
    connect(btn_theme_, &QPushButton::clicked, this, [this]() {
        dark_theme_ = !dark_theme_;
        viewport_->dark_theme = dark_theme_;
        viewcube_->dark_theme = dark_theme_;
        btn_theme_->setText(dark_theme_ ? "Theme: Dark" : "Theme: Light");
        apply_theme();
        viewport_->update();
        viewcube_->update();
    });
    btn_units_ = make_btn("Units: mm", "btnUnits", "Toggle Units", sm_inner);
    connect(btn_units_, &QPushButton::clicked, this, [this]() {
        unit_inches_ = !unit_inches_;
        btn_units_->setText(unit_inches_ ? "Units: in" : "Units: mm");
        viewport_->unit_inches = unit_inches_;
        refresh_unit_labels();
        rebuild_feature_tree();
        refresh_measure_ui();
        if (viewport_->sketch_mode) refresh_sketch_ui();
        viewport_->update();
        if (viewport_->overlay()) viewport_->overlay()->update();
    });
    btn_section_ = make_btn("Section Cut: Off", "btnSectionCut", "Toggle Section Cut", sm_inner);
    connect(btn_section_, &QPushButton::clicked, this, [this]() {
        viewport_->section_enabled = !viewport_->section_enabled;
        viewport_->section_z = 0.5 * (viewport_->mesh().bbox_min.z + viewport_->mesh().bbox_max.z);
        btn_section_->setText(viewport_->section_enabled ? "Section Cut: On" : "Section Cut: Off");
        viewport_->update();
    });
    btn_diag_ = make_btn("Diagnostics: Off", "btnDiagnostics", "Toggle Diagnostics", sm_inner);
    connect(btn_diag_, &QPushButton::clicked, this, [this]() {
        show_diagnostics_ = !show_diagnostics_;
        btn_diag_->setText(show_diagnostics_ ? "Diagnostics: On" : "Diagnostics: Off");
        if (lbl_diagnostics_) lbl_diagnostics_->setVisible(show_diagnostics_);
    });
    sml->addWidget(btn_theme_);
    sml->addWidget(btn_units_);
    sml->addWidget(btn_section_);
    sml->addWidget(btn_diag_);
    sm_scroll->setWidget(sm_inner);
    sm_outer->addWidget(sm_scroll);
    studio_menu_->setVisible(false);

    // 6. Empty Part First-Run Overlay (3 clear choices: New Sketch, Open, Examples)
    empty_overlay_ = new QFrame(viewport_);
    empty_overlay_->setObjectName("emptyPartOverlay");
    empty_overlay_->setAccessibleName("Start Actions");
    auto* eol = new QVBoxLayout(empty_overlay_);
    eol->setContentsMargins(18, 16, 18, 16);
    eol->setSpacing(10);
    auto* eo_title = make_lbl("Start Designing", "lblStartTitle", empty_overlay_, true);
    eo_title->setAlignment(Qt::AlignCenter);
    auto* eo_sub = make_lbl("Create a new sketch on XY, open a file, or try an example part.", "lblStartSubtitle", empty_overlay_);
    eo_sub->setWordWrap(true);
    eo_sub->setAlignment(Qt::AlignCenter);
    eol->addWidget(eo_title);
    eol->addWidget(eo_sub);

    auto* eo_row = new QHBoxLayout();
    eo_row->setSpacing(8);
    auto* btn_start_sk = make_btn("New Sketch", "btnStartNewSketch", "New Sketch", empty_overlay_);
    btn_start_sk->setProperty("accent", true);
    connect(btn_start_sk, &QPushButton::clicked, this, [this]() {
        enter_sketch_new("XY", "");
    });
    auto* btn_start_open = make_btn("Open", "btnStartOpen", "Open", empty_overlay_);
    btn_start_open->setProperty("primary", true);
    connect(btn_start_open, &QPushButton::clicked, this, [this]() {
        action_open_file();
    });
    auto* btn_start_ex = make_btn("Examples", "btnStartExamples", "Examples", empty_overlay_);
    connect(btn_start_ex, &QPushButton::clicked, this, [this]() {
        examples_menu_->setVisible(true);
        update_hud_layout();
    });
    eo_row->addWidget(btn_start_sk, 1);
    eo_row->addWidget(btn_start_open, 1);
    eo_row->addWidget(btn_start_ex, 1);
    eol->addLayout(eo_row);

    // 7. Autosave Recovery Banner
    recovery_banner_ = new QFrame(viewport_);
    recovery_banner_->setObjectName("recoveryBanner");
    recovery_banner_->setAccessibleName("Autosave Recovery");
    auto* rbl = new QHBoxLayout(recovery_banner_);
    rbl->setContentsMargins(12, 6, 12, 6);
    rbl->setSpacing(8);
    rbl->addWidget(make_lbl("Unsaved work was recovered from autosave.", "lblRecoveryText", recovery_banner_), 1);
    auto* btn_rec = make_btn("Recover", "btnRecoverAutosave", "Recover", recovery_banner_);
    btn_rec->setProperty("accent", true);
    connect(btn_rec, &QPushButton::clicked, this, [this]() {
        // S12: If user already started new work, ask before discarding it!
        if (!session_.is_empty() || session_.is_dirty()) {
            const int choice = ask_unsaved_dialog(this, QString::fromStdString(session_.display_name()));
            if (choice == QMessageBox::Save) {
                if (!action_save_file()) return;
            } else if (choice != QMessageBox::Discard) {
                return;
            }
        }
        std::string err;
        if (session_.recover_autosave(err)) {
            recovery_banner_->setVisible(false);
            sync_viewport_from_session(true);
            show_toast("Recovered autosaved part");
        } else {
            show_error(QString::fromStdString(err));
        }
    });
    auto* btn_disc = make_btn("Discard", "btnDiscardAutosave", "Discard", recovery_banner_);
    connect(btn_disc, &QPushButton::clicked, this, [this]() {
        session_.clear_autosave();
        recovery_banner_->setVisible(false);
        update_hud_layout();
    });
    rbl->addWidget(btn_rec);
    rbl->addWidget(btn_disc);
    recovery_banner_->setVisible(false);

    // 8. Error Banner (never disappears silently on errors; supports S6 Replace & Delete constraint actions)
    error_frame_ = new QFrame(viewport_);
    error_frame_->setObjectName("errorFrame");
    auto* erfl = new QHBoxLayout(error_frame_);
    erfl->setContentsMargins(12, 6, 8, 6);
    erfl->setSpacing(8);
    lbl_error_banner_ = make_lbl("", "lblErrorBanner", error_frame_, true);
    lbl_error_banner_->setAccessibleName("Error Message");
    lbl_error_banner_->setWordWrap(true);
    btn_replace_constraint_ = make_btn("Replace", "btnReplaceConstraint", "Replace Conflicting Constraint", error_frame_);
    btn_replace_constraint_->setVisible(false);
    connect(btn_replace_constraint_, &QPushButton::clicked, this, [this]() {
        if (!pending_conflict_.has_conflict) return;
        const auto snapshot = active_sketch_;
        std::string err;
        if (!sketch_replace_conflicting_constraint(active_sketch_, pending_conflict_cn_, pending_conflict_, err)) {
            pending_conflict_ = {};
            btn_replace_constraint_->setVisible(false);
            show_error(QString::fromStdString(err));
            return;
        }
        sketch_undo_stack_.push_back(snapshot);
        sketch_redo_stack_.clear();
        const bool from_op = pending_conflict_from_op_;
        clear_error();
        if (from_op) {
            op_mode_ = OpMode::None;
            op_panel_->setVisible(false);
            close_numpad();
        }
        selected_sketch_ent_ids_.clear();
        selected_sketch_pt_id_ = 0;
        viewport_->selected_sketch_ent_ids.clear();
        viewport_->selected_sketch_pt_id = 0;
        refresh_sketch_ui();
        update_hud_layout();
    });
    btn_delete_constraint_ = make_btn("Delete", "btnDeleteConstraint", "Delete Inspected Constraint", error_frame_);
    btn_delete_constraint_->setVisible(false);
    connect(btn_delete_constraint_, &QPushButton::clicked, this, [this]() {
        if (!inspecting_con_mark_) return;
        const auto snapshot = active_sketch_;
        bool ok = false;
        if (inspected_con_mark_.con_id != 0) {
            ok = sketch_delete_constraint(active_sketch_, inspected_con_mark_.con_id);
        } else if (inspected_con_mark_.lock_ent_id != 0 || inspected_con_mark_.lock_pt_id != 0) {
            ok = sketch_clear_entity_lock(active_sketch_, inspected_con_mark_.lock_ent_id,
                                          inspected_con_mark_.lock_kind, inspected_con_mark_.lock_pt_id);
        }
        if (ok) {
            sketch_undo_stack_.push_back(snapshot);
            sketch_redo_stack_.clear();
        }
        clear_error();
        refresh_sketch_ui();
        update_hud_layout();
    });
    auto* btn_err_ok = make_btn("OK", "btnDismissError", "Dismiss Error", error_frame_);
    connect(btn_err_ok, &QPushButton::clicked, this, [this]() { clear_error(); });
    erfl->addWidget(lbl_error_banner_, 1);
    erfl->addWidget(btn_replace_constraint_);
    erfl->addWidget(btn_delete_constraint_);
    erfl->addWidget(btn_err_ok);
    error_frame_->setVisible(false);

    // 8b. Cancellable Rebuild Progress Bar (S9)
    progress_frame_ = new QFrame(viewport_);
    progress_frame_->setObjectName("progressFrame");
    auto* pfl = new QHBoxLayout(progress_frame_);
    pfl->setContentsMargins(12, 4, 8, 4);
    pfl->setSpacing(8);
    lbl_progress_ = make_lbl("Rebuilding...", "lblProgressText", progress_frame_, true);
    btn_cancel_rebuild_ = make_btn("Cancel", "btnCancelRebuild", "Cancel Rebuild", progress_frame_);
    connect(btn_cancel_rebuild_, &QPushButton::clicked, this, [this]() {
        rebuild_cancel_requested_ = true;
    });
    pfl->addWidget(lbl_progress_, 1);
    pfl->addWidget(btn_cancel_rebuild_);
    progress_frame_->setVisible(false);

    // 9. Transient Toast
    lbl_toast_ = make_lbl("", "lblToast", viewport_, true);
    lbl_toast_->setAlignment(Qt::AlignCenter);
    lbl_toast_->setVisible(false);

    // 10. ViewCube + ISO Button
    viewcube_wrap_ = new QWidget(viewport_);
    viewcube_wrap_->setObjectName("viewcubeWrap");
    auto* vcl = new QVBoxLayout(viewcube_wrap_);
    vcl->setContentsMargins(0, 0, 0, 0);
    vcl->setSpacing(4);
    viewcube_ = new ViewCubeWidget(viewcube_wrap_);
    viewcube_->on_snap = [this](const QString& n) { snap_standard_view(n); };
    viewcube_->on_drag = [this](double dy, double dp) {
        viewport_->yaw += dy;
        viewport_->pitch = std::clamp(viewport_->pitch + dp, -1.48, 1.48);
        viewcube_->yaw = viewport_->yaw;
        viewcube_->pitch = viewport_->pitch;
        viewcube_->update();
        viewport_->update();
    };
    btn_iso_view_ = make_btn("ISO", "btnIsoView", "Isometric View", viewcube_wrap_);
    btn_iso_view_->setFixedSize(56, 44);
    connect(btn_iso_view_, &QPushButton::clicked, this, [this]() { snap_standard_view("ISO"); });
    vcl->addWidget(viewcube_, 0, Qt::AlignHCenter);
    vcl->addWidget(btn_iso_view_, 0, Qt::AlignHCenter);

    // 11. Context Selection Bar
    context_bar_ = new QFrame(viewport_);
    context_bar_->setObjectName("contextBar");
    context_bar_->setAccessibleName("Context Actions");
    ctx_layout_ = new QBoxLayout(QBoxLayout::LeftToRight, context_bar_);
    ctx_layout_->setContentsMargins(4, 4, 4, 4);
    ctx_layout_->setSpacing(4);

    // 12. Sketch Header Bar (Real DOF + Gap Status + Cancel / Update Sketch)
    sketch_header_bar_ = new QFrame(viewport_);
    sketch_header_bar_->setObjectName("statusPill");
    sketch_header_bar_->setAccessibleName("Sketch Status");
    auto* shl = new QHBoxLayout(sketch_header_bar_);
    shl->setContentsMargins(10, 4, 6, 4);
    shl->setSpacing(8);
    lbl_sketch_dof_ = make_lbl("Empty sketch", "lblSketchDof", sketch_header_bar_, true);
    lbl_sketch_dof_->setAccessibleName("Sketch DOF");
    lbl_sketch_gap_ = make_lbl("", "lblSketchGap", sketch_header_bar_, true);
    lbl_sketch_gap_->setAccessibleName("Sketch Gap Status");
    lbl_sketch_gap_->setVisible(false);
    btn_sketch_commit_edit_ = make_btn("Update", "btnSketchCommitEdit", "Update Sketch", sketch_header_bar_);
    btn_sketch_commit_edit_->setProperty("accent", true);
    btn_sketch_commit_edit_->setVisible(false);
    connect(btn_sketch_commit_edit_, &QPushButton::clicked, this, [this]() {
        if (active_sketch_summary_.has_open_profile || active_sketch_summary_.closed_loop_count == 0) {
            show_error(active_sketch_summary_.has_open_profile
                ? QString::fromStdString(active_sketch_summary_.gap_message)
                : "Sketch has no closed profile");
            return;
        }
        std::string err;
        if (!session_.edit_feature_sketch(editing_sketch_feature_id_, active_sketch_, err)) {
            show_error(QString::fromStdString(err));
            return;
        }
        exit_sketch_mode();
        sync_viewport_from_session(false);
        schedule_autosave();
    });
    btn_sketch_cancel_ = make_btn("Cancel", "btnSketchCancel", "Cancel Sketch", sketch_header_bar_);
    connect(btn_sketch_cancel_, &QPushButton::clicked, this, [this]() { exit_sketch_mode(); });
    shl->addWidget(lbl_sketch_dof_);
    shl->addWidget(lbl_sketch_gap_);
    shl->addStretch(1);
    shl->addWidget(btn_sketch_commit_edit_);
    shl->addWidget(btn_sketch_cancel_);
    sketch_header_bar_->setVisible(false);

    // 13. Sketch Parameter Bar (Exact typed dimensions for Rect / Circle / Line; wraps cleanly on phones so Apply never clips: R6)
    sketch_param_bar_ = new QFrame(viewport_);
    sketch_param_bar_->setObjectName("sketchParamBar");
    sketch_param_bar_->setAccessibleName("Sketch Dimensions");
    sketch_param_layout_ = new QBoxLayout(QBoxLayout::LeftToRight, sketch_param_bar_);
    sketch_param_layout_->setContentsMargins(6, 4, 6, 4);
    sketch_param_layout_->setSpacing(4);

    // Rect params
    rect_param_group_ = new QWidget(sketch_param_bar_);
    auto* rpl = new QHBoxLayout(rect_param_group_);
    rpl->setContentsMargins(0, 0, 0, 0);
    rpl->setSpacing(4);
    lbl_rect_w_ = make_lbl("W (mm)", nullptr, rect_param_group_);
    rpl->addWidget(lbl_rect_w_);
    edit_sketch_w_ = make_edit("60", "editSketchW", "Rectangle Width", rect_param_group_, 46);
    rpl->addWidget(edit_sketch_w_, 1);
    lbl_rect_h_ = make_lbl("H", nullptr, rect_param_group_);
    rpl->addWidget(lbl_rect_h_);
    edit_sketch_h_ = make_edit("40", "editSketchH", "Rectangle Height", rect_param_group_, 46);
    rpl->addWidget(edit_sketch_h_, 1);
    lbl_rect_x_ = make_lbl("X", nullptr, rect_param_group_);
    rpl->addWidget(lbl_rect_x_);
    edit_sketch_x_ = make_edit("0", "editSketchX", "Rectangle Origin X", rect_param_group_, 40);
    rpl->addWidget(edit_sketch_x_, 1);
    lbl_rect_y_ = make_lbl("Y", nullptr, rect_param_group_);
    rpl->addWidget(lbl_rect_y_);
    edit_sketch_y_ = make_edit("0", "editSketchY", "Rectangle Origin Y", rect_param_group_, 40);
    rpl->addWidget(edit_sketch_y_, 1);

    // Circle params
    circle_param_group_ = new QWidget(sketch_param_bar_);
    auto* cpl = new QHBoxLayout(circle_param_group_);
    cpl->setContentsMargins(0, 0, 0, 0);
    cpl->setSpacing(4);
    lbl_circle_dia_ = make_lbl("Dia (mm)", nullptr, circle_param_group_);
    cpl->addWidget(lbl_circle_dia_);
    edit_circle_dia_ = make_edit("10", "editCircleDia", "Circle Diameter", circle_param_group_, 48);
    cpl->addWidget(edit_circle_dia_, 1);
    lbl_circle_x_ = make_lbl("X", nullptr, circle_param_group_);
    cpl->addWidget(lbl_circle_x_);
    edit_circle_x_ = make_edit("20", "editCircleX", "Circle Center X", circle_param_group_, 44);
    cpl->addWidget(edit_circle_x_, 1);
    lbl_circle_y_ = make_lbl("Y", nullptr, circle_param_group_);
    cpl->addWidget(lbl_circle_y_);
    edit_circle_y_ = make_edit("20", "editCircleY", "Circle Center Y", circle_param_group_, 44);
    cpl->addWidget(edit_circle_y_, 1);

    // Line params
    line_param_group_ = new QWidget(sketch_param_bar_);
    auto* lpl = new QHBoxLayout(line_param_group_);
    lpl->setContentsMargins(0, 0, 0, 0);
    lpl->setSpacing(4);
    lbl_line_len_ = make_lbl("Length (mm)", nullptr, line_param_group_);
    lpl->addWidget(lbl_line_len_);
    edit_line_len_ = make_edit("30", "editLineLen", "Line Length", line_param_group_, 60);
    lpl->addWidget(edit_line_len_, 1);

    // Slot params
    slot_param_group_ = new QWidget(sketch_param_bar_);
    auto* slpl = new QHBoxLayout(slot_param_group_);
    slpl->setContentsMargins(0, 0, 0, 0);
    slpl->setSpacing(4);
    lbl_slot_len_ = make_lbl("Center Dist (mm)", nullptr, slot_param_group_);
    slpl->addWidget(lbl_slot_len_);
    edit_slot_len_ = make_edit("40", "editSlotLen", "Slot Center Distance", slot_param_group_, 52);
    slpl->addWidget(edit_slot_len_, 1);
    lbl_slot_rad_ = make_lbl("Radius", nullptr, slot_param_group_);
    slpl->addWidget(lbl_slot_rad_);
    edit_slot_rad_ = make_edit("6", "editSlotRad", "Slot Radius", slot_param_group_, 48);
    slpl->addWidget(edit_slot_rad_, 1);

    // Arc params (T12: useful arc radius field instead of empty box!)
    arc_param_group_ = new QWidget(sketch_param_bar_);
    auto* apl = new QHBoxLayout(arc_param_group_);
    apl->setContentsMargins(0, 0, 0, 0);
    apl->setSpacing(4);
    lbl_arc_rad_ = make_lbl("Arc Radius (mm)", nullptr, arc_param_group_);
    apl->addWidget(lbl_arc_rad_);
    edit_arc_rad_ = make_edit("20", "editArcRad", "Arc Radius", arc_param_group_, 60);
    apl->addWidget(edit_arc_rad_, 1);

    btn_sketch_param_apply_ = make_btn("Apply", "btnSketchParamApply", "Apply Sketch Dimension", sketch_param_bar_);
    btn_sketch_param_apply_->setProperty("accent", true);
    btn_sketch_param_apply_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    connect(btn_sketch_param_apply_, &QPushButton::clicked, this, [this]() { apply_sketch_param_inputs(); });

    sketch_param_layout_->addWidget(rect_param_group_, 1);
    sketch_param_layout_->addWidget(circle_param_group_, 1);
    sketch_param_layout_->addWidget(line_param_group_, 1);
    sketch_param_layout_->addWidget(slot_param_group_, 1);
    sketch_param_layout_->addWidget(arc_param_group_, 1);
    sketch_param_layout_->addWidget(btn_sketch_param_apply_, 0);
    sketch_param_bar_->setVisible(false);

    // 14. Primary Sketch Tool Bar (7 buttons with icons & whole words; icon-only on phones/tablets: R9)
    sketch_bar_ = new QFrame(viewport_);
    sketch_bar_->setObjectName("sketchBar");
    sketch_bar_->setAccessibleName("Sketch Tools");
    auto* sbl = new QHBoxLayout(sketch_bar_);
    sbl->setContentsMargins(4, 4, 4, 4);
    sbl->setSpacing(3);

    btn_tool_line_ = make_btn("Line", "btnToolLine", "Line Tool", sketch_bar_, "icon_line.svg");
    btn_tool_rect_ = make_btn("Rectangle", "btnToolRect", "Rectangle Tool", sketch_bar_, "icon_rect.svg");
    btn_tool_circle_ = make_btn("Circle", "btnToolCircle", "Circle Tool", sketch_bar_, "icon_circle.svg");
    btn_sketch_constraints_ = make_btn("Constraints", "btnSketchConstraints", "Sketch Constraints", sketch_bar_, "icon_constraint.svg");
    btn_sketch_more_ = make_btn("More", "btnSketchMore", "More Sketch Tools", sketch_bar_, "icon_more.svg");
    btn_sketch_extrude_ = make_btn("Extrude", "btnSketchExtrude", "Extrude", sketch_bar_, "icon_extrude_128.png");
    btn_sketch_extrude_->setProperty("primary", true);
    btn_sketch_cut_ = make_btn("Cut", "btnSketchCut", "Cut", sketch_bar_, "icon_cut.svg");
    btn_sketch_cut_->setProperty("accent", true);

    connect(btn_tool_line_, &QPushButton::clicked, this, [this]() { set_sketch_tool(SketchToolKind::Line); });
    connect(btn_tool_rect_, &QPushButton::clicked, this, [this]() { set_sketch_tool(SketchToolKind::Rect); });
    connect(btn_tool_circle_, &QPushButton::clicked, this, [this]() { set_sketch_tool(SketchToolKind::Circle); });
    connect(btn_sketch_constraints_, &QPushButton::clicked, this, [this]() {
        const bool show = !btn_sketch_constraints_->property("accent").toBool();
        sketch_more_menu_->setVisible(false);
        if (show) set_sketch_tool(SketchToolKind::Select);
        btn_sketch_constraints_->setProperty("accent", show);
        constraint_bar_->setVisible(show);
        apply_theme();
        update_hud_layout();
    });
    connect(btn_sketch_more_, &QPushButton::clicked, this, [this]() {
        sketch_more_menu_->setVisible(!sketch_more_menu_->isVisible());
        update_hud_layout();
    });
    connect(btn_sketch_extrude_, &QPushButton::clicked, this, [this]() {
        refresh_sketch_ui();
        if (active_sketch_summary_.has_open_profile || active_sketch_summary_.closed_loop_count == 0) {
            const QString msg = active_sketch_summary_.has_open_profile
                ? QString::fromStdString(active_sketch_summary_.gap_message)
                : "Cannot extrude: sketch has no closed profile";
            show_error(msg);
            return;
        }
        start_op(OpMode::ExtrudeBoss, "Extrude Height (mm)", 10.0);
    });
    connect(btn_sketch_cut_, &QPushButton::clicked, this, [this]() {
        refresh_sketch_ui();
        if (active_sketch_summary_.has_open_profile || active_sketch_summary_.closed_loop_count == 0) {
            const QString msg = active_sketch_summary_.has_open_profile
                ? QString::fromStdString(active_sketch_summary_.gap_message)
                : "Cannot cut: sketch has no closed profile";
            show_error(msg);
            return;
        }
        if (session_.is_empty()) {
            show_error("Cannot cut when there is no solid part");
            return;
        }
        cut_through_ = false;
        start_op(OpMode::CutProfile, "Cut Depth (mm)", 5.0);
    });

    sbl->addWidget(btn_tool_line_, 1);
    sbl->addWidget(btn_tool_rect_, 1);
    sbl->addWidget(btn_tool_circle_, 1);
    sbl->addWidget(btn_sketch_constraints_, 1);
    sbl->addWidget(btn_sketch_more_, 1);
    sbl->addWidget(btn_sketch_extrude_, 1);
    sbl->addWidget(btn_sketch_cut_, 1);
    sketch_bar_->setVisible(false);

    // 14b. "More" Sketch Tools Popover (Opaque & scrollable so 360px height never stacks: R8 & T10)
    sketch_more_menu_ = new QFrame(viewport_);
    sketch_more_menu_->setObjectName("sketchMoreMenu");
    sketch_more_menu_->setAccessibleName("More Sketch Tools");
    sketch_more_menu_->setAutoFillBackground(true);
    auto* smm_outer = new QVBoxLayout(sketch_more_menu_);
    smm_outer->setContentsMargins(6, 6, 6, 6);
    auto* smm_scroll = new QScrollArea(sketch_more_menu_);
    smm_scroll->setWidgetResizable(true);
    smm_scroll->setFrameShape(QFrame::NoFrame);
    smm_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* smm_inner = new QWidget(smm_scroll);
    auto* smm = new QGridLayout(smm_inner);
    smm->setContentsMargins(2, 2, 2, 2);
    smm->setSpacing(6);
    auto add_sm_tool = [&](const QString& lbl, const char* oname, const QString& icon, int r, int c, auto fn) {
        auto* b = make_btn(lbl, oname, lbl, smm_inner, icon);
        connect(b, &QPushButton::clicked, this, [this, fn]() {
            sketch_more_menu_->setVisible(false);
            fn();
        });
        smm->addWidget(b, r, c);
    };
    add_sm_tool("Arc", "btnToolArc", "icon_arc.svg", 0, 0, [this]() { set_sketch_tool(SketchToolKind::Arc); });
    add_sm_tool("Slot", "btnToolSlot", "icon_slot.svg", 0, 1, [this]() { set_sketch_tool(SketchToolKind::Slot); });
    add_sm_tool("Trim", "btnToolTrim", "icon_trim.svg", 0, 2, [this]() { set_sketch_tool(SketchToolKind::Trim); });
    add_sm_tool("Construction", "btnToolConstruction", "icon_construction.svg", 1, 0, [this]() {
        const std::uint32_t eid = !selected_sketch_ent_ids_.empty() ? selected_sketch_ent_ids_.back() : active_sketch_ent_id_;
        if (eid == 0) {
            show_error("Select a sketch shape to toggle Construction");
            return;
        }
        push_sketch_undo();
        if (sketch_toggle_construction(active_sketch_, eid)) {
            refresh_sketch_ui();
            show_toast("Toggled construction geometry");
        } else {
            show_error("Select a sketch shape to toggle Construction");
        }
    });
    add_sm_tool("Select", "btnToolSelect", "icon_multi.svg", 1, 1, [this]() { set_sketch_tool(SketchToolKind::Select); });
    add_sm_tool("Revolve", "btnSketchRevolve", "icon_revolve_128.png", 1, 2, [this]() {
        refresh_sketch_ui();
        if (active_sketch_summary_.closed_loop_count == 0) {
            show_error("Cannot revolve: sketch has no closed profile");
            return;
        }
        open_revolve_panel(0);
    });
    add_sm_tool("XY Plane", "btnPlaneXY", "", 2, 0, [this]() {
        if (active_sketch_.plane_mode != "Face") { active_sketch_.plane_mode = "XY"; enter_sketch_new("XY", ""); }
    });
    add_sm_tool("XZ Plane", "btnPlaneXZ", "", 2, 1, [this]() {
        if (active_sketch_.plane_mode != "Face") { active_sketch_.plane_mode = "XZ"; enter_sketch_new("XZ", ""); }
    });
    add_sm_tool("YZ Plane", "btnPlaneYZ", "", 2, 2, [this]() {
        if (active_sketch_.plane_mode != "Face") { active_sketch_.plane_mode = "YZ"; enter_sketch_new("YZ", ""); }
    });
    add_sm_tool("Delete", "btnToolDeleteEnt", "icon_delete.svg", 3, 0, [this]() {
        const std::uint32_t eid = !selected_sketch_ent_ids_.empty() ? selected_sketch_ent_ids_.back() : active_sketch_ent_id_;
        if (eid == 0) {
            show_error("Select a sketch shape to delete");
            return;
        }
        const auto snapshot = active_sketch_;
        if (sketch_delete_entity(active_sketch_, eid)) {
            sketch_undo_stack_.push_back(snapshot);
            sketch_redo_stack_.clear();
            selected_sketch_ent_ids_.clear();
            active_sketch_ent_id_ = active_sketch_.entities.empty() ? 0 : active_sketch_.entities.back().id;
            refresh_sketch_ui();
            show_toast("Deleted sketch shape");
        } else {
            show_error("Select a sketch shape to delete");
        }
    });
    add_sm_tool("Clear All", "btnSketchClearAll", "", 3, 1, [this]() {
        viewport_->reset_sketch_interaction();
        if (active_sketch_.entities.empty() && active_sketch_.points.empty()) {
            show_error("Sketch is already empty");
            return;
        }
        push_sketch_undo();
        active_sketch_.points.clear();
        active_sketch_.entities.clear();
        active_sketch_.constraints.clear();
        active_sketch_ent_id_ = 0;
        selected_sketch_ent_ids_.clear();
        selected_sketch_pt_id_ = 0;
        sketch_line_has_prev_ = false;
        sketch_circle_has_center_ = false;
        sketch_arc_stage_ = 0;
        refresh_sketch_ui();
        show_toast("Cleared sketch");
    });
    smm_scroll->setWidget(smm_inner);
    smm_outer->addWidget(smm_scroll);
    sketch_more_menu_->setVisible(false);

    // 14c. Sketch Constraint Palette (Opaque, responsive columns + scrollable so 360x640/390x844 NEVER overlap/clip: T8!)
    constraint_bar_ = new QFrame(viewport_);
    constraint_bar_->setObjectName("constraintBar");
    constraint_bar_->setAccessibleName("Sketch Constraints Bar");
    constraint_bar_->setAutoFillBackground(true);
    auto* cb_outer = new QVBoxLayout(constraint_bar_);
    cb_outer->setContentsMargins(6, 6, 6, 6);
    auto* cb_scroll = new QScrollArea(constraint_bar_);
    cb_scroll->setWidgetResizable(true);
    cb_scroll->setFrameShape(QFrame::NoFrame);
    cb_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* cb_inner = new QWidget(cb_scroll);
    cb_inner->setObjectName("constraintBarContent");
    constraint_grid_ = new QGridLayout(cb_inner);
    constraint_grid_->setContentsMargins(2, 2, 2, 2);
    constraint_grid_->setSpacing(4);
    auto add_con_btn = [&](const QString& lbl, const char* oname, const char* kind) {
        auto* b = make_btn(lbl, oname, lbl + " Constraint", cb_inner);
        connect(b, &QPushButton::clicked, this, [this, k = std::string(kind)]() {
            apply_sketch_constraint(k);
        });
        constraint_btns_.push_back(b);
    };
    add_con_btn("Horizontal", "btnConHorizontal", "Horizontal");
    add_con_btn("Vertical", "btnConVertical", "Vertical");
    add_con_btn("Parallel", "btnConParallel", "Parallel");
    add_con_btn("Perpendicular", "btnConPerpendicular", "Perpendicular");
    add_con_btn("Tangent", "btnConTangent", "Tangent");
    add_con_btn("Equal", "btnConEqual", "Equal");
    add_con_btn("Concentric", "btnConConcentric", "Concentric");
    add_con_btn("Midpoint", "btnConMidpoint", "Midpoint");
    add_con_btn("Symmetric", "btnConSymmetric", "Symmetric");
    add_con_btn("Fix", "btnConFix", "Fixed");
    add_con_btn("Distance", "btnConDistance", "Distance");
    add_con_btn("Radius", "btnConRadius", "Radius");
    add_con_btn("Angle", "btnConAngle", "Angle");
    for (int i = 0; i < static_cast<int>(constraint_btns_.size()); ++i) {
        constraint_grid_->addWidget(constraint_btns_[i], i / 7, i % 7);
    }
    last_constraint_cols_ = 7;
    cb_scroll->setWidget(cb_inner);
    cb_outer->addWidget(cb_scroll);
    constraint_bar_->setVisible(false);

    // 15. Operation Parameter Panel (Extrude / Cut / Fillet / Chamfer / Push-Pull / Shell / Edit)
    op_panel_ = new QFrame(viewport_);
    op_panel_->setObjectName("opPanel");
    op_panel_->setAccessibleName("Operation Parameters");
    auto* opl = new QVBoxLayout(op_panel_);
    opl->setContentsMargins(10, 8, 10, 8);
    opl->setSpacing(6);

    lbl_op_title_ = make_lbl("Depth (mm)", "lblOpTitle", op_panel_, true);
    opl->addWidget(lbl_op_title_);

    cut_mode_row_ = new QWidget(op_panel_);
    auto* cml = new QHBoxLayout(cut_mode_row_);
    cml->setContentsMargins(0, 0, 0, 0);
    cml->setSpacing(6);
    btn_op_cut_blind_ = make_btn("Pocket", "btnOpCutBlind", "Cut Pocket", cut_mode_row_);
    btn_op_cut_through_ = make_btn("Through", "btnOpCutThrough", "Cut Through", cut_mode_row_);
    btn_op_flip_ = make_btn("Flip", "btnOpFlip", "Flip Direction", cut_mode_row_);
    connect(btn_op_cut_blind_, &QPushButton::clicked, this, [this]() {
        cut_through_ = false;
        btn_op_cut_blind_->setProperty("accent", true);
        btn_op_cut_through_->setProperty("accent", false);
        edit_op_value_->setEnabled(true);
        apply_theme();
        update_extrude_dir_preview();
    });
    connect(btn_op_cut_through_, &QPushButton::clicked, this, [this]() {
        cut_through_ = true;
        btn_op_cut_blind_->setProperty("accent", false);
        btn_op_cut_through_->setProperty("accent", true);
        edit_op_value_->setEnabled(false);
        apply_theme();
        update_extrude_dir_preview();
    });
    connect(btn_op_flip_, &QPushButton::clicked, this, [this]() {
        op_flip_direction_ = !op_flip_direction_;
        btn_op_flip_->setProperty("accent", op_flip_direction_);
        apply_theme();
        update_extrude_dir_preview();
    });
    cml->addWidget(btn_op_cut_blind_, 1);
    cml->addWidget(btn_op_cut_through_, 1);
    cml->addWidget(btn_op_flip_, 1);
    opl->addWidget(cut_mode_row_);
    cut_mode_row_->setVisible(false);

    auto* op_in_row = new QHBoxLayout();
    op_in_row->setSpacing(6);
    edit_op_value_ = make_edit("10", "editOpValue", "Operation Value", op_panel_, 72);
    connect(edit_op_value_, &QLineEdit::returnPressed, this, [this]() { commit_op(); });
    btn_open_numpad_ = make_btn("123", "btnOpenNumpad", "Open Numpad", op_panel_);
    connect(btn_open_numpad_, &QPushButton::clicked, this, [this]() {
        if (numpad_open_) close_numpad();
        else open_numpad(edit_op_value_);
    });
    btn_op_ok_ = make_btn("OK", "btnOpOk", "Apply Operation", op_panel_);
    btn_op_ok_->setProperty("accent", true);
    connect(btn_op_ok_, &QPushButton::clicked, this, [this]() { commit_op(); });
    btn_op_cancel_ = make_btn("Cancel", "btnOpCancel", "Cancel Operation", op_panel_);
    connect(btn_op_cancel_, &QPushButton::clicked, this, [this]() { cancel_op(); });
    op_in_row->addWidget(edit_op_value_, 1);
    op_in_row->addWidget(btn_open_numpad_);
    op_in_row->addWidget(btn_op_ok_);
    op_in_row->addWidget(btn_op_cancel_);
    opl->addLayout(op_in_row);
    op_panel_->setVisible(false);

    // 16. Touch Numeric Keypad (4x5 grid, all keys >= 44x44)
    numpad_panel_ = new QFrame(viewport_);
    numpad_panel_->setObjectName("numpadPanel");
    numpad_panel_->setAccessibleName("Numeric Keypad");
    auto* ngrid = new QGridLayout(numpad_panel_);
    ngrid->setContentsMargins(6, 6, 6, 6);
    ngrid->setSpacing(4);
    const char* keys[20] = {
        "7", "8", "9", "BS", "C",
        "4", "5", "6", "+", "-",
        "1", "2", "3", "*", "/",
        "0", ".", "+/-", "Esc", "OK"
    };
    for (int i = 0; i < 20; ++i) {
        const QString k = QString::fromLatin1(keys[i]);
        const std::string oname = "btnNum_" + std::string(keys[i] == std::string("+/-") ? "Sign" : (keys[i] == std::string(".") ? "Dot" : keys[i]));
        auto* b = make_btn(k, oname.c_str(), "Numpad " + k, numpad_panel_);
        b->setFixedSize(48, 44);
        if (k == "OK") b->setProperty("accent", true);
        connect(b, &QPushButton::clicked, this, [this, k]() { on_numpad_key(k); });
        ngrid->addWidget(b, i / 5, i % 5);
    }
    numpad_panel_->setVisible(false);

    // 17. Touch Measure Result Panel (J8)
    measure_panel_ = new QFrame(viewport_);
    measure_panel_->setObjectName("measurePanel");
    measure_panel_->setAccessibleName("Measure Panel");
    auto* mpl = new QHBoxLayout(measure_panel_);
    mpl->setContentsMargins(10, 6, 6, 6);
    mpl->setSpacing(8);
    auto* mp_col = new QVBoxLayout();
    mp_col->setSpacing(2);
    lbl_measure_result_ = make_lbl("Tap 1 or 2 faces or edges to measure", "lblMeasureResult", measure_panel_, true);
    lbl_measure_result_->setAccessibleName("Measurement Result");
    lbl_measure_details_ = make_lbl("", "lblMeasureDetails", measure_panel_);
    mp_col->addWidget(lbl_measure_result_);
    mp_col->addWidget(lbl_measure_details_);
    auto* btn_m_clr = make_btn("Clear", "btnMeasureClear", "Clear Measurement", measure_panel_);
    connect(btn_m_clr, &QPushButton::clicked, this, [this]() {
        clear_selection();
        refresh_measure_ui();
    });
    auto* btn_m_cls = make_btn("Done", "btnMeasureClose", "Close Measure", measure_panel_);
    connect(btn_m_cls, &QPushButton::clicked, this, [this]() { toggle_measure_mode(false); });
    mpl->addLayout(mp_col, 1);
    mpl->addWidget(btn_m_clr);
    mpl->addWidget(btn_m_cls);
    measure_panel_->setVisible(false);

    // 18. Feature Tree Drawer (Pinned header + scrollable body so tools & cards NEVER squeeze/overlap on short screens: M8)
    inspector_drawer_ = new QFrame(viewport_);
    inspector_drawer_->setObjectName("inspectorDrawer");
    inspector_drawer_->setAccessibleName("Feature Tree");
    auto* idl = new QVBoxLayout(inspector_drawer_);
    idl->setContentsMargins(10, 8, 10, 8);
    idl->setSpacing(6);

    auto* id_hdr = new QHBoxLayout();
    id_hdr->addWidget(make_lbl("Feature Tree", "lblTreeTitle", inspector_drawer_, true), 1);
    auto* btn_tree_close = make_btn("Close", "btnTreeClose", "Close Feature Tree", inspector_drawer_);
    connect(btn_tree_close, &QPushButton::clicked, this, [this]() {
        tree_open_ = false;
        update_hud_layout();
    });
    id_hdr->addWidget(btn_tree_close);
    idl->addLayout(id_hdr);

    auto* scroll = new QScrollArea(inspector_drawer_);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* tree_body = new QWidget(scroll);
    auto* tbl_body = new QVBoxLayout(tree_body);
    tbl_body->setContentsMargins(0, 0, 2, 0);
    tbl_body->setSpacing(6);

    lbl_part_metrics_ = make_lbl("Empty part", "lblPartMetrics", tree_body);
    lbl_part_metrics_->setWordWrap(true);
    tbl_body->addWidget(lbl_part_metrics_);

    lbl_diagnostics_ = make_lbl("", "lblDiagnostics", tree_body);
    lbl_diagnostics_->setWordWrap(true);
    lbl_diagnostics_->setVisible(false);
    tbl_body->addWidget(lbl_diagnostics_);

    // Part B 3D Feature Tools Grid (visible whole words + icons: Linear, Circular, Mirror, Plane)
    auto* feat_tools_box = new QWidget(tree_body);
    feat_tools_box->setObjectName("featToolsBox");
    feat_tools_grid_ = new QGridLayout(feat_tools_box);
    feat_tools_grid_->setContentsMargins(0, 0, 0, 0);
    feat_tools_grid_->setSpacing(4);
    btn_linear_pattern_ = make_btn("Linear", "btnLinearPattern", "Linear Pattern", feat_tools_box, "icon_pattern_linear.svg");
    btn_circular_pattern_ = make_btn("Circular", "btnCircularPattern", "Circular Pattern", feat_tools_box, "icon_pattern_circular.svg");
    btn_mirror_feature_ = make_btn("Mirror", "btnMirrorFeature", "Mirror", feat_tools_box, "icon_mirror.svg");
    btn_datum_plane_ = make_btn("Plane", "btnDatumPlane", "Offset Datum Plane", feat_tools_box, "icon_plane.svg");
    connect(btn_linear_pattern_, &QPushButton::clicked, this, [this]() {
        open_linear_pattern_panel(0);
    });
    connect(btn_circular_pattern_, &QPushButton::clicked, this, [this]() {
        open_circular_pattern_panel(0);
    });
    connect(btn_mirror_feature_, &QPushButton::clicked, this, [this]() {
        open_mirror_panel(0);
    });
    connect(btn_datum_plane_, &QPushButton::clicked, this, [this]() {
        start_op(OpMode::DatumPlane, "Datum Plane Offset (mm)", 15.0);
    });
    feat_tools_grid_->addWidget(btn_linear_pattern_, 0, 0);
    feat_tools_grid_->addWidget(btn_circular_pattern_, 0, 1);
    feat_tools_grid_->addWidget(btn_mirror_feature_, 1, 0);
    feat_tools_grid_->addWidget(btn_datum_plane_, 1, 1);
    tbl_body->addWidget(feat_tools_box);

    lbl_rollback_ = make_lbl("History: 0 / 0", "lblRollback", tree_body);
    tbl_body->addWidget(lbl_rollback_);
    slider_rollback_ = new QSlider(Qt::Horizontal, tree_body);
    slider_rollback_->setObjectName("sliderRollback");
    slider_rollback_->setAccessibleName("History Rollback");
    slider_rollback_->setMinimumHeight(32);
    connect(slider_rollback_, &QSlider::valueChanged, this, [this](int v) {
        session_.set_rollback(static_cast<std::size_t>(v));
        sync_viewport_from_session(false);
    });
    tbl_body->addWidget(slider_rollback_);

    feat_list_container_ = new QWidget(tree_body);
    feat_list_layout_ = new QVBoxLayout(feat_list_container_);
    feat_list_layout_->setContentsMargins(0, 0, 0, 0);
    feat_list_layout_->setSpacing(6);
    tbl_body->addWidget(feat_list_container_);
    tbl_body->addStretch(1);

    scroll->setWidget(tree_body);
    idl->addWidget(scroll, 1);
    inspector_drawer_->setVisible(false);

    // 19. Part B Dedicated Touch-First Feature Panels (Linear Pattern, Circular Pattern, Mirror, Revolve)
    build_feature_panels();
}

void StudioWindow::build_feature_panels() {
    auto make_scrollable_panel = [&](const char* oname, const QString& acc_name, QVBoxLayout*& out_inner_l) -> QFrame* {
        auto* f = new QFrame(viewport_);
        f->setObjectName(QString::fromLatin1(oname));
        f->setAccessibleName(acc_name);
        f->setAutoFillBackground(true);
        auto* ol = new QVBoxLayout(f);
        ol->setContentsMargins(6, 6, 6, 6);
        auto* sc = new QScrollArea(f);
        sc->setWidgetResizable(true);
        sc->setFrameShape(QFrame::NoFrame);
        sc->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        auto* inner = new QWidget(sc);
        out_inner_l = new QVBoxLayout(inner);
        out_inner_l->setContentsMargins(4, 4, 4, 4);
        out_inner_l->setSpacing(6);
        sc->setWidget(inner);
        ol->addWidget(sc);
        f->setVisible(false);
        return f;
    };

    auto make_chip_row = [&](QWidget* parent, QWidget*& box_out, QHBoxLayout*& lay_out) -> QScrollArea* {
        auto* sc = new QScrollArea(parent);
        sc->setWidgetResizable(true);
        sc->setFrameShape(QFrame::NoFrame);
        sc->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        sc->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        sc->setFixedHeight(58);
        box_out = new QWidget(sc);
        lay_out = new QHBoxLayout(box_out);
        lay_out->setContentsMargins(0, 2, 0, 2);
        lay_out->setSpacing(6);
        sc->setWidget(box_out);
        return sc;
    };

    // --- A. Linear Pattern Panel ---
    {
        QVBoxLayout* l = nullptr;
        linear_pattern_panel_ = make_scrollable_panel("linearPatternPanel", "Linear Pattern Panel", l);
        QWidget* par = l->parentWidget();
        lbl_pat_title_ = make_lbl("Linear Pattern", "lblPatTitle", par, true);
        l->addWidget(lbl_pat_title_);
        l->addWidget(make_lbl("Features (tap to toggle)", nullptr, par));
        l->addWidget(make_chip_row(par, pat_feats_box_, pat_feats_layout_));

        auto* dir_row = new QHBoxLayout();
        dir_row->setSpacing(6);
        btn_pat_pick_dir1_ = make_btn("Pick Edge", "btnPatPickDir1", "Pick Pattern Direction Edge", par);
        btn_pat_flip_dir1_ = make_btn("Flip", "btnPatFlipDir1", "Flip Pattern Direction", par);
        connect(btn_pat_pick_dir1_, &QPushButton::clicked, this, [this]() {
            pick_ref_mode_ = (pick_ref_mode_ == PickRefMode::LinearDir1) ? PickRefMode::None : PickRefMode::LinearDir1;
            btn_pat_pick_dir1_->setProperty("accent", pick_ref_mode_ == PickRefMode::LinearDir1);
            update_feature_panel_ok_states();
            apply_theme();
            if (pick_ref_mode_ == PickRefMode::LinearDir1) show_toast("Tap a straight edge for direction");
        });
        connect(btn_pat_flip_dir1_, &QPushButton::clicked, this, [this]() {
            pat_flip_x_ = !pat_flip_x_;
            btn_pat_flip_dir1_->setProperty("accent", pat_flip_x_);
            apply_theme();
            refresh_feature_panel_preview();
        });
        dir_row->addWidget(btn_pat_pick_dir1_, 1);
        dir_row->addWidget(btn_pat_flip_dir1_, 0);
        l->addLayout(dir_row);

        // Count 1 (- / edit / +)
        auto* c1_row = new QHBoxLayout();
        c1_row->setSpacing(4);
        c1_row->addWidget(make_lbl("Count 1", nullptr, par));
        auto* cx_m = make_btn("-", "btnPatCxMinus", "Decrease Count 1", par);
        cx_m->setFixedSize(44, 44);
        edit_pat_cx_ = make_edit("2", "editPatCx", "Direction 1 Count", par, 48);
        auto* cx_p = make_btn("+", "btnPatCxPlus", "Increase Count 1", par);
        cx_p->setFixedSize(44, 44);
        connect(cx_m, &QPushButton::clicked, this, [this]() {
            const int v = std::max(1, static_cast<int>(std::round(parse_number_expr(edit_pat_cx_->text()).value_or(2.0))) - 1);
            edit_pat_cx_->setText(QString::number(v));
            refresh_feature_panel_preview();
        });
        connect(cx_p, &QPushButton::clicked, this, [this]() {
            const int v = std::min(50, static_cast<int>(std::round(parse_number_expr(edit_pat_cx_->text()).value_or(2.0))) + 1);
            edit_pat_cx_->setText(QString::number(v));
            refresh_feature_panel_preview();
        });
        connect(edit_pat_cx_, &QLineEdit::textChanged, this, [this]() { refresh_feature_panel_preview(); });
        c1_row->addWidget(cx_m); c1_row->addWidget(edit_pat_cx_, 1); c1_row->addWidget(cx_p);
        l->addLayout(c1_row);

        // Spacing 1
        auto* s1_row = new QHBoxLayout();
        s1_row->setSpacing(4);
        lbl_pat_sx_ = make_lbl("Spacing 1 (mm)", nullptr, par);
        s1_row->addWidget(lbl_pat_sx_);
        edit_pat_sx_ = make_edit("20", "editPatSx", "Direction 1 Spacing", par, 64);
        auto* sx_kp = make_btn("123", "btnPatSxKeypad", "Spacing 1 Keypad", par);
        connect(sx_kp, &QPushButton::clicked, this, [this]() { open_numpad(edit_pat_sx_); });
        connect(edit_pat_sx_, &QLineEdit::textChanged, this, [this]() { refresh_feature_panel_preview(); });
        s1_row->addWidget(edit_pat_sx_, 1); s1_row->addWidget(sx_kp);
        l->addLayout(s1_row);

        // Count 2 (- / edit / +)
        auto* c2_row = new QHBoxLayout();
        c2_row->setSpacing(4);
        c2_row->addWidget(make_lbl("Count 2", nullptr, par));
        auto* cy_m = make_btn("-", "btnPatCyMinus", "Decrease Count 2", par);
        cy_m->setFixedSize(44, 44);
        edit_pat_cy_ = make_edit("1", "editPatCy", "Direction 2 Count", par, 48);
        auto* cy_p = make_btn("+", "btnPatCyPlus", "Increase Count 2", par);
        cy_p->setFixedSize(44, 44);
        connect(cy_m, &QPushButton::clicked, this, [this]() {
            const int v = std::max(1, static_cast<int>(std::round(parse_number_expr(edit_pat_cy_->text()).value_or(1.0))) - 1);
            edit_pat_cy_->setText(QString::number(v));
            refresh_feature_panel_preview();
        });
        connect(cy_p, &QPushButton::clicked, this, [this]() {
            const int v = std::min(50, static_cast<int>(std::round(parse_number_expr(edit_pat_cy_->text()).value_or(1.0))) + 1);
            edit_pat_cy_->setText(QString::number(v));
            refresh_feature_panel_preview();
        });
        connect(edit_pat_cy_, &QLineEdit::textChanged, this, [this]() { refresh_feature_panel_preview(); });
        c2_row->addWidget(cy_m); c2_row->addWidget(edit_pat_cy_, 1); c2_row->addWidget(cy_p);
        l->addLayout(c2_row);

        // Spacing 2
        auto* s2_row = new QHBoxLayout();
        s2_row->setSpacing(4);
        lbl_pat_sy_ = make_lbl("Spacing 2 (mm)", nullptr, par);
        s2_row->addWidget(lbl_pat_sy_);
        edit_pat_sy_ = make_edit("20", "editPatSy", "Direction 2 Spacing", par, 64);
        auto* sy_kp = make_btn("123", "btnPatSyKeypad", "Spacing 2 Keypad", par);
        connect(sy_kp, &QPushButton::clicked, this, [this]() { open_numpad(edit_pat_sy_); });
        connect(edit_pat_sy_, &QLineEdit::textChanged, this, [this]() { refresh_feature_panel_preview(); });
        s2_row->addWidget(edit_pat_sy_, 1); s2_row->addWidget(sy_kp);
        l->addLayout(s2_row);

        lbl_pat_preview_ = make_lbl("Preview: ready", "lblPatPreview", par);
        lbl_pat_preview_->setWordWrap(true);
        l->addWidget(lbl_pat_preview_);

        auto* act_row = new QHBoxLayout();
        act_row->setSpacing(6);
        btn_pat_ok_ = make_btn("OK", "btnPatOk", "Apply Linear Pattern", par);
        btn_pat_ok_->setProperty("accent", true);
        auto* can_b = make_btn("Cancel", "btnPatCancel", "Cancel Linear Pattern", par);
        connect(btn_pat_ok_, &QPushButton::clicked, this, [this]() {
            if (panel_target_fids_.empty()) { show_error("Select at least one feature to pattern"); return; }
            const auto cx_opt = parse_number_expr(edit_pat_cx_->text());
            const auto cy_opt = parse_number_expr(edit_pat_cy_->text());
            const auto sx_opt = parse_length_mm(edit_pat_sx_->text());
            const auto sy_opt = parse_length_mm(edit_pat_sy_->text());
            if (!cx_opt || !cy_opt || *cx_opt < 1.0 || *cy_opt < 1.0) {
                show_error("Pattern counts must be whole numbers of at least 1");
                return;
            }
            const long long cx = static_cast<long long>(std::llround(*cx_opt));
            const long long cy = static_cast<long long>(std::llround(*cy_opt));
            if (cx > 50 || cy > 50 || cx * cy > 100) {
                show_error("Linear pattern count exceeds the maximum of 50 per direction (100 copies total). Reduce the count.");
                return;
            }
            if (cx * cy < 2) { show_error("Pattern needs at least 2 total copies"); return; }
            if ((cx > 1 && (!sx_opt || *sx_opt <= 0.0)) || (cy > 1 && (!sy_opt || *sy_opt <= 0.0))) {
                show_error("Pattern spacing must be greater than zero");
                return;
            }
            const tcad::FeatureNode spec = build_active_panel_spec();
            const std::uint32_t efid = panel_edit_fid_;
            close_feature_panels();
            rebuild_cancel_requested_ = false;
            session_.apply_feature_spec(spec, efid);
            if (progress_frame_) progress_frame_->setVisible(false);
            sync_viewport_from_session(false);
            schedule_autosave();
        });
        connect(can_b, &QPushButton::clicked, this, [this]() { close_feature_panels(); });
        act_row->addWidget(btn_pat_ok_, 1); act_row->addWidget(can_b, 1);
        l->addLayout(act_row);
    }

    // --- B. Circular Pattern Panel ---
    {
        QVBoxLayout* l = nullptr;
        circular_pattern_panel_ = make_scrollable_panel("circularPatternPanel", "Circular Pattern Panel", l);
        QWidget* par = l->parentWidget();
        lbl_circ_title_ = make_lbl("Circular Pattern", "lblCircTitle", par, true);
        l->addWidget(lbl_circ_title_);
        l->addWidget(make_lbl("Features (tap to toggle)", nullptr, par));
        l->addWidget(make_chip_row(par, circ_feats_box_, circ_feats_layout_));

        auto* ax_row = new QHBoxLayout();
        ax_row->setSpacing(4);
        btn_circ_pick_axis_ = make_btn("Pick Axis", "btnCircPickAxis", "Pick Round Face or Edge Axis", par);
        btn_circ_axis_z_ = make_btn("Z", "btnCircAxisZ", "Z Axis", par);
        btn_circ_axis_x_ = make_btn("X", "btnCircAxisX", "X Axis", par);
        btn_circ_axis_y_ = make_btn("Y", "btnCircAxisY", "Y Axis", par);
        btn_circ_axis_z_->setFixedSize(44, 44);
        btn_circ_axis_x_->setFixedSize(44, 44);
        btn_circ_axis_y_->setFixedSize(44, 44);
        connect(btn_circ_pick_axis_, &QPushButton::clicked, this, [this]() {
            pick_ref_mode_ = (pick_ref_mode_ == PickRefMode::CircularAxis) ? PickRefMode::None : PickRefMode::CircularAxis;
            btn_circ_pick_axis_->setProperty("accent", pick_ref_mode_ == PickRefMode::CircularAxis);
            update_feature_panel_ok_states();
            apply_theme();
            if (pick_ref_mode_ == PickRefMode::CircularAxis) show_toast("Tap a round face, circular edge, or straight edge");
        });
        auto set_base_ax = [this](const std::string& ax) {
            pick_ref_mode_ = PickRefMode::None;
            circ_axis_ref_.clear();
            circ_base_axis_ = ax;
            btn_circ_pick_axis_->setText("Pick Axis");
            btn_circ_pick_axis_->setProperty("accent", false);
            btn_circ_axis_z_->setProperty("accent", ax == "Z");
            btn_circ_axis_x_->setProperty("accent", ax == "X");
            btn_circ_axis_y_->setProperty("accent", ax == "Y");
            update_feature_panel_ok_states();
            apply_theme();
            refresh_feature_panel_preview();
        };
        connect(btn_circ_axis_z_, &QPushButton::clicked, this, [set_base_ax]() { set_base_ax("Z"); });
        connect(btn_circ_axis_x_, &QPushButton::clicked, this, [set_base_ax]() { set_base_ax("X"); });
        connect(btn_circ_axis_y_, &QPushButton::clicked, this, [set_base_ax]() { set_base_ax("Y"); });
        ax_row->addWidget(btn_circ_pick_axis_, 1);
        ax_row->addWidget(btn_circ_axis_z_); ax_row->addWidget(btn_circ_axis_x_); ax_row->addWidget(btn_circ_axis_y_);
        l->addLayout(ax_row);

        auto* cnt_row = new QHBoxLayout();
        cnt_row->setSpacing(4);
        cnt_row->addWidget(make_lbl("Count", nullptr, par));
        auto* cm = make_btn("-", "btnCircCntMinus", "Decrease Circular Count", par); cm->setFixedSize(44, 44);
        edit_circ_count_ = make_edit("6", "editCircCount", "Circular Pattern Count", par, 48);
        auto* cp = make_btn("+", "btnCircCntPlus", "Increase Circular Count", par); cp->setFixedSize(44, 44);
        connect(cm, &QPushButton::clicked, this, [this]() {
            const int v = std::max(2, static_cast<int>(std::round(parse_number_expr(edit_circ_count_->text()).value_or(6.0))) - 1);
            edit_circ_count_->setText(QString::number(v));
            refresh_feature_panel_preview();
        });
        connect(cp, &QPushButton::clicked, this, [this]() {
            const int v = std::min(60, static_cast<int>(std::round(parse_number_expr(edit_circ_count_->text()).value_or(6.0))) + 1);
            edit_circ_count_->setText(QString::number(v));
            refresh_feature_panel_preview();
        });
        connect(edit_circ_count_, &QLineEdit::textChanged, this, [this]() { refresh_feature_panel_preview(); });
        cnt_row->addWidget(cm); cnt_row->addWidget(edit_circ_count_, 1); cnt_row->addWidget(cp);
        l->addLayout(cnt_row);

        auto* ang_row = new QHBoxLayout();
        ang_row->setSpacing(4);
        ang_row->addWidget(make_lbl("Angle (deg)", nullptr, par));
        edit_circ_angle_ = make_edit("360", "editCircAngle", "Circular Pattern Angle", par, 64);
        auto* akp = make_btn("123", "btnCircAngleKeypad", "Angle Keypad", par);
        connect(akp, &QPushButton::clicked, this, [this]() { open_numpad(edit_circ_angle_); });
        connect(edit_circ_angle_, &QLineEdit::textChanged, this, [this]() { refresh_feature_panel_preview(); });
        ang_row->addWidget(edit_circ_angle_, 1); ang_row->addWidget(akp);
        l->addLayout(ang_row);

        lbl_circ_preview_ = make_lbl("Preview: ready", "lblCircPreview", par);
        lbl_circ_preview_->setWordWrap(true);
        l->addWidget(lbl_circ_preview_);

        auto* act_row = new QHBoxLayout();
        act_row->setSpacing(6);
        btn_circ_ok_ = make_btn("OK", "btnCircOk", "Apply Circular Pattern", par); btn_circ_ok_->setProperty("accent", true);
        auto* can_b = make_btn("Cancel", "btnCircCancel", "Cancel Circular Pattern", par);
        connect(btn_circ_ok_, &QPushButton::clicked, this, [this]() {
            if (panel_target_fids_.empty()) { show_error("Select at least one feature to pattern"); return; }
            const auto cnt_opt = parse_number_expr(edit_circ_count_->text());
            const auto ang_opt = parse_number_expr(edit_circ_angle_->text());
            if (!cnt_opt || *cnt_opt < 2.0) { show_error("Circular pattern count must be at least 2"); return; }
            const long long cnt = static_cast<long long>(std::llround(*cnt_opt));
            if (cnt > 60) {
                show_error("Circular pattern count exceeds the maximum of 60 copies. Reduce the count.");
                return;
            }
            if (!ang_opt || std::fabs(*ang_opt) < 1e-6 || std::fabs(*ang_opt) > 360.0) {
                show_error("Circular pattern angle must be between -360 and 360 degrees and cannot be 0");
                return;
            }
            const tcad::FeatureNode spec = build_active_panel_spec();
            const std::uint32_t efid = panel_edit_fid_;
            close_feature_panels();
            rebuild_cancel_requested_ = false;
            session_.apply_feature_spec(spec, efid);
            if (progress_frame_) progress_frame_->setVisible(false);
            sync_viewport_from_session(false);
            schedule_autosave();
        });
        connect(can_b, &QPushButton::clicked, this, [this]() { close_feature_panels(); });
        act_row->addWidget(btn_circ_ok_, 1); act_row->addWidget(can_b, 1);
        l->addLayout(act_row);
    }

    // --- C. Mirror Panel (Zero free text: T5!) ---
    {
        QVBoxLayout* l = nullptr;
        mirror_panel_ = make_scrollable_panel("mirrorPanel", "Mirror Panel", l);
        QWidget* par = l->parentWidget();
        lbl_mir_title_ = make_lbl("Mirror", "lblMirTitle", par, true);
        l->addWidget(lbl_mir_title_);

        auto* mode_row = new QHBoxLayout();
        mode_row->setSpacing(6);
        btn_op_mirror_feat_ = make_btn("Feature", "btnOpMirrorFeat", "Mirror Feature", par);
        btn_op_mirror_body_ = make_btn("Whole Body", "btnOpMirrorBody", "Mirror Whole Body", par);
        connect(btn_op_mirror_feat_, &QPushButton::clicked, this, [this]() {
            mirror_body_mode_ = false;
            btn_op_mirror_feat_->setProperty("accent", true);
            btn_op_mirror_body_->setProperty("accent", false);
            apply_theme();
            refresh_feature_panel_preview();
        });
        connect(btn_op_mirror_body_, &QPushButton::clicked, this, [this]() {
            mirror_body_mode_ = true;
            btn_op_mirror_feat_->setProperty("accent", false);
            btn_op_mirror_body_->setProperty("accent", true);
            apply_theme();
            refresh_feature_panel_preview();
        });
        mode_row->addWidget(btn_op_mirror_feat_, 1); mode_row->addWidget(btn_op_mirror_body_, 1);
        l->addLayout(mode_row);

        l->addWidget(make_lbl("Features (tap to toggle)", nullptr, par));
        l->addWidget(make_chip_row(par, mir_feats_box_, mir_feats_layout_));

        l->addWidget(make_lbl("Mirror Plane", nullptr, par));
        auto update_mir_btns = [this]() {
            auto mark = [&](QPushButton* b, const std::string& m) {
                if (b) b->setProperty("accent", mirror_plane_choice_ == m);
            };
            mark(btn_mir_mid_x_, "MidX"); mark(btn_mir_mid_y_, "MidY"); mark(btn_mir_mid_z_, "MidZ");
            mark(btn_mir_yz_, "YZ"); mark(btn_mir_xz_, "XZ"); mark(btn_mir_xy_, "XY");
            if (btn_mir_pick_plane_) {
                btn_mir_pick_plane_->setProperty("accent", pick_ref_mode_ == PickRefMode::MirrorPlane ||
                                                 mirror_plane_choice_ == "Face" || mirror_plane_choice_ == "DatumPlane");
            }
            update_feature_panel_ok_states();
            apply_theme();
            refresh_feature_panel_preview();
        };
        auto* p1 = new QHBoxLayout(); p1->setSpacing(4);
        btn_mir_mid_x_ = make_btn("Mid X", "btnMirrorMidX", "Middle of Part in X", par);
        btn_mir_mid_y_ = make_btn("Mid Y", "btnMirrorMidY", "Middle of Part in Y", par);
        btn_mir_mid_z_ = make_btn("Mid Z", "btnMirrorMidZ", "Middle of Part in Z", par);
        p1->addWidget(btn_mir_mid_x_, 1); p1->addWidget(btn_mir_mid_y_, 1); p1->addWidget(btn_mir_mid_z_, 1);
        l->addLayout(p1);

        auto* p2 = new QHBoxLayout(); p2->setSpacing(4);
        btn_mir_yz_ = make_btn("YZ", "btnMirrorYZ", "YZ Base Plane", par);
        btn_mir_xz_ = make_btn("XZ", "btnMirrorXZ", "XZ Base Plane", par);
        btn_mir_xy_ = make_btn("XY", "btnMirrorXY", "XY Base Plane", par);
        p2->addWidget(btn_mir_yz_, 1); p2->addWidget(btn_mir_xz_, 1); p2->addWidget(btn_mir_xy_, 1);
        l->addLayout(p2);

        btn_mir_pick_plane_ = make_btn("Pick Face / Plane", "btnMirrorPickPlane", "Pick Mirror Face or Datum Plane", par);
        l->addWidget(btn_mir_pick_plane_);

        auto bind_mp = [this, update_mir_btns](QPushButton* b, const std::string& mode) {
            connect(b, &QPushButton::clicked, this, [this, mode, update_mir_btns]() {
                pick_ref_mode_ = PickRefMode::None;
                mirror_plane_choice_ = mode;
                mirror_plane_ref_.clear();
                btn_mir_pick_plane_->setText("Pick Face / Plane");
                update_mir_btns();
            });
        };
        bind_mp(btn_mir_mid_x_, "MidX"); bind_mp(btn_mir_mid_y_, "MidY"); bind_mp(btn_mir_mid_z_, "MidZ");
        bind_mp(btn_mir_yz_, "YZ"); bind_mp(btn_mir_xz_, "XZ"); bind_mp(btn_mir_xy_, "XY");
        connect(btn_mir_pick_plane_, &QPushButton::clicked, this, [this, update_mir_btns]() {
            pick_ref_mode_ = (pick_ref_mode_ == PickRefMode::MirrorPlane) ? PickRefMode::None : PickRefMode::MirrorPlane;
            update_mir_btns();
            if (pick_ref_mode_ == PickRefMode::MirrorPlane) show_toast("Tap a planar face to mirror about");
        });

        lbl_mir_preview_ = make_lbl("Preview: ready", "lblMirPreview", par);
        lbl_mir_preview_->setWordWrap(true);
        l->addWidget(lbl_mir_preview_);

        auto* act_row = new QHBoxLayout();
        act_row->setSpacing(6);
        btn_mir_ok_ = make_btn("OK", "btnMirOk", "Apply Mirror", par); btn_mir_ok_->setProperty("accent", true);
        auto* can_b = make_btn("Cancel", "btnMirCancel", "Cancel Mirror", par);
        connect(btn_mir_ok_, &QPushButton::clicked, this, [this]() {
            if (!mirror_body_mode_ && panel_target_fids_.empty()) { show_error("Select a feature to mirror"); return; }
            if ((mirror_plane_choice_ == "Face" || mirror_plane_choice_ == "DatumPlane") && mirror_plane_ref_.empty()) {
                show_error("Tap a planar face or choose a mirror plane first");
                return;
            }
            const tcad::FeatureNode spec = build_active_panel_spec();
            const std::uint32_t efid = panel_edit_fid_;
            close_feature_panels();
            session_.apply_feature_spec(spec, efid);
            sync_viewport_from_session(false);
            schedule_autosave();
        });
        connect(can_b, &QPushButton::clicked, this, [this]() { close_feature_panels(); });
        act_row->addWidget(btn_mir_ok_, 1); act_row->addWidget(can_b, 1);
        l->addLayout(act_row);
    }

    // --- D. Revolve Panel (Boss / Cut + Axis Y / X / Pick Sketch Line + Angle) ---
    {
        QVBoxLayout* l = nullptr;
        revolve_panel_ = make_scrollable_panel("revolvePanel", "Revolve Panel", l);
        QWidget* par = l->parentWidget();
        lbl_rev_title_ = make_lbl("Revolve", "lblRevTitle", par, true);
        l->addWidget(lbl_rev_title_);

        auto* op_row = new QHBoxLayout();
        op_row->setSpacing(6);
        btn_rev_boss_ = make_btn("Boss", "btnRevBoss", "Revolve Boss", par);
        btn_rev_cut_ = make_btn("Cut", "btnRevCut", "Revolve Cut", par);
        connect(btn_rev_boss_, &QPushButton::clicked, this, [this]() {
            rev_cut_mode_ = false;
            btn_rev_boss_->setProperty("accent", true);
            btn_rev_cut_->setProperty("accent", false);
            apply_theme();
        });
        connect(btn_rev_cut_, &QPushButton::clicked, this, [this]() {
            if (session_.is_empty()) { show_error("Cannot revolve cut when there is no solid part"); return; }
            rev_cut_mode_ = true;
            btn_rev_boss_->setProperty("accent", false);
            btn_rev_cut_->setProperty("accent", true);
            apply_theme();
        });
        op_row->addWidget(btn_rev_boss_, 1); op_row->addWidget(btn_rev_cut_, 1);
        l->addLayout(op_row);

        auto* ax_row = new QHBoxLayout();
        ax_row->setSpacing(4);
        btn_rev_axis_y_ = make_btn("Y Axis", "btnRevAxisY", "Revolve About Y Axis", par);
        btn_rev_axis_x_ = make_btn("X Axis", "btnRevAxisX", "Revolve About X Axis", par);
        btn_rev_pick_line_ = make_btn("Sketch Line", "btnRevPickLine", "Pick Sketch Line as Revolve Axis", par);
        auto mark_rev_ax = [this]() {
            const bool is_picked = (rev_axis_choice_.rfind("Line:", 0) == 0 ||
                                    rev_axis_choice_.rfind("RectEdge:", 0) == 0 ||
                                    rev_axis_choice_.rfind("SlotEdge:", 0) == 0);
            btn_rev_axis_y_->setProperty("accent", rev_axis_choice_ == "Y" && pick_ref_mode_ != PickRefMode::RevolveSketchLine);
            btn_rev_axis_x_->setProperty("accent", rev_axis_choice_ == "X" && pick_ref_mode_ != PickRefMode::RevolveSketchLine);
            btn_rev_pick_line_->setProperty("accent", pick_ref_mode_ == PickRefMode::RevolveSketchLine || is_picked);
            update_feature_panel_ok_states();
            apply_theme();
        };
        connect(btn_rev_axis_y_, &QPushButton::clicked, this, [this, mark_rev_ax]() {
            pick_ref_mode_ = PickRefMode::None; rev_axis_choice_ = "Y";
            viewport_->highlighted_sketch_axis.active = false;
            btn_rev_pick_line_->setText("Sketch Line");
            mark_rev_ax();
            if (viewport_->overlay()) viewport_->overlay()->update();
        });
        connect(btn_rev_axis_x_, &QPushButton::clicked, this, [this, mark_rev_ax]() {
            pick_ref_mode_ = PickRefMode::None; rev_axis_choice_ = "X";
            viewport_->highlighted_sketch_axis.active = false;
            btn_rev_pick_line_->setText("Sketch Line");
            mark_rev_ax();
            if (viewport_->overlay()) viewport_->overlay()->update();
        });
        connect(btn_rev_pick_line_, &QPushButton::clicked, this, [this, mark_rev_ax]() {
            pick_ref_mode_ = (pick_ref_mode_ == PickRefMode::RevolveSketchLine) ? PickRefMode::None : PickRefMode::RevolveSketchLine;
            if (pick_ref_mode_ == PickRefMode::RevolveSketchLine) {
                viewport_->sketch_tool = SketchToolKind::Select;
                show_toast("Tap any straight line or rectangle/slot edge in the sketch for the revolve axis");
            }
            mark_rev_ax();
        });
        ax_row->addWidget(btn_rev_axis_y_, 1); ax_row->addWidget(btn_rev_axis_x_, 1); ax_row->addWidget(btn_rev_pick_line_, 1);
        l->addLayout(ax_row);

        auto* ang_row = new QHBoxLayout();
        ang_row->setSpacing(4);
        ang_row->addWidget(make_lbl("Angle (deg)", nullptr, par));
        edit_rev_angle_ = make_edit("360", "editRevAngle", "Revolve Angle Degrees", par, 64);
        auto* rkp = make_btn("123", "btnRevAngleKeypad", "Revolve Angle Keypad", par);
        connect(rkp, &QPushButton::clicked, this, [this]() { open_numpad(edit_rev_angle_); });
        ang_row->addWidget(edit_rev_angle_, 1); ang_row->addWidget(rkp);
        l->addLayout(ang_row);

        auto* act_row = new QHBoxLayout();
        act_row->setSpacing(6);
        btn_rev_ok_ = make_btn("OK", "btnRevOk", "Apply Revolve", par); btn_rev_ok_->setProperty("accent", true);
        auto* can_b = make_btn("Cancel", "btnRevCancel", "Cancel Revolve", par);
        connect(btn_rev_ok_, &QPushButton::clicked, this, [this]() {
            if (pick_ref_mode_ == PickRefMode::RevolveSketchLine) {
                show_error("Tap a straight sketch edge for the revolve axis first");
                return;
            }
            const auto ang = parse_number_expr(edit_rev_angle_->text());
            if (!ang || *ang <= 0.0 || *ang > 360.0) { show_error("Revolve angle must be between 1 and 360 degrees"); return; }
            const std::uint32_t efid = panel_edit_fid_;
            const tcad::FeatureNode spec = build_active_panel_spec();
            close_feature_panels();
            if (viewport_->sketch_mode) exit_sketch_mode();
            clear_selection();
            session_.apply_feature_spec(spec, efid);
            sync_viewport_from_session(session_.doc().features.size() == 1);
            schedule_autosave();
        });
        connect(can_b, &QPushButton::clicked, this, [this]() { close_feature_panels(); });
        act_row->addWidget(btn_rev_ok_, 1); act_row->addWidget(can_b, 1);
        l->addLayout(act_row);
    }
}

bool StudioWindow::any_feature_panel_visible() const {
    return (linear_pattern_panel_ && linear_pattern_panel_->isVisible()) ||
           (circular_pattern_panel_ && circular_pattern_panel_->isVisible()) ||
           (mirror_panel_ && mirror_panel_->isVisible()) ||
           (revolve_panel_ && revolve_panel_->isVisible());
}

void StudioWindow::close_feature_panels() {
    pick_ref_mode_ = PickRefMode::None;
    panel_edit_fid_ = 0;
    toast_timer_.stop();
    if (lbl_toast_) lbl_toast_->setVisible(false);
    if (linear_pattern_panel_) linear_pattern_panel_->setVisible(false);
    if (circular_pattern_panel_) circular_pattern_panel_->setVisible(false);
    if (mirror_panel_) mirror_panel_->setVisible(false);
    if (revolve_panel_) revolve_panel_->setVisible(false);
    viewport_->pattern_previews.clear();
    viewport_->highlighted_sketch_axis.active = false;
    close_numpad();
    remap_selection_after_rebuild();
    if (viewport_->overlay()) viewport_->overlay()->update();
    update_hud_layout();
}

void StudioWindow::update_feature_panel_ok_states() {
    if (btn_pat_ok_) {
        btn_pat_ok_->setEnabled(pick_ref_mode_ == PickRefMode::None && !panel_target_fids_.empty());
    }
    if (btn_circ_ok_) {
        btn_circ_ok_->setEnabled(pick_ref_mode_ == PickRefMode::None && !panel_target_fids_.empty());
    }
    if (btn_mir_ok_) {
        const bool need_face = (mirror_plane_choice_ == "Face" || mirror_plane_choice_ == "DatumPlane") && mirror_plane_ref_.empty();
        btn_mir_ok_->setEnabled(pick_ref_mode_ == PickRefMode::None && !need_face && (mirror_body_mode_ || !panel_target_fids_.empty()));
    }
    if (btn_rev_ok_) {
        btn_rev_ok_->setEnabled(pick_ref_mode_ == PickRefMode::None && !rev_axis_choice_.empty());
    }
}

void StudioWindow::rebuild_target_feature_chips(QWidget* container, QLayout* layout, const char* prefix) {
    if (!container || !layout) return;
    while (auto* item = layout->takeAt(0)) {
        if (auto* w = item->widget()) { w->hide(); w->setParent(nullptr); w->deleteLater(); }
        delete item;
    }
    for (const auto& f : session_.doc().features) {
        if (f.suppressed) continue;
        // S10: Cannot target self or features created after the edited feature; ALLOW earlier Patterns & Mirrors!
        if (panel_edit_fid_ != 0 && f.id >= panel_edit_fid_) continue;
        if (f.type == tcad::FeatureType::DatumPlane ||
            f.type == tcad::FeatureType::CornerFillet ||
            f.type == tcad::FeatureType::Shell ||
            f.type == tcad::FeatureType::FaceOffset) continue;
        const std::uint32_t fid = f.id;
        const bool sel = std::find(panel_target_fids_.begin(), panel_target_fids_.end(), fid) != panel_target_fids_.end();
        const std::string oname = std::string(prefix) + std::to_string(fid);
        // S11: Show both number and feature name ("#2 Cut Through") without clipping!
        const QString chip_lbl = QString("#%1 %2").arg(fid).arg(QString::fromStdString(f.name));
        auto* chip = make_btn(chip_lbl, oname.c_str(),
                              QString("Toggle Feature %1").arg(chip_lbl), container);
        chip->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
        chip->setProperty("accent", sel);
        connect(chip, &QPushButton::clicked, this, [this, fid, container, layout, prefix]() {
            auto it = std::find(panel_target_fids_.begin(), panel_target_fids_.end(), fid);
            if (it != panel_target_fids_.end()) {
                if (panel_target_fids_.size() > 1) panel_target_fids_.erase(it);
            } else {
                panel_target_fids_.push_back(fid);
            }
            rebuild_target_feature_chips(container, layout, prefix);
            update_feature_panel_ok_states();
            refresh_feature_panel_preview();
        });
        layout->addWidget(chip);
    }
    if (auto* hl = qobject_cast<QHBoxLayout*>(layout)) hl->addStretch(1);
    apply_theme();
}

void StudioWindow::open_linear_pattern_panel(std::uint32_t edit_fid) {
    cancel_op();
    close_popovers();
    close_feature_panels();
    if (session_.is_empty()) { show_error("Create a feature before adding a linear pattern"); return; }

    panel_edit_fid_ = edit_fid;
    panel_target_fids_.clear();
    pat_dir1_ref_.clear();
    pat_dir2_ref_.clear();
    pat_flip_x_ = false;
    pat_flip_y_ = false;
    pat_default_u_ = {1.0, 0.0, 0.0};
    pat_default_v_ = {0.0, 1.0, 0.0};

    if (edit_fid != 0) {
        if (const auto* fn = session_.doc().find_feature(edit_fid)) {
            lbl_pat_title_->setText("Edit Linear Pattern");
            panel_target_fids_ = fn->pattern_target_ids;
            if (panel_target_fids_.empty() && fn->pattern_target_id != 0) panel_target_fids_.push_back(fn->pattern_target_id);
            pat_dir1_ref_ = fn->pattern_dir_ref;
            pat_dir2_ref_ = fn->pattern_dir2_ref;
            pat_flip_x_ = fn->pattern_flip_x;
            pat_flip_y_ = fn->pattern_flip_y;
            pat_default_u_ = fn->pattern_axis;
            pat_default_v_ = fn->pattern_axis_y;
            edit_pat_cx_->setText(QString::number(fn->pattern_count));
            edit_pat_cy_->setText(QString::number(fn->pattern_count_y));
            edit_pat_sx_->setText(QString::number(to_display_len(fn->pattern_spacing_mm), 'g', 6));
            edit_pat_sy_->setText(QString::number(to_display_len(fn->pattern_spacing_y_mm), 'g', 6));
        }
    } else {
        lbl_pat_title_->setText("Linear Pattern");
        // Take over currently selected face's owning feature or tree selection!
        std::uint32_t init_fid = 0;
#ifdef TCAD_HAS_OCCT
        if (!selected_refs_.empty()) {
            const std::uint32_t rfid = session_.occt().feature_id_for_ref(selected_refs_[0]);
            if (rfid != 0 && session_.doc().find_feature(rfid)) init_fid = rfid;
        }
#endif
        if (init_fid == 0) init_fid = default_pattern_target_id();
        if (init_fid != 0) panel_target_fids_.push_back(init_fid);
#ifdef TCAD_HAS_OCCT
        if (!panel_target_fids_.empty()) {
            if (auto axes = session_.occt().feature_host_axes(panel_target_fids_[0])) {
                pat_default_u_ = axes->first;
                pat_default_v_ = axes->second;
            }
        }
#endif
        edit_pat_cx_->setText("2");
        edit_pat_cy_->setText("1");
        edit_pat_sx_->setText(unit_inches_ ? "1" : "20");
        edit_pat_sy_->setText(unit_inches_ ? "1" : "20");
    }
    refresh_unit_labels();
    btn_pat_pick_dir1_->setText(pat_dir1_ref_.empty() ? "Pick Edge" : "Edge Picked");
    btn_pat_pick_dir1_->setProperty("accent", false);
    btn_pat_flip_dir1_->setProperty("accent", pat_flip_x_);
    rebuild_target_feature_chips(pat_feats_box_, pat_feats_layout_, "btnPatFeat_");
    linear_pattern_panel_->setVisible(true);
    update_feature_panel_ok_states();
    apply_theme();
    refresh_feature_panel_preview();
    update_hud_layout();
}

void StudioWindow::open_circular_pattern_panel(std::uint32_t edit_fid) {
    cancel_op();
    close_popovers();
    close_feature_panels();
    if (session_.is_empty()) { show_error("Create a feature before adding a circular pattern"); return; }

    panel_edit_fid_ = edit_fid;
    panel_target_fids_.clear();
    circ_axis_ref_.clear();
    circ_base_axis_ = "Z";
    circ_flip_axis_ = false;

    if (edit_fid != 0) {
        if (const auto* fn = session_.doc().find_feature(edit_fid)) {
            lbl_circ_title_->setText("Edit Circular Pattern");
            panel_target_fids_ = fn->pattern_target_ids;
            if (panel_target_fids_.empty() && fn->pattern_target_id != 0) panel_target_fids_.push_back(fn->pattern_target_id);
            circ_axis_ref_ = fn->pattern_axis_ref;
            circ_flip_axis_ = fn->pattern_axis_flip;
            if (std::fabs(fn->pattern_axis.x) > 0.9) circ_base_axis_ = "X";
            else if (std::fabs(fn->pattern_axis.y) > 0.9) circ_base_axis_ = "Y";
            else circ_base_axis_ = "Z";
            edit_circ_count_->setText(QString::number(fn->pattern_count));
            edit_circ_angle_->setText(QString::number(fn->revolve_angle_deg, 'g', 6));
        }
    } else {
        lbl_circ_title_->setText("Circular Pattern");
        std::uint32_t init_fid = default_pattern_target_id();
        if (init_fid != 0) panel_target_fids_.push_back(init_fid);
        edit_circ_count_->setText("6");
        edit_circ_angle_->setText("360");
    }
    btn_circ_pick_axis_->setText(circ_axis_ref_.empty() ? "Pick Axis" : "Axis Picked");
    btn_circ_pick_axis_->setProperty("accent", !circ_axis_ref_.empty());
    btn_circ_axis_z_->setProperty("accent", circ_axis_ref_.empty() && circ_base_axis_ == "Z");
    btn_circ_axis_x_->setProperty("accent", circ_axis_ref_.empty() && circ_base_axis_ == "X");
    btn_circ_axis_y_->setProperty("accent", circ_axis_ref_.empty() && circ_base_axis_ == "Y");
    rebuild_target_feature_chips(circ_feats_box_, circ_feats_layout_, "btnCircFeat_");
    circular_pattern_panel_->setVisible(true);
    update_feature_panel_ok_states();
    apply_theme();
    refresh_feature_panel_preview();
    update_hud_layout();
}

void StudioWindow::open_mirror_panel(std::uint32_t edit_fid) {
    cancel_op();
    close_popovers();
    close_feature_panels();
    if (session_.is_empty()) { show_error("Create a solid before mirroring"); return; }

    panel_edit_fid_ = edit_fid;
    panel_target_fids_.clear();
    mirror_body_mode_ = false;
    mirror_plane_choice_ = "MidX";
    mirror_plane_ref_.clear();

    if (edit_fid != 0) {
        if (const auto* fn = session_.doc().find_feature(edit_fid)) {
            lbl_mir_title_->setText("Edit Mirror");
            panel_target_fids_ = fn->pattern_target_ids;
            if (panel_target_fids_.empty() && fn->pattern_target_id != 0) panel_target_fids_.push_back(fn->pattern_target_id);
            mirror_body_mode_ = fn->mirror_body;
            mirror_plane_choice_ = fn->mirror_plane_mode.empty() ? "MidX" : fn->mirror_plane_mode;
            if (!fn->target_refs.empty()) mirror_plane_ref_ = fn->target_refs[0];
        }
    } else {
        lbl_mir_title_->setText("Mirror");
        std::uint32_t init_fid = default_pattern_target_id();
        if (init_fid != 0) panel_target_fids_.push_back(init_fid);
        // Take over a selected planar face as the mirror plane if one is already selected!
#ifdef TCAD_HAS_OCCT
        if (selected_refs_.size() == 1) {
            if (auto f = session_.occt().face_by_ref(selected_refs_[0]); f && f->is_planar) {
                mirror_plane_choice_ = "Face";
                mirror_plane_ref_ = selected_refs_[0];
            }
        }
#endif
    }
    btn_op_mirror_feat_->setProperty("accent", !mirror_body_mode_);
    btn_op_mirror_body_->setProperty("accent", mirror_body_mode_);
    btn_mir_mid_x_->setProperty("accent", mirror_plane_choice_ == "MidX");
    btn_mir_mid_y_->setProperty("accent", mirror_plane_choice_ == "MidY");
    btn_mir_mid_z_->setProperty("accent", mirror_plane_choice_ == "MidZ");
    btn_mir_yz_->setProperty("accent", mirror_plane_choice_ == "YZ");
    btn_mir_xz_->setProperty("accent", mirror_plane_choice_ == "XZ");
    btn_mir_xy_->setProperty("accent", mirror_plane_choice_ == "XY");
    btn_mir_pick_plane_->setText(mirror_plane_ref_.empty() ? "Pick Face / Plane" : "Face Picked");
    btn_mir_pick_plane_->setProperty("accent", !mirror_plane_ref_.empty());
    rebuild_target_feature_chips(mir_feats_box_, mir_feats_layout_, "btnMirFeat_");
    mirror_panel_->setVisible(true);
    update_feature_panel_ok_states();
    apply_theme();
    refresh_feature_panel_preview();
    update_hud_layout();
}

void StudioWindow::open_revolve_panel(std::uint32_t edit_fid) {
    cancel_op();
    close_popovers();
    close_feature_panels();
    panel_edit_fid_ = edit_fid;
    rev_cut_mode_ = false;
    rev_axis_choice_ = "Y";
    if (edit_fid != 0) {
        if (const auto* fn = session_.doc().find_feature(edit_fid)) {
            lbl_rev_title_->setText("Edit Revolve");
            rev_cut_mode_ = (fn->extrude_op == "Cut");
            rev_axis_choice_ = fn->revolve_axis.empty() ? "Y" : fn->revolve_axis;
            edit_rev_angle_->setText(QString::number(fn->revolve_angle_deg, 'g', 6));
        }
    } else {
        lbl_rev_title_->setText("Revolve");
        for (const auto& e : active_sketch_.entities) {
            if (e.construction && e.kind == "Line") { rev_axis_choice_ = "Line:" + std::to_string(e.id); break; }
        }
        edit_rev_angle_->setText("360");
    }
    btn_rev_boss_->setProperty("accent", !rev_cut_mode_);
    btn_rev_cut_->setProperty("accent", rev_cut_mode_);
    btn_rev_cut_->setEnabled(!session_.is_empty() || edit_fid != 0);
    btn_rev_axis_y_->setProperty("accent", rev_axis_choice_ == "Y");
    btn_rev_axis_x_->setProperty("accent", rev_axis_choice_ == "X");
    const bool rev_picked = (rev_axis_choice_.rfind("Line:", 0) == 0 ||
                             rev_axis_choice_.rfind("RectEdge:", 0) == 0 ||
                             rev_axis_choice_.rfind("SlotEdge:", 0) == 0);
    btn_rev_pick_line_->setText(rev_picked ? "Edge Picked" : "Sketch Line");
    btn_rev_pick_line_->setProperty("accent", rev_picked);
    revolve_panel_->setVisible(true);
    update_feature_panel_ok_states();
    apply_theme();
    update_hud_layout();
}

tcad::FeatureNode StudioWindow::build_active_panel_spec() const {
    tcad::FeatureNode fn;
    if (linear_pattern_panel_ && linear_pattern_panel_->isVisible()) {
        fn.type = tcad::FeatureType::LinearPattern;
        const auto cx = static_cast<std::uint32_t>(std::max(1.0, std::round(parse_number_expr(edit_pat_cx_->text()).value_or(2.0))));
        const auto cy = static_cast<std::uint32_t>(std::max(1.0, std::round(parse_number_expr(edit_pat_cy_->text()).value_or(1.0))));
        const double sx = parse_length_mm(edit_pat_sx_->text()).value_or(20.0);
        const double sy = parse_length_mm(edit_pat_sy_->text()).value_or(20.0);
        fn.name = "Linear Pattern " + std::to_string(cx) + "x" + std::to_string(cy);
        fn.pattern_target_ids = panel_target_fids_;
        fn.pattern_target_id = panel_target_fids_.empty() ? 0 : panel_target_fids_[0];
        fn.pattern_count = cx;
        fn.pattern_count_y = cy;
        fn.pattern_spacing_mm = sx;
        fn.pattern_spacing_y_mm = sy;
        fn.pattern_axis = pat_default_u_;
        fn.pattern_axis_y = pat_default_v_;
        fn.pattern_dir_ref = pat_dir1_ref_;
        fn.pattern_dir2_ref = pat_dir2_ref_;
        fn.pattern_flip_x = pat_flip_x_;
        fn.pattern_flip_y = pat_flip_y_;
    } else if (circular_pattern_panel_ && circular_pattern_panel_->isVisible()) {
        fn.type = tcad::FeatureType::CircularPattern;
        const auto cnt = static_cast<std::uint32_t>(std::max(1.0, std::round(parse_number_expr(edit_circ_count_->text()).value_or(6.0))));
        // S8: Do NOT silently clamp angle; preserve negative angles and 0 for explicit validation!
        const double ang = parse_number_expr(edit_circ_angle_->text()).value_or(360.0);
        fn.name = "Circular Pattern " + std::to_string(cnt) + "x";
        fn.pattern_target_ids = panel_target_fids_;
        fn.pattern_target_id = panel_target_fids_.empty() ? 0 : panel_target_fids_[0];
        fn.pattern_count = cnt;
        fn.revolve_angle_deg = ang;
        fn.pattern_axis_ref = circ_axis_ref_;
        fn.pattern_axis_flip = circ_flip_axis_;
        fn.pattern_axis = (circ_base_axis_ == "X") ? tcad::Vec3{1, 0, 0} : ((circ_base_axis_ == "Y") ? tcad::Vec3{0, 1, 0} : tcad::Vec3{0, 0, 1});
#ifdef TCAD_HAS_OCCT
        const auto& oc = session_.outcome();
        if (oc.has_shape) {
            fn.pattern_origin = {0.5 * (oc.bbox_min[0] + oc.bbox_max[0]),
                                 0.5 * (oc.bbox_min[1] + oc.bbox_max[1]),
                                 0.5 * (oc.bbox_min[2] + oc.bbox_max[2])};
        }
#endif
    } else if (mirror_panel_ && mirror_panel_->isVisible()) {
        fn.type = tcad::FeatureType::Mirror;
        fn.name = mirror_body_mode_ ? "Mirror Body" : "Mirror Feature";
        fn.mirror_body = mirror_body_mode_;
        fn.pattern_target_ids = panel_target_fids_;
        fn.pattern_target_id = panel_target_fids_.empty() ? 0 : panel_target_fids_[0];
        fn.mirror_plane_mode = mirror_plane_choice_;
        if (!mirror_plane_ref_.empty()) fn.target_refs = {mirror_plane_ref_};
    } else if (revolve_panel_ && revolve_panel_->isVisible()) {
        fn.type = tcad::FeatureType::SketchRevolve;
        fn.name = rev_cut_mode_ ? "Revolve Cut" : "Revolve";
        fn.extrude_op = rev_cut_mode_ ? "Cut" : "Boss";
        fn.revolve_axis = rev_axis_choice_;
        fn.revolve_angle_deg = parse_number_expr(edit_rev_angle_->text()).value_or(360.0);
        if (panel_edit_fid_ == 0) {
            fn.has_sketch = true;
            fn.sketch = active_sketch_;
        }
    }
    return fn;
}

void StudioWindow::refresh_feature_panel_preview() {
    viewport_->pattern_previews.clear();
#ifdef TCAD_HAS_OCCT
    if ((linear_pattern_panel_ && linear_pattern_panel_->isVisible()) ||
        (circular_pattern_panel_ && circular_pattern_panel_->isVisible()) ||
        (mirror_panel_ && mirror_panel_->isVisible())) {
        // S11 & S7: Light up selected target features and picked 3D reference in the viewport!
        viewport_->selected_pick_ids.clear();
        const auto& oc = session_.outcome();
        for (const auto& f : oc.faces) {
            const std::uint32_t ffid = session_.occt().feature_id_for_ref(f.ref_id);
            if (ffid != 0 && std::find(panel_target_fids_.begin(), panel_target_fids_.end(), ffid) != panel_target_fids_.end()) {
                if (viewport_->selected_pick_ids.size() < 28) viewport_->selected_pick_ids.push_back(f.pick_id);
            }
        }
        auto add_ref_hl = [&](const std::string& ref) {
            if (ref.empty()) return;
            const std::uint32_t pid = session_.occt().pick_id_for_ref(ref);
            if (pid != 0 && viewport_->selected_pick_ids.size() < 32) viewport_->selected_pick_ids.push_back(pid);
        };
        if (linear_pattern_panel_->isVisible()) { add_ref_hl(pat_dir1_ref_); add_ref_hl(pat_dir2_ref_); }
        else if (circular_pattern_panel_->isVisible()) add_ref_hl(circ_axis_ref_);
        else if (mirror_panel_->isVisible()) add_ref_hl(mirror_plane_ref_);
        viewport_->update();

        const tcad::FeatureNode spec = build_active_panel_spec();
        const bool over_limit = (spec.type == tcad::FeatureType::LinearPattern && (spec.pattern_count > 50 || spec.pattern_count_y > 50 || spec.pattern_count * spec.pattern_count_y > 100)) ||
                                (spec.type == tcad::FeatureType::CircularPattern && spec.pattern_count > 60);
        const bool bad_angle = (spec.type == tcad::FeatureType::CircularPattern && (std::fabs(spec.revolve_angle_deg) < 1e-6 || std::fabs(spec.revolve_angle_deg) > 360.0));
        if (over_limit) {
            const QString msg = (spec.type == tcad::FeatureType::LinearPattern)
                ? "Limit exceeded: max 50 per axis (100 copies total)"
                : "Limit exceeded: max 60 circular copies";
            if (linear_pattern_panel_->isVisible() && lbl_pat_preview_) { lbl_pat_preview_->setText(msg); lbl_pat_preview_->setStyleSheet("color: #dc2626; font-weight: 700;"); }
            if (circular_pattern_panel_->isVisible() && lbl_circ_preview_) { lbl_circ_preview_->setText(msg); lbl_circ_preview_->setStyleSheet("color: #dc2626; font-weight: 700;"); }
        } else if (bad_angle) {
            if (lbl_circ_preview_) { lbl_circ_preview_->setText("Angle must be -360..360 deg (not 0)"); lbl_circ_preview_->setStyleSheet("color: #dc2626; font-weight: 700;"); }
        } else {
            viewport_->pattern_previews = session_.occt().preview_pattern_or_mirror(spec);
            int hits = 0, misses = 0;
            for (const auto& c : viewport_->pattern_previews) {
                if (c.hits_part) ++hits; else ++misses;
            }
            const QString msg = (viewport_->pattern_previews.empty())
                ? "Preview: no copies"
                : ((misses == 0)
                    ? QString("Preview: %1 %2 part").arg(hits).arg(hits == 1 ? "copy hits" : "copies hit")
                    : QString("Preview: %1 hit, %2 miss (shown in red)").arg(hits).arg(misses));
            const QString style = (misses > 0) ? "color: #dc2626; font-weight: 700;" : "color: #0c7a6b; font-weight: 700;";
            if (linear_pattern_panel_->isVisible() && lbl_pat_preview_) { lbl_pat_preview_->setText(msg); lbl_pat_preview_->setStyleSheet(style); }
            if (circular_pattern_panel_->isVisible() && lbl_circ_preview_) { lbl_circ_preview_->setText(msg); lbl_circ_preview_->setStyleSheet(style); }
            if (mirror_panel_->isVisible() && lbl_mir_preview_) { lbl_mir_preview_->setText(msg); lbl_mir_preview_->setStyleSheet(style); }
        }
    }
#endif
    if (viewport_->overlay()) viewport_->overlay()->update();
}

void StudioWindow::apply_theme() {
    // 100% opaque panel & popover backgrounds so menus never bleed through Feature Tree (R8)
    const QString bg = dark_theme_ ? "#18212c" : "#ffffff";
    const QString fg = dark_theme_ ? "#eef4fa" : "#111c29";
    const QString bdr = dark_theme_ ? "#334457" : "#c7d3df";
    const QString soft = dark_theme_ ? "#243242" : "#edf2f7";
    setStyleSheet(QString(R"(
        QWidget { font-family: "Segoe UI"; font-size: 13px; color: %2; }
        #topBar, #utilBar, #contextBar, #sketchBar, #sketchParamBar, #statusPill,
        #opPanel, #numpadPanel, #measurePanel, #inspectorDrawer, #fileMenu,
        #examplesMenu, #studioMenu, #sketchMoreMenu, #emptyPartOverlay, #recoveryBanner,
        #constraintBar, #linearPatternPanel, #circularPatternPanel, #mirrorPanel, #revolvePanel, #progressFrame {
            background: %1; border: 1px solid %3; border-radius: 14px;
        }
        QScrollArea, QScrollArea > QWidget > QWidget { background: transparent; border: none; }
        QScrollBar:vertical {
            background: transparent; width: 6px; margin: 4px 1px 4px 1px; border: none;
        }
        QScrollBar::handle:vertical {
            background: %3; min-height: 28px; border-radius: 3px;
        }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical,
        QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical {
            background: transparent; height: 0px; border: none;
        }
        #errorFrame {
            background: #b91c1c; border: 1px solid #fecaca; border-radius: 14px;
        }
        #errorFrame QLabel { color: white; font-size: 13px; font-weight: 700; }
        #errorFrame QPushButton { background: #dc2626; color: white; border: 1px solid #fca5a5; }
        #lblToast {
            background: #111c29; color: white; border-radius: 14px;
            padding: 8px 16px; font-size: 13px; font-weight: 700;
        }
        #lblSketchGap { color: #dc2626; font-weight: 700; }
        QLabel { font-size: 13px; color: %2; background: transparent; }
        QLineEdit {
            background: %4; color: %2; border: 1px solid %3; border-radius: 8px;
            padding: 4px 6px; font-size: 13px; font-weight: 600;
        }
        QPushButton {
            background: %4; color: %2; border: 1px solid %3; border-radius: 10px;
            padding: 4px 8px; font-size: 13px; font-weight: 600;
        }
        QPushButton:hover { border-color: #0c7a6b; }
        #utilBar QPushButton, #sketchBar QPushButton, #contextBar QPushButton { padding: 4px 6px; }
        QPushButton:disabled { opacity: 0.45; color: #7a8b9d; }
        QPushButton[primary="true"] { background: #123a63; color: white; border: none; }
        QPushButton[accent="true"] { background: #0c7a6b; color: white; border: none; }
        QPushButton[danger="true"] { background: #dc2626; color: white; border: none; }
        QFrame[featCard="true"] {
            background: %4; border: 1px solid %3; border-radius: 10px;
        }
        QFrame[featFailed="true"] {
            background: #fee2e2; border: 1px solid #dc2626; border-radius: 10px;
        }
    )").arg(bg, fg, bdr, soft));
}

void StudioWindow::sync_viewport_from_session(bool fit_camera) {
    ViewportMesh vm;
#ifdef TCAD_HAS_OCCT
    const auto& oc = session_.outcome();
    vm.has_shape = oc.has_shape;
    vm.vertices = oc.vertices;
    vm.indices = oc.indices;
    vm.edge_segments.reserve(oc.edge_segments.size());
    for (const auto& s : oc.edge_segments) {
        RenderEdgeSeg rs;
        for (int k = 0; k < 3; ++k) { rs.p0[k] = s.p0[k]; rs.p1[k] = s.p1[k]; }
        rs.pick_id = s.pick_id;
        vm.edge_segments.push_back(rs);
    }
    vm.bbox_min = {oc.bbox_min[0], oc.bbox_min[1], oc.bbox_min[2]};
    vm.bbox_max = {oc.bbox_max[0], oc.bbox_max[1], oc.bbox_max[2]};
    vm.bbox_center = {0.5 * (oc.bbox_min[0] + oc.bbox_max[0]),
                      0.5 * (oc.bbox_min[1] + oc.bbox_max[1]),
                      0.5 * (oc.bbox_min[2] + oc.bbox_max[2])};
    vm.bbox_radius = std::max(15.0, 0.5 * std::sqrt(
        std::pow(oc.bbox_max[0] - oc.bbox_min[0], 2) +
        std::pow(oc.bbox_max[1] - oc.bbox_min[1], 2) +
        std::pow(oc.bbox_max[2] - oc.bbox_min[2], 2)));

    viewport_->datum_planes.clear();
    for (const auto& dp : oc.datum_planes) {
        RenderDatumPlane rdp;
        rdp.feature_id = dp.feature_id;
        rdp.origin = {dp.origin[0], dp.origin[1], dp.origin[2]};
        rdp.u = {dp.u_dir[0], dp.u_dir[1], dp.u_dir[2]};
        rdp.v = {dp.v_dir[0], dp.v_dir[1], dp.v_dir[2]};
        rdp.half_size = std::max(30.0, vm.bbox_radius * 0.9);
        rdp.name = QString::fromStdString(dp.name);
        viewport_->datum_planes.push_back(rdp);
    }

    if (oc.any_feature_failed && !oc.first_error.empty()) {
        show_error(QString::fromStdString(oc.first_error));
    } else if (!viewport_->sketch_mode) {
        clear_error();
    }
#endif
    viewport_->set_mesh(vm, fit_camera);
    remap_selection_after_rebuild();
    update_face_handle();
    rebuild_feature_tree();
    rebuild_context_bar(true);
    if (measure_mode_) refresh_measure_ui();
    update_window_title();
    update_hud_layout();
}

void StudioWindow::update_window_title() {
    const QString name = QString::fromStdString(session_.display_name());
    const QString star = session_.is_dirty() ? "*" : "";
    setWindowTitle(QString("TactileCAD Studio - %1%2").arg(name, star));
    set_label_accessible(lbl_doc_title_, "Document Title", name + star);
}

void StudioWindow::remap_selection_after_rebuild() {
    viewport_->selected_pick_ids.clear();
#ifdef TCAD_HAS_OCCT
    std::vector<std::string> surviving;
    for (const auto& r : selected_refs_) {
        const std::uint32_t pid = session_.occt().pick_id_for_ref(r);
        if (pid != 0) {
            surviving.push_back(r);
            viewport_->selected_pick_ids.push_back(pid);
        }
    }
    selected_refs_ = std::move(surviving);
#endif
    viewport_->update();
}

void StudioWindow::update_face_handle() {
    viewport_->handle.visible = false;
#ifdef TCAD_HAS_OCCT
    if (!viewport_->sketch_mode && !measure_mode_ && selected_refs_.size() == 1) {
        if (auto f = session_.occt().face_by_ref(selected_refs_[0])) {
            if (f->is_planar) {
                viewport_->handle.visible = true;
                viewport_->handle.base_world = {f->centroid[0], f->centroid[1], f->centroid[2]};
                viewport_->handle.normal_world = {f->normal[0], f->normal[1], f->normal[2]};
            }
        }
    }
#endif
    if (viewport_->overlay()) viewport_->overlay()->update();
}

void StudioWindow::clear_selection() {
    selected_refs_.clear();
    viewport_->selected_pick_ids.clear();
    viewport_->measure_overlay = {};
    update_face_handle();
    rebuild_context_bar(true);
    update_hud_layout();
    viewport_->update();
}

void StudioWindow::handle_viewport_pick(std::uint32_t pick_id, QPointF, bool shift_held) {
    file_menu_->setVisible(false);
    studio_menu_->setVisible(false);
    examples_menu_->setVisible(false);

#ifdef TCAD_HAS_OCCT
    if (pick_id == 0) {
        if (!multi_select_mode_ && !measure_mode_) clear_selection();
        return;
    }
    const std::string ref = session_.occt().ref_for_pick_id(pick_id);
    if (ref.empty()) return;

    // Part B touch reference picking for Linear Pattern, Circular Pattern, Mirror!
    if (pick_ref_mode_ == PickRefMode::LinearDir1 || pick_ref_mode_ == PickRefMode::LinearDir2) {
        auto edge = session_.occt().edge_by_ref(ref);
        if (!edge || !edge->is_linear) {
            show_error("Tap a straight edge for pattern direction");
            return;
        }
        if (pick_ref_mode_ == PickRefMode::LinearDir1) {
            pat_dir1_ref_ = ref;
            // Smart default orientation: point inward toward part center from the target feature, while Flip reverses anytime!
            pat_flip_x_ = false;
            const auto& oc = session_.outcome();
            tcad::Vec3 ed{edge->p1[0] - edge->p0[0], edge->p1[1] - edge->p0[1], edge->p1[2] - edge->p0[2]};
            if (ed.len() > 1e-6 && oc.has_shape) {
                ed = ed.norm();
                const auto pre0 = session_.occt().preview_pattern_or_mirror(build_active_panel_spec());
                int h0 = 0; for (const auto& c : pre0) if (c.hits_part) ++h0;
                pat_flip_x_ = true;
                const auto pre1 = session_.occt().preview_pattern_or_mirror(build_active_panel_spec());
                int h1 = 0; for (const auto& c : pre1) if (c.hits_part) ++h1;
                if (h0 >= h1) pat_flip_x_ = false;
            }
            btn_pat_pick_dir1_->setText("Edge Picked");
            btn_pat_pick_dir1_->setProperty("accent", false);
            btn_pat_flip_dir1_->setProperty("accent", pat_flip_x_);
        } else {
            pat_dir2_ref_ = ref;
        }
        pick_ref_mode_ = PickRefMode::None;
        toast_timer_.stop();
        if (lbl_toast_) lbl_toast_->setVisible(false);
        update_feature_panel_ok_states();
        apply_theme();
        refresh_feature_panel_preview();
        return;
    }
    if (pick_ref_mode_ == PickRefMode::CircularAxis) {
        auto f = session_.occt().face_by_ref(ref);
        auto e = session_.occt().edge_by_ref(ref);
        const bool ok_ax = (f && f->is_cylindrical) || (e && (e->is_circular || e->is_linear));
        if (!ok_ax) {
            show_error("Tap a cylindrical face, circular edge, or straight edge for the axis");
            return;
        }
        circ_axis_ref_ = ref;
        pick_ref_mode_ = PickRefMode::None;
        toast_timer_.stop();
        if (lbl_toast_) lbl_toast_->setVisible(false);
        btn_circ_pick_axis_->setText("Axis Picked");
        btn_circ_pick_axis_->setProperty("accent", true);
        btn_circ_axis_z_->setProperty("accent", false);
        btn_circ_axis_x_->setProperty("accent", false);
        btn_circ_axis_y_->setProperty("accent", false);
        update_feature_panel_ok_states();
        apply_theme();
        refresh_feature_panel_preview();
        return;
    }
    if (pick_ref_mode_ == PickRefMode::MirrorPlane) {
        auto f = session_.occt().face_by_ref(ref);
        if (!f || !f->is_planar) {
            show_error("Tap a planar face for the mirror plane");
            return;
        }
        mirror_plane_choice_ = "Face";
        mirror_plane_ref_ = ref;
        pick_ref_mode_ = PickRefMode::None;
        toast_timer_.stop();
        if (lbl_toast_) lbl_toast_->setVisible(false);
        btn_mir_pick_plane_->setText("Face Picked");
        btn_mir_mid_x_->setProperty("accent", false);
        btn_mir_mid_y_->setProperty("accent", false);
        btn_mir_mid_z_->setProperty("accent", false);
        btn_mir_yz_->setProperty("accent", false);
        btn_mir_xz_->setProperty("accent", false);
        btn_mir_xy_->setProperty("accent", false);
        btn_mir_pick_plane_->setProperty("accent", true);
        update_feature_panel_ok_states();
        apply_theme();
        refresh_feature_panel_preview();
        return;
    }
    // Tapping a face on the part while a Pattern/Mirror panel is open toggles its owning feature!
    if ((linear_pattern_panel_ && linear_pattern_panel_->isVisible()) ||
        (circular_pattern_panel_ && circular_pattern_panel_->isVisible()) ||
        (mirror_panel_ && mirror_panel_->isVisible() && !mirror_body_mode_)) {
        const std::uint32_t rfid = session_.occt().feature_id_for_ref(ref);
        if (rfid != 0 && rfid != panel_edit_fid_) {
            auto it = std::find(panel_target_fids_.begin(), panel_target_fids_.end(), rfid);
            if (it != panel_target_fids_.end()) {
                if (panel_target_fids_.size() > 1) panel_target_fids_.erase(it);
            } else {
                panel_target_fids_.push_back(rfid);
            }
            if (linear_pattern_panel_->isVisible()) rebuild_target_feature_chips(pat_feats_box_, pat_feats_layout_, "btnPatFeat_");
            else if (circular_pattern_panel_->isVisible()) rebuild_target_feature_chips(circ_feats_box_, circ_feats_layout_, "btnCircFeat_");
            else if (mirror_panel_->isVisible()) rebuild_target_feature_chips(mir_feats_box_, mir_feats_layout_, "btnMirFeat_");
            refresh_feature_panel_preview();
            return;
        }
    }

    if (measure_mode_) {
        if (selected_refs_.size() >= 2) selected_refs_.clear();
        if (std::find(selected_refs_.begin(), selected_refs_.end(), ref) == selected_refs_.end()) {
            selected_refs_.push_back(ref);
        }
        remap_selection_after_rebuild();
        refresh_measure_ui();
        update_hud_layout();
        return;
    }

    const bool add_mode = multi_select_mode_ || shift_held;
    if (add_mode) {
        auto it = std::find(selected_refs_.begin(), selected_refs_.end(), ref);
        if (it != selected_refs_.end()) selected_refs_.erase(it);
        else selected_refs_.push_back(ref);
    } else {
        selected_refs_.clear();
        selected_refs_.push_back(ref);
    }
    remap_selection_after_rebuild();
    update_face_handle();
    rebuild_context_bar(true);
    update_hud_layout();
#else
    (void)pick_id; (void)shift_held;
#endif
}

void StudioWindow::rebuild_context_bar(bool force) {
    int face_cnt = 0, planar_cnt = 0, edge_cnt = 0;
#ifdef TCAD_HAS_OCCT
    for (const auto& r : selected_refs_) {
        if (auto f = session_.occt().face_by_ref(r)) {
            ++face_cnt;
            if (f->is_planar) ++planar_cnt;
        } else if (session_.occt().edge_by_ref(r)) {
            ++edge_cnt;
        }
    }
#endif
    int sig = 0;
    if (session_.is_empty()) sig = -2;
    else if (edge_cnt >= 1 && face_cnt == 0) sig = 20 + (multi_select_mode_ ? 1 : 0);
    else if (face_cnt >= 2) sig = 30;
    else if (face_cnt == 1 && planar_cnt == 1) sig = 10 + (multi_select_mode_ ? 1 : 0);
    else if (face_cnt == 1) sig = 15 + (multi_select_mode_ ? 1 : 0);
    else sig = 0 + (multi_select_mode_ ? 1 : 0);

    if (!force && sig == last_ctx_sig_) return;
    last_ctx_sig_ = sig;

    // Immediately detach & hide old buttons before scheduling deletion (fixes E3 overlapping labels!)
    for (const auto& cb : ctx_buttons_) {
        ctx_layout_->removeWidget(cb.btn);
        cb.btn->hide();
        cb.btn->setParent(nullptr);
        cb.btn->deleteLater();
    }
    ctx_buttons_.clear();

    auto add_btn = [&](const QString& full_lbl, const QString& icon_name, const char* oname, const char* prop, bool enabled, const QString& tip, auto fn) {
        auto* b = make_btn(full_lbl, oname, full_lbl, context_bar_, icon_name);
        b->setEnabled(enabled);
        b->setToolTip(tip);
        if (prop) b->setProperty(prop, true);
        connect(b, &QPushButton::clicked, this, fn);
        ctx_layout_->addWidget(b);
        ctx_buttons_.push_back({b, full_lbl, icon_name});
        return b;
    };

    const QString multi_lbl = multi_select_mode_ ? "Multi: ON" : "Multi";
    const char* multi_prop = multi_select_mode_ ? "accent" : nullptr;

    if (session_.is_empty()) {
        add_btn("New Sketch", "icon_sketch_128.png", "btnCtxSketch", "accent", true, "Start a new sketch on XY plane", [this]() {
            enter_sketch_new("XY", "");
        });
    } else if (edge_cnt >= 1 && face_cnt == 0) {
        add_btn("Fillet", "icon_fillet_128.png", "btnCtxFillet", "accent", true, "Fillet selected edge(s)", [this]() {
            start_op(OpMode::Fillet, "Fillet Radius (mm)", 5.0);
        });
        add_btn("Chamfer", "icon_chamfer.svg", "btnCtxChamfer", "primary", true, "Chamfer selected edge(s)", [this]() {
            start_op(OpMode::Chamfer, "Chamfer Distance (mm)", 5.0);
        });
        add_btn(multi_lbl, "icon_multi.svg", "btnCtxMultiSelect", multi_prop, true, "Toggle touch multi-select", [this]() {
            multi_select_mode_ = !multi_select_mode_;
            rebuild_context_bar(true);
            update_hud_layout();
        });
        add_btn("Measure", "icon_measure.svg", "btnCtxMeasure", nullptr, true, "Measure selected edge", [this]() {
            toggle_measure_mode(true);
        });
        add_btn("Clear", "", "btnCtxClear", nullptr, true, "Clear selection", [this]() {
            multi_select_mode_ = false;
            clear_selection();
        });
    } else if (face_cnt >= 2) {
        add_btn("Measure", "icon_measure.svg", "btnCtxMeasure", "accent", true, "Measure selected faces", [this]() {
            toggle_measure_mode(true);
        });
        add_btn("Shell", "icon_shell_128.png", "btnCtxShell", "primary", true, "Shell opening selected faces", [this]() {
            start_op(OpMode::Shell, "Shell Wall Thickness (mm)", 2.5);
        });
        add_btn("Clear", "", "btnCtxClear", nullptr, true, "Clear selection", [this]() {
            multi_select_mode_ = false;
            clear_selection();
        });
    } else if (face_cnt == 1) {
        const bool is_planar = (planar_cnt == 1);
        add_btn("Push/Pull", "icon_pushpull.svg", "btnCtxPushPull", "accent", is_planar,
                is_planar ? "Move selected face along its normal" : "Select a planar face to push/pull", [this]() {
            start_op(OpMode::PushPull, "Push / Pull Offset (mm)", 2.0);
        });
        add_btn("Sketch", "icon_sketch_128.png", "btnCtxSketch", "primary", is_planar,
                is_planar ? "Sketch on selected planar face" : "Select a planar face to sketch on", [this]() {
            if (!selected_refs_.empty()) enter_sketch_new("Face", selected_refs_[0]);
        });
        add_btn("Shell", "icon_shell_128.png", "btnCtxShell", nullptr, true, "Shell part opening selected face", [this]() {
            start_op(OpMode::Shell, "Shell Wall Thickness (mm)", 2.5);
        });
#ifdef TCAD_HAS_OCCT
        if (!selected_refs_.empty() && session_.occt().feature_id_for_ref(selected_refs_[0]) > 0) {
            add_btn("Linear", "icon_pattern_linear.svg", "btnCtxLinear", nullptr, true, "Linear pattern selected feature", [this]() {
                open_linear_pattern_panel(0);
            });
            add_btn("Circular", "icon_pattern_circular.svg", "btnCtxCircular", nullptr, true, "Circular pattern selected feature", [this]() {
                open_circular_pattern_panel(0);
            });
            add_btn("Mirror", "icon_mirror.svg", "btnCtxMirror", nullptr, true, "Mirror selected feature", [this]() {
                open_mirror_panel(0);
            });
        }
#endif
        add_btn(multi_lbl, "icon_multi.svg", "btnCtxMultiSelect", multi_prop, true, "Toggle touch multi-select", [this]() {
            multi_select_mode_ = !multi_select_mode_;
            rebuild_context_bar(true);
            update_hud_layout();
        });
        add_btn("Clear", "", "btnCtxClear", nullptr, true, "Clear selection", [this]() {
            multi_select_mode_ = false;
            clear_selection();
        });
    } else {
        // 0 entities selected, solid exists
        add_btn("Sketch", "icon_sketch_128.png", "btnCtxSketch", "primary", true, "New sketch on XY plane", [this]() {
            enter_sketch_new("XY", "");
        });
        add_btn(multi_lbl, "icon_multi.svg", "btnCtxMultiSelect", multi_prop, true, "Toggle touch multi-select", [this]() {
            multi_select_mode_ = !multi_select_mode_;
            rebuild_context_bar(true);
            update_hud_layout();
        });
        add_btn("Measure", "icon_measure.svg", "btnCtxMeasure", nullptr, true, "Measure distances, diameters and angles", [this]() {
            toggle_measure_mode(true);
        });
        add_btn("Fit", "icon_fit_128.png", "btnCtxFit", nullptr, true, "Fit part in view", [this]() {
            snap_standard_view("ISO");
        });
    }
    apply_theme();
}

void StudioWindow::rebuild_feature_tree() {
    while (auto* item = feat_list_layout_->takeAt(0)) {
        if (auto* w = item->widget()) {
            w->hide();
            w->setParent(nullptr);
            w->deleteLater();
        }
        delete item;
    }

#ifdef TCAD_HAS_OCCT
    const auto& oc = session_.outcome();
    if (oc.has_shape) {
        const double vol = unit_inches_ ? (oc.volume_mm3 / 16387.064) : oc.volume_mm3;
        const double area = unit_inches_ ? (oc.area_mm2 / 645.16) : oc.area_mm2;
        const QString vu = unit_inches_ ? "in3" : "mm3";
        const QString au = unit_inches_ ? "in2" : "mm2";
        const int prec = unit_inches_ ? 3 : 2;
        lbl_part_metrics_->setText(QString("Volume: %1 %2  |  Area: %3 %4")
            .arg(vol, 0, 'f', prec).arg(vu).arg(area, 0, 'f', prec).arg(au));
        lbl_diagnostics_->setText(QString("OCCT Solid: %1 | Faces: %2 (Planar %3, Cyl %4) | Edges: %5 | Tris: %6")
            .arg(oc.valid ? "Valid" : "Invalid").arg(oc.face_count).arg(oc.planar_face_count)
            .arg(oc.cylindrical_face_count).arg(oc.edge_count).arg(oc.indices.size() / 3));
    } else {
        lbl_part_metrics_->setText("Empty part");
        lbl_diagnostics_->setText("No solid geometry");
    }
#else
    lbl_part_metrics_->setText("Built without OpenCASCADE (DCEL fallback mode)");
#endif

    const auto& feats = session_.doc().features;
    slider_rollback_->blockSignals(true);
    slider_rollback_->setRange(0, std::max(1, static_cast<int>(feats.size())));
    slider_rollback_->setValue(static_cast<int>(std::min(session_.doc().rollback_count, feats.size())));
    slider_rollback_->blockSignals(false);
    lbl_rollback_->setText(QString("History: %1 / %2")
        .arg(std::min(session_.doc().rollback_count, feats.size())).arg(feats.size()));

    for (std::size_t i = 0; i < feats.size(); ++i) {
        const auto& f = feats[i];
        bool feat_ok = true;
        QString feat_err;
        QString feat_warn;
#ifdef TCAD_HAS_OCCT
        for (const auto& st : session_.outcome().feature_statuses) {
            if (st.feature_id == f.id) {
                feat_ok = st.ok;
                feat_err = QString::fromStdString(st.message);
                feat_warn = QString::fromStdString(st.warning);
                break;
            }
        }
#endif
        auto* card = new QFrame(feat_list_container_);
        card->setProperty("featCard", true);
        if (!feat_ok) card->setProperty("featFailed", true);
        auto* cl = new QVBoxLayout(card);
        cl->setContentsMargins(8, 6, 8, 6);
        cl->setSpacing(4);

        const QString title_txt = QString("#%1 %2%3")
            .arg(f.id)
            .arg(QString::fromStdString(f.name))
            .arg(f.suppressed ? " (Hidden)" : (!feat_ok ? " (Failed)" : ""));
        auto* lbl_nm = make_lbl(title_txt, nullptr, card, true);
        lbl_nm->setWordWrap(true);
        cl->addWidget(lbl_nm);

        if (!feat_ok && !feat_err.isEmpty()) {
            auto* lbl_e = make_lbl(feat_err, nullptr, card);
            lbl_e->setWordWrap(true);
            lbl_e->setStyleSheet("color: #dc2626; font-weight: 600;");
            cl->addWidget(lbl_e);
        } else if (!feat_warn.isEmpty()) {
            auto* lbl_w = make_lbl(feat_warn, nullptr, card);
            lbl_w->setWordWrap(true);
            lbl_w->setStyleSheet("color: #b86e18; font-weight: 600;");
            cl->addWidget(lbl_w);
        }

        auto* row = new QHBoxLayout();
        row->setSpacing(4);

        const std::uint32_t fid = f.id;
        const bool has_num_param = (f.type == tcad::FeatureType::BaseExtrude ||
                                    f.type == tcad::FeatureType::SketchExtrude ||
                                    f.type == tcad::FeatureType::BaseRevolve ||
                                    f.type == tcad::FeatureType::SketchRevolve ||
                                    f.type == tcad::FeatureType::ThroughHole ||
                                    f.type == tcad::FeatureType::CornerFillet ||
                                    f.type == tcad::FeatureType::Shell ||
                                    f.type == tcad::FeatureType::FaceOffset ||
                                    f.type == tcad::FeatureType::FaceBoss ||
                                    f.type == tcad::FeatureType::FacePocket ||
                                    f.type == tcad::FeatureType::LinearPattern ||
                                    f.type == tcad::FeatureType::CircularPattern ||
                                    f.type == tcad::FeatureType::Mirror ||
                                    f.type == tcad::FeatureType::DatumPlane);
        if (has_num_param) {
            const std::string en = "btnFeatEdit_" + std::to_string(fid);
            auto* be = make_btn("Edit", en.c_str(), QString("Edit Feature %1").arg(fid), card);
            connect(be, &QPushButton::clicked, this, [this, fid]() {
                selected_tree_feature_id_ = fid;
                const auto* fn = session_.doc().find_feature(fid);
                if (!fn) return;
                if (fn->type == tcad::FeatureType::LinearPattern) { open_linear_pattern_panel(fid); return; }
                if (fn->type == tcad::FeatureType::CircularPattern) { open_circular_pattern_panel(fid); return; }
                if (fn->type == tcad::FeatureType::Mirror) { open_mirror_panel(fid); return; }
                if (fn->type == tcad::FeatureType::SketchRevolve) { open_revolve_panel(fid); return; }
                double cur = fn->height_or_depth;
                QString title = "Edit Depth (mm)";
                if (fn->type == tcad::FeatureType::CornerFillet) { cur = fn->radius; title = fn->as_chamfer ? "Edit Chamfer (mm)" : "Edit Fillet Radius (mm)"; }
                else if (fn->type == tcad::FeatureType::Shell) { cur = fn->wall_thickness; title = "Edit Wall Thickness (mm)"; }
                else if (fn->type == tcad::FeatureType::FaceOffset) { cur = fn->offset_mm; title = "Edit Push/Pull Offset (mm)"; }
                else if (fn->type == tcad::FeatureType::ThroughHole) { cur = fn->radius * 2.0; title = "Edit Hole Diameter (mm)"; }
                else if (fn->type == tcad::FeatureType::BaseRevolve) { cur = fn->revolve_angle_deg; title = "Edit Revolve Angle (deg)"; }
                else if (fn->type == tcad::FeatureType::DatumPlane) { cur = fn->offset_mm; title = "Edit Plane Offset (mm)"; }
                edit_feature_id_ = fid;
                op_flip_direction_ = fn->flip_direction;
                start_op(OpMode::EditFeatureValue, title, cur);
            });
            row->addWidget(be, 1);
        }

        if (f.type == tcad::FeatureType::DatumPlane) {
            const std::string pn = "btnFeatSketchPlane_" + std::to_string(fid);
            auto* bp = make_btn("Sketch", pn.c_str(), QString("Sketch on Plane %1").arg(fid), card);
            connect(bp, &QPushButton::clicked, this, [this, fid]() {
                selected_tree_feature_id_ = fid;
                enter_sketch_new("DatumPlane", "P:" + std::to_string(fid));
            });
            row->addWidget(bp, 1);
        }

        if (f.has_sketch) {
            const std::string sn = "btnFeatEditSketch_" + std::to_string(fid);
            auto* bs = make_btn("Sketch", sn.c_str(), QString("Edit Sketch %1").arg(fid), card);
            connect(bs, &QPushButton::clicked, this, [this, fid]() {
                selected_tree_feature_id_ = fid;
                enter_sketch_edit(fid);
            });
            row->addWidget(bs, 1);
        }

        const std::string supn = "btnFeatSuppress_" + std::to_string(fid);
        auto* bsup = make_btn(f.suppressed ? "Show" : "Hide", supn.c_str(),
                              QString("%1 Feature %2").arg(f.suppressed ? "Unsuppress" : "Suppress").arg(fid), card);
        connect(bsup, &QPushButton::clicked, this, [this, fid]() {
            selected_tree_feature_id_ = fid;
            session_.toggle_suppress(fid);
            sync_viewport_from_session(false);
            schedule_autosave();
        });
        row->addWidget(bsup, 1);

        const std::string deln = "btnFeatDelete_" + std::to_string(fid);
        auto* bdel = make_btn("Delete", deln.c_str(), QString("Delete Feature %1").arg(fid), card, "icon_delete.svg");
        bdel->setText(""); // clean icon-only delete button with whole-word accessibleName & tooltip (R9, prevents card crowding!)
        bdel->setMinimumSize(44, 44);
        bdel->setMaximumWidth(48);
        connect(bdel, &QPushButton::clicked, this, [this, fid]() {
            session_.delete_feature(fid);
            sync_viewport_from_session(false);
            schedule_autosave();
        });
        row->addWidget(bdel, 0);

        cl->addLayout(row);
        feat_list_layout_->addWidget(card);
    }
    feat_list_layout_->addStretch(1);
    apply_theme();
}

// ---------------------------------------------------------------------------
// 2D Sketch Mode
// ---------------------------------------------------------------------------
void StudioWindow::enter_sketch_new(const std::string& plane_mode, const std::string& host_face_ref) {
    cancel_op();
    toggle_measure_mode(false);
    file_menu_->setVisible(false);
    examples_menu_->setVisible(false);
    studio_menu_->setVisible(false);

    editing_existing_sketch_ = false;
    editing_sketch_feature_id_ = 0;
    active_sketch_ = tcad::SketchData{};
    sketch_undo_stack_.clear();
    sketch_redo_stack_.clear();
    sketch_live_drag_pushed_ = false;
    active_sketch_.plane_mode = plane_mode;
    active_sketch_.host_face_ref = host_face_ref;
    active_sketch_ent_id_ = 0;
    sketch_line_has_prev_ = false;
    sketch_circle_has_center_ = false;

    SketchPlaneBasis basis;
    if (plane_mode == "XZ") {
        basis = {{0,0,0}, {0,-1,0}, {1,0,0}, {0,0,1}, 80.0, 50.0};
    } else if (plane_mode == "YZ") {
        basis = {{0,0,0}, {1,0,0}, {0,1,0}, {0,0,1}, 80.0, 50.0};
    } else {
        basis = {{0,0,0}, {0,0,1}, {1,0,0}, {0,1,0}, 80.0, 50.0};
    }
#ifdef TCAD_HAS_OCCT
    if (plane_mode == "Face" && !host_face_ref.empty()) {
        if (auto f = session_.occt().face_by_ref(host_face_ref)) {
            if (f->is_planar) {
                basis.origin = {f->origin[0], f->origin[1], f->origin[2]};
                basis.normal = {f->normal[0], f->normal[1], f->normal[2]};
                basis.u = {f->u_dir[0], f->u_dir[1], f->u_dir[2]};
                basis.v = {f->v_dir[0], f->v_dir[1], f->v_dir[2]};
                basis.u_span = std::max(10.0, f->u_span);
                basis.v_span = std::max(10.0, f->v_span);
            }
        }
    } else if (plane_mode == "DatumPlane" && !host_face_ref.empty()) {
        if (auto dp = session_.occt().datum_plane_by_ref(host_face_ref)) {
            basis.origin = {dp->origin[0], dp->origin[1], dp->origin[2]};
            basis.normal = {dp->normal[0], dp->normal[1], dp->normal[2]};
            basis.u = {dp->u_dir[0], dp->u_dir[1], dp->u_dir[2]};
            basis.v = {dp->v_dir[0], dp->v_dir[1], dp->v_dir[2]};
            basis.u_span = 80.0;
            basis.v_span = 50.0;
        }
    }
#endif

    selected_sketch_ent_ids_.clear();
    selected_sketch_pt_id_ = 0;
    sketch_arc_stage_ = 0;
    viewport_->selected_sketch_ent_ids.clear();
    viewport_->selected_sketch_pt_id = 0;
    viewport_->sketch_has_mid_anchor = false;
    if (constraint_bar_) constraint_bar_->setVisible(false);
    if (btn_sketch_constraints_) btn_sketch_constraints_->setProperty("accent", false);

    viewport_->sketch_mode = true;
    viewport_->use_sketch_camera = true;
    viewport_->sketch_plane = basis;
    viewport_->sketch_data = &active_sketch_;
    viewport_->reset_sketch_interaction();
    viewport_->handle.visible = false;

    set_sketch_tool(SketchToolKind::Line);
    refresh_sketch_ui();
    update_hud_layout();
    // Center & fit the sketch plane / face inside the unobstructed free rect (R2 & R7)!
    viewport_->fit_sketch_to_free_rect();
    viewport_->update();
}

void StudioWindow::enter_sketch_edit(std::uint32_t feature_id) {
    const auto* fn = session_.doc().find_feature(feature_id);
    if (!fn || !fn->has_sketch) return;
    enter_sketch_new(fn->sketch.plane_mode, fn->sketch.host_face_ref);
    editing_existing_sketch_ = true;
    editing_sketch_feature_id_ = feature_id;
    active_sketch_ = fn->sketch;
    sketch_undo_stack_.clear();
    sketch_redo_stack_.clear();
    sketch_live_drag_pushed_ = false;
    viewport_->sketch_data = &active_sketch_;

    // Pre-select first entity into parameter bar so user can immediately edit e.g. width 60->70 (J4)
    if (!active_sketch_.entities.empty()) {
        const auto& e = active_sketch_.entities[0];
        active_sketch_ent_id_ = e.id;
        viewport_->selected_sketch_ent_id = e.id;
        if (e.kind == "Rect") {
            set_sketch_tool(SketchToolKind::Rect);
            edit_sketch_x_->setText(QString::number(to_display_len(e.dim_x), 'g', 6));
            edit_sketch_y_->setText(QString::number(to_display_len(e.dim_y), 'g', 6));
            edit_sketch_w_->setText(QString::number(to_display_len(e.dim_size), 'g', 6));
            edit_sketch_h_->setText(QString::number(to_display_len(e.dim_height), 'g', 6));
        } else if (e.kind == "Circle") {
            set_sketch_tool(SketchToolKind::Circle);
            edit_circle_dia_->setText(QString::number(to_display_len(e.radius * 2.0), 'g', 6));
            edit_circle_x_->setText(QString::number(to_display_len(e.dim_x), 'g', 6));
            edit_circle_y_->setText(QString::number(to_display_len(e.dim_y), 'g', 6));
        } else if (e.kind == "Slot") {
            set_sketch_tool(SketchToolKind::Slot);
            edit_slot_len_->setText(QString::number(to_display_len(e.dim_size > 0.0 ? e.dim_size : 40.0), 'g', 6));
            edit_slot_rad_->setText(QString::number(to_display_len(e.radius > 0.0 ? e.radius : 6.0), 'g', 6));
        }
    }
    refresh_sketch_ui();
    update_hud_layout();
}

void StudioWindow::exit_sketch_mode() {
    cancel_op();
    viewport_->sketch_mode = false;
    viewport_->use_sketch_camera = false;
    viewport_->sketch_data = nullptr;
    viewport_->selected_sketch_ent_id = 0;
    viewport_->selected_sketch_ent_ids.clear();
    viewport_->selected_sketch_pt_id = 0;
    viewport_->sketch_has_mid_anchor = false;
    viewport_->reset_sketch_interaction();
    editing_existing_sketch_ = false;
    editing_sketch_feature_id_ = 0;
    sketch_undo_stack_.clear();
    sketch_redo_stack_.clear();
    sketch_live_drag_pushed_ = false;
    viewport_->extrude_dir_preview.active = false;
    viewport_->highlighted_sketch_axis.active = false;
    selected_sketch_ent_ids_.clear();
    selected_sketch_pt_id_ = 0;
    sketch_arc_stage_ = 0;
    sketch_more_menu_->setVisible(false);
    if (constraint_bar_) constraint_bar_->setVisible(false);
    if (btn_sketch_constraints_) btn_sketch_constraints_->setProperty("accent", false);
    clear_error();

    // Restore nice isometric camera
    viewport_->yaw = 0.72;
    viewport_->pitch = 0.52;
    viewport_->roll = 0.0;
    update_face_handle();
    rebuild_context_bar(true);
    update_hud_layout();
    viewport_->fit_to_bounds();
}

void StudioWindow::set_sketch_tool(SketchToolKind tool) {
    viewport_->sketch_tool = tool;
    sketch_line_has_prev_ = false;
    sketch_circle_has_center_ = false;
    sketch_arc_stage_ = 0;
    viewport_->sketch_has_mid_anchor = false;
    viewport_->reset_sketch_interaction(); // No preview survives a tool change (R4)!
    if (tool != SketchToolKind::Select && constraint_bar_ && constraint_bar_->isVisible()) {
        constraint_bar_->setVisible(false);
        if (btn_sketch_constraints_) btn_sketch_constraints_->setProperty("accent", false);
    }
    if (!editing_existing_sketch_) {
        active_sketch_ent_id_ = 0;
        viewport_->selected_sketch_ent_id = 0;
    }

    btn_tool_line_->setProperty("accent", tool == SketchToolKind::Line);
    btn_tool_rect_->setProperty("accent", tool == SketchToolKind::Rect);
    btn_tool_circle_->setProperty("accent", tool == SketchToolKind::Circle);
    rect_param_group_->setVisible(tool == SketchToolKind::Rect);
    circle_param_group_->setVisible(tool == SketchToolKind::Circle);
    line_param_group_->setVisible(tool == SketchToolKind::Line);
    if (slot_param_group_) slot_param_group_->setVisible(tool == SketchToolKind::Slot);
    if (arc_param_group_) arc_param_group_->setVisible(tool == SketchToolKind::Arc);
    apply_theme();
    update_hud_layout();
}

void StudioWindow::handle_sketch_drag_commit(tcad::Vec2 a, tcad::Vec2 b) {
    sketch_line_has_prev_ = false;
    sketch_circle_has_center_ = false;
    if (viewport_->sketch_tool == SketchToolKind::Line) {
        if (std::hypot(b.x - a.x, b.y - a.y) > 1e-4) push_sketch_undo();
        const std::uint32_t lid = sketch_add_line(active_sketch_, a.x, a.y, b.x, b.y, 2.5);
        if (lid != 0) {
            active_sketch_ent_id_ = lid;
            viewport_->selected_sketch_ent_id = lid;
            edit_line_len_->setText(QString::number(to_display_len(std::hypot(b.x - a.x, b.y - a.y)), 'f', unit_inches_ ? 3 : 2));
            refresh_sketch_ui();
        }
    } else if (viewport_->sketch_tool == SketchToolKind::Rect) {
        const double x0 = std::min(a.x, b.x);
        const double y0 = std::min(a.y, b.y);
        const double rw = std::fabs(b.x - a.x);
        const double rh = std::fabs(b.y - a.y);
        if (rw >= 0.5 && rh >= 0.5) {
            push_sketch_undo();
            const std::uint32_t rid = sketch_add_rect(active_sketch_, x0, y0, rw, rh, false, false);
            active_sketch_ent_id_ = rid;
            viewport_->selected_sketch_ent_id = rid;
            const int dp = unit_inches_ ? 3 : 2;
            edit_sketch_x_->setText(QString::number(to_display_len(x0), 'f', dp));
            edit_sketch_y_->setText(QString::number(to_display_len(y0), 'f', dp));
            edit_sketch_w_->setText(QString::number(to_display_len(rw), 'f', dp));
            edit_sketch_h_->setText(QString::number(to_display_len(rh), 'f', dp));
            refresh_sketch_ui();
        }
    } else if (viewport_->sketch_tool == SketchToolKind::Circle) {
        const double r = std::hypot(b.x - a.x, b.y - a.y);
        if (r >= 0.5) {
            push_sketch_undo();
            const std::uint32_t cid = sketch_add_circle(active_sketch_, a.x, a.y, r, false, false);
            active_sketch_ent_id_ = cid;
            viewport_->selected_sketch_ent_id = cid;
            const int dp = unit_inches_ ? 3 : 2;
            edit_circle_dia_->setText(QString::number(to_display_len(2.0 * r), 'f', dp));
            edit_circle_x_->setText(QString::number(to_display_len(a.x), 'f', dp));
            edit_circle_y_->setText(QString::number(to_display_len(a.y), 'f', dp));
            refresh_sketch_ui();
        }
    } else if (viewport_->sketch_tool == SketchToolKind::Slot) {
        const double L = std::hypot(b.x - a.x, b.y - a.y);
        if (L >= 1.0) {
            push_sketch_undo();
            const double rad = parse_length_mm(edit_slot_rad_->text()).value_or(6.0);
            const std::uint32_t sid = sketch_add_slot(active_sketch_, a.x, a.y, b.x, b.y, std::max(0.5, rad), false, false);
            active_sketch_ent_id_ = sid;
            viewport_->selected_sketch_ent_id = sid;
            edit_slot_len_->setText(QString::number(to_display_len(L), 'f', unit_inches_ ? 3 : 2));
            refresh_sketch_ui();
        }
    }
    viewport_->update();
    if (viewport_->overlay()) viewport_->overlay()->update();
}

void StudioWindow::handle_sketch_canvas_click(tcad::Vec2 uv) {
    if (viewport_->sketch_tool == SketchToolKind::Line) {
        if (!sketch_line_has_prev_) {
            sketch_line_has_prev_ = true;
            sketch_line_prev_uv_ = uv;
            viewport_->sketch_drawing_anchor = true;
            viewport_->sketch_anchor_uv = uv;
        } else {
            push_sketch_undo();
            const std::uint32_t lid = sketch_add_line(active_sketch_, sketch_line_prev_uv_.x, sketch_line_prev_uv_.y, uv.x, uv.y, 1.5);
            if (lid != 0) {
                active_sketch_ent_id_ = lid;
                viewport_->selected_sketch_ent_id = lid;
                // Stop chaining automatically if we snapped closed onto a degree-2 vertex
                refresh_sketch_ui();
                if (!active_sketch_summary_.has_open_profile && active_sketch_summary_.closed_loop_count > 0) {
                    sketch_line_has_prev_ = false;
                    viewport_->sketch_drawing_anchor = false;
                } else {
                    sketch_line_prev_uv_ = uv;
                    viewport_->sketch_anchor_uv = uv;
                }
            }
        }
    } else if (viewport_->sketch_tool == SketchToolKind::Circle) {
        if (!sketch_circle_has_center_) {
            sketch_circle_has_center_ = true;
            sketch_circle_center_uv_ = uv;
            viewport_->sketch_drawing_anchor = true;
            viewport_->sketch_anchor_uv = uv;
        } else {
            push_sketch_undo();
            const double r = std::max(1.0, std::hypot(uv.x - sketch_circle_center_uv_.x, uv.y - sketch_circle_center_uv_.y));
            // Free undimensioned circle -> real solver computes 3 DOF (Decision 5)!
            const std::uint32_t cid = sketch_add_circle(active_sketch_, sketch_circle_center_uv_.x, sketch_circle_center_uv_.y, r, false, false);
            active_sketch_ent_id_ = cid;
            viewport_->selected_sketch_ent_id = cid;
            sketch_circle_has_center_ = false;
            viewport_->sketch_drawing_anchor = false;
            const int dp = unit_inches_ ? 3 : 2;
            edit_circle_dia_->setText(QString::number(to_display_len(2.0 * r), 'f', dp));
            edit_circle_x_->setText(QString::number(to_display_len(sketch_circle_center_uv_.x), 'f', dp));
            edit_circle_y_->setText(QString::number(to_display_len(sketch_circle_center_uv_.y), 'f', dp));
            refresh_sketch_ui();
        }
    } else if (viewport_->sketch_tool == SketchToolKind::Rect) {
        if (!sketch_line_has_prev_) {
            sketch_line_has_prev_ = true;
            sketch_line_prev_uv_ = uv;
            viewport_->sketch_drawing_anchor = true;
            viewport_->sketch_anchor_uv = uv;
        } else {
            push_sketch_undo();
            const double x0 = std::min(sketch_line_prev_uv_.x, uv.x);
            const double y0 = std::min(sketch_line_prev_uv_.y, uv.y);
            const double rw = std::max(1.0, std::fabs(uv.x - sketch_line_prev_uv_.x));
            const double rh = std::max(1.0, std::fabs(uv.y - sketch_line_prev_uv_.y));
            const std::uint32_t rid = sketch_add_rect(active_sketch_, x0, y0, rw, rh, false, false);
            active_sketch_ent_id_ = rid;
            viewport_->selected_sketch_ent_id = rid;
            sketch_line_has_prev_ = false;
            viewport_->sketch_drawing_anchor = false;
            const int dp = unit_inches_ ? 3 : 2;
            edit_sketch_x_->setText(QString::number(to_display_len(x0), 'f', dp));
            edit_sketch_y_->setText(QString::number(to_display_len(y0), 'f', dp));
            edit_sketch_w_->setText(QString::number(to_display_len(rw), 'f', dp));
            edit_sketch_h_->setText(QString::number(to_display_len(rh), 'f', dp));
            refresh_sketch_ui();
        }
    } else if (viewport_->sketch_tool == SketchToolKind::Arc) {
        if (sketch_arc_stage_ == 0) {
            sketch_arc_p0_ = uv;
            sketch_arc_stage_ = 1;
            viewport_->sketch_drawing_anchor = true;
            viewport_->sketch_anchor_uv = uv;
            viewport_->sketch_has_mid_anchor = false;
        } else if (sketch_arc_stage_ == 1) {
            sketch_arc_p1_ = uv;
            sketch_arc_stage_ = 2;
            viewport_->sketch_mid_uv = uv;
            viewport_->sketch_has_mid_anchor = true;
        } else {
            push_sketch_undo();
            const std::uint32_t aid = sketch_add_arc(active_sketch_,
                sketch_arc_p0_.x, sketch_arc_p0_.y,
                sketch_arc_p1_.x, sketch_arc_p1_.y,
                uv.x, uv.y, 2.5);
            sketch_arc_stage_ = 0;
            viewport_->sketch_drawing_anchor = false;
            viewport_->sketch_has_mid_anchor = false;
            if (aid != 0) {
                active_sketch_ent_id_ = aid;
                viewport_->selected_sketch_ent_id = aid;
                refresh_sketch_ui();
            }
        }
    } else if (viewport_->sketch_tool == SketchToolKind::Slot) {
        if (!sketch_line_has_prev_) {
            sketch_line_has_prev_ = true;
            sketch_line_prev_uv_ = uv;
            viewport_->sketch_drawing_anchor = true;
            viewport_->sketch_anchor_uv = uv;
        } else {
            push_sketch_undo();
            const double rad = parse_length_mm(edit_slot_rad_->text()).value_or(6.0);
            const std::uint32_t sid = sketch_add_slot(active_sketch_,
                sketch_line_prev_uv_.x, sketch_line_prev_uv_.y, uv.x, uv.y, std::max(0.5, rad), false, false);
            active_sketch_ent_id_ = sid;
            viewport_->selected_sketch_ent_id = sid;
            sketch_line_has_prev_ = false;
            viewport_->sketch_drawing_anchor = false;
            edit_slot_len_->setText(QString::number(to_display_len(std::hypot(uv.x - sketch_line_prev_uv_.x, uv.y - sketch_line_prev_uv_.y)), 'f', unit_inches_ ? 3 : 2));
            refresh_sketch_ui();
        }
    } else if (viewport_->sketch_tool == SketchToolKind::Trim) {
        const auto snapshot = active_sketch_;
        if (sketch_trim_at(active_sketch_, uv)) {
            sketch_undo_stack_.push_back(snapshot);
            sketch_redo_stack_.clear();
            refresh_sketch_ui();
        }
    } else if (viewport_->sketch_tool == SketchToolKind::Select) {
        std::unordered_map<std::uint32_t, tcad::Vec2> pmap;
        for (const auto& pt : active_sketch_.points) pmap[pt.id] = {pt.x, pt.y};

        // 1. Find nearest sketch vertex
        std::uint32_t best_pt = 0;
        double best_pt_d = 4.5;
        for (const auto& pt : active_sketch_.points) {
            const double d = std::hypot(pt.x - uv.x, pt.y - uv.y);
            if (d < best_pt_d) { best_pt_d = d; best_pt = pt.id; }
        }

        // 2. Find nearest sketch entity (Line, Arc, Circle, Rect, Slot)
        auto dist_pt_seg = [](const tcad::Vec2& p, const tcad::Vec2& a, const tcad::Vec2& b) {
            const double dx = b.x - a.x, dy = b.y - a.y;
            const double l2 = dx * dx + dy * dy;
            double t = (l2 > 1e-12) ? ((p.x - a.x) * dx + (p.y - a.y) * dy) / l2 : 0.0;
            t = std::clamp(t, 0.0, 1.0);
            return std::hypot(p.x - (a.x + t * dx), p.y - (a.y + t * dy));
        };
        std::uint32_t best_ent = 0;
        double best_ent_d = 6.5;
        for (const auto& e : active_sketch_.entities) {
            double d = 1e9;
            if ((e.kind == "Line" || e.kind == "Slot") && pmap.count(e.p0) && pmap.count(e.p1)) {
                d = dist_pt_seg(uv, pmap[e.p0], pmap[e.p1]);
                if (e.kind == "Slot") d = std::max(0.0, d - e.radius);
            } else if (e.kind == "Circle" && pmap.count(e.p0)) {
                d = std::fabs(std::hypot(uv.x - pmap[e.p0].x, uv.y - pmap[e.p0].y) - e.radius);
            } else if (e.kind == "Arc" && pmap.count(e.p0) && pmap.count(e.p1) && pmap.count(e.p3)) {
                d = std::min(dist_pt_seg(uv, pmap[e.p0], pmap[e.p3]), dist_pt_seg(uv, pmap[e.p3], pmap[e.p1]));
            } else if (e.kind == "Rect" && pmap.count(e.p0) && pmap.count(e.p1) && pmap.count(e.p2) && pmap.count(e.p3)) {
                d = std::min({dist_pt_seg(uv, pmap[e.p0], pmap[e.p1]), dist_pt_seg(uv, pmap[e.p1], pmap[e.p2]),
                              dist_pt_seg(uv, pmap[e.p2], pmap[e.p3]), dist_pt_seg(uv, pmap[e.p3], pmap[e.p0])});
            }
            if (d < best_ent_d) { best_ent_d = d; best_ent = e.id; }
        }

        selected_sketch_pt_id_ = best_pt;
        // S7: Revolve axis pick supports ANY straight sketch edge (Line, Rect edge 0..3, Slot straight side 0..1)!
        if (pick_ref_mode_ == PickRefMode::RevolveSketchLine) {
            std::string best_ax_ref;
            tcad::Vec2 best_ax_a{0, 0}, best_ax_b{0, 0};
            double best_ax_d = 8.0;
            auto consider_seg = [&](const tcad::Vec2& sa, const tcad::Vec2& sb, const std::string& rstr) {
                const double d = dist_pt_seg(uv, sa, sb);
                if (d < best_ax_d) {
                    best_ax_d = d;
                    best_ax_ref = rstr;
                    best_ax_a = sa;
                    best_ax_b = sb;
                }
            };
            for (const auto& en : active_sketch_.entities) {
                if (en.kind == "Line" && pmap.count(en.p0) && pmap.count(en.p1)) {
                    consider_seg(pmap[en.p0], pmap[en.p1], "Line:" + std::to_string(en.id));
                } else if (en.kind == "Rect" && pmap.count(en.p0) && pmap.count(en.p1) && pmap.count(en.p2) && pmap.count(en.p3)) {
                    const tcad::Vec2 pts[4] = {pmap[en.p0], pmap[en.p1], pmap[en.p2], pmap[en.p3]};
                    for (int k = 0; k < 4; ++k) {
                        consider_seg(pts[k], pts[(k + 1) % 4], "RectEdge:" + std::to_string(en.id) + ":" + std::to_string(k));
                    }
                } else if (en.kind == "Slot" && pmap.count(en.p0) && pmap.count(en.p1)) {
                    const tcad::Vec2 c0 = pmap[en.p0], c1 = pmap[en.p1];
                    const double dx = c1.x - c0.x, dy = c1.y - c0.y;
                    const double L = std::hypot(dx, dy);
                    if (L > 1e-6) {
                        const double nx = -dy / L * en.radius, ny = dx / L * en.radius;
                        consider_seg({c0.x + nx, c0.y + ny}, {c1.x + nx, c1.y + ny}, "SlotEdge:" + std::to_string(en.id) + ":0");
                        consider_seg({c0.x - nx, c0.y - ny}, {c1.x - nx, c1.y - ny}, "SlotEdge:" + std::to_string(en.id) + ":1");
                    }
                }
            }
            if (!best_ax_ref.empty()) {
                rev_axis_choice_ = best_ax_ref;
                pick_ref_mode_ = PickRefMode::None;
                viewport_->highlighted_sketch_axis = {true, best_ax_a, best_ax_b};
                if (btn_rev_axis_y_) btn_rev_axis_y_->setProperty("accent", false);
                if (btn_rev_axis_x_) btn_rev_axis_x_->setProperty("accent", false);
                if (btn_rev_pick_line_) { btn_rev_pick_line_->setText("Edge Picked"); btn_rev_pick_line_->setProperty("accent", true); }
                update_feature_panel_ok_states();
                apply_theme();
                show_toast("Revolve axis set to selected sketch edge");
                if (viewport_->overlay()) viewport_->overlay()->update();
                return;
            } else {
                show_error("Tap a straight sketch line or rectangle/slot edge for the revolve axis");
                return;
            }
        }
        if (best_ent != 0) {
            active_sketch_ent_id_ = best_ent;
            if (std::find(selected_sketch_ent_ids_.begin(), selected_sketch_ent_ids_.end(), best_ent) == selected_sketch_ent_ids_.end()) {
                selected_sketch_ent_ids_.push_back(best_ent);
                if (selected_sketch_ent_ids_.size() > 2) selected_sketch_ent_ids_.erase(selected_sketch_ent_ids_.begin());
            }
        } else if (best_pt == 0) {
            selected_sketch_ent_ids_.clear();
            active_sketch_ent_id_ = 0;
        }
        viewport_->selected_sketch_pt_id = selected_sketch_pt_id_;
        viewport_->selected_sketch_ent_ids = selected_sketch_ent_ids_;
        viewport_->selected_sketch_ent_id = active_sketch_ent_id_;
    }
    viewport_->update();
    if (viewport_->overlay()) viewport_->overlay()->update();
}

void StudioWindow::handle_sketch_live_drag(tcad::Vec2 uv, bool finished) {
    if (selected_sketch_pt_id_ == 0) {
        if (finished) sketch_live_drag_pushed_ = false;
        return;
    }
    if (!sketch_live_drag_pushed_) {
        push_sketch_undo();
        sketch_live_drag_pushed_ = true;
    }
    if (sketch_drag_point_solved(active_sketch_, selected_sketch_pt_id_, uv)) {
        refresh_sketch_ui();
    }
    if (finished) sketch_live_drag_pushed_ = false;
}

void StudioWindow::handle_sketch_dim_tap(std::uint32_t con_id) {
    for (const auto& cn : active_sketch_.constraints) {
        if (cn.id == con_id) {
            editing_con_id_ = con_id;
            QString title = "Edit Dimension (mm)";
            if (cn.kind == "Radius") title = "Edit Radius (mm)";
            else if (cn.kind == "Diameter") title = "Edit Diameter (mm)";
            else if (cn.kind == "Angle") title = "Edit Angle (deg)";
            start_op(OpMode::EditConstraintDim, title, cn.value);
            return;
        }
    }
}

void StudioWindow::handle_sketch_con_mark_tap(const SketchConstraintMark& mk) {
    clear_error();
    inspected_con_mark_ = mk;
    inspecting_con_mark_ = true;
    if (btn_delete_constraint_) btn_delete_constraint_->setVisible(true);
    show_error(mk.description + " - tap Delete to remove");
}

void StudioWindow::apply_sketch_constraint(const std::string& kind) {
    clear_error();
    auto find_ent = [&](std::uint32_t id) -> const tcad::SketchEntityData* {
        for (const auto& e : active_sketch_.entities) if (e.id == id) return &e;
        return nullptr;
    };
    auto find_pt = [&](std::uint32_t id) -> const tcad::SketchPointData* {
        for (const auto& p : active_sketch_.points) if (p.id == id) return &p;
        return nullptr;
    };

    const tcad::SketchEntityData* e0 = !selected_sketch_ent_ids_.empty() ? find_ent(selected_sketch_ent_ids_.back()) : find_ent(active_sketch_ent_id_);
    const tcad::SketchEntityData* e1 = (selected_sketch_ent_ids_.size() >= 2) ? find_ent(selected_sketch_ent_ids_[0]) : nullptr;

    tcad::SketchConstraintData cn;
    cn.kind = kind;

    if (kind == "Fixed") {
        std::uint32_t pid = selected_sketch_pt_id_;
        if (pid == 0 && e0) pid = e0->p0;
        const auto* pt = find_pt(pid);
        if (!pt) { show_error("Select a vertex or shape to fix"); return; }
        cn.a = pt->id;
        cn.value = pt->x;
    } else if (kind == "Horizontal" || kind == "Vertical") {
        if (!e0 || e0->kind != "Line") { show_error("Select a line for " + QString::fromStdString(kind)); return; }
        cn.a = e0->p0; cn.b = e0->p1; cn.ent0 = e0->id;
    } else if (kind == "Parallel" || kind == "Perpendicular") {
        if (!e0 || !e1 || e0->kind != "Line" || e1->kind != "Line") {
            show_error("Select two lines for " + QString::fromStdString(kind));
            return;
        }
        cn.a = e1->p0; cn.b = e1->p1; cn.c = e0->p0; cn.d = e0->p1;
        cn.ent0 = e1->id; cn.ent1 = e0->id;
    } else if (kind == "Equal") {
        if (!e0 || !e1) { show_error("Select two lines, two circles/arcs, or two slots for Equal"); return; }
        const bool both_lines = (e0->kind == "Line" && e1->kind == "Line");
        const bool both_round = ((e0->kind == "Circle" || e0->kind == "Arc") && (e1->kind == "Circle" || e1->kind == "Arc"));
        const bool both_slots = (e0->kind == "Slot" && e1->kind == "Slot");
        if (both_lines) {
            cn.a = e1->p0; cn.b = e1->p1; cn.c = e0->p0; cn.d = e0->p1;
            cn.ent0 = e1->id; cn.ent1 = e0->id;
        } else if (both_round || both_slots) {
            cn.a = e1->p0; cn.b = e0->p0; cn.ent0 = e1->id; cn.ent1 = e0->id;
        } else {
            show_error("Equal requires two lines, two circles/arcs, or two slots");
            return;
        }
    } else if (kind == "Concentric") {
        if (!e0 || !e1 || (e0->kind != "Circle" && e0->kind != "Arc") || (e1->kind != "Circle" && e1->kind != "Arc")) {
            show_error("Select two circles or arcs for Concentric");
            return;
        }
        cn.a = e1->p0; cn.b = e0->p0; cn.ent0 = e1->id; cn.ent1 = e0->id;
    } else if (kind == "Tangent") {
        if (!e0 || !e1) { show_error("Select a line and a circle/arc, or two circles/arcs, for Tangent"); return; }
        const bool e0_round = (e0->kind == "Circle" || e0->kind == "Arc");
        const bool e1_round = (e1->kind == "Circle" || e1->kind == "Arc");
        cn.ent0 = e1->id; cn.ent1 = e0->id;
        if (e1->kind == "Line" && e0_round) {
            cn.a = e1->p0; cn.b = e1->p1; cn.c = e0->p0; cn.value = e0->radius;
        } else if (e0->kind == "Line" && e1_round) {
            cn.a = e0->p0; cn.b = e0->p1; cn.c = e1->p0; cn.value = e1->radius;
            std::swap(cn.ent0, cn.ent1);
        } else if (e0_round && e1_round) {
            cn.a = e1->p0; cn.b = e0->p0; cn.value = e1->radius + e0->radius;
        } else {
            show_error("Tangent requires a line and a circle/arc, or two circles/arcs");
            return;
        }
    } else if (kind == "Midpoint") {
        if (selected_sketch_pt_id_ == 0 || !e0 || e0->kind != "Line") {
            show_error("Select a point and a line for Midpoint");
            return;
        }
        cn.a = selected_sketch_pt_id_; cn.b = e0->p0; cn.c = e0->p1; cn.ent0 = e0->id;
    } else if (kind == "Symmetric") {
        if (!e0 || !e1 || e0->kind != "Line" || e1->kind != "Line") {
            show_error("Select two lines for Symmetric");
            return;
        }
        cn.a = e1->p0; cn.b = e0->p0; cn.c = e1->p1; cn.d = e0->p1;
        cn.ent0 = e1->id; cn.ent1 = e0->id;
    } else if (kind == "Distance") {
        if (!e0 || e0->kind != "Line") { show_error("Select a line for Distance dimension"); return; }
        const auto* pa = find_pt(e0->p0);
        const auto* pb = find_pt(e0->p1);
        if (!pa || !pb) return;
        pending_con_kind_ = "Distance";
        start_op(OpMode::AddConstraintDim, "Distance (mm)", std::hypot(pb->x - pa->x, pb->y - pa->y));
        return;
    } else if (kind == "Radius") {
        if (!e0 || (e0->kind != "Circle" && e0->kind != "Arc" && e0->kind != "Slot")) {
            show_error("Select a circle, arc, or slot for Radius dimension");
            return;
        }
        pending_con_kind_ = "Radius";
        start_op(OpMode::AddConstraintDim, "Radius (mm)", e0->radius > 0.0 ? e0->radius : 10.0);
        return;
    } else if (kind == "Angle") {
        if (!e0 || !e1 || e0->kind != "Line" || e1->kind != "Line") {
            show_error("Select two lines for Angle dimension");
            return;
        }
        pending_con_kind_ = "Angle";
        start_op(OpMode::AddConstraintDim, "Angle (deg)", 90.0);
        return;
    } else {
        return;
    }

    const auto snapshot = active_sketch_;
    std::string err;
    ConstraintConflictInfo conflict;
    if (!sketch_try_add_constraint(active_sketch_, cn, err, &conflict)) {
        if (conflict.has_conflict) {
            pending_conflict_ = conflict;
            pending_conflict_cn_ = cn;
            pending_conflict_from_op_ = false;
            if (btn_replace_constraint_) btn_replace_constraint_->setVisible(true);
        }
        show_error(QString::fromStdString(err));
        return;
    }
    sketch_undo_stack_.push_back(snapshot);
    sketch_redo_stack_.clear();
    selected_sketch_ent_ids_.clear();
    selected_sketch_pt_id_ = 0;
    viewport_->selected_sketch_ent_ids.clear();
    viewport_->selected_sketch_pt_id = 0;
    refresh_sketch_ui();
}

std::uint32_t StudioWindow::default_pattern_target_id() const {
    if (selected_tree_feature_id_ != 0) {
        if (const auto* f = session_.doc().find_feature(selected_tree_feature_id_)) {
            if (!f->suppressed && f->type != tcad::FeatureType::DatumPlane &&
                f->type != tcad::FeatureType::CornerFillet &&
                f->type != tcad::FeatureType::Shell &&
                f->type != tcad::FeatureType::FaceOffset) {
                return f->id;
            }
        }
    }
    const auto& feats = session_.doc().features;
    for (auto it = feats.rbegin(); it != feats.rend(); ++it) {
        if (it->suppressed) continue;
        if (it->type == tcad::FeatureType::SketchExtrude ||
            it->type == tcad::FeatureType::BaseExtrude ||
            it->type == tcad::FeatureType::ThroughHole ||
            it->type == tcad::FeatureType::FaceBoss ||
            it->type == tcad::FeatureType::FacePocket ||
            it->type == tcad::FeatureType::SketchRevolve ||
            it->type == tcad::FeatureType::BaseRevolve ||
            it->type == tcad::FeatureType::LinearPattern ||
            it->type == tcad::FeatureType::CircularPattern ||
            it->type == tcad::FeatureType::Mirror) {
            return it->id;
        }
    }
    return 0;
}

QString StudioWindow::unit_tag() const {
    return unit_inches_ ? "in" : "mm";
}

double StudioWindow::to_display_len(double mm) const {
    return unit_inches_ ? (mm / 25.4) : mm;
}

std::optional<double> StudioWindow::parse_length_mm(const QString& raw) const {
    QString s = raw.trimmed();
    if (s.isEmpty()) return std::nullopt;
    double scale = unit_inches_ ? 25.4 : 1.0;
    const QString low = s.toLower();
    if (low.endsWith("inches")) { s = s.left(s.size() - 6).trimmed(); scale = 25.4; }
    else if (low.endsWith("inch")) { s = s.left(s.size() - 4).trimmed(); scale = 25.4; }
    else if (low.endsWith("in")) { s = s.left(s.size() - 2).trimmed(); scale = 25.4; }
    else if (low.endsWith("\"")) { s = s.left(s.size() - 1).trimmed(); scale = 25.4; }
    else if (low.endsWith("mm")) { s = s.left(s.size() - 2).trimmed(); scale = 1.0; }
    else if (low.endsWith("cm")) { s = s.left(s.size() - 2).trimmed(); scale = 10.0; }
    else if (low.endsWith("m") && !low.endsWith("mm") && !low.endsWith("cm")) { s = s.left(s.size() - 1).trimmed(); scale = 1000.0; }
    const auto v = parse_number_expr(s);
    if (!v) return std::nullopt;
    return (*v) * scale;
}

void StudioWindow::refresh_unit_labels() {
    const QString u = unit_tag();
    if (lbl_rect_w_) lbl_rect_w_->setText(QString("W (%1)").arg(u));
    if (lbl_circle_dia_) lbl_circle_dia_->setText(QString("Dia (%1)").arg(u));
    if (lbl_line_len_) lbl_line_len_->setText(QString("Length (%1)").arg(u));
    if (lbl_slot_len_) lbl_slot_len_->setText(QString("Center Dist (%1)").arg(u));
    if (lbl_arc_rad_) lbl_arc_rad_->setText(QString("Arc Radius (%1)").arg(u));
    if (lbl_pat_sx_) lbl_pat_sx_->setText(QString("Spacing 1 (%1)").arg(u));
    if (lbl_pat_sy_) lbl_pat_sy_->setText(QString("Spacing 2 (%1)").arg(u));
    if (!viewport_->sketch_mode) {
        if (edit_sketch_w_) edit_sketch_w_->setText(unit_inches_ ? "2" : "60");
        if (edit_sketch_h_) edit_sketch_h_->setText(unit_inches_ ? "1.5" : "40");
        if (edit_circle_dia_) edit_circle_dia_->setText(unit_inches_ ? "0.5" : "10");
        if (edit_circle_x_) edit_circle_x_->setText(unit_inches_ ? "1" : "20");
        if (edit_circle_y_) edit_circle_y_->setText(unit_inches_ ? "1" : "20");
        if (edit_line_len_) edit_line_len_->setText(unit_inches_ ? "1" : "30");
        if (edit_slot_len_) edit_slot_len_->setText(unit_inches_ ? "1.5" : "40");
        if (edit_slot_rad_) edit_slot_rad_->setText(unit_inches_ ? "0.25" : "6");
        if (edit_arc_rad_) edit_arc_rad_->setText(unit_inches_ ? "1" : "20");
    }
    if (op_panel_ && op_panel_->isVisible() && lbl_op_title_) {
        QString t = lbl_op_title_->text();
        if (unit_inches_) t.replace("(mm)", "(in)");
        else t.replace("(in)", "(mm)");
        lbl_op_title_->setText(t);
    }
}

void StudioWindow::push_sketch_undo() {
    sketch_undo_stack_.push_back(active_sketch_);
    if (sketch_undo_stack_.size() > 100) sketch_undo_stack_.erase(sketch_undo_stack_.begin());
    sketch_redo_stack_.clear();
}

void StudioWindow::sketch_undo() {
    viewport_->reset_sketch_interaction();
    if (sketch_undo_stack_.empty()) {
        show_toast("Nothing to undo in sketch");
        return;
    }
    sketch_redo_stack_.push_back(active_sketch_);
    active_sketch_ = std::move(sketch_undo_stack_.back());
    sketch_undo_stack_.pop_back();
    active_sketch_ent_id_ = active_sketch_.entities.empty() ? 0 : active_sketch_.entities.back().id;
    selected_sketch_ent_ids_.clear();
    selected_sketch_pt_id_ = 0;
    viewport_->selected_sketch_ent_id = active_sketch_ent_id_;
    viewport_->selected_sketch_ent_ids.clear();
    viewport_->selected_sketch_pt_id = 0;
    refresh_sketch_ui();
    show_toast("Sketch Undo");
}

void StudioWindow::sketch_redo() {
    viewport_->reset_sketch_interaction();
    if (sketch_redo_stack_.empty()) {
        show_toast("Nothing to redo in sketch");
        return;
    }
    sketch_undo_stack_.push_back(active_sketch_);
    active_sketch_ = std::move(sketch_redo_stack_.back());
    sketch_redo_stack_.pop_back();
    active_sketch_ent_id_ = active_sketch_.entities.empty() ? 0 : active_sketch_.entities.back().id;
    selected_sketch_ent_ids_.clear();
    selected_sketch_pt_id_ = 0;
    viewport_->selected_sketch_ent_id = active_sketch_ent_id_;
    viewport_->selected_sketch_ent_ids.clear();
    viewport_->selected_sketch_pt_id = 0;
    refresh_sketch_ui();
    show_toast("Sketch Redo");
}

void StudioWindow::update_extrude_dir_preview() {
    viewport_->extrude_dir_preview.active = false;
    viewport_->highlighted_sketch_axis.active = false;
    if (!viewport_->sketch_mode) {
        if (viewport_->overlay()) viewport_->overlay()->update();
        return;
    }
    if (op_mode_ != OpMode::ExtrudeBoss && op_mode_ != OpMode::CutProfile) {
        if (viewport_->overlay()) viewport_->overlay()->update();
        return;
    }
    const auto& pl = viewport_->sketch_plane;
    double cx = 0.0, cy = 0.0;
    int cnt = 0;
    for (const auto& pt : active_sketch_.points) { cx += pt.x; cy += pt.y; ++cnt; }
    if (cnt > 0) { cx /= cnt; cy /= cnt; }
    const tcad::Vec3 origin{
        pl.origin.x + pl.u.x * cx + pl.v.x * cy,
        pl.origin.y + pl.u.y * cx + pl.v.y * cy,
        pl.origin.z + pl.u.z * cx + pl.v.z * cy
    };
    const bool is_cut = (op_mode_ == OpMode::CutProfile);
    tcad::Vec3 dir = pl.normal;
    if (is_cut) {
        if (active_sketch_.plane_mode == "Face") {
            dir = {-pl.normal.x, -pl.normal.y, -pl.normal.z};
        } else {
            const auto& bm = viewport_->mesh();
            if (bm.has_shape) {
                const double xs[2] = {bm.bbox_min.x, bm.bbox_max.x};
                const double ys[2] = {bm.bbox_min.y, bm.bbox_max.y};
                const double zs[2] = {bm.bbox_min.z, bm.bbox_max.z};
                double mn = 1e18, mx = -1e18;
                for (double x : xs) for (double y : ys) for (double z : zs) {
                    const double p = (x - pl.origin.x) * pl.normal.x + (y - pl.origin.y) * pl.normal.y + (z - pl.origin.z) * pl.normal.z;
                    mn = std::min(mn, p); mx = std::max(mx, p);
                }
                if (mx > 1e-3 && mn >= -1e-3) dir = pl.normal;
                else if (mn < -1e-3 && mx <= 1e-3) dir = {-pl.normal.x, -pl.normal.y, -pl.normal.z};
                else if (-mn > mx) dir = {-pl.normal.x, -pl.normal.y, -pl.normal.z};
            } else {
                dir = {-pl.normal.x, -pl.normal.y, -pl.normal.z};
            }
        }
    }
    if (op_flip_direction_) dir = {-dir.x, -dir.y, -dir.z};
    viewport_->extrude_dir_preview.active = true;
    viewport_->extrude_dir_preview.is_cut = is_cut;
    viewport_->extrude_dir_preview.origin = origin;
    viewport_->extrude_dir_preview.dir = dir;
    viewport_->extrude_dir_preview.length = std::max(14.0, viewport_->dist * 0.16);
    if (viewport_->overlay()) viewport_->overlay()->update();
}

void StudioWindow::apply_sketch_param_inputs() {
    clear_error();
    if (viewport_->sketch_tool == SketchToolKind::Rect) {
        const auto w = parse_length_mm(edit_sketch_w_->text());
        const auto h = parse_length_mm(edit_sketch_h_->text());
        const auto x = parse_length_mm(edit_sketch_x_->text());
        const auto y = parse_length_mm(edit_sketch_y_->text());
        if (!w || !h || *w <= 0.0 || *h <= 0.0) {
            show_error("Rectangle width and height must be positive numbers");
            return;
        }
        push_sketch_undo();
        const double ox = x.value_or(0.0), oy = y.value_or(0.0);
        if (active_sketch_ent_id_ != 0 && sketch_update_rect(active_sketch_, active_sketch_ent_id_, ox, oy, *w, *h, true, true)) {
            // updated existing rect
        } else {
            active_sketch_ent_id_ = sketch_add_rect(active_sketch_, ox, oy, *w, *h, true, true);
        }
        viewport_->selected_sketch_ent_id = active_sketch_ent_id_;
        refresh_sketch_ui();
        viewport_->fit_sketch_to_free_rect();
    } else if (viewport_->sketch_tool == SketchToolKind::Circle) {
        const auto dia = parse_length_mm(edit_circle_dia_->text());
        const auto cx = parse_length_mm(edit_circle_x_->text());
        const auto cy = parse_length_mm(edit_circle_y_->text());
        if (!dia || *dia <= 0.0) {
            show_error("Circle diameter must be a positive number");
            return;
        }
        push_sketch_undo();
        const double x = cx.value_or(0.0), y = cy.value_or(0.0);
        if (active_sketch_ent_id_ != 0 && sketch_update_circle(active_sketch_, active_sketch_ent_id_, x, y, *dia, true, true)) {
            // updated existing circle
        } else {
            active_sketch_ent_id_ = sketch_add_circle(active_sketch_, x, y, *dia * 0.5, true, true);
        }
        viewport_->selected_sketch_ent_id = active_sketch_ent_id_;
        refresh_sketch_ui();
        viewport_->fit_sketch_to_free_rect();
    } else if (viewport_->sketch_tool == SketchToolKind::Line) {
        const auto len = parse_length_mm(edit_line_len_->text());
        if (!len || *len <= 0.0) {
            show_error("Line length must be positive");
            return;
        }
        for (auto& e : active_sketch_.entities) {
            if (e.id == active_sketch_ent_id_ && e.kind == "Line") {
                push_sketch_undo();
                e.has_dim_size = true;
                e.dim_size = *len;
                refresh_sketch_ui();
                break;
            }
        }
    } else if (viewport_->sketch_tool == SketchToolKind::Slot) {
        const auto slen = parse_length_mm(edit_slot_len_->text());
        const auto srad = parse_length_mm(edit_slot_rad_->text());
        if (!slen || !srad || *slen <= 0.0 || *srad <= 0.0) {
            show_error("Slot center distance and radius must be positive");
            return;
        }
        push_sketch_undo();
        if (active_sketch_ent_id_ != 0 && sketch_update_slot(active_sketch_, active_sketch_ent_id_, *slen, *srad)) {
            // updated existing slot
        } else {
            active_sketch_ent_id_ = sketch_add_slot(active_sketch_, 0.0, 0.0, *slen, 0.0, *srad, true, true);
        }
        viewport_->selected_sketch_ent_id = active_sketch_ent_id_;
        refresh_sketch_ui();
        viewport_->fit_sketch_to_free_rect();
    } else if (viewport_->sketch_tool == SketchToolKind::Arc) {
        const auto arad = parse_length_mm(edit_arc_rad_->text());
        if (!arad || *arad <= 0.0) {
            show_error("Arc radius must be a positive number");
            return;
        }
        const auto snapshot = active_sketch_;
        if (active_sketch_ent_id_ != 0 && sketch_update_arc_radius(active_sketch_, active_sketch_ent_id_, *arad)) {
            sketch_undo_stack_.push_back(snapshot);
            sketch_redo_stack_.clear();
            refresh_sketch_ui();
        } else {
            show_error("Draw an arc first (3 taps), then apply a new radius");
        }
    }
    if (viewport_->overlay()) viewport_->overlay()->update();
}

void StudioWindow::refresh_sketch_ui() {
    active_sketch_summary_ = solve_and_analyze_sketch(active_sketch_);
    viewport_->sketch_summary = active_sketch_summary_;
    set_label_accessible(lbl_sketch_dof_, "Sketch DOF", QString::fromStdString(active_sketch_summary_.dof_label));

    if (active_sketch_summary_.has_open_profile) {
        set_label_accessible(lbl_sketch_gap_, "Sketch Gap Status", QString::fromStdString(active_sketch_summary_.gap_message));
        lbl_sketch_gap_->setVisible(true);
    } else {
        set_label_accessible(lbl_sketch_gap_, "Sketch Gap Status", "");
        lbl_sketch_gap_->setVisible(false);
    }
    btn_sketch_commit_edit_->setVisible(editing_existing_sketch_);
    btn_sketch_cut_->setEnabled(!session_.is_empty());
    if (btn_undo_) {
        const bool can_u = !sketch_undo_stack_.empty();
        btn_undo_->setEnabled(can_u);
        btn_undo_->setToolTip(can_u ? "Undo Sketch Change" : "Nothing to undo in sketch");
    }
    if (btn_redo_) {
        const bool can_r = !sketch_redo_stack_.empty();
        btn_redo_->setEnabled(can_r);
        btn_redo_->setToolTip(can_r ? "Redo Sketch Change" : "Nothing to redo in sketch");
    }
    if (viewport_->overlay()) viewport_->overlay()->update();
}

// ---------------------------------------------------------------------------
// Operation Parameter Panel & Touch Numpad
// ---------------------------------------------------------------------------
void StudioWindow::start_op(OpMode mode, const QString& title, double initial_val) {
    clear_error();
    op_mode_ = mode;
    if (mode != OpMode::EditFeatureValue) op_flip_direction_ = false;
    const bool is_angle_op = title.contains("(deg)", Qt::CaseInsensitive) || mode == OpMode::Revolve || mode == OpMode::CircularPattern;
    QString disp_title = title;
    if (!is_angle_op && unit_inches_) disp_title.replace("(mm)", "(in)");
    lbl_op_title_->setText(disp_title);

    double disp_val = initial_val;
    if (!is_angle_op && unit_inches_) {
        if (mode == OpMode::ExtrudeBoss) disp_val = 0.5;
        else if (mode == OpMode::CutProfile) disp_val = 0.25;
        else if (mode == OpMode::Fillet || mode == OpMode::Chamfer) disp_val = 0.2;
        else if (mode == OpMode::Shell) disp_val = 0.1;
        else if (mode == OpMode::PushPull) disp_val = 0.1;
        else if (mode == OpMode::DatumPlane) disp_val = 0.5;
        else disp_val = to_display_len(initial_val);
    }
    edit_op_value_->setText(QString::number(disp_val, 'g', 6));
    edit_op_value_->setEnabled(true);

    bool edit_is_extrude = false;
    if (mode == OpMode::EditFeatureValue) {
        if (const auto* fn = session_.doc().find_feature(edit_feature_id_)) {
            edit_is_extrude = (fn->type == tcad::FeatureType::SketchExtrude || fn->type == tcad::FeatureType::BaseExtrude);
        }
    }
    const bool show_flip_row = (mode == OpMode::CutProfile || mode == OpMode::ExtrudeBoss || edit_is_extrude);
    cut_mode_row_->setVisible(show_flip_row);
    btn_op_cut_blind_->setVisible(mode == OpMode::CutProfile);
    btn_op_cut_through_->setVisible(mode == OpMode::CutProfile);
    if (btn_op_flip_) {
        btn_op_flip_->setVisible(show_flip_row);
        btn_op_flip_->setProperty("accent", op_flip_direction_);
    }
    if (mirror_mode_row_) mirror_mode_row_->setVisible(mode == OpMode::Mirror);
    if (mode == OpMode::CutProfile) {
        btn_op_cut_blind_->setProperty("accent", !cut_through_);
        btn_op_cut_through_->setProperty("accent", cut_through_);
        edit_op_value_->setEnabled(!cut_through_);
    } else if (mode == OpMode::Mirror && btn_op_mirror_feat_ && btn_op_mirror_body_) {
        btn_op_mirror_feat_->setProperty("accent", !mirror_body_mode_);
        btn_op_mirror_body_->setProperty("accent", mirror_body_mode_);
    }
    op_panel_->setVisible(true);
    apply_theme();
    update_hud_layout();
    update_extrude_dir_preview();
    edit_op_value_->setFocus();
    edit_op_value_->selectAll();
}

void StudioWindow::commit_op() {
    const OpMode mode = op_mode_;
    if (mode == OpMode::None) return;

    const bool is_angle_op = (lbl_op_title_ && lbl_op_title_->text().contains("(deg)", Qt::CaseInsensitive)) ||
                             mode == OpMode::Revolve || mode == OpMode::CircularPattern;
    const auto parsed_raw = parse_number_expr(edit_op_value_->text());
    const auto parsed_len = parse_length_mm(edit_op_value_->text());
    const bool has_val = is_angle_op ? parsed_raw.has_value() : parsed_len.has_value();
    const double val_mm = is_angle_op ? parsed_raw.value_or(0.0) : parsed_len.value_or(0.0);

    if (mode == OpMode::ExtrudeBoss) {
        if (!has_val || val_mm <= 0.0) { show_error("Extrude height must be greater than zero"); return; }
        const std::string name = session_.is_empty() ? "Base Extrude" : "Extrude Boss";
        session_.add_sketch_extrude(active_sketch_, "Boss", val_mm, name, op_flip_direction_);
        op_mode_ = OpMode::None;
        op_flip_direction_ = false;
        viewport_->extrude_dir_preview.active = false;
    viewport_->highlighted_sketch_axis.active = false;
        op_panel_->setVisible(false);
        close_numpad();
        exit_sketch_mode();
        clear_selection();
        sync_viewport_from_session(session_.doc().features.size() == 1);
        schedule_autosave();
    } else if (mode == OpMode::CutProfile) {
        if (!cut_through_ && (!has_val || val_mm <= 0.0)) { show_error("Cut depth must be greater than zero"); return; }
        const std::string op = cut_through_ ? "CutThrough" : "CutBlind";
        const std::string name = cut_through_ ? "Cut Through" : "Cut Pocket";
        session_.add_sketch_extrude(active_sketch_, op, cut_through_ ? 10.0 : val_mm, name, op_flip_direction_);
        op_mode_ = OpMode::None;
        op_flip_direction_ = false;
        viewport_->extrude_dir_preview.active = false;
    viewport_->highlighted_sketch_axis.active = false;
        op_panel_->setVisible(false);
        close_numpad();
        exit_sketch_mode();
        clear_selection();
        sync_viewport_from_session(false);
        schedule_autosave();
    } else if (mode == OpMode::Revolve) {
        if (!parsed_raw || val_mm <= 0.0 || val_mm > 360.0) { show_error("Revolve angle must be between 1 and 360 degrees"); return; }
        std::string axis = "Y";
        for (const auto& e : active_sketch_.entities) {
            if (e.construction && e.kind == "Line") { axis = "Line:" + std::to_string(e.id); break; }
        }
        session_.add_sketch_revolve(active_sketch_, axis, val_mm, "Boss", "Revolve");
        op_mode_ = OpMode::None;
        op_panel_->setVisible(false);
        close_numpad();
        exit_sketch_mode();
        clear_selection();
        sync_viewport_from_session(session_.doc().features.size() == 1);
        schedule_autosave();
    } else if (mode == OpMode::LinearPattern || mode == OpMode::EditLinearPattern) {
        const QStringList parts = edit_op_value_->text().split(',', Qt::SkipEmptyParts);
        if (parts.size() < 2) { show_error("Enter cx,cy,sx,sy (e.g. 4,3,25,20)"); return; }
        const auto cx_opt = parse_number_expr(parts[0]);
        const auto cy_opt = (parts.size() >= 4) ? parse_number_expr(parts[1]) : std::optional<double>(1.0);
        const auto sx_opt = (parts.size() >= 4) ? parse_number_expr(parts[2]) : parse_number_expr(parts[1]);
        const auto sy_opt = (parts.size() >= 4) ? parse_number_expr(parts[3]) : std::optional<double>(0.0);
        if (!cx_opt || !cy_opt || !sx_opt || !sy_opt || *cx_opt < 1.0 || *cy_opt < 1.0) {
            show_error("Linear pattern requires positive counts and spacings");
            return;
        }
        const auto cx = static_cast<std::uint32_t>(std::round(*cx_opt));
        const auto cy = static_cast<std::uint32_t>(std::round(*cy_opt));
        if (mode == OpMode::LinearPattern) {
            session_.add_linear_pattern(pattern_target_fid_, cx, cy, *sx_opt, *sy_opt);
        } else {
            std::string err;
            if (!session_.edit_linear_pattern(edit_feature_id_, cx, cy, *sx_opt, *sy_opt, err)) {
                show_error(QString::fromStdString(err));
                return;
            }
        }
        op_mode_ = OpMode::None;
        op_panel_->setVisible(false);
        close_numpad();
        sync_viewport_from_session(false);
        schedule_autosave();
    } else if (mode == OpMode::CircularPattern) {
        if (!parsed_raw || *parsed_raw < 2.0) { show_error("Circular pattern count must be at least 2"); return; }
        tcad::Vec3 origin{0.0, 0.0, 0.0};
#ifdef TCAD_HAS_OCCT
        const auto& oc = session_.outcome();
        if (oc.has_shape) {
            origin.x = 0.5 * (oc.bbox_min[0] + oc.bbox_max[0]);
            origin.y = 0.5 * (oc.bbox_min[1] + oc.bbox_max[1]);
        }
#endif
        session_.add_circular_pattern(pattern_target_fid_, static_cast<std::uint32_t>(std::round(*parsed_raw)), origin, {0.0, 0.0, 1.0}, 360.0);
        op_mode_ = OpMode::None;
        op_panel_->setVisible(false);
        close_numpad();
        sync_viewport_from_session(false);
        schedule_autosave();
    } else if (mode == OpMode::Mirror) {
        const QString txt = edit_op_value_->text().trimmed().toUpper();
        std::string pmode = "YZ";
        std::string pref;
        if (txt == "XY" || txt == "XZ" || txt == "YZ") {
            pmode = txt.toStdString();
        } else if (!selected_refs_.empty()) {
            pmode = "Face";
            pref = selected_refs_[0];
        }
        session_.add_mirror(pattern_target_fid_, mirror_body_mode_, pmode, pref);
        op_mode_ = OpMode::None;
        op_panel_->setVisible(false);
        close_numpad();
        sync_viewport_from_session(false);
        schedule_autosave();
    } else if (mode == OpMode::DatumPlane) {
        if (!has_val) { show_error(QString("Enter a valid offset in %1").arg(unit_tag())); return; }
        std::string base_mode = "XY";
        std::string base_ref;
        if (!selected_refs_.empty()) {
            base_mode = "Face";
            base_ref = selected_refs_[0];
        }
        session_.add_datum_plane(base_mode, base_ref, val_mm);
        op_mode_ = OpMode::None;
        op_panel_->setVisible(false);
        close_numpad();
        sync_viewport_from_session(false);
        schedule_autosave();
    } else if (mode == OpMode::AddConstraintDim) {
        if (!has_val || val_mm <= 0.0) { show_error("Dimension value must be greater than zero"); return; }
        auto find_ent = [&](std::uint32_t id) -> const tcad::SketchEntityData* {
            for (const auto& e : active_sketch_.entities) if (e.id == id) return &e;
            return nullptr;
        };
        const tcad::SketchEntityData* e0 = !selected_sketch_ent_ids_.empty() ? find_ent(selected_sketch_ent_ids_.back()) : find_ent(active_sketch_ent_id_);
        const tcad::SketchEntityData* e1 = (selected_sketch_ent_ids_.size() >= 2) ? find_ent(selected_sketch_ent_ids_[0]) : nullptr;
        tcad::SketchConstraintData cn;
        cn.kind = pending_con_kind_;
        cn.value = val_mm;
        if (pending_con_kind_ == "Distance" && e0 && e0->kind == "Line") {
            cn.a = e0->p0; cn.b = e0->p1; cn.ent0 = e0->id;
        } else if (pending_con_kind_ == "Radius" && e0) {
            cn.a = e0->p0; cn.ent0 = e0->id;
        } else if (pending_con_kind_ == "Angle" && e0 && e1) {
            cn.a = e1->p0; cn.b = e1->p1; cn.c = e0->p0; cn.d = e0->p1;
            cn.ent0 = e1->id; cn.ent1 = e0->id;
        } else {
            show_error("No valid sketch entity selected for dimension");
            return;
        }
        const auto snapshot = active_sketch_;
        std::string err;
        ConstraintConflictInfo conflict;
        if (!sketch_try_add_constraint(active_sketch_, cn, err, &conflict)) {
            if (conflict.has_conflict) {
                pending_conflict_ = conflict;
                pending_conflict_cn_ = cn;
                pending_conflict_from_op_ = true;
                if (btn_replace_constraint_) btn_replace_constraint_->setVisible(true);
            }
            show_error(QString::fromStdString(err));
            return;
        }
        sketch_undo_stack_.push_back(snapshot);
        sketch_redo_stack_.clear();
        op_mode_ = OpMode::None;
        op_panel_->setVisible(false);
        close_numpad();
        selected_sketch_ent_ids_.clear();
        selected_sketch_pt_id_ = 0;
        viewport_->selected_sketch_ent_ids.clear();
        viewport_->selected_sketch_pt_id = 0;
        refresh_sketch_ui();
        update_hud_layout();
    } else if (mode == OpMode::EditConstraintDim) {
        if (!has_val || val_mm <= 0.0) { show_error("Dimension value must be greater than zero"); return; }
        const auto snapshot = active_sketch_;
        std::string err;
        if (!sketch_update_constraint_value(active_sketch_, editing_con_id_, val_mm, err)) {
            show_error(QString::fromStdString(err));
            return;
        }
        sketch_undo_stack_.push_back(snapshot);
        sketch_redo_stack_.clear();
        op_mode_ = OpMode::None;
        op_panel_->setVisible(false);
        close_numpad();
        refresh_sketch_ui();
        update_hud_layout();
    } else if (mode == OpMode::Fillet || mode == OpMode::Chamfer) {
        if (!has_val || val_mm <= 0.0) { show_error("Size must be greater than zero"); return; }
        std::vector<std::string> edge_refs;
#ifdef TCAD_HAS_OCCT
        for (const auto& r : selected_refs_) {
            if (session_.occt().edge_by_ref(r)) edge_refs.push_back(r);
        }
#endif
        if (edge_refs.empty()) { show_error("Select at least one edge first"); return; }
        session_.add_fillet_or_chamfer(edge_refs, val_mm, mode == OpMode::Chamfer);
        op_mode_ = OpMode::None;
        op_panel_->setVisible(false);
        close_numpad();
        multi_select_mode_ = false;
        clear_selection();
        sync_viewport_from_session(false);
        schedule_autosave();
    } else if (mode == OpMode::PushPull) {
        if (!has_val) { show_error(QString("Enter a valid offset in %1").arg(unit_tag())); return; }
        if (selected_refs_.empty()) { show_error("Select a planar face first"); return; }
        session_.add_push_pull(selected_refs_[0], val_mm);
        op_mode_ = OpMode::None;
        op_panel_->setVisible(false);
        close_numpad();
        clear_selection();
        sync_viewport_from_session(false);
        schedule_autosave();
    } else if (mode == OpMode::Shell) {
        if (!has_val || val_mm <= 0.0) { show_error("Wall thickness must be greater than zero"); return; }
        std::vector<std::string> face_refs;
#ifdef TCAD_HAS_OCCT
        for (const auto& r : selected_refs_) {
            if (session_.occt().face_by_ref(r)) face_refs.push_back(r);
        }
#endif
        if (face_refs.empty()) { show_error("Select at least one face to open for Shell"); return; }
        session_.add_shell(face_refs, val_mm);
        op_mode_ = OpMode::None;
        op_panel_->setVisible(false);
        close_numpad();
        clear_selection();
        sync_viewport_from_session(false);
        schedule_autosave();
    } else if (mode == OpMode::EditFeatureValue) {
        if (!has_val) { show_error("Enter a valid number"); return; }
        std::string err;
        session_.set_feature_flip(edit_feature_id_, op_flip_direction_, err);
        if (!session_.edit_feature_value(edit_feature_id_, val_mm, err)) {
            show_error(QString::fromStdString(err));
            return;
        }
        op_mode_ = OpMode::None;
        op_flip_direction_ = false;
        op_panel_->setVisible(false);
        close_numpad();
        sync_viewport_from_session(false);
        schedule_autosave();
    }
}

void StudioWindow::cancel_op() {
    op_mode_ = OpMode::None;
    op_flip_direction_ = false;
    viewport_->extrude_dir_preview.active = false;
    viewport_->highlighted_sketch_axis.active = false;
    op_panel_->setVisible(false);
    close_numpad();
    if (viewport_->overlay()) viewport_->overlay()->update();
    update_hud_layout();
}

void StudioWindow::open_numpad(QLineEdit* target_edit) {
    numpad_target_ = target_edit;
    numpad_open_ = true;
    numpad_panel_->setVisible(true);
    update_hud_layout();
}

void StudioWindow::close_numpad() {
    numpad_open_ = false;
    numpad_target_ = nullptr;
    numpad_panel_->setVisible(false);
    update_hud_layout();
}

void StudioWindow::on_numpad_key(const QString& key) {
    if (key == "Esc") { close_numpad(); return; }
    if (key == "OK") {
        if (numpad_target_) {
            if (auto v = parse_number_expr(numpad_target_->text())) {
                numpad_target_->setText(QString::number(*v, 'g', 6));
            }
        }
        const bool in_feat_panel = any_feature_panel_visible();
        close_numpad();
        if (in_feat_panel) {
            refresh_feature_panel_preview();
        } else if (op_mode_ != OpMode::None) {
            commit_op();
        }
        return;
    }
    if (!numpad_target_) return;
    QString t = numpad_target_->text();
    if (key == "C") t.clear();
    else if (key == "BS") t.chop(1);
    else if (key == "+/-") {
        if (t.startsWith("-")) t.remove(0, 1);
        else t.prepend("-");
    } else {
        t += key;
    }
    numpad_target_->setText(t);
}

// ---------------------------------------------------------------------------
// Measure Mode (J8)
// ---------------------------------------------------------------------------
void StudioWindow::toggle_measure_mode(bool active) {
    measure_mode_ = active;
    btn_measure_mode_->setProperty("accent", measure_mode_);
    measure_panel_->setVisible(measure_mode_);
    if (measure_mode_) {
        cancel_op();
        multi_select_mode_ = false;
        viewport_->handle.visible = false;
        refresh_measure_ui();
    } else {
        viewport_->measure_overlay = {};
        update_face_handle();
    }
    apply_theme();
    update_hud_layout();
    viewport_->update();
}

void StudioWindow::refresh_measure_ui() {
    viewport_->measure_overlay = {};
    if (!measure_mode_) return;
    auto fmt_meas = [this](const std::string& raw) -> QString {
        QString s = QString::fromStdString(raw);
        if (!unit_inches_) return s;
        static const QRegularExpression re_mm2(R"((-?\d+(?:\.\d+)?)\s*mm2\b)");
        QString out;
        int last = 0;
        auto it2 = re_mm2.globalMatch(s);
        while (it2.hasNext()) {
            const auto m = it2.next();
            out += s.mid(last, m.capturedStart() - last);
            out += QString::number(m.captured(1).toDouble() / 645.16, 'f', 3) + " in2";
            last = m.capturedEnd();
        }
        out += s.mid(last);
        s = out; out.clear(); last = 0;
        static const QRegularExpression re_mm(R"((-?\d+(?:\.\d+)?)\s*mm\b)");
        auto it = re_mm.globalMatch(s);
        while (it.hasNext()) {
            const auto m = it.next();
            out += s.mid(last, m.capturedStart() - last);
            out += QString::number(m.captured(1).toDouble() / 25.4, 'f', 3) + " in";
            last = m.capturedEnd();
        }
        out += s.mid(last);
        return out;
    };
#ifdef TCAD_HAS_OCCT
    if (selected_refs_.empty()) {
        set_label_accessible(lbl_measure_result_, "Measurement Result", "Tap 1 or 2 faces or edges to measure");
        set_label_accessible(lbl_measure_details_, "Measurement Details", "");
    } else if (selected_refs_.size() == 1) {
        const auto m = session_.measure_single(selected_refs_[0]);
        if (m.valid) {
            const QString sum = fmt_meas(m.summary);
            const QString det = fmt_meas(m.details);
            set_label_accessible(lbl_measure_result_, "Measurement Result", sum);
            set_label_accessible(lbl_measure_details_, "Measurement Details", det);
            viewport_->measure_overlay.active = true;
            viewport_->measure_overlay.has_points = m.has_points;
            viewport_->measure_overlay.pt_a = {m.pt_a[0], m.pt_a[1], m.pt_a[2]};
            viewport_->measure_overlay.pt_b = {m.pt_b[0], m.pt_b[1], m.pt_b[2]};
            viewport_->measure_overlay.label = sum;
        }
    } else {
        const auto m = session_.measure_pair(selected_refs_[0], selected_refs_[1]);
        if (m.valid) {
            const QString sum = fmt_meas(m.summary);
            const QString det = fmt_meas(m.details);
            set_label_accessible(lbl_measure_result_, "Measurement Result", sum);
            set_label_accessible(lbl_measure_details_, "Measurement Details", det);
            viewport_->measure_overlay.active = true;
            viewport_->measure_overlay.has_points = m.has_points;
            viewport_->measure_overlay.pt_a = {m.pt_a[0], m.pt_a[1], m.pt_a[2]};
            viewport_->measure_overlay.pt_b = {m.pt_b[0], m.pt_b[1], m.pt_b[2]};
            viewport_->measure_overlay.label = sum;
        }
    }
#endif
    if (viewport_->overlay()) viewport_->overlay()->update();
}

// ---------------------------------------------------------------------------
// File Operations, Unsaved Prompts, Recent Files, Autosave (J9 & J10)
// ---------------------------------------------------------------------------
bool StudioWindow::confirm_discard_unsaved() {
    if (!session_.is_dirty()) return true;
    const int choice = ask_unsaved_dialog(this, QString::fromStdString(session_.display_name()));
    if (choice == QMessageBox::Save) return action_save_file();
    if (choice == QMessageBox::Discard) {
        session_.clear_autosave();
        return true;
    }
    return false;
}

void StudioWindow::action_new_part() {
    if (!confirm_discard_unsaved()) return;
    if (viewport_->sketch_mode) exit_sketch_mode();
    cancel_op();
    toggle_measure_mode(false);
    tree_open_ = false;
    clear_selection();
    clear_error();
    session_.new_empty();
    sync_viewport_from_session(true);
}

void StudioWindow::action_open_file() {
    const QString path = next_file_path_or_dialog(this, false, "Open Project", "", "TactileCAD (*.tcad *.json)");
    if (path.isEmpty()) return;
    if (!confirm_discard_unsaved()) return;
    std::string err;
    if (!session_.open_tcad(path.toStdString(), err)) {
        show_error(QString::fromStdString(err));
        return;
    }
    if (viewport_->sketch_mode) exit_sketch_mode();
    cancel_op();
    clear_selection();
    clear_error();
    record_recent_file(path);
    sync_viewport_from_session(true);
    show_toast("Opened " + QFileInfo(path).fileName());
}

void StudioWindow::action_open_recent(const QString& path) {
    if (!confirm_discard_unsaved()) return;
    std::string err;
    if (!session_.open_tcad(path.toStdString(), err)) {
        show_error(QString::fromStdString(err));
        return;
    }
    if (viewport_->sketch_mode) exit_sketch_mode();
    cancel_op();
    clear_selection();
    clear_error();
    sync_viewport_from_session(true);
}

bool StudioWindow::action_save_file() {
    if (session_.file_path().empty()) return action_save_as();
    std::string err;
    if (!session_.save_tcad(session_.file_path(), err)) {
        show_error(QString::fromStdString(err));
        return false;
    }
    record_recent_file(QString::fromStdString(session_.file_path()));
    update_window_title();
    show_toast("Saved");
    return true;
}

bool StudioWindow::action_save_as() {
    const QString def = QString::fromStdString(session_.doc().name + ".tcad");
    const QString path = next_file_path_or_dialog(this, true, "Save Project As", def, "TactileCAD (*.tcad)");
    if (path.isEmpty()) return false;
    std::string err;
    if (!session_.save_tcad(path.toStdString(), err)) {
        show_error(QString::fromStdString(err));
        return false;
    }
    record_recent_file(path);
    update_window_title();
    show_toast("Saved " + QFileInfo(path).fileName());
    return true;
}

void StudioWindow::action_import_step() {
    const QString path = next_file_path_or_dialog(this, false, "Import STEP", "", "STEP (*.step *.stp)");
    if (path.isEmpty()) return;
    std::string err;
    if (!session_.import_step(path.toStdString(), err)) {
        show_error(QString::fromStdString(err));
        return;
    }
    if (viewport_->sketch_mode) exit_sketch_mode();
    clear_selection();
    clear_error();
    sync_viewport_from_session(true);
    schedule_autosave();
    show_toast("Imported " + QFileInfo(path).fileName());
}

void StudioWindow::action_export_step() {
    const QString def = QString::fromStdString(session_.doc().name + ".step");
    const QString path = next_file_path_or_dialog(this, true, "Export STEP", def, "STEP (*.step *.stp)");
    if (path.isEmpty()) return;
    std::string err;
    if (!session_.export_step(path.toStdString(), err)) {
        show_error(QString::fromStdString(err));
        return;
    }
    show_toast("Exported STEP");
}

void StudioWindow::action_export_stl() {
    const QString def = QString::fromStdString(session_.doc().name + ".stl");
    const QString path = next_file_path_or_dialog(this, true, "Export STL", def, "STL (*.stl)");
    if (path.isEmpty()) return;
    std::string err;
    if (!session_.export_stl(path.toStdString(), err)) {
        show_error(QString::fromStdString(err));
        return;
    }
    show_toast("Exported STL");
}

void StudioWindow::action_export_3mf() {
    const QString def = QString::fromStdString(session_.doc().name + ".3mf");
    const QString path = next_file_path_or_dialog(this, true, "Export 3MF", def, "3MF (*.3mf)");
    if (path.isEmpty()) return;
    std::string err;
    if (!session_.export_3mf(path.toStdString(), err)) {
        show_error(QString::fromStdString(err));
        return;
    }
    show_toast("Exported 3MF");
}

void StudioWindow::action_load_example(int idx) {
    if (!confirm_discard_unsaved()) return;
    if (viewport_->sketch_mode) exit_sketch_mode();
    cancel_op();
    clear_selection();
    clear_error();
    session_.load_example(idx);
    sync_viewport_from_session(true);
}

void StudioWindow::close_popovers() {
    bool changed = false;
    for (QFrame* f : {file_menu_, examples_menu_, studio_menu_, sketch_more_menu_}) {
        if (f && f->isVisible()) { f->setVisible(false); changed = true; }
    }
    if (changed) update_hud_layout();
}

void StudioWindow::record_recent_file(const QString& path) {
    auto s = make_studio_settings();
    QStringList list = s->value("recent_files").toStringList();
    list.removeAll(path);
    list.prepend(path);
    while (list.size() > 6) list.removeLast();
    s->setValue("recent_files", list);
}

void StudioWindow::refresh_recent_files_ui() {
    while (auto* item = recent_files_layout_->takeAt(0)) {
        if (auto* w = item->widget()) { w->hide(); w->setParent(nullptr); w->deleteLater(); }
        delete item;
    }
    auto s = make_studio_settings();
    const QStringList list = s->value("recent_files").toStringList();
    int idx = 0;
    for (const auto& p : list) {
        if (!QFileInfo::exists(p)) continue;
        const std::string oname = "btnRecent_" + std::to_string(idx++);
        auto* b = make_btn(QFileInfo(p).fileName(), oname.c_str(), "Open Recent " + QFileInfo(p).fileName(), file_menu_);
        connect(b, &QPushButton::clicked, this, [this, p]() {
            file_menu_->setVisible(false);
            action_open_recent(p);
        });
        recent_files_layout_->addWidget(b);
        if (idx >= 3) break;
    }
}

void StudioWindow::schedule_autosave() {
    autosave_timer_.start(1200);
}

void StudioWindow::show_error(const QString& msg) {
    set_label_accessible(lbl_error_banner_, "Error Message", msg);
    error_frame_->setVisible(true);
    error_frame_->raise();
    update_hud_layout();
}

void StudioWindow::clear_error() {
    pending_conflict_ = {};
    pending_conflict_from_op_ = false;
    inspecting_con_mark_ = false;
    if (btn_replace_constraint_) btn_replace_constraint_->setVisible(false);
    if (btn_delete_constraint_) btn_delete_constraint_->setVisible(false);
    set_label_accessible(lbl_error_banner_, "Error Message", "");
    error_frame_->setVisible(false);
}

void StudioWindow::show_toast(const QString& msg) {
    lbl_toast_->setText(msg);
    lbl_toast_->adjustSize();
    const int tw = std::min(viewport_->width() - 24, lbl_toast_->width() + 28);
    lbl_toast_->setGeometry((viewport_->width() - tw) / 2, 72, tw, 44);
    lbl_toast_->setVisible(true);
    lbl_toast_->raise();
    toast_timer_.start(1400);
}

void StudioWindow::snap_standard_view(const QString& name) {
    if (name == "TOP")        { viewport_->yaw = -kPi * 0.5; viewport_->pitch = 1.52; }
    else if (name == "BOT")   { viewport_->yaw = -kPi * 0.5; viewport_->pitch = -1.52; }
    else if (name == "FRONT") { viewport_->yaw = -kPi * 0.5; viewport_->pitch = 0.02; }
    else if (name == "BACK")  { viewport_->yaw =  kPi * 0.5; viewport_->pitch = 0.02; }
    else if (name == "RIGHT") { viewport_->yaw =  0.0;       viewport_->pitch = 0.02; }
    else if (name == "LEFT")  { viewport_->yaw =  kPi;       viewport_->pitch = 0.02; }
    else                      { viewport_->yaw =  0.72;      viewport_->pitch = 0.52; }
    viewport_->fit_to_bounds();
}

// ---------------------------------------------------------------------------
// Responsive Zero-Overlap Layout Engine (R6, R7, R8, R9, J11, K9: 360x360..2560x1440 @ 100%/125%/150%)
// ---------------------------------------------------------------------------
void StudioWindow::update_hud_layout() {
    const int vw = (viewport_->width() > 100) ? viewport_->width() : width();
    const int vh = (viewport_->height() > 100) ? viewport_->height() : height();
    const int w = std::max(320, vw);
    const int h = std::max(240, vh);
    const int m = 8;
    const bool narrow = (w < 540);
    const bool compact_w = (w < 740);
    const bool short_h = (h < 460);

    // 1. Top row: topBar (left) and utilBar (right), icon-only on phones/compact widths so text NEVER clips (R6, R9, T11)!
    const bool in_sketch = viewport_->sketch_mode;
    const bool inline_sketch_hdr = in_sketch && short_h && (w >= 620);
    // Keep top utility buttons truthfully enabled/disabled with plain reasons (N3)
    const bool can_u = in_sketch ? !sketch_undo_stack_.empty() : session_.can_undo();
    const bool can_r = in_sketch ? !sketch_redo_stack_.empty() : session_.can_redo();
    btn_undo_->setEnabled(can_u);
    btn_undo_->setToolTip(can_u ? "Undo" : "Nothing to undo");
    btn_redo_->setEnabled(can_r);
    btn_redo_->setToolTip(can_r ? "Redo" : "Nothing to redo");
    btn_tree_toggle_->setEnabled(!in_sketch);
    btn_tree_toggle_->setToolTip(in_sketch ? "Finish or cancel sketch before opening Feature Tree" : "Feature Tree");
    btn_measure_mode_->setEnabled(!in_sketch && !session_.is_empty());
    btn_measure_mode_->setToolTip(in_sketch ? "Finish or cancel sketch before measuring" : (session_.is_empty() ? "Create a part before measuring" : "Measure"));
    btn_measure_mode_->setVisible(!narrow && !inline_sketch_hdr);
    apply_btn_mode(btn_file_menu_, "File", narrow || inline_sketch_hdr);
    apply_btn_mode(btn_undo_, "Undo", compact_w || inline_sketch_hdr);
    apply_btn_mode(btn_redo_, "Redo", compact_w || inline_sketch_hdr);
    apply_btn_mode(btn_tree_toggle_, "Tree", compact_w || inline_sketch_hdr);
    apply_btn_mode(btn_measure_mode_, "Measure", compact_w || inline_sketch_hdr);
    apply_btn_mode(btn_more_menu_, "", true);

    // Use !isHidden() instead of isVisible() so pre-show layout (--example 0/1/2: T11) computes full utilBar width!
    int util_w = 12;
    int vis_util = 0;
    for (QPushButton* b : {btn_undo_, btn_redo_, btn_tree_toggle_, btn_measure_mode_, btn_more_menu_}) {
        if (b->isHidden()) continue;
        util_w += std::max(b->minimumWidth(), b->sizeHint().width());
        ++vis_util;
    }
    if (vis_util > 1) util_w += (vis_util - 1) * 4;
    util_w = std::min(util_w, w - 2 * m - 110);
    lbl_doc_title_->setVisible(!inline_sketch_hdr);
    const int top_w = inline_sketch_hdr
        ? 56
        : std::min(narrow ? (w - 2 * m - util_w - 6) : 280, w - 2 * m - util_w - 6);
    top_bar_->setGeometry(m, m, std::max(56, top_w), 52);
    if (!inline_sketch_hdr) {
        const QString full_doc = QString::fromStdString(session_.display_name()) + (session_.is_dirty() ? "*" : "");
        const int avail_title_w = std::max(36, top_bar_->width() - btn_file_menu_->minimumWidth() - 24);
        const QFontMetrics tfm(lbl_doc_title_->font());
        lbl_doc_title_->setText(tfm.elidedText(full_doc, Qt::ElideRight, avail_title_w));
        lbl_doc_title_->setAccessibleName("Document Title: " + full_doc);
    }
    util_bar_->setGeometry(w - m - util_w, m, util_w, 52);
    top_bar_->setVisible(true);
    util_bar_->setVisible(true);

    // Track free canvas bounds for off-axis part & sketch refit (E4 / R7 / R8 / J11 / K9)
    int free_left = m;
    int free_right = w - m;
    int free_top = m + 52 + 6;
    int free_bottom = h - m - 52 - 6;

    // 1b. Autosave Recovery Banner placed FIRST and reserves free_top so it NEVER covers Tree, Pattern, Mirror, or Revolve (S12!)
    if (recovery_banner_->isVisible()) {
        const int rw = std::min(w - 2 * m, 520);
        const int rh = 52;
        recovery_banner_->setGeometry((w - rw) / 2, free_top, rw, rh);
        recovery_banner_->raise();
        free_top = recovery_banner_->geometry().bottom() + 6;
    }

    // 2. Bottom primary bar: either sketchBar OR contextBar (never both at once!)
    const bool feat_panel_open = any_feature_panel_visible();
    const bool hide_bottom_bar = (op_mode_ != OpMode::None) || numpad_open_ || measure_mode_ || feat_panel_open;

    if (in_sketch && !hide_bottom_bar) {
        context_bar_->setVisible(false);

        const bool sketch_icon_only = (w < 780);
        apply_btn_mode(btn_tool_line_, "Line", sketch_icon_only);
        apply_btn_mode(btn_tool_rect_, "Rectangle", sketch_icon_only);
        apply_btn_mode(btn_tool_circle_, "Circle", sketch_icon_only);
        apply_btn_mode(btn_sketch_constraints_, "Constraints", sketch_icon_only);
        apply_btn_mode(btn_sketch_more_, "More", sketch_icon_only);
        apply_btn_mode(btn_sketch_extrude_, "Extrude", sketch_icon_only);
        apply_btn_mode(btn_sketch_cut_, "Cut", sketch_icon_only);

        int sb_need = 10 + 6 * 3;
        for (QPushButton* b : {btn_tool_line_, btn_tool_rect_, btn_tool_circle_, btn_sketch_constraints_, btn_sketch_more_, btn_sketch_extrude_, btn_sketch_cut_}) {
            sb_need += std::max(b->minimumWidth(), b->sizeHint().width());
        }
        const int sb_w = std::min(w - 2 * m, std::max(sb_need, sketch_icon_only ? 334 : 660));
        sketch_bar_->setGeometry((w - sb_w) / 2, h - m - 52, sb_w, 52);
        sketch_bar_->setVisible(true);

        // Sketch Header Bar (DOF + Gap + Cancel): inline in top row on short landscape (740x360: R8!) so part is unobstructed
        if (inline_sketch_hdr) {
            const int hx = top_bar_->geometry().right() + 6;
            const int hw = std::max(180, util_bar_->geometry().left() - hx - 6);
            sketch_header_bar_->setGeometry(hx, m, hw, 52);
            sketch_header_bar_->setVisible(true);
        } else {
            const int sh_w = std::min(w - 2 * m, 520);
            sketch_header_bar_->setGeometry((w - sh_w) / 2, free_top, sh_w, 52);
            sketch_header_bar_->setVisible(true);
            free_top += 56;
        }

        const bool show_con = btn_sketch_constraints_ && btn_sketch_constraints_->property("accent").toBool();
        if (constraint_bar_) constraint_bar_->setVisible(show_con);
        if (constraint_bar_ && show_con) {
            sketch_param_bar_->setVisible(false);
            // T8: Responsive column count so constraint buttons NEVER clip or overlap on 360x640 / 390x844!
            const int target_cols = (w < 520) ? 3 : ((w < 740) ? 4 : 7);
            if (constraint_grid_ && target_cols != last_constraint_cols_) {
                while (constraint_grid_->count() > 0) constraint_grid_->takeAt(0);
                for (int i = 0; i < static_cast<int>(constraint_btns_.size()); ++i) {
                    constraint_grid_->addWidget(constraint_btns_[i], i / target_cols, i % target_cols);
                }
                last_constraint_cols_ = target_cols;
            }
            const int rows = (static_cast<int>(constraint_btns_.size()) + target_cols - 1) / target_cols;
            const int ideal_h = rows * 48 + 18;
            const int max_cb_h = std::max(108, sketch_bar_->y() - free_top - 12);
            const int cb_h = std::min(ideal_h, std::min(max_cb_h, 256));
            const int cb_w = (target_cols == 7) ? std::min(w - 2 * m, 720) : (w - 2 * m);
            constraint_bar_->setGeometry((w - cb_w) / 2, sketch_bar_->y() - 6 - cb_h, cb_w, cb_h);
            constraint_bar_->raise();
            free_bottom = constraint_bar_->y() - 6;
        } else {
            // T12: Show sketchParamBar ONLY for tools that actually have parameter fields (hide for Trim/Select/DeleteEnt)!
            const bool tool_has_params = (viewport_->sketch_tool == SketchToolKind::Rect ||
                                          viewport_->sketch_tool == SketchToolKind::Circle ||
                                          viewport_->sketch_tool == SketchToolKind::Line ||
                                          viewport_->sketch_tool == SketchToolKind::Slot ||
                                          viewport_->sketch_tool == SketchToolKind::Arc);
            if (tool_has_params) {
                const bool stack_param = (w < 540) && (viewport_->sketch_tool == SketchToolKind::Rect ||
                                                     viewport_->sketch_tool == SketchToolKind::Circle ||
                                                     viewport_->sketch_tool == SketchToolKind::Slot);
                sketch_param_layout_->setDirection(stack_param ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
                apply_btn_mode(btn_sketch_param_apply_, "Apply", false);
                const int sp_h = stack_param ? 102 : 54;
                const int sp_need = std::max(340, sketch_param_bar_->sizeHint().width() + 14);
                const int sp_w = std::min(w - 2 * m, stack_param ? (w - 2 * m) : sp_need);
                sketch_param_bar_->setGeometry((w - sp_w) / 2, h - m - 52 - 6 - sp_h, sp_w, sp_h);
                sketch_param_bar_->setVisible(true);
                free_bottom = sketch_param_bar_->y() - 6;
            } else {
                sketch_param_bar_->setVisible(false);
                free_bottom = sketch_bar_->y() - 6;
            }
        }
    } else {
        sketch_bar_->setVisible(false);
        sketch_header_bar_->setVisible(false);
        sketch_param_bar_->setVisible(false);
        sketch_more_menu_->setVisible(false);
        if (constraint_bar_) constraint_bar_->setVisible(false);

        if (!hide_bottom_bar && !session_.is_empty()) {
            const bool dock_tree = tree_open_ && (w >= 760);
            const int drawer_w = dock_tree ? std::clamp(static_cast<int>(w * 0.34), 290, 340) : 0;
            const int avail_l = dock_tree ? (m + drawer_w + 8) : m;
            const int avail_w = std::max(160, (w - m) - avail_l);

            // Show feature pattern/mirror shortcuts on contextBar when there is room (tablet/desktop >= 680px)
            int vis_nbtn = 0;
            for (auto& cb : ctx_buttons_) {
                const QString on = cb.btn->objectName();
                const bool extra_feat_btn = (on == "btnCtxLinear" || on == "btnCtxCircular" || on == "btnCtxMirror");
                const bool show_btn = !extra_feat_btn || (avail_w >= 680);
                cb.btn->setVisible(show_btn);
                if (show_btn) ++vis_nbtn;
            }
            // First try whole-word labels; if total width exceeds avail_w, switch icon buttons to icon-only (R6 & R9)
            int full_sum = 12 + std::max(0, vis_nbtn - 1) * 4;
            for (auto& cb : ctx_buttons_) {
                if (cb.btn->isHidden()) continue;
                apply_btn_mode(cb.btn, cb.full_label, false);
                full_sum += std::max(cb.btn->minimumWidth(), cb.btn->sizeHint().width());
            }
            const bool ctx_icon_only = (full_sum > avail_w);
            int cur_sum = 12 + std::max(0, vis_nbtn - 1) * 4;
            for (auto& cb : ctx_buttons_) {
                if (cb.btn->isHidden()) continue;
                apply_btn_mode(cb.btn, cb.full_label, ctx_icon_only);
                cur_sum += std::max(cb.btn->minimumWidth(), cb.btn->sizeHint().width());
            }
            const int cw = std::min(avail_w, std::max(100, cur_sum));
            int cx = avail_l + std::max(0, (avail_w - cw) / 2);
            if (cx + cw > w - m) cx = w - m - cw;
            context_bar_->setGeometry(cx, h - m - 52, cw, 52);
            context_bar_->setVisible(true);
        } else {
            context_bar_->setVisible(false);
        }
    }

    // 3. Measure panel (bottom-center)
    if (measure_mode_) {
        const int mw = std::min(w - 2 * m, 520);
        const int mh = 60;
        measure_panel_->setGeometry((w - mw) / 2, h - m - mh, mw, mh);
        measure_panel_->setVisible(true);
        free_bottom = measure_panel_->y() - 6;
    } else {
        measure_panel_->setVisible(false);
    }

    // 4. Operation Panel / Part B Feature Panels + Touch Numpad (zero overlap across all 11 sizes!)
    QFrame* active_fp = nullptr;
    if (linear_pattern_panel_ && linear_pattern_panel_->isVisible()) active_fp = linear_pattern_panel_;
    else if (circular_pattern_panel_ && circular_pattern_panel_->isVisible()) active_fp = circular_pattern_panel_;
    else if (mirror_panel_ && mirror_panel_->isVisible()) active_fp = mirror_panel_;
    else if (revolve_panel_ && revolve_panel_->isVisible()) active_fp = revolve_panel_;

    const bool op_has_extra_row = cut_mode_row_->isVisible();
    if (active_fp) {
        const int ideal_h = (active_fp == linear_pattern_panel_) ? 470 : ((active_fp == mirror_panel_) ? 420 : ((active_fp == circular_pattern_panel_) ? 370 : 280));
        if (w >= 760) {
            const int pw = std::clamp(static_cast<int>(w * 0.34), 320, 380);
            const int ph = std::min(ideal_h, std::max(180, h - free_top - m));
            active_fp->setGeometry(m, free_top, pw, ph);
            active_fp->raise();
            free_left = m + pw + 8;
            if (numpad_open_) {
                const int np_w = 276, np_h = 204;
                numpad_panel_->setGeometry(w - m - np_w, h - m - np_h, np_w, np_h);
                numpad_panel_->raise();
            }
        } else if (numpad_open_) {
            const int np_w = 276, np_h = 204;
            if (short_h) {
                const int pw = std::max(180, w - 2 * m - np_w - 8);
                const int ph = std::max(140, h - free_top - m);
                active_fp->setGeometry(m, free_top, pw, ph);
                numpad_panel_->setGeometry(w - m - np_w, h - m - np_h, np_w, np_h);
            } else {
                numpad_panel_->setGeometry((w - np_w) / 2, h - m - np_h, np_w, np_h);
                const int avail_h = std::max(140, numpad_panel_->y() - free_top - 8);
                const int ph = std::min(ideal_h, avail_h);
                active_fp->setGeometry(m, numpad_panel_->y() - 8 - ph, w - 2 * m, ph);
            }
            active_fp->raise();
            numpad_panel_->raise();
            free_bottom = std::min(free_bottom, active_fp->y() - 8);
        } else {
            const int pw = w - 2 * m;
            const int max_ph = std::max(140, h - free_top - m - (short_h ? 24 : 120));
            const int ph = std::min(ideal_h, max_ph);
            active_fp->setGeometry(m, h - m - ph, pw, ph);
            active_fp->raise();
            free_bottom = std::min(free_bottom, active_fp->y() - 8);
        }
    } else if (numpad_open_) {
        const int np_w = 276, np_h = 204;
        if (short_h && op_panel_->isVisible()) {
            const int op_w = std::min(380, w - 2 * m - np_w - 10);
            const int op_h = op_has_extra_row ? 142 : 96;
            op_panel_->setGeometry(m, h - m - op_h, op_w, op_h);
            numpad_panel_->setGeometry(w - m - np_w, h - m - np_h, np_w, np_h);
        } else {
            numpad_panel_->setGeometry((w - np_w) / 2, h - m - np_h, np_w, np_h);
            if (op_panel_->isVisible()) {
                const int op_w = std::min(w - 2 * m, 390);
                const int op_h = op_has_extra_row ? 142 : 96;
                op_panel_->setGeometry((w - op_w) / 2, numpad_panel_->y() - 8 - op_h, op_w, op_h);
            }
        }
        numpad_panel_->raise();
        if (op_panel_->isVisible()) op_panel_->raise();
        free_bottom = std::min(free_bottom, (op_panel_->isVisible() ? op_panel_->y() : numpad_panel_->y()) - 8);
    } else if (op_panel_->isVisible()) {
        const int op_w = std::min(w - 2 * m, 400);
        const int op_h = op_has_extra_row ? 142 : 96;
        op_panel_->setGeometry((w - op_w) / 2, h - m - op_h, op_w, op_h);
        op_panel_->raise();
        free_bottom = std::min(free_bottom, op_panel_->y() - 8);
    }

    // 5. Feature Tree Drawer (Side drawer on >=760px, bottom sheet on <760px so 600x960 never covers toolbars: R8!)
    if (feat_tools_grid_ && btn_linear_pattern_ && btn_circular_pattern_ && btn_mirror_feature_ && btn_datum_plane_) {
        const bool compact_tree_tools = (h < 500);
        feat_tools_grid_->removeWidget(btn_linear_pattern_);
        feat_tools_grid_->removeWidget(btn_circular_pattern_);
        feat_tools_grid_->removeWidget(btn_mirror_feature_);
        feat_tools_grid_->removeWidget(btn_datum_plane_);
        apply_btn_mode(btn_linear_pattern_, "Linear", compact_tree_tools);
        apply_btn_mode(btn_circular_pattern_, "Circular", compact_tree_tools);
        apply_btn_mode(btn_mirror_feature_, "Mirror", compact_tree_tools);
        apply_btn_mode(btn_datum_plane_, "Plane", compact_tree_tools);
        if (compact_tree_tools) {
            feat_tools_grid_->addWidget(btn_linear_pattern_, 0, 0);
            feat_tools_grid_->addWidget(btn_circular_pattern_, 0, 1);
            feat_tools_grid_->addWidget(btn_mirror_feature_, 0, 2);
            feat_tools_grid_->addWidget(btn_datum_plane_, 0, 3);
        } else {
            feat_tools_grid_->addWidget(btn_linear_pattern_, 0, 0);
            feat_tools_grid_->addWidget(btn_circular_pattern_, 0, 1);
            feat_tools_grid_->addWidget(btn_mirror_feature_, 1, 0);
            feat_tools_grid_->addWidget(btn_datum_plane_, 1, 1);
        }
    }
    if (tree_open_ && !in_sketch && !numpad_open_ && !feat_panel_open && op_mode_ == OpMode::None) {
        if (w < 760) {
            const int dw = w - 2 * m;
            const int max_dh = std::max(140, (context_bar_->isVisible() ? context_bar_->y() : (h - m)) - free_top - 16);
            const int dh = std::min(max_dh, std::min(340, std::max(200, static_cast<int>(h * 0.40))));
            const int dy = (context_bar_->isVisible() ? context_bar_->y() : (h - m)) - 8 - dh;
            inspector_drawer_->setGeometry(m, std::max(free_top, dy), dw, dh);
            free_bottom = std::min(free_bottom, inspector_drawer_->y() - 8);
        } else {
            const int dw = std::clamp(static_cast<int>(w * 0.34), 290, 340);
            const int dh = h - free_top - m;
            inspector_drawer_->setGeometry(m, free_top, dw, dh);
            free_left = m + dw + 8;
        }
        inspector_drawer_->setVisible(true);
        inspector_drawer_->raise();
    } else {
        inspector_drawer_->setVisible(false);
    }

    // 6. ViewCube (top-right, automatically hides if it would collide with any panel or crowd narrow phone with tree!)
    const int vc_w = 72, vc_h = 114;
    const QRect vc_rect(w - m - vc_w, std::max(m + 58, free_top), vc_w, vc_h);
    bool vc_ok = !short_h && !in_sketch && !numpad_open_ && !(narrow && tree_open_);
    if (vc_ok && inspector_drawer_->isVisible() && vc_rect.intersects(inspector_drawer_->geometry())) vc_ok = false;
    if (vc_ok && op_panel_->isVisible() && vc_rect.intersects(op_panel_->geometry())) vc_ok = false;
    if (vc_ok && active_fp && vc_rect.intersects(active_fp->geometry())) vc_ok = false;
    viewcube_wrap_->setGeometry(vc_rect);
    viewcube_wrap_->setVisible(vc_ok);

    // 7. Empty Part Start Card (centered in free canvas)
    const bool show_empty = session_.is_empty() && !in_sketch && !file_menu_->isVisible() && !examples_menu_->isVisible();
    if (show_empty) {
        const int ew = std::min(w - 2 * m, 370);
        const int eh = 152;
        empty_overlay_->setGeometry((w - ew) / 2, std::max(free_top + 8, (h - eh) / 2), ew, eh);
        empty_overlay_->setVisible(true);
    } else {
        empty_overlay_->setVisible(false);
    }

    // 8. Error Banner (never covers recoveryBanner or docked left drawer/panel!)
    if (error_frame_->isVisible()) {
        const int avail_ew = std::max(220, free_right - free_left);
        const int ew = std::min(avail_ew, 560);
        const int ex = free_left + std::max(0, (avail_ew - ew) / 2);
        const int ey = in_sketch ? (sketch_header_bar_->geometry().bottom() + 6) : free_top;
        error_frame_->setGeometry(ex, ey, ew, 58);
        error_frame_->raise();
    }

    // 9. Popover menus (opaque, scrollable, & multi-column on short screens so buttons NEVER stack: R8, T9, T10)
    if (file_menu_->isVisible()) {
        const bool two_col = (h < 520 && w >= 420);
        if (file_menu_grid_) {
            while (file_menu_grid_->count() > 0) file_menu_grid_->takeAt(0);
            const int cols = two_col ? 2 : 1;
            for (int i = 0; i < static_cast<int>(file_menu_btns_.size()); ++i) {
                file_menu_grid_->addWidget(file_menu_btns_[i], i / cols, i % cols);
            }
        }
        const int fw = std::min(w - 2 * m, two_col ? 376 : 240);
        const int max_fh = std::max(140, h - 2 * m - 58);
        const int rows = two_col ? ((static_cast<int>(file_menu_btns_.size()) + 1) / 2) : static_cast<int>(file_menu_btns_.size());
        const int ideal_fh = rows * 48 + 48;
        const int fh = std::min(max_fh, ideal_fh);
        file_menu_->setGeometry(m, m + 58, fw, fh);
        file_menu_->raise();
    }
    if (examples_menu_->isVisible()) {
        const int ew = std::min(w - 2 * m, 250);
        const int eh = std::min(h - 2 * m, 260);
        examples_menu_->setGeometry((w - ew) / 2, std::max(m, (h - eh) / 2), ew, eh);
        examples_menu_->raise();
    }
    if (studio_menu_->isVisible()) {
        const int sw = std::min(w - 2 * m, 224);
        const int sh = std::min(h - 2 * m - 58, 220);
        studio_menu_->setGeometry(w - m - sw, m + 58, sw, sh);
        studio_menu_->raise();
    }
    if (sketch_more_menu_->isVisible()) {
        const int mw = std::min(w - 2 * m, 360);
        const int bottom_anchor = sketch_param_bar_->isVisible() ? sketch_param_bar_->y() : sketch_bar_->y();
        const int avail_h = std::max(120, bottom_anchor - free_top - 8);
        const int mh = std::min(avail_h, 232);
        sketch_more_menu_->setGeometry((w - mw) / 2, std::max(free_top, bottom_anchor - mh - 6), mw, mh);
        sketch_more_menu_->raise();
    }

    // 10. Refit 3D viewport camera into unobstructed free canvas rectangle (E4 / R7 / R8 / J11 / K9)!
    const QRect free_rc(free_left, free_top, std::max(80, free_right - free_left), std::max(40, free_bottom - free_top));
    viewport_->set_free_canvas_rect(free_rc);
}

// ---------------------------------------------------------------------------
// Events & Keyboard Shortcuts (J12 & D7)
// ---------------------------------------------------------------------------
void StudioWindow::showEvent(QShowEvent* e) {
    QMainWindow::showEvent(e);
    update_hud_layout();
    QTimer::singleShot(0, this, [this]() { update_hud_layout(); });
}

void StudioWindow::resizeEvent(QResizeEvent* e) {
    QMainWindow::resizeEvent(e);
    update_hud_layout();
}

void StudioWindow::closeEvent(QCloseEvent* e) {
    if (!confirm_discard_unsaved()) {
        e->ignore();
        return;
    }
    e->accept();
}

void StudioWindow::keyPressEvent(QKeyEvent* e) {
    const auto mods = e->modifiers();
    const int k = e->key();

    if (k == Qt::Key_Escape) {
        if (numpad_open_) { close_numpad(); return; }
        if (any_feature_panel_visible()) { close_feature_panels(); return; }
        if (op_mode_ != OpMode::None) { cancel_op(); return; }
        if (file_menu_->isVisible() || studio_menu_->isVisible() || examples_menu_->isVisible() || sketch_more_menu_->isVisible()) {
            file_menu_->setVisible(false);
            studio_menu_->setVisible(false);
            examples_menu_->setVisible(false);
            sketch_more_menu_->setVisible(false);
            update_hud_layout();
            return;
        }
        if (constraint_bar_ && constraint_bar_->isVisible()) {
            btn_sketch_constraints_->setProperty("accent", false);
            constraint_bar_->setVisible(false);
            apply_theme();
            update_hud_layout();
            return;
        }
        if (measure_mode_) { toggle_measure_mode(false); return; }
        if (viewport_->sketch_mode) { exit_sketch_mode(); return; }
        if (!selected_refs_.empty()) { multi_select_mode_ = false; clear_selection(); return; }
        if (tree_open_) { tree_open_ = false; update_hud_layout(); return; }
        return;
    }

    if ((mods & Qt::ControlModifier) && k == Qt::Key_Z) {
        if (viewport_->sketch_mode) {
            if (mods & Qt::ShiftModifier) sketch_redo();
            else sketch_undo();
            return;
        }
        if (mods & Qt::ShiftModifier) {
            if (session_.redo()) { sync_viewport_from_session(false); schedule_autosave(); show_toast("Redo"); }
        } else {
            if (session_.undo()) { sync_viewport_from_session(false); schedule_autosave(); show_toast("Undo"); }
        }
        return;
    }
    if ((mods & Qt::ControlModifier) && k == Qt::Key_Y) {
        if (viewport_->sketch_mode) {
            sketch_redo();
            return;
        }
        if (session_.redo()) { sync_viewport_from_session(false); schedule_autosave(); show_toast("Redo"); }
        return;
    }
    if ((mods & Qt::ControlModifier) && k == Qt::Key_S) {
        if (mods & Qt::ShiftModifier) action_save_as();
        else action_save_file();
        return;
    }
    if ((mods & Qt::ControlModifier) && k == Qt::Key_N) {
        action_new_part();
        return;
    }
    if ((mods & Qt::ControlModifier) && k == Qt::Key_O) {
        action_open_file();
        return;
    }
    if (k == Qt::Key_Delete) {
        if (viewport_->sketch_mode && active_sketch_ent_id_ != 0) {
            const auto snapshot = active_sketch_;
            if (sketch_delete_entity(active_sketch_, active_sketch_ent_id_)) {
                sketch_undo_stack_.push_back(snapshot);
                sketch_redo_stack_.clear();
                active_sketch_ent_id_ = active_sketch_.entities.empty() ? 0 : active_sketch_.entities.back().id;
                refresh_sketch_ui();
            }
            return;
        }
        if (selected_tree_feature_id_ != 0) {
            session_.delete_feature(selected_tree_feature_id_);
            selected_tree_feature_id_ = 0;
            sync_viewport_from_session(false);
            schedule_autosave();
            return;
        }
    }

    QMainWindow::keyPressEvent(e);
}

// ---------------------------------------------------------------------------
// Read-only Inspection API & CLI helpers
// ---------------------------------------------------------------------------
void StudioWindow::open_feature_tree(bool open) {
    tree_open_ = open;
    update_hud_layout();
}

void StudioWindow::load_example_part(int idx) {
    session_.load_example(idx);
    sync_viewport_from_session(true);
}

DisplayedShapeMetrics StudioWindow::inspect_displayed_shape() const {
    DisplayedShapeMetrics m;
#ifdef TCAD_HAS_OCCT
    const auto& oc = session_.outcome();
    m.has_occt_shape = oc.has_shape;
    m.valid = oc.valid;
    m.volume_mm3 = oc.volume_mm3;
    m.area_mm2 = oc.area_mm2;
    m.solid_count = oc.solid_count;
    m.face_count = oc.face_count;
    m.cylindrical_face_count = oc.cylindrical_face_count;
    m.planar_face_count = oc.planar_face_count;
    m.edge_count = oc.edge_count;
    for (int k = 0; k < 3; ++k) { m.bbox_min[k] = oc.bbox_min[k]; m.bbox_max[k] = oc.bbox_max[k]; }
#endif
    return m;
}

std::optional<QPoint> StudioWindow::project_world_to_viewport(double x, double y, double z) const {
    return viewport_->project_world_point({x, y, z});
}

std::optional<QPoint> StudioWindow::project_sketch_to_viewport(double u, double v) const {
    return viewport_->project_sketch_point({u, v});
}

HandleScreenPos StudioWindow::inspect_active_handle() const {
    HandleScreenPos h;
    h.visible = viewport_->handle.visible;
    h.base_px = viewport_->handle.base_px.toPoint();
    h.tip_px = viewport_->handle.tip_px.toPoint();
    h.base_world[0] = viewport_->handle.base_world.x;
    h.base_world[1] = viewport_->handle.base_world.y;
    h.base_world[2] = viewport_->handle.base_world.z;
    h.normal_world[0] = viewport_->handle.normal_world.x;
    h.normal_world[1] = viewport_->handle.normal_world.y;
    h.normal_world[2] = viewport_->handle.normal_world.z;
    return h;
}

// ---------------------------------------------------------------------------
// studio_window_api.hpp free functions
// ---------------------------------------------------------------------------
QMainWindow* create_studio_window(bool start_empty) {
    return new StudioWindow(start_empty);
}

DisplayedShapeMetrics inspect_displayed_shape(QMainWindow* win) {
    if (auto* sw = dynamic_cast<StudioWindow*>(win)) return sw->inspect_displayed_shape();
    return {};
}

std::optional<QPoint> project_world_to_viewport(QMainWindow* win, double x, double y, double z) {
    if (auto* sw = dynamic_cast<StudioWindow*>(win)) return sw->project_world_to_viewport(x, y, z);
    return std::nullopt;
}

std::optional<QPoint> project_sketch_to_viewport(QMainWindow* win, double u, double v) {
    if (auto* sw = dynamic_cast<StudioWindow*>(win)) return sw->project_sketch_to_viewport(u, v);
    return std::nullopt;
}

HandleScreenPos inspect_active_handle(QMainWindow* win) {
    if (auto* sw = dynamic_cast<StudioWindow*>(win)) return sw->inspect_active_handle();
    return {};
}

void set_test_file_dialog_queue(const QStringList& paths) { g_test_file_queue = paths; }
void clear_test_file_dialog_queue() { g_test_file_queue.clear(); }
void set_test_messagebox_auto_button(int std_button) { g_test_msgbox_btn = std_button; }
int last_test_messagebox_count() { return g_test_msgbox_count; }
void reset_test_messagebox_count() { g_test_msgbox_count = 0; }

} // namespace tcad_studio
