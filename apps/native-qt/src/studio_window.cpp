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
            viewport_->reset_sketch_interaction();
            if (!active_sketch_.entities.empty()) {
                sketch_delete_entity(active_sketch_, active_sketch_.entities.back().id);
                active_sketch_ent_id_ = active_sketch_.entities.empty() ? 0 : active_sketch_.entities.back().id;
                refresh_sketch_ui();
            }
            return;
        }
        if (session_.undo()) { sync_viewport_from_session(false); schedule_autosave(); show_toast("Undo"); }
    });
    btn_redo_ = make_btn("Redo", "btnRedo", "Redo", util_bar_, "icon_redo_128.png");
    connect(btn_redo_, &QPushButton::clicked, this, [this]() {
        if (session_.redo()) { sync_viewport_from_session(false); schedule_autosave(); show_toast("Redo"); }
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
        rebuild_feature_tree();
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

    // 8. Error Banner (never disappears silently on errors)
    error_frame_ = new QFrame(viewport_);
    error_frame_->setObjectName("errorFrame");
    auto* erfl = new QHBoxLayout(error_frame_);
    erfl->setContentsMargins(12, 6, 8, 6);
    erfl->setSpacing(8);
    lbl_error_banner_ = make_lbl("", "lblErrorBanner", error_frame_, true);
    lbl_error_banner_->setAccessibleName("Error Message");
    lbl_error_banner_->setWordWrap(true);
    auto* btn_err_ok = make_btn("OK", "btnDismissError", "Dismiss Error", error_frame_);
    connect(btn_err_ok, &QPushButton::clicked, this, [this]() { clear_error(); });
    erfl->addWidget(lbl_error_banner_, 1);
    erfl->addWidget(btn_err_ok);
    error_frame_->setVisible(false);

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
    rpl->addWidget(make_lbl("W", nullptr, rect_param_group_));
    edit_sketch_w_ = make_edit("60", "editSketchW", "Rectangle Width", rect_param_group_, 46);
    rpl->addWidget(edit_sketch_w_, 1);
    rpl->addWidget(make_lbl("H", nullptr, rect_param_group_));
    edit_sketch_h_ = make_edit("40", "editSketchH", "Rectangle Height", rect_param_group_, 46);
    rpl->addWidget(edit_sketch_h_, 1);
    rpl->addWidget(make_lbl("X", nullptr, rect_param_group_));
    edit_sketch_x_ = make_edit("0", "editSketchX", "Rectangle Origin X", rect_param_group_, 40);
    rpl->addWidget(edit_sketch_x_, 1);
    rpl->addWidget(make_lbl("Y", nullptr, rect_param_group_));
    edit_sketch_y_ = make_edit("0", "editSketchY", "Rectangle Origin Y", rect_param_group_, 40);
    rpl->addWidget(edit_sketch_y_, 1);

    // Circle params
    circle_param_group_ = new QWidget(sketch_param_bar_);
    auto* cpl = new QHBoxLayout(circle_param_group_);
    cpl->setContentsMargins(0, 0, 0, 0);
    cpl->setSpacing(4);
    cpl->addWidget(make_lbl("Dia", nullptr, circle_param_group_));
    edit_circle_dia_ = make_edit("10", "editCircleDia", "Circle Diameter", circle_param_group_, 48);
    cpl->addWidget(edit_circle_dia_, 1);
    cpl->addWidget(make_lbl("X", nullptr, circle_param_group_));
    edit_circle_x_ = make_edit("20", "editCircleX", "Circle Center X", circle_param_group_, 44);
    cpl->addWidget(edit_circle_x_, 1);
    cpl->addWidget(make_lbl("Y", nullptr, circle_param_group_));
    edit_circle_y_ = make_edit("20", "editCircleY", "Circle Center Y", circle_param_group_, 44);
    cpl->addWidget(edit_circle_y_, 1);

    // Line params
    line_param_group_ = new QWidget(sketch_param_bar_);
    auto* lpl = new QHBoxLayout(line_param_group_);
    lpl->setContentsMargins(0, 0, 0, 0);
    lpl->setSpacing(4);
    lpl->addWidget(make_lbl("Length", nullptr, line_param_group_));
    edit_line_len_ = make_edit("30", "editLineLen", "Line Length", line_param_group_, 60);
    lpl->addWidget(edit_line_len_, 1);

    // Slot params
    slot_param_group_ = new QWidget(sketch_param_bar_);
    auto* slpl = new QHBoxLayout(slot_param_group_);
    slpl->setContentsMargins(0, 0, 0, 0);
    slpl->setSpacing(4);
    slpl->addWidget(make_lbl("Center Dist", nullptr, slot_param_group_));
    edit_slot_len_ = make_edit("40", "editSlotLen", "Slot Center Distance", slot_param_group_, 52);
    slpl->addWidget(edit_slot_len_, 1);
    slpl->addWidget(make_lbl("Radius", nullptr, slot_param_group_));
    edit_slot_rad_ = make_edit("6", "editSlotRad", "Slot Radius", slot_param_group_, 48);
    slpl->addWidget(edit_slot_rad_, 1);

    // Arc params (T12: useful arc radius field instead of empty box!)
    arc_param_group_ = new QWidget(sketch_param_bar_);
    auto* apl = new QHBoxLayout(arc_param_group_);
    apl->setContentsMargins(0, 0, 0, 0);
    apl->setSpacing(4);
    apl->addWidget(make_lbl("Arc Radius", nullptr, arc_param_group_));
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
        if (eid != 0 && sketch_toggle_construction(active_sketch_, eid)) {
            refresh_sketch_ui();
        }
    });
    add_sm_tool("Select", "btnToolSelect", "icon_multi.svg", 1, 1, [this]() { set_sketch_tool(SketchToolKind::Select); });
    add_sm_tool("Revolve", "btnSketchRevolve", "icon_revolve_128.png", 1, 2, [this]() {
        refresh_sketch_ui();
        if (active_sketch_summary_.has_open_profile || active_sketch_summary_.closed_loop_count == 0) {
            show_error("Cannot revolve: sketch has no closed profile");
            return;
        }
        start_op(OpMode::Revolve, "Revolve Angle (deg)", 360.0);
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
        if (eid != 0 && sketch_delete_entity(active_sketch_, eid)) {
            selected_sketch_ent_ids_.clear();
            active_sketch_ent_id_ = active_sketch_.entities.empty() ? 0 : active_sketch_.entities.back().id;
            refresh_sketch_ui();
        }
    });
    add_sm_tool("Clear All", "btnSketchClearAll", "", 3, 1, [this]() {
        viewport_->reset_sketch_interaction();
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
    connect(btn_op_cut_blind_, &QPushButton::clicked, this, [this]() {
        cut_through_ = false;
        btn_op_cut_blind_->setProperty("accent", true);
        btn_op_cut_through_->setProperty("accent", false);
        edit_op_value_->setEnabled(true);
        apply_theme();
    });
    connect(btn_op_cut_through_, &QPushButton::clicked, this, [this]() {
        cut_through_ = true;
        btn_op_cut_blind_->setProperty("accent", false);
        btn_op_cut_through_->setProperty("accent", true);
        edit_op_value_->setEnabled(false);
        apply_theme();
    });
    cml->addWidget(btn_op_cut_blind_, 1);
    cml->addWidget(btn_op_cut_through_, 1);
    opl->addWidget(cut_mode_row_);
    cut_mode_row_->setVisible(false);

    mirror_mode_row_ = new QWidget(op_panel_);
    auto* mml = new QHBoxLayout(mirror_mode_row_);
    mml->setContentsMargins(0, 0, 0, 0);
    mml->setSpacing(6);
    btn_op_mirror_feat_ = make_btn("Feature", "btnOpMirrorFeat", "Mirror Feature", mirror_mode_row_);
    btn_op_mirror_body_ = make_btn("Whole Body", "btnOpMirrorBody", "Mirror Whole Body", mirror_mode_row_);
    connect(btn_op_mirror_feat_, &QPushButton::clicked, this, [this]() {
        mirror_body_mode_ = false;
        btn_op_mirror_feat_->setProperty("accent", true);
        btn_op_mirror_body_->setProperty("accent", false);
        apply_theme();
    });
    connect(btn_op_mirror_body_, &QPushButton::clicked, this, [this]() {
        mirror_body_mode_ = true;
        btn_op_mirror_feat_->setProperty("accent", false);
        btn_op_mirror_body_->setProperty("accent", true);
        apply_theme();
    });
    mml->addWidget(btn_op_mirror_feat_, 1);
    mml->addWidget(btn_op_mirror_body_, 1);
    opl->addWidget(mirror_mode_row_);
    mirror_mode_row_->setVisible(false);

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

    // 18. Feature Tree Drawer (Plain language; Edit, Sketch, Suppress, Delete per feature)
    inspector_drawer_ = new QFrame(viewport_);
    inspector_drawer_->setObjectName("inspectorDrawer");
    inspector_drawer_->setAccessibleName("Feature Tree");
    auto* idl = new QVBoxLayout(inspector_drawer_);
    idl->setContentsMargins(10, 10, 10, 10);
    idl->setSpacing(8);

    auto* id_hdr = new QHBoxLayout();
    id_hdr->addWidget(make_lbl("Feature Tree", "lblTreeTitle", inspector_drawer_, true), 1);
    auto* btn_tree_close = make_btn("Close", "btnTreeClose", "Close Feature Tree", inspector_drawer_);
    connect(btn_tree_close, &QPushButton::clicked, this, [this]() {
        tree_open_ = false;
        update_hud_layout();
    });
    id_hdr->addWidget(btn_tree_close);
    idl->addLayout(id_hdr);

    lbl_part_metrics_ = make_lbl("Empty part", "lblPartMetrics", inspector_drawer_);
    lbl_part_metrics_->setWordWrap(true);
    idl->addWidget(lbl_part_metrics_);

    lbl_diagnostics_ = make_lbl("", "lblDiagnostics", inspector_drawer_);
    lbl_diagnostics_->setWordWrap(true);
    lbl_diagnostics_->setVisible(false);
    idl->addWidget(lbl_diagnostics_);

    // Part B 3D Feature Tools Row (Linear Pattern, Circular Pattern, Mirror, Datum Plane)
    auto* feat_tools_row = new QHBoxLayout();
    feat_tools_row->setSpacing(4);
    btn_linear_pattern_ = make_btn("", "btnLinearPattern", "Linear Pattern", inspector_drawer_, "icon_pattern_linear.svg");
    btn_circular_pattern_ = make_btn("", "btnCircularPattern", "Circular Pattern", inspector_drawer_, "icon_pattern_circular.svg");
    btn_mirror_feature_ = make_btn("", "btnMirrorFeature", "Mirror", inspector_drawer_, "icon_mirror.svg");
    btn_datum_plane_ = make_btn("", "btnDatumPlane", "Offset Datum Plane", inspector_drawer_, "icon_plane.svg");
    connect(btn_linear_pattern_, &QPushButton::clicked, this, [this]() {
        pattern_target_fid_ = default_pattern_target_id();
        if (pattern_target_fid_ == 0) { show_error("Create a feature before adding a linear pattern"); return; }
        start_op(OpMode::LinearPattern, "Linear Pattern (cx,cy,sx,sy)", 0.0);
        edit_op_value_->setText("2,1,20,0");
        edit_op_value_->selectAll();
    });
    connect(btn_circular_pattern_, &QPushButton::clicked, this, [this]() {
        pattern_target_fid_ = default_pattern_target_id();
        if (pattern_target_fid_ == 0) { show_error("Create a feature before adding a circular pattern"); return; }
        start_op(OpMode::CircularPattern, "Circular Pattern Count", 6.0);
    });
    connect(btn_mirror_feature_, &QPushButton::clicked, this, [this]() {
        if (session_.is_empty()) { show_error("Create a solid before mirroring"); return; }
        pattern_target_fid_ = default_pattern_target_id();
        mirror_body_mode_ = false;
        mirror_plane_choice_ = "YZ";
        start_op(OpMode::Mirror, "Mirror Plane (YZ, XZ, XY)", 0.0);
        edit_op_value_->setText("YZ");
        edit_op_value_->selectAll();
    });
    connect(btn_datum_plane_, &QPushButton::clicked, this, [this]() {
        start_op(OpMode::DatumPlane, "Datum Plane Offset (mm)", 15.0);
    });
    feat_tools_row->addWidget(btn_linear_pattern_, 1);
    feat_tools_row->addWidget(btn_circular_pattern_, 1);
    feat_tools_row->addWidget(btn_mirror_feature_, 1);
    feat_tools_row->addWidget(btn_datum_plane_, 1);
    idl->addLayout(feat_tools_row);

    lbl_rollback_ = make_lbl("History: 0 / 0", "lblRollback", inspector_drawer_);
    idl->addWidget(lbl_rollback_);
    slider_rollback_ = new QSlider(Qt::Horizontal, inspector_drawer_);
    slider_rollback_->setObjectName("sliderRollback");
    slider_rollback_->setAccessibleName("History Rollback");
    slider_rollback_->setMinimumHeight(32);
    connect(slider_rollback_, &QSlider::valueChanged, this, [this](int v) {
        session_.set_rollback(static_cast<std::size_t>(v));
        sync_viewport_from_session(false);
    });
    idl->addWidget(slider_rollback_);

    auto* scroll = new QScrollArea(inspector_drawer_);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    feat_list_container_ = new QWidget(scroll);
    feat_list_layout_ = new QVBoxLayout(feat_list_container_);
    feat_list_layout_->setContentsMargins(0, 0, 2, 0);
    feat_list_layout_->setSpacing(6);
    scroll->setWidget(feat_list_container_);
    idl->addWidget(scroll, 1);
    inspector_drawer_->setVisible(false);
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
        #constraintBar, #linearPatternPanel, #circularPatternPanel, #mirrorPanel, #revolvePanel {
            background: %1; border: 1px solid %3; border-radius: 14px;
        }
        QScrollArea, QScrollArea > QWidget > QWidget { background: transparent; border: none; }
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
        lbl_part_metrics_->setText(QString("Volume: %1 %2  |  Area: %3 %4")
            .arg(vol, 0, 'f', 2).arg(vu).arg(area, 0, 'f', 2).arg(au));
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
                                    f.type == tcad::FeatureType::DatumPlane);
        if (has_num_param) {
            const std::string en = "btnFeatEdit_" + std::to_string(fid);
            auto* be = make_btn("Edit", en.c_str(), QString("Edit Feature %1").arg(fid), card);
            connect(be, &QPushButton::clicked, this, [this, fid]() {
                selected_tree_feature_id_ = fid;
                const auto* fn = session_.doc().find_feature(fid);
                if (!fn) return;
                double cur = fn->height_or_depth;
                QString title = "Edit Depth (mm)";
                if (fn->type == tcad::FeatureType::CornerFillet) { cur = fn->radius; title = fn->as_chamfer ? "Edit Chamfer (mm)" : "Edit Fillet Radius (mm)"; }
                else if (fn->type == tcad::FeatureType::Shell) { cur = fn->wall_thickness; title = "Edit Wall Thickness (mm)"; }
                else if (fn->type == tcad::FeatureType::FaceOffset) { cur = fn->offset_mm; title = "Edit Push/Pull Offset (mm)"; }
                else if (fn->type == tcad::FeatureType::ThroughHole) { cur = fn->radius * 2.0; title = "Edit Hole Diameter (mm)"; }
                else if (fn->type == tcad::FeatureType::BaseRevolve || fn->type == tcad::FeatureType::SketchRevolve) { cur = fn->revolve_angle_deg; title = "Edit Revolve Angle (deg)"; }
                else if (fn->type == tcad::FeatureType::CircularPattern) { cur = static_cast<double>(fn->pattern_count); title = "Edit Circular Pattern Count"; }
                else if (fn->type == tcad::FeatureType::DatumPlane) { cur = fn->offset_mm; title = "Edit Plane Offset (mm)"; }
                edit_feature_id_ = fid;
                if (fn->type == tcad::FeatureType::LinearPattern) {
                    start_op(OpMode::EditLinearPattern, "Edit Linear Pattern (cx,cy,sx,sy)", 0.0);
                    edit_op_value_->setText(QString("%1,%2,%3,%4")
                        .arg(fn->pattern_count).arg(fn->pattern_count_y)
                        .arg(fn->pattern_spacing_mm, 0, 'g', 6).arg(fn->pattern_spacing_y_mm, 0, 'g', 6));
                    edit_op_value_->selectAll();
                } else {
                    start_op(OpMode::EditFeatureValue, title, cur);
                }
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
    viewport_->sketch_data = &active_sketch_;

    // Pre-select first entity into parameter bar so user can immediately edit e.g. width 60->70 (J4)
    if (!active_sketch_.entities.empty()) {
        const auto& e = active_sketch_.entities[0];
        active_sketch_ent_id_ = e.id;
        viewport_->selected_sketch_ent_id = e.id;
        if (e.kind == "Rect") {
            set_sketch_tool(SketchToolKind::Rect);
            edit_sketch_x_->setText(QString::number(e.dim_x, 'g', 6));
            edit_sketch_y_->setText(QString::number(e.dim_y, 'g', 6));
            edit_sketch_w_->setText(QString::number(e.dim_size, 'g', 6));
            edit_sketch_h_->setText(QString::number(e.dim_height, 'g', 6));
        } else if (e.kind == "Circle") {
            set_sketch_tool(SketchToolKind::Circle);
            edit_circle_dia_->setText(QString::number(e.radius * 2.0, 'g', 6));
            edit_circle_x_->setText(QString::number(e.dim_x, 'g', 6));
            edit_circle_y_->setText(QString::number(e.dim_y, 'g', 6));
        } else if (e.kind == "Slot") {
            set_sketch_tool(SketchToolKind::Slot);
            edit_slot_len_->setText(QString::number(e.dim_size > 0.0 ? e.dim_size : 40.0, 'g', 6));
            edit_slot_rad_->setText(QString::number(e.radius > 0.0 ? e.radius : 6.0, 'g', 6));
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
        const std::uint32_t lid = sketch_add_line(active_sketch_, a.x, a.y, b.x, b.y, 2.5);
        if (lid != 0) {
            active_sketch_ent_id_ = lid;
            viewport_->selected_sketch_ent_id = lid;
            edit_line_len_->setText(QString::number(std::hypot(b.x - a.x, b.y - a.y), 'f', 2));
            refresh_sketch_ui();
        }
    } else if (viewport_->sketch_tool == SketchToolKind::Rect) {
        const double x0 = std::min(a.x, b.x);
        const double y0 = std::min(a.y, b.y);
        const double rw = std::fabs(b.x - a.x);
        const double rh = std::fabs(b.y - a.y);
        if (rw >= 0.5 && rh >= 0.5) {
            const std::uint32_t rid = sketch_add_rect(active_sketch_, x0, y0, rw, rh, false, false);
            active_sketch_ent_id_ = rid;
            viewport_->selected_sketch_ent_id = rid;
            edit_sketch_x_->setText(QString::number(x0, 'f', 2));
            edit_sketch_y_->setText(QString::number(y0, 'f', 2));
            edit_sketch_w_->setText(QString::number(rw, 'f', 2));
            edit_sketch_h_->setText(QString::number(rh, 'f', 2));
            refresh_sketch_ui();
        }
    } else if (viewport_->sketch_tool == SketchToolKind::Circle) {
        const double r = std::hypot(b.x - a.x, b.y - a.y);
        if (r >= 0.5) {
            const std::uint32_t cid = sketch_add_circle(active_sketch_, a.x, a.y, r, false, false);
            active_sketch_ent_id_ = cid;
            viewport_->selected_sketch_ent_id = cid;
            edit_circle_dia_->setText(QString::number(2.0 * r, 'f', 2));
            edit_circle_x_->setText(QString::number(a.x, 'f', 2));
            edit_circle_y_->setText(QString::number(a.y, 'f', 2));
            refresh_sketch_ui();
        }
    } else if (viewport_->sketch_tool == SketchToolKind::Slot) {
        const double L = std::hypot(b.x - a.x, b.y - a.y);
        if (L >= 1.0) {
            const double rad = parse_number_expr(edit_slot_rad_->text()).value_or(6.0);
            const std::uint32_t sid = sketch_add_slot(active_sketch_, a.x, a.y, b.x, b.y, std::max(0.5, rad), false, false);
            active_sketch_ent_id_ = sid;
            viewport_->selected_sketch_ent_id = sid;
            edit_slot_len_->setText(QString::number(L, 'f', 2));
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
            const double r = std::max(1.0, std::hypot(uv.x - sketch_circle_center_uv_.x, uv.y - sketch_circle_center_uv_.y));
            // Free undimensioned circle -> real solver computes 3 DOF (Decision 5)!
            const std::uint32_t cid = sketch_add_circle(active_sketch_, sketch_circle_center_uv_.x, sketch_circle_center_uv_.y, r, false, false);
            active_sketch_ent_id_ = cid;
            viewport_->selected_sketch_ent_id = cid;
            sketch_circle_has_center_ = false;
            viewport_->sketch_drawing_anchor = false;
            edit_circle_dia_->setText(QString::number(2.0 * r, 'f', 2));
            edit_circle_x_->setText(QString::number(sketch_circle_center_uv_.x, 'f', 2));
            edit_circle_y_->setText(QString::number(sketch_circle_center_uv_.y, 'f', 2));
            refresh_sketch_ui();
        }
    } else if (viewport_->sketch_tool == SketchToolKind::Rect) {
        if (!sketch_line_has_prev_) {
            sketch_line_has_prev_ = true;
            sketch_line_prev_uv_ = uv;
            viewport_->sketch_drawing_anchor = true;
            viewport_->sketch_anchor_uv = uv;
        } else {
            const double x0 = std::min(sketch_line_prev_uv_.x, uv.x);
            const double y0 = std::min(sketch_line_prev_uv_.y, uv.y);
            const double rw = std::max(1.0, std::fabs(uv.x - sketch_line_prev_uv_.x));
            const double rh = std::max(1.0, std::fabs(uv.y - sketch_line_prev_uv_.y));
            const std::uint32_t rid = sketch_add_rect(active_sketch_, x0, y0, rw, rh, false, false);
            active_sketch_ent_id_ = rid;
            viewport_->selected_sketch_ent_id = rid;
            sketch_line_has_prev_ = false;
            viewport_->sketch_drawing_anchor = false;
            edit_sketch_x_->setText(QString::number(x0, 'f', 2));
            edit_sketch_y_->setText(QString::number(y0, 'f', 2));
            edit_sketch_w_->setText(QString::number(rw, 'f', 2));
            edit_sketch_h_->setText(QString::number(rh, 'f', 2));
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
            const double rad = parse_number_expr(edit_slot_rad_->text()).value_or(6.0);
            const std::uint32_t sid = sketch_add_slot(active_sketch_,
                sketch_line_prev_uv_.x, sketch_line_prev_uv_.y, uv.x, uv.y, std::max(0.5, rad), false, false);
            active_sketch_ent_id_ = sid;
            viewport_->selected_sketch_ent_id = sid;
            sketch_line_has_prev_ = false;
            viewport_->sketch_drawing_anchor = false;
            edit_slot_len_->setText(QString::number(std::hypot(uv.x - sketch_line_prev_uv_.x, uv.y - sketch_line_prev_uv_.y), 'f', 2));
            refresh_sketch_ui();
        }
    } else if (viewport_->sketch_tool == SketchToolKind::Trim) {
        if (sketch_trim_at(active_sketch_, uv)) {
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

void StudioWindow::handle_sketch_live_drag(tcad::Vec2 uv, bool) {
    if (selected_sketch_pt_id_ == 0) return;
    if (sketch_drag_point_solved(active_sketch_, selected_sketch_pt_id_, uv)) {
        refresh_sketch_ui();
    }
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
        if (!pt) { show_error("Select a vertex to fix"); return; }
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
        if (!e0 || !e1) { show_error("Select two lines or two circles for Equal"); return; }
        if (e0->kind == "Line" && e1->kind == "Line") {
            cn.a = e1->p0; cn.b = e1->p1; cn.c = e0->p0; cn.d = e0->p1;
            cn.ent0 = e1->id; cn.ent1 = e0->id;
        } else if (e0->kind == "Circle" && e1->kind == "Circle") {
            cn.a = e1->p0; cn.b = e0->p0; cn.ent0 = e1->id; cn.ent1 = e0->id;
        } else {
            show_error("Equal requires two lines or two circles");
            return;
        }
    } else if (kind == "Concentric") {
        if (!e0 || !e1 || (e0->kind != "Circle" && e0->kind != "Arc") || (e1->kind != "Circle" && e1->kind != "Arc")) {
            show_error("Select two circles or arcs for Concentric");
            return;
        }
        cn.a = e1->p0; cn.b = e0->p0; cn.ent0 = e1->id; cn.ent1 = e0->id;
    } else if (kind == "Tangent") {
        if (!e0 || !e1) { show_error("Select a line and a circle/arc (or two circles) for Tangent"); return; }
        cn.ent0 = e1->id; cn.ent1 = e0->id;
        if (e1->kind == "Line" && (e0->kind == "Circle" || e0->kind == "Arc")) {
            cn.a = e1->p0; cn.b = e1->p1; cn.c = e0->p0; cn.value = e0->radius;
        } else if (e0->kind == "Line" && (e1->kind == "Circle" || e1->kind == "Arc")) {
            cn.a = e0->p0; cn.b = e0->p1; cn.c = e1->p0; cn.value = e1->radius;
            std::swap(cn.ent0, cn.ent1);
        } else {
            cn.a = e1->p0; cn.b = e0->p0; cn.value = e1->radius + e0->radius;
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
            show_error("Select a circle, arc or slot for Radius dimension");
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

    std::string err;
    if (!sketch_try_add_constraint(active_sketch_, cn, err)) {
        show_error(QString::fromStdString(err));
        return;
    }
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
                f->type != tcad::FeatureType::LinearPattern &&
                f->type != tcad::FeatureType::CircularPattern &&
                f->type != tcad::FeatureType::Mirror) {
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
            it->type == tcad::FeatureType::BaseRevolve) {
            return it->id;
        }
    }
    return 0;
}

void StudioWindow::apply_sketch_param_inputs() {
    clear_error();
    if (viewport_->sketch_tool == SketchToolKind::Rect) {
        const auto w = parse_number_expr(edit_sketch_w_->text());
        const auto h = parse_number_expr(edit_sketch_h_->text());
        const auto x = parse_number_expr(edit_sketch_x_->text());
        const auto y = parse_number_expr(edit_sketch_y_->text());
        if (!w || !h || *w <= 0.0 || *h <= 0.0) {
            show_error("Rectangle width and height must be positive numbers");
            return;
        }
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
        const auto dia = parse_number_expr(edit_circle_dia_->text());
        const auto cx = parse_number_expr(edit_circle_x_->text());
        const auto cy = parse_number_expr(edit_circle_y_->text());
        if (!dia || *dia <= 0.0) {
            show_error("Circle diameter must be a positive number");
            return;
        }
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
        const auto len = parse_number_expr(edit_line_len_->text());
        if (!len || *len <= 0.0) {
            show_error("Line length must be positive");
            return;
        }
        for (auto& e : active_sketch_.entities) {
            if (e.id == active_sketch_ent_id_ && e.kind == "Line") {
                e.has_dim_size = true;
                e.dim_size = *len;
                refresh_sketch_ui();
                break;
            }
        }
    } else if (viewport_->sketch_tool == SketchToolKind::Slot) {
        const auto slen = parse_number_expr(edit_slot_len_->text());
        const auto srad = parse_number_expr(edit_slot_rad_->text());
        if (!slen || !srad || *slen <= 0.0 || *srad <= 0.0) {
            show_error("Slot center distance and radius must be positive");
            return;
        }
        if (active_sketch_ent_id_ != 0 && sketch_update_slot(active_sketch_, active_sketch_ent_id_, *slen, *srad)) {
            // updated existing slot
        } else {
            active_sketch_ent_id_ = sketch_add_slot(active_sketch_, 0.0, 0.0, *slen, 0.0, *srad, true, true);
        }
        viewport_->selected_sketch_ent_id = active_sketch_ent_id_;
        refresh_sketch_ui();
        viewport_->fit_sketch_to_free_rect();
    } else if (viewport_->sketch_tool == SketchToolKind::Arc) {
        const auto arad = parse_number_expr(edit_arc_rad_->text());
        if (!arad || *arad <= 0.0) {
            show_error("Arc radius must be a positive number");
            return;
        }
        if (active_sketch_ent_id_ != 0 && sketch_update_arc_radius(active_sketch_, active_sketch_ent_id_, *arad)) {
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
    if (viewport_->overlay()) viewport_->overlay()->update();
}

// ---------------------------------------------------------------------------
// Operation Parameter Panel & Touch Numpad
// ---------------------------------------------------------------------------
void StudioWindow::start_op(OpMode mode, const QString& title, double initial_val) {
    clear_error();
    op_mode_ = mode;
    lbl_op_title_->setText(title);
    edit_op_value_->setText(QString::number(initial_val, 'g', 6));
    edit_op_value_->setEnabled(true);
    cut_mode_row_->setVisible(mode == OpMode::CutProfile);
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
    edit_op_value_->setFocus();
    edit_op_value_->selectAll();
}

void StudioWindow::commit_op() {
    const OpMode mode = op_mode_;
    if (mode == OpMode::None) return;

    const auto parsed = parse_number_expr(edit_op_value_->text());
    double val_mm = parsed.value_or(0.0);
    if (unit_inches_ && parsed.has_value() &&
        mode != OpMode::Revolve && mode != OpMode::CircularPattern &&
        mode != OpMode::AddConstraintDim && mode != OpMode::EditConstraintDim) {
        val_mm *= 25.4;
    }

    if (mode == OpMode::ExtrudeBoss) {
        if (!parsed || val_mm <= 0.0) { show_error("Extrude height must be greater than zero"); return; }
        const std::string name = session_.is_empty() ? "Base Extrude" : "Extrude Boss";
        session_.add_sketch_extrude(active_sketch_, "Boss", val_mm, name);
        op_mode_ = OpMode::None;
        op_panel_->setVisible(false);
        close_numpad();
        exit_sketch_mode();
        clear_selection();
        sync_viewport_from_session(session_.doc().features.size() == 1);
        schedule_autosave();
    } else if (mode == OpMode::CutProfile) {
        if (!cut_through_ && (!parsed || val_mm <= 0.0)) { show_error("Cut depth must be greater than zero"); return; }
        const std::string op = cut_through_ ? "CutThrough" : "CutBlind";
        const std::string name = cut_through_ ? "Cut Through" : "Cut Pocket";
        session_.add_sketch_extrude(active_sketch_, op, cut_through_ ? 10.0 : val_mm, name);
        op_mode_ = OpMode::None;
        op_panel_->setVisible(false);
        close_numpad();
        exit_sketch_mode();
        clear_selection();
        sync_viewport_from_session(false);
        schedule_autosave();
    } else if (mode == OpMode::Revolve) {
        if (!parsed || val_mm <= 0.0 || val_mm > 360.0) { show_error("Revolve angle must be between 1 and 360 degrees"); return; }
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
        if (!parsed || *parsed < 2.0) { show_error("Circular pattern count must be at least 2"); return; }
        tcad::Vec3 origin{0.0, 0.0, 0.0};
#ifdef TCAD_HAS_OCCT
        const auto& oc = session_.outcome();
        if (oc.has_shape) {
            origin.x = 0.5 * (oc.bbox_min[0] + oc.bbox_max[0]);
            origin.y = 0.5 * (oc.bbox_min[1] + oc.bbox_max[1]);
        }
#endif
        session_.add_circular_pattern(pattern_target_fid_, static_cast<std::uint32_t>(std::round(*parsed)), origin, {0.0, 0.0, 1.0}, 360.0);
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
        if (!parsed) { show_error("Enter a valid offset in mm"); return; }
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
        if (!parsed || *parsed <= 0.0) { show_error("Dimension value must be greater than zero"); return; }
        auto find_ent = [&](std::uint32_t id) -> const tcad::SketchEntityData* {
            for (const auto& e : active_sketch_.entities) if (e.id == id) return &e;
            return nullptr;
        };
        const tcad::SketchEntityData* e0 = !selected_sketch_ent_ids_.empty() ? find_ent(selected_sketch_ent_ids_.back()) : find_ent(active_sketch_ent_id_);
        const tcad::SketchEntityData* e1 = (selected_sketch_ent_ids_.size() >= 2) ? find_ent(selected_sketch_ent_ids_[0]) : nullptr;
        tcad::SketchConstraintData cn;
        cn.kind = pending_con_kind_;
        cn.value = *parsed;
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
        std::string err;
        if (!sketch_try_add_constraint(active_sketch_, cn, err)) {
            show_error(QString::fromStdString(err));
            return;
        }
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
        if (!parsed || *parsed <= 0.0) { show_error("Dimension value must be greater than zero"); return; }
        std::string err;
        if (!sketch_update_constraint_value(active_sketch_, editing_con_id_, *parsed, err)) {
            show_error(QString::fromStdString(err));
            return;
        }
        op_mode_ = OpMode::None;
        op_panel_->setVisible(false);
        close_numpad();
        refresh_sketch_ui();
        update_hud_layout();
    } else if (mode == OpMode::Fillet || mode == OpMode::Chamfer) {
        if (!parsed || val_mm <= 0.0) { show_error("Size must be greater than zero"); return; }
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
        if (!parsed) { show_error("Enter a valid offset in mm"); return; }
        if (selected_refs_.empty()) { show_error("Select a planar face first"); return; }
        session_.add_push_pull(selected_refs_[0], val_mm);
        op_mode_ = OpMode::None;
        op_panel_->setVisible(false);
        close_numpad();
        clear_selection();
        sync_viewport_from_session(false);
        schedule_autosave();
    } else if (mode == OpMode::Shell) {
        if (!parsed || val_mm <= 0.0) { show_error("Wall thickness must be greater than zero"); return; }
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
        if (!parsed) { show_error("Enter a valid number"); return; }
        std::string err;
        if (!session_.edit_feature_value(edit_feature_id_, val_mm, err)) {
            show_error(QString::fromStdString(err));
            return;
        }
        op_mode_ = OpMode::None;
        op_panel_->setVisible(false);
        close_numpad();
        sync_viewport_from_session(false);
        schedule_autosave();
    }
}

void StudioWindow::cancel_op() {
    op_mode_ = OpMode::None;
    op_panel_->setVisible(false);
    close_numpad();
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
        close_numpad();
        if (op_mode_ != OpMode::None) commit_op();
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
#ifdef TCAD_HAS_OCCT
    if (selected_refs_.empty()) {
        set_label_accessible(lbl_measure_result_, "Measurement Result", "Tap 1 or 2 faces or edges to measure");
        set_label_accessible(lbl_measure_details_, "Measurement Details", "");
    } else if (selected_refs_.size() == 1) {
        const auto m = session_.measure_single(selected_refs_[0]);
        if (m.valid) {
            set_label_accessible(lbl_measure_result_, "Measurement Result", QString::fromStdString(m.summary));
            set_label_accessible(lbl_measure_details_, "Measurement Details", QString::fromStdString(m.details));
            viewport_->measure_overlay.active = true;
            viewport_->measure_overlay.has_points = m.has_points;
            viewport_->measure_overlay.pt_a = {m.pt_a[0], m.pt_a[1], m.pt_a[2]};
            viewport_->measure_overlay.pt_b = {m.pt_b[0], m.pt_b[1], m.pt_b[2]};
            viewport_->measure_overlay.label = QString::fromStdString(m.summary);
        }
    } else {
        const auto m = session_.measure_pair(selected_refs_[0], selected_refs_[1]);
        if (m.valid) {
            set_label_accessible(lbl_measure_result_, "Measurement Result", QString::fromStdString(m.summary));
            set_label_accessible(lbl_measure_details_, "Measurement Details", QString::fromStdString(m.details));
            viewport_->measure_overlay.active = true;
            viewport_->measure_overlay.has_points = m.has_points;
            viewport_->measure_overlay.pt_a = {m.pt_a[0], m.pt_a[1], m.pt_a[2]};
            viewport_->measure_overlay.pt_b = {m.pt_b[0], m.pt_b[1], m.pt_b[2]};
            viewport_->measure_overlay.label = QString::fromStdString(m.summary);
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

    // 2. Bottom primary bar: either sketchBar OR contextBar (never both at once!)
    const bool hide_bottom_bar = (op_mode_ != OpMode::None) || numpad_open_ || measure_mode_;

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
            const int nbtn = static_cast<int>(ctx_buttons_.size());
            const bool dock_tree = tree_open_ && (w >= 760);
            const int drawer_w = dock_tree ? std::clamp(static_cast<int>(w * 0.34), 290, 340) : 0;
            const int avail_l = dock_tree ? (m + drawer_w + 8) : m;
            const int avail_w = std::max(160, (w - m) - avail_l);

            // First try whole-word labels; if total width exceeds avail_w, switch icon buttons to icon-only (R6 & R9)
            int full_sum = 12 + std::max(0, nbtn - 1) * 4;
            for (auto& cb : ctx_buttons_) {
                apply_btn_mode(cb.btn, cb.full_label, false);
                full_sum += std::max(cb.btn->minimumWidth(), cb.btn->sizeHint().width());
            }
            const bool ctx_icon_only = (full_sum > avail_w);
            int cur_sum = 12 + std::max(0, nbtn - 1) * 4;
            for (auto& cb : ctx_buttons_) {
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

    // 4. Operation Panel + Touch Numpad (zero overlap even at 844x390 and 360x640!)
    const bool op_has_extra_row = cut_mode_row_->isVisible() || (mirror_mode_row_ && mirror_mode_row_->isVisible());
    if (numpad_open_) {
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
    if (tree_open_ && !in_sketch && !numpad_open_ && op_mode_ == OpMode::None) {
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
    const QRect vc_rect(w - m - vc_w, m + 58, vc_w, vc_h);
    bool vc_ok = !short_h && !in_sketch && !numpad_open_ && !(narrow && tree_open_);
    if (vc_ok && inspector_drawer_->isVisible() && vc_rect.intersects(inspector_drawer_->geometry())) vc_ok = false;
    if (vc_ok && op_panel_->isVisible() && vc_rect.intersects(op_panel_->geometry())) vc_ok = false;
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

    // 8. Autosave Recovery Banner & Error Banner
    if (recovery_banner_->isVisible()) {
        const int rw = std::min(w - 2 * m, 520);
        recovery_banner_->setGeometry((w - rw) / 2, free_top, rw, 56);
        recovery_banner_->raise();
    }
    if (error_frame_->isVisible()) {
        const int ew = std::min(w - 2 * m, 540);
        const int ey = in_sketch ? (sketch_header_bar_->geometry().bottom() + 6) : free_top;
        error_frame_->setGeometry((w - ew) / 2, ey, ew, 56);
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
            viewport_->reset_sketch_interaction();
            if (!active_sketch_.entities.empty()) {
                sketch_delete_entity(active_sketch_, active_sketch_.entities.back().id);
                active_sketch_ent_id_ = active_sketch_.entities.empty() ? 0 : active_sketch_.entities.back().id;
                refresh_sketch_ui();
            }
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
            if (sketch_delete_entity(active_sketch_, active_sketch_ent_id_)) {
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
