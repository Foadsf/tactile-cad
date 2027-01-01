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
    void showEvent(QShowEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void closeEvent(QCloseEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;

private:
    enum class OpMode {
        None = 0,
        ExtrudeBoss,
        CutProfile,
        Revolve,
        Fillet,
        Chamfer,
        PushPull,
        Shell,
        LinearPattern,
        EditLinearPattern,
        CircularPattern,
        Mirror,
        DatumPlane,
        AddConstraintDim,
        EditConstraintDim,
        EditFeatureValue,
    };

    enum class PickRefMode {
        None = 0,
        LinearDir1,
        LinearDir2,
        CircularAxis,
        MirrorPlane,
        RevolveSketchLine,
    };

    void build_ui();
    void build_feature_panels();
    void open_linear_pattern_panel(std::uint32_t edit_fid = 0);
    void open_circular_pattern_panel(std::uint32_t edit_fid = 0);
    void open_mirror_panel(std::uint32_t edit_fid = 0);
    void open_revolve_panel(std::uint32_t edit_fid = 0);
    void close_feature_panels();
    bool any_feature_panel_visible() const;
    void rebuild_target_feature_chips(QWidget* container, QLayout* layout, const char* prefix);
    void update_feature_panel_ok_states();
    void refresh_feature_panel_preview();
    tcad::FeatureNode build_active_panel_spec() const;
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
    void handle_sketch_live_drag(tcad::Vec2 uv, bool finished);
    void handle_sketch_dim_tap(std::uint32_t con_id);
    void handle_sketch_con_mark_tap(const SketchConstraintMark& mk);
    void apply_sketch_constraint(const std::string& kind);
    void apply_sketch_param_inputs();
    void push_sketch_undo();
    void sketch_undo();
    void sketch_redo();
    void refresh_unit_labels();
    QString unit_tag() const;
    double to_display_len(double mm) const;
    std::optional<double> parse_length_mm(const QString& raw) const;
    void update_extrude_dir_preview();
    void close_popovers();
    std::uint32_t default_pattern_target_id() const;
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
    std::vector<tcad::SketchData> sketch_undo_stack_;
    std::vector<tcad::SketchData> sketch_redo_stack_;
    bool sketch_live_drag_pushed_{false};
    SketchSolveSummary active_sketch_summary_;
    std::uint32_t active_sketch_ent_id_{0};
    std::vector<std::uint32_t> selected_sketch_ent_ids_;
    std::uint32_t selected_sketch_pt_id_{0};
    bool sketch_line_has_prev_{false};
    tcad::Vec2 sketch_line_prev_uv_{0, 0};
    bool sketch_circle_has_center_{false};
    tcad::Vec2 sketch_circle_center_uv_{0, 0};
    int sketch_arc_stage_{0};
    tcad::Vec2 sketch_arc_p0_{0, 0};
    tcad::Vec2 sketch_arc_p1_{0, 0};
    std::string pending_con_kind_;
    std::uint32_t editing_con_id_{0};
    ConstraintConflictInfo pending_conflict_;
    tcad::SketchConstraintData pending_conflict_cn_;
    bool pending_conflict_from_op_{false};
    SketchConstraintMark inspected_con_mark_;
    bool inspecting_con_mark_{false};

    // Active operation state
    OpMode op_mode_{OpMode::None};
    PickRefMode pick_ref_mode_{PickRefMode::None};
    bool cut_through_{false};
    bool op_flip_direction_{false};
    bool mirror_body_mode_{false};
    std::string mirror_plane_choice_{"MidX"};
    std::string mirror_plane_ref_;
    std::uint32_t pattern_target_fid_{0};
    std::vector<std::uint32_t> panel_target_fids_;
    std::uint32_t panel_edit_fid_{0};
    std::string pat_dir1_ref_;
    std::string pat_dir2_ref_;
    bool pat_flip_x_{false};
    bool pat_flip_y_{false};
    tcad::Vec3 pat_default_u_{1.0, 0.0, 0.0};
    tcad::Vec3 pat_default_v_{0.0, 1.0, 0.0};
    std::string circ_axis_ref_;
    std::string circ_base_axis_{"Z"};
    bool circ_flip_axis_{false};
    bool rev_cut_mode_{false};
    std::string rev_axis_choice_{"Y"};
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
    QGridLayout* file_menu_grid_{nullptr};
    std::vector<QPushButton*> file_menu_btns_;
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
    QPushButton* btn_replace_constraint_{nullptr};
    QPushButton* btn_delete_constraint_{nullptr};
    QFrame* progress_frame_{nullptr};
    QLabel* lbl_progress_{nullptr};
    QPushButton* btn_cancel_rebuild_{nullptr};
    bool rebuild_cancel_requested_{false};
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
    QLabel* lbl_rect_w_{nullptr};
    QLabel* lbl_rect_h_{nullptr};
    QLabel* lbl_rect_x_{nullptr};
    QLabel* lbl_rect_y_{nullptr};
    QLineEdit* edit_sketch_x_{nullptr};
    QLineEdit* edit_sketch_y_{nullptr};
    QLineEdit* edit_sketch_w_{nullptr};
    QLineEdit* edit_sketch_h_{nullptr};
    QWidget* circle_param_group_{nullptr};
    QLabel* lbl_circle_dia_{nullptr};
    QLabel* lbl_circle_x_{nullptr};
    QLabel* lbl_circle_y_{nullptr};
    QLineEdit* edit_circle_dia_{nullptr};
    QLineEdit* edit_circle_x_{nullptr};
    QLineEdit* edit_circle_y_{nullptr};
    QWidget* line_param_group_{nullptr};
    QLabel* lbl_line_len_{nullptr};
    QLineEdit* edit_line_len_{nullptr};
    QWidget* slot_param_group_{nullptr};
    QLabel* lbl_slot_len_{nullptr};
    QLabel* lbl_slot_rad_{nullptr};
    QLineEdit* edit_slot_len_{nullptr};
    QLineEdit* edit_slot_rad_{nullptr};
    QWidget* arc_param_group_{nullptr};
    QLabel* lbl_arc_rad_{nullptr};
    QLineEdit* edit_arc_rad_{nullptr};
    QPushButton* btn_sketch_param_apply_{nullptr};

    QFrame* sketch_bar_{nullptr};
    QPushButton* btn_tool_line_{nullptr};
    QPushButton* btn_tool_rect_{nullptr};
    QPushButton* btn_tool_circle_{nullptr};
    QPushButton* btn_sketch_constraints_{nullptr};
    QPushButton* btn_sketch_more_{nullptr};
    QPushButton* btn_sketch_extrude_{nullptr};
    QPushButton* btn_sketch_cut_{nullptr};
    QFrame* sketch_more_menu_{nullptr};
    QFrame* constraint_bar_{nullptr};
    QGridLayout* constraint_grid_{nullptr};
    std::vector<QPushButton*> constraint_btns_;
    int last_constraint_cols_{0};

    QFrame* op_panel_{nullptr};
    QLabel* lbl_op_title_{nullptr};
    QWidget* cut_mode_row_{nullptr};
    QPushButton* btn_op_cut_blind_{nullptr};
    QPushButton* btn_op_cut_through_{nullptr};
    QPushButton* btn_op_flip_{nullptr};
    QWidget* mirror_mode_row_{nullptr};
    QPushButton* btn_op_mirror_feat_{nullptr};
    QPushButton* btn_op_mirror_body_{nullptr};
    QLineEdit* edit_op_value_{nullptr};
    QPushButton* btn_open_numpad_{nullptr};
    QPushButton* btn_op_ok_{nullptr};
    QPushButton* btn_op_cancel_{nullptr};

    // Part B Dedicated Touch-First Feature Panels
    QFrame* linear_pattern_panel_{nullptr};
    QLabel* lbl_pat_title_{nullptr};
    QWidget* pat_feats_box_{nullptr};
    QHBoxLayout* pat_feats_layout_{nullptr};
    QPushButton* btn_pat_pick_dir1_{nullptr};
    QPushButton* btn_pat_flip_dir1_{nullptr};
    QLineEdit* edit_pat_cx_{nullptr};
    QLabel* lbl_pat_sx_{nullptr};
    QLineEdit* edit_pat_sx_{nullptr};
    QLineEdit* edit_pat_cy_{nullptr};
    QLabel* lbl_pat_sy_{nullptr};
    QLineEdit* edit_pat_sy_{nullptr};
    QLabel* lbl_pat_preview_{nullptr};
    QPushButton* btn_pat_ok_{nullptr};

    QFrame* circular_pattern_panel_{nullptr};
    QLabel* lbl_circ_title_{nullptr};
    QWidget* circ_feats_box_{nullptr};
    QHBoxLayout* circ_feats_layout_{nullptr};
    QPushButton* btn_circ_pick_axis_{nullptr};
    QPushButton* btn_circ_axis_z_{nullptr};
    QPushButton* btn_circ_axis_x_{nullptr};
    QPushButton* btn_circ_axis_y_{nullptr};
    QLineEdit* edit_circ_count_{nullptr};
    QLineEdit* edit_circ_angle_{nullptr};
    QLabel* lbl_circ_preview_{nullptr};
    QPushButton* btn_circ_ok_{nullptr};

    QFrame* mirror_panel_{nullptr};
    QLabel* lbl_mir_title_{nullptr};
    QWidget* mir_feats_box_{nullptr};
    QHBoxLayout* mir_feats_layout_{nullptr};
    QPushButton* btn_mir_mid_x_{nullptr};
    QPushButton* btn_mir_mid_y_{nullptr};
    QPushButton* btn_mir_mid_z_{nullptr};
    QPushButton* btn_mir_yz_{nullptr};
    QPushButton* btn_mir_xz_{nullptr};
    QPushButton* btn_mir_xy_{nullptr};
    QPushButton* btn_mir_pick_plane_{nullptr};
    QLabel* lbl_mir_preview_{nullptr};
    QPushButton* btn_mir_ok_{nullptr};

    QFrame* revolve_panel_{nullptr};
    QLabel* lbl_rev_title_{nullptr};
    QPushButton* btn_rev_boss_{nullptr};
    QPushButton* btn_rev_cut_{nullptr};
    QPushButton* btn_rev_axis_y_{nullptr};
    QPushButton* btn_rev_axis_x_{nullptr};
    QPushButton* btn_rev_pick_line_{nullptr};
    QLineEdit* edit_rev_angle_{nullptr};
    QPushButton* btn_rev_ok_{nullptr};

    QFrame* numpad_panel_{nullptr};

    QFrame* measure_panel_{nullptr};
    QLabel* lbl_measure_result_{nullptr};
    QLabel* lbl_measure_details_{nullptr};

    QFrame* inspector_drawer_{nullptr};
    QLabel* lbl_part_metrics_{nullptr};
    QLabel* lbl_diagnostics_{nullptr};
    QGridLayout* feat_tools_grid_{nullptr};
    QPushButton* btn_linear_pattern_{nullptr};
    QPushButton* btn_circular_pattern_{nullptr};
    QPushButton* btn_mirror_feature_{nullptr};
    QPushButton* btn_datum_plane_{nullptr};
    QSlider* slider_rollback_{nullptr};
    QLabel* lbl_rollback_{nullptr};
    QWidget* feat_list_container_{nullptr};
    QVBoxLayout* feat_list_layout_{nullptr};
};

} // namespace tcad_studio
