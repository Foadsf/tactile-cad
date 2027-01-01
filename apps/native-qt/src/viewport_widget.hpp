#pragma once

#include "document_session.hpp"
#include "tcad/math.hpp"
#include "tcad/project_io.hpp"

#include <GL/glew.h>

#include <QColor>
#include <QElapsedTimer>
#include <QImage>
#include <QOpenGLWidget>
#include <QPoint>
#include <QPointF>
#include <QRect>
#include <QTimer>
#include <QWidget>

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace tcad_studio {

struct RenderEdgeSeg {
    float p0[3]{0.0f, 0.0f, 0.0f};
    float p1[3]{0.0f, 0.0f, 0.0f};
    std::uint32_t pick_id{0};
};

struct ViewportMesh {
    std::vector<tcad::GpuVertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<RenderEdgeSeg> edge_segments;
    bool has_shape{false};
    tcad::Vec3 bbox_min{0, 0, 0};
    tcad::Vec3 bbox_max{0, 0, 0};
    tcad::Vec3 bbox_center{0, 0, 0};
    double bbox_radius{40.0};
};

struct SketchPlaneBasis {
    tcad::Vec3 origin{0, 0, 0};
    tcad::Vec3 normal{0, 0, 1};
    tcad::Vec3 u{1, 0, 0};
    tcad::Vec3 v{0, 1, 0};
    double u_span{80.0};
    double v_span{50.0};
};

enum class SketchToolKind {
    Select = 0,
    Line = 1,
    Rect = 2,
    Circle = 3,
    Dim = 4,
    DeleteEnt = 5,
    Trim = 6,
    Arc = 7,
    Slot = 8,
};

struct ActiveHandleInfo {
    bool visible{false};
    tcad::Vec3 base_world{0, 0, 0};
    tcad::Vec3 normal_world{0, 0, 1};
    QPointF base_px;
    QPointF tip_px;
    QString label;
};

struct MeasureOverlayInfo {
    bool active{false};
    bool has_points{false};
    tcad::Vec3 pt_a{0, 0, 0};
    tcad::Vec3 pt_b{0, 0, 0};
    QString label;
};

struct RenderDatumPlane {
    std::uint32_t feature_id{0};
    tcad::Vec3 origin{0, 0, 0};
    tcad::Vec3 u{1, 0, 0};
    tcad::Vec3 v{0, 1, 0};
    double half_size{45.0};
    QString name;
};

struct SketchDimPill {
    std::uint32_t constraint_id{0};
    QRectF rect_px;
    QString text;
};

struct SketchConstraintMark {
    std::uint32_t con_id{0};
    std::uint32_t lock_ent_id{0};
    std::uint32_t lock_pt_id{0};
    std::string lock_kind; // "Pos", "Size", "Height", "PtFix"
    QString symbol;
    QString description;
    QRectF rect_px;
};

struct HighlightedSketchAxis {
    bool active{false};
    tcad::Vec2 a{0, 0};
    tcad::Vec2 b{0, 0};
};

struct ExtrudeDirPreview {
    bool active{false};
    bool is_cut{false};
    tcad::Vec3 origin{0, 0, 0};
    tcad::Vec3 dir{0, 0, 1};
    double length{20.0};
};

// Interactive 3D Orientation ViewCube Widget
class ViewCubeWidget : public QWidget {
public:
    double yaw{0.72};
    double pitch{0.52};
    bool dark_theme{false};
    std::function<void(const QString&)> on_snap;
    std::function<void(double, double)> on_drag;

    explicit ViewCubeWidget(QWidget* parent = nullptr);

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;

private:
    struct CubeFace {
        QString name;
        tcad::Vec3 n;
        std::vector<tcad::Vec3> pts;
        QPolygonF poly;
        QPointF center;
        double dot{0.0};
    };
    std::vector<CubeFace> visible_;
    bool dragging_{false};
    bool moved_{false};
    QPoint last_;
};

// Transparent 2D vector overlay on top of the 3D OpenGL viewport
class ViewportOverlay : public QWidget {
public:
    explicit ViewportOverlay(QWidget* parent = nullptr);
    std::function<void(QPainter&)> draw_fn;
protected:
    void paintEvent(QPaintEvent*) override;
};

class CadViewportWidget : public QOpenGLWidget {
public:
    // Camera state
    double yaw{0.72};
    double pitch{0.52};
    double roll{0.0};
    double dist{128.0};
    tcad::Vec3 target{30.0, 20.0, 5.0};
    bool dark_theme{false};
    bool unit_inches{false};
    bool section_enabled{false};
    double section_z{10.0};

    // Selection highlights (supports multi-selection up to 32 simultaneous picks)
    std::vector<std::uint32_t> selected_pick_ids;
    std::uint32_t hovered_pick_id{0};
    std::uint32_t failing_pick_id{0};

    // Face-anchored 3D Push/Pull handle (E7 / J5)
    ActiveHandleInfo handle;

    // 3D Measure witness line overlay (J8)
    MeasureOverlayInfo measure_overlay;

    // 3D Datum Planes (Part B)
    std::vector<RenderDatumPlane> datum_planes;

    // Live 3D Pattern / Mirror preview copies (Part B: teal = hits part, red = misses part)
    std::vector<tcad::OcctPreviewCopy> pattern_previews;

    // Live 3D Extrude / Cut direction preview arrow (S1)
    ExtrudeDirPreview extrude_dir_preview;

    // Tappable 2D Sketch Dimension Pills & Constraint Marks (populated during overlay paint)
    std::vector<SketchDimPill> sketch_dim_pills;
    std::vector<SketchConstraintMark> sketch_con_marks;
    HighlightedSketchAxis highlighted_sketch_axis;

    // Active 2D Sketch rendering & interactive drawing
    bool sketch_mode{false};
    bool use_sketch_camera{false};
    SketchPlaneBasis sketch_plane;
    SketchToolKind sketch_tool{SketchToolKind::Line};
    const tcad::SketchData* sketch_data{nullptr};
    SketchSolveSummary sketch_summary;
    std::uint32_t selected_sketch_ent_id{0};
    std::vector<std::uint32_t> selected_sketch_ent_ids;
    std::uint32_t selected_sketch_pt_id{0};
    bool sketch_drawing_anchor{false};
    tcad::Vec2 sketch_anchor_uv{0, 0};
    tcad::Vec2 sketch_mid_uv{0, 0};
    bool sketch_has_mid_anchor{false};
    tcad::Vec2 sketch_hover_uv{0, 0};
    bool sketch_hover_valid{false};
    bool sketch_hover_snapped{false};
    tcad::Vec2 sketch_snap_uv{0, 0};

    // Callbacks
    std::function<void(std::uint32_t, QPointF, bool)> on_pick; // pick_id, screen_pos, shift_held
    std::function<void(double, bool)> on_handle_drag;          // signed_delta_mm, finished
    std::function<void(tcad::Vec2)> on_sketch_click;           // 2D uv click on sketch plane
    std::function<void(std::uint32_t)> on_sketch_dim_tap;      // tapped a dimension pill (constraint_id)
    std::function<void(const SketchConstraintMark&)> on_sketch_con_mark_tap; // tapped a constraint mark (S6)
    std::function<void(tcad::Vec2, tcad::Vec2)> on_sketch_drag_commit; // start_uv, end_uv
    std::function<void(tcad::Vec2, bool)> on_sketch_live_drag; // live point/edge drag in Select mode (uv, finished)
    std::function<void(int)> on_multi_finger_tap;              // 2=undo, 3=redo
    std::function<void(bool)> on_double_tap;                   // hit_part
    std::function<void()> on_camera_changed;
    std::function<void()> on_outside_tap;
    std::function<void()> on_resized;

    explicit CadViewportWidget(QWidget* parent = nullptr);
    ~CadViewportWidget() override;

    void set_mesh(const ViewportMesh& mesh, bool fit_camera);
    void set_free_canvas_rect(const QRect& free_rect);
    void fit_to_bounds();
    void fit_sketch_to_free_rect();
    void reset_sketch_interaction();
    void activate_loupe_at(QPointF pt);
    void deactivate_loupe();

    std::optional<QPoint> project_world_point(const tcad::Vec3& p) const;
    std::optional<QPoint> project_sketch_point(const tcad::Vec2& uv) const;
    std::optional<tcad::Vec2> unproject_to_sketch_plane(const QPoint& px) const;
    std::uint32_t run_gpu_pick_at(int px_logical, int py_logical);
    void add_ripple(QPointF pt, QColor col = QColor("#0c7a6b"));
    void pan_pixels(double dx, double dy);

    ViewportOverlay* overlay() const { return overlay_; }
    const ViewportMesh& mesh() const { return mesh_; }

protected:
    bool event(QEvent* ev) override;
    void resizeEvent(QResizeEvent* e) override;
    void focusOutEvent(QFocusEvent* e) override;
    void initializeGL() override;
    void paintGL() override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void tabletEvent(QTabletEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;

private:
    struct Mat4f { float m[16]{}; };
    struct TouchRipple { QPointF pos; qint64 t0_ms; QColor color; };
    struct PenInkPt { QPointF px; double pressure; };

    tcad::Vec3 compute_eye() const;
    Mat4f compute_vp(int dw, int dh) const;
    void ensure_ssao_fbo(int w, int h);
    void ensure_pick_fbo(int w, int h);
    void upload_if_dirty();
    void paint_2d_overlay(QPainter& p);
    tcad::Vec3 sketch_to_world(const tcad::Vec2& uv, double lift = 0.15) const;
    bool find_snap_point(const tcad::Vec2& raw_uv, tcad::Vec2& out_uv) const;
    tcad::Vec2 snap_or_grid(const tcad::Vec2& raw_uv) const;
    void handle_sketch_pointer_press(const QPoint& pos);
    void handle_sketch_pointer_move(const QPoint& pos);
    void handle_sketch_pointer_release(const QPoint& pos);

    ViewportOverlay* overlay_{nullptr};
    QElapsedTimer clock_;
    QRect free_rect_;
    bool gl_ready_{false};
    bool mesh_dirty_{false};
    bool dragging_{false};
    bool moved_{false};
    bool panning_mouse_{false};
    bool dragging_handle_{false};
    double handle_drag_accum_{0.0};
    QPoint press_pos_;
    QPoint last_pos_;
    QPoint last_tap_pos_;
    qint64 last_tap_ms_{0};
    qint64 last_hover_ms_{0};

    // Sketch press-drag-release & live-drag state (R4, R5, K3, K7)
    bool sketch_drag_candidate_{false};
    bool sketch_dragging_{false};
    bool sketch_tap_consumed_{false};
    bool sketch_select_dragging_{false};
    QPoint sketch_press_px_;

    // Pen / stylus pressure ink + palm rejection (R10)
    bool pen_down_{false};
    qint64 last_pen_ms_{-10000};
    std::vector<PenInkPt> pen_ink_stroke_;

    // 2.5x touch magnifying loupe (K10)
    QTimer loupe_timer_;
    bool loupe_active_{false};
    QPointF loupe_touch_px_;
    QImage loupe_snapshot_;

    // Multi-touch state
    int touch_peak_{0};
    qint64 touch_start_ms_{0};
    bool touch_moved_{false};
    bool touch_single_active_{false};
    QPointF touch_single_start_;
    QPointF touch_single_last_;
    double touch_dist0_{0.0};
    double touch_angle0_{0.0};
    QPointF touch_mid0_;
    std::vector<QPointF> touch_last_pts_;

    // OpenGL objects
    GLuint prog_pbr_{0}, prog_grid_{0}, prog_edge_ribbon_{0}, prog_pick_{0}, prog_ssao_{0};
    GLuint grid_vao_{0}, grid_vbo_{0}, ssao_vao_{0};
    GLuint mesh_vao_{0}, mesh_vbo_{0}, mesh_ebo_{0};
    GLuint edge_vao_{0}, edge_vbo_{0};
    GLuint edge_ribbon_vao_{0}, edge_ribbon_vbo_{0};
    GLuint pick_fbo_{0}, pick_tex_{0}, pick_depth_{0};
    GLuint ssao_fbo_{0}, ssao_color_tex_{0}, ssao_depth_tex_{0};
    GLuint ssao_msaa_fbo_{0}, ssao_msaa_color_rbo_{0}, ssao_msaa_depth_rbo_{0};
    int pick_w_{0}, pick_h_{0}, ssao_w_{0}, ssao_h_{0}, msaa_samples_{1};
    GLsizei index_count_{0}, edge_vert_count_{0}, edge_ribbon_vert_count_{0};

    ViewportMesh mesh_;
    std::vector<TouchRipple> ripples_;
};

} // namespace tcad_studio
