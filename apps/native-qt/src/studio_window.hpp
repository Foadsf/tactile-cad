#pragma once

#include "document_session.hpp"
#include "studio_window_api.hpp"
#include "viewport_widget.hpp"

#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QTimer>
#include <QVBoxLayout>

#include <cstdint>
#include <string>
#include <vector>

namespace tcad_studio {

class StudioWindow : public QMainWindow {
public:
    explicit StudioWindow(bool start_empty = true);
    ~StudioWindow() override;

    // Read-only inspection helpers for studio_window_api.hpp
    DisplayedShapeMetrics inspect_displayed_shape() const;
    std::optional<QPoint> project_world_to_viewport(double x, double y, double z) const;
    std::optional<QPoint> project_sketch_to_viewport(double u, double v) const;
    HandleScreenPos inspect_active_handle() const;

    // CLI / startup helpers
    void open_feature_tree(bool open);
    void load_example_part(int idx);

protected:
    void resizeEvent(QResizeEvent* e) override;
    void closeEvent(QCloseEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;

private:
    enum class OpMode {
        None = 0,
        ExtrudeBoss,
        CutProfile,
        Fillet,
        Chamfer,
        PushPull,
        Shell,
        EditFeatureValue,
    };

    void build_ui();
    void apply_theme();
    void sync_viewport_from_session(bool fit_camera);
    void update_window_title();
    void update_hud_layout();
    void rebuild_context_bar(bool force);
    void rebuild_feature_tree();
    void refresh_sketch_ui();
    void refresh_measure_ui();
    void refresh_recent_files_ui();

    // Selection helpers
    void clear_selection();
    void handle_viewport_pick(std::uint32_t pick_id, QPointF screen_pos, bool shift_held);
    void remap_selection_after_rebuild();
    void update_face_handle();

    // Mode transitions
    void enter_sketch_new(const std::string& plane_mode, const std::string& host_face_ref);
    void enter_sketch_edit(std::uint32_t feature_id);
    void exit_sketch_mode();
    void set_sketch_tool(SketchToolKind tool);
    void handle_sketch_canvas_click(tcad::Vec2 uv);
    void handle_sketch_drag_commit(tcad::Vec2 a, tcad::Vec2 b);
    void apply_sketch_param_inputs();
    void close_popovers();
    void start_op(OpMode mode, const QString& title, double initial_val);
    void commit_op();
    void cancel_op();
    void toggle_measure_mode(bool active);
    void open_numpad(QLineEdit* target_edit);
    void close_numpad();
    void on_numpad_key(const QString& key);

    // File actions & prompts
    bool confirm_discard_unsaved();
    void action_new_part();
    void action_open_file();
    void action_open_recent(const QString& path);
    bool action_save_file();
    bool action_save_as();
    void action_import_step();
    void action_export_step();
    void action_export_stl();
    void action_export_3mf();
    void action_load_example(int idx);
    void record_recent_file(const QString& path);
    void schedule_autosave();

    // Feedback
    void show_error(const QString& msg);
    void clear_error();
    void show_toast(const QString& msg);
    void snap_standard_view(const QString& name);

    // Core session & viewport
    DocumentSession session_;
    CadViewportWidget* viewport_{nullptr};
    ViewCubeWidget* viewcube_{nullptr};

    // Selection state (stored as persistent TopoRef strings so rebuilds never jump selection: C5!)
    std::vector<std::string> selected_refs_;
    bool multi_select_mode_{false};
    bool measure_mode_{false};
    std::uint32_t selected_tree_feature_id_{0};

    // Active sketch state
    bool editing_existing_sketch_{false};
    std::uint32_t editing_sketch_feature_id_{0};
    tcad::SketchData active_sketch_;
    SketchSolveSummary active_sketch_summary_;
    std::uint32_t active_sketch_ent_id_{0};
    bool sketch_line_has_prev_{false};
    tcad::Vec2 sketch_line_prev_uv_{0, 0};
    bool sketch_circle_has_center_{false};
    tcad::Vec2 sketch_circle_center_uv_{0, 0};

    // Active operation state
    OpMode op_mode_{OpMode::None};
    bool cut_through_{false};
    std::uint32_t edit_feature_id_{0};
    QLineEdit* numpad_target_{nullptr};
    double drag_pushpull_initial_offset_{0.0};
    std::uint32_t drag_pushpull_fid_{0};

    // UI state
    bool dark_theme_{false};
    bool unit_inches_{false};
    bool tree_open_{false};
    bool numpad_open_{false};
    bool show_diagnostics_{false};
    int last_ctx_sig_{-1};

    // Top-level HUD widgets
    QFrame* top_bar_{nullptr};
    QPushButton* btn_file_menu_{nullptr};
    QLabel* lbl_doc_title_{nullptr};

    QFrame* util_bar_{nullptr};
    QPushButton* btn_undo_{nullptr};
    QPushButton* btn_redo_{nullptr};
    QPushButton* btn_tree_toggle_{nullptr};
    QPushButton* btn_measure_mode_{nullptr};
    QPushButton* btn_more_menu_{nullptr};

    QFrame* file_menu_{nullptr};
    QVBoxLayout* recent_files_layout_{nullptr};
    QFrame* examples_menu_{nullptr};
    QFrame* studio_menu_{nullptr};
    QPushButton* btn_theme_{nullptr};
    QPushButton* btn_units_{nullptr};
    QPushButton* btn_section_{nullptr};
    QPushButton* btn_diag_{nullptr};

    QFrame* empty_overlay_{nullptr};
    QFrame* recovery_banner_{nullptr};
    QFrame* error_frame_{nullptr};
    QLabel* lbl_error_banner_{nullptr};
    QLabel* lbl_toast_{nullptr};
    QTimer toast_timer_;
    QTimer autosave_timer_;

    QWidget* viewcube_wrap_{nullptr};
    QPushButton* btn_iso_view_{nullptr};

    QFrame* context_bar_{nullptr};
    QBoxLayout* ctx_layout_{nullptr};
    struct CtxBtn { QPushButton* btn; QString full_label; QString icon_name; };
    std::vector<CtxBtn> ctx_buttons_;

    QFrame* sketch_header_bar_{nullptr};
    QLabel* lbl_sketch_dof_{nullptr};
    QLabel* lbl_sketch_gap_{nullptr};
    QPushButton* btn_sketch_commit_edit_{nullptr};
    QPushButton* btn_sketch_cancel_{nullptr};

    QFrame* sketch_param_bar_{nullptr};
    QBoxLayout* sketch_param_layout_{nullptr};
    QWidget* rect_param_group_{nullptr};
    QLineEdit* edit_sketch_x_{nullptr};
    QLineEdit* edit_sketch_y_{nullptr};
    QLineEdit* edit_sketch_w_{nullptr};
    QLineEdit* edit_sketch_h_{nullptr};
    QWidget* circle_param_group_{nullptr};
    QLineEdit* edit_circle_dia_{nullptr};
    QLineEdit* edit_circle_x_{nullptr};
    QLineEdit* edit_circle_y_{nullptr};
    QWidget* line_param_group_{nullptr};
    QLineEdit* edit_line_len_{nullptr};
    QPushButton* btn_sketch_param_apply_{nullptr};

    QFrame* sketch_bar_{nullptr};
    QPushButton* btn_tool_line_{nullptr};
    QPushButton* btn_tool_rect_{nullptr};
    QPushButton* btn_tool_circle_{nullptr};
    QPushButton* btn_sketch_more_{nullptr};
    QPushButton* btn_sketch_extrude_{nullptr};
    QPushButton* btn_sketch_cut_{nullptr};
    QFrame* sketch_more_menu_{nullptr};

    QFrame* op_panel_{nullptr};
    QLabel* lbl_op_title_{nullptr};
    QWidget* cut_mode_row_{nullptr};
    QPushButton* btn_op_cut_blind_{nullptr};
    QPushButton* btn_op_cut_through_{nullptr};
    QLineEdit* edit_op_value_{nullptr};
    QPushButton* btn_open_numpad_{nullptr};
    QPushButton* btn_op_ok_{nullptr};
    QPushButton* btn_op_cancel_{nullptr};

    QFrame* numpad_panel_{nullptr};

    QFrame* measure_panel_{nullptr};
    QLabel* lbl_measure_result_{nullptr};
    QLabel* lbl_measure_details_{nullptr};

    QFrame* inspector_drawer_{nullptr};
    QLabel* lbl_part_metrics_{nullptr};
    QLabel* lbl_diagnostics_{nullptr};
    QSlider* slider_rollback_{nullptr};
    QLabel* lbl_rollback_{nullptr};
    QWidget* feat_list_container_{nullptr};
    QVBoxLayout* feat_list_layout_{nullptr};
};

} // namespace tcad_studio
