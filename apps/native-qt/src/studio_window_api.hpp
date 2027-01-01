#pragma once

#include <QMainWindow>
#include <QPoint>
#include <QString>
#include <QStringList>

#include <optional>

namespace tcad_studio {

struct DisplayedShapeMetrics {
    bool has_occt_shape{false};
    bool valid{false};
    double volume_mm3{0.0};
    double area_mm2{0.0};
    int solid_count{0};
    int face_count{0};
    int cylindrical_face_count{0};
    int planar_face_count{0};
    int edge_count{0};
    double bbox_min[3]{0.0, 0.0, 0.0};
    double bbox_max[3]{0.0, 0.0, 0.0};
};

struct HandleScreenPos {
    bool visible{false};
    QPoint base_px;
    QPoint tip_px;
    double base_world[3]{0.0, 0.0, 0.0};
    double normal_world[3]{0.0, 0.0, 0.0};
};

// Creates the main TactileCAD Studio window.
QMainWindow* create_studio_window(bool start_empty = true);

// Read-only inspection of the currently displayed OCCT shape (for verification).
DisplayedShapeMetrics inspect_displayed_shape(QMainWindow* win);

// Read-only projection of a 3D world point (mm) to viewport logical coordinates.
std::optional<QPoint> project_world_to_viewport(QMainWindow* win, double x, double y, double z);

// Read-only projection of a 2D sketch point (u, v in mm) to viewport logical coordinates.
std::optional<QPoint> project_sketch_to_viewport(QMainWindow* win, double u, double v);

// Read-only inspection of the active 3D Push/Pull handle screen & world geometry.
HandleScreenPos inspect_active_handle(QMainWindow* win);

// Test hooks for non-blocking file dialogs and confirmation prompts.
// When empty / 0, standard interactive Qt dialogs are used.
void set_test_file_dialog_queue(const QStringList& paths);
void clear_test_file_dialog_queue();
void set_test_messagebox_auto_button(int std_button);
int last_test_messagebox_count();
void reset_test_messagebox_count();

} // namespace tcad_studio
