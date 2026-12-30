// TactileCAD OpenCASCADE (OCCT 7.9+/8.x) Production B-Rep Adapter
// License: LGPL-2.1-only WITH OCCT-exception-1.0

#ifndef _USE_MATH_DEFINES
#define _USE_MATH_DEFINES
#endif
#include <cmath>
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#ifndef M_PI_2
#define M_PI_2 1.57079632679489661923
#endif

#include "tcad_occt.h"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <GCPnts_UniformDeflection.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepFilletAPI_MakeFillet.hxx>
#include <BRepGProp.hxx>
#include <BRepGProp_Face.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepOffsetAPI_MakeThickSolid.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <Interface_Static.hxx>
#include <Poly_Triangulation.hxx>
#include <STEPControl_Reader.hxx>
#include <STEPControl_Writer.hxx>
#include <TopAbs.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopTools_ListOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax2.hxx>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>
#include <gp_Pnt2d.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace {

struct RawMesh {
    std::vector<float> positions;
    std::vector<float> normals;
    std::vector<uint32_t> face_ids;
    std::vector<uint32_t> indices;
    std::vector<float> edge_positions;
};

RawMesh tessellate_exact_normals(const TopoDS_Shape& shape, double deflection_mm) {
    RawMesh out;
    const double tol = std::max(deflection_mm, 1e-4);
    BRepMesh_IncrementalMesh mesher(shape, tol, Standard_False, 0.25, Standard_True);
    mesher.Perform();

    uint32_t face_id = 0;
    for (TopExp_Explorer exp(shape, TopAbs_FACE); exp.More(); exp.Next()) {
        ++face_id;
        const TopoDS_Face face = TopoDS::Face(exp.Current());
        TopLoc_Location loc;
        Handle(Poly_Triangulation) tri = BRep_Tool::Triangulation(face, loc);
        if (tri.IsNull()) continue;

        BRepGProp_Face prop(face);
        const gp_Trsf trsf = loc.Transformation();
        const bool reversed = (face.Orientation() == TopAbs_REVERSED);
        const uint32_t base = static_cast<uint32_t>(out.positions.size() / 3);

        for (int i = 1; i <= tri->NbNodes(); ++i) {
            const gp_Pnt p = tri->Node(i).Transformed(trsf);
            gp_Vec n_vec(0.0, 0.0, 1.0);
            if (tri->HasUVNodes()) {
                const gp_Pnt2d uv = tri->UVNode(i);
                gp_Pnt surf_p;
                prop.Normal(uv.X(), uv.Y(), surf_p, n_vec);
                if (n_vec.SquareMagnitude() > 1e-18) {
                    n_vec.Normalize();
                    n_vec.Transform(trsf);
                    if (n_vec.SquareMagnitude() > 1e-18) n_vec.Normalize();
                }
            }
            out.positions.push_back(static_cast<float>(p.X()));
            out.positions.push_back(static_cast<float>(p.Y()));
            out.positions.push_back(static_cast<float>(p.Z()));
            out.normals.push_back(static_cast<float>(n_vec.X()));
            out.normals.push_back(static_cast<float>(n_vec.Y()));
            out.normals.push_back(static_cast<float>(n_vec.Z()));
            out.face_ids.push_back(face_id);
        }

        for (int t = 1; t <= tri->NbTriangles(); ++t) {
            int n1 = 0, n2 = 0, n3 = 0;
            tri->Triangle(t).Get(n1, n2, n3);
            if (reversed) std::swap(n2, n3);
            out.indices.push_back(base + static_cast<uint32_t>(n1 - 1));
            out.indices.push_back(base + static_cast<uint32_t>(n2 - 1));
            out.indices.push_back(base + static_cast<uint32_t>(n3 - 1));
        }
    }

    // Extract analytical B-Rep topological edges for crisp silhouette/crease rendering
    TopTools_IndexedMapOfShape edge_map;
    TopExp::MapShapes(shape, TopAbs_EDGE, edge_map);
    for (int i = 1; i <= edge_map.Extent(); ++i) {
        const TopoDS_Edge edge = TopoDS::Edge(edge_map(i));
        if (BRep_Tool::Degenerated(edge)) continue;
        BRepAdaptor_Curve curve(edge);
        GCPnts_UniformDeflection sampler(curve, tol);
        if (sampler.IsDone() && sampler.NbPoints() >= 2) {
            for (int k = 1; k < sampler.NbPoints(); ++k) {
                const gp_Pnt a = sampler.Value(k);
                const gp_Pnt b = sampler.Value(k + 1);
                out.edge_positions.push_back(static_cast<float>(a.X()));
                out.edge_positions.push_back(static_cast<float>(a.Y()));
                out.edge_positions.push_back(static_cast<float>(a.Z()));
                out.edge_positions.push_back(static_cast<float>(b.X()));
                out.edge_positions.push_back(static_cast<float>(b.Y()));
                out.edge_positions.push_back(static_cast<float>(b.Z()));
            }
        }
    }
    return out;
}

void fill_c_mesh(const RawMesh& src, tcad_occt_mesh_t* dst) {
    if (!dst) return;
    std::memset(dst, 0, sizeof(*dst));
    const uint32_t nv = static_cast<uint32_t>(src.positions.size() / 3);
    const uint32_t nt = static_cast<uint32_t>(src.indices.size() / 3);
    const uint32_t ne = static_cast<uint32_t>(src.edge_positions.size() / 6);
    dst->vertex_count = nv;
    dst->triangle_count = nt;
    dst->edge_segment_count = ne;
    if (nv > 0) {
        dst->positions = static_cast<float*>(std::malloc(src.positions.size() * sizeof(float)));
        dst->normals = static_cast<float*>(std::malloc(src.normals.size() * sizeof(float)));
        dst->face_ids = static_cast<uint32_t*>(std::malloc(src.face_ids.size() * sizeof(uint32_t)));
        std::memcpy(dst->positions, src.positions.data(), src.positions.size() * sizeof(float));
        std::memcpy(dst->normals, src.normals.data(), src.normals.size() * sizeof(float));
        std::memcpy(dst->face_ids, src.face_ids.data(), src.face_ids.size() * sizeof(uint32_t));
    }
    if (nt > 0) {
        dst->indices = static_cast<uint32_t*>(std::malloc(src.indices.size() * sizeof(uint32_t)));
        std::memcpy(dst->indices, src.indices.data(), src.indices.size() * sizeof(uint32_t));
    }
    if (ne > 0) {
        dst->edge_positions = static_cast<float*>(std::malloc(src.edge_positions.size() * sizeof(float)));
        std::memcpy(dst->edge_positions, src.edge_positions.data(), src.edge_positions.size() * sizeof(float));
    }
}

void inspect_shape(
    const TopoDS_Shape& shape,
    double deflection_mm,
    tcad_occt_report_t* out_report,
    tcad_occt_mesh_t* out_mesh
) {
    const RawMesh mesh = tessellate_exact_normals(shape, deflection_mm);
    if (out_report) {
        std::memset(out_report, 0, sizeof(*out_report));
        out_report->valid = shape.IsNull() ? 0 : 1;
        BRepCheck_Analyzer analyzer(shape);
        out_report->shape_valid_analyzer = analyzer.IsValid() ? 1 : 0;

        GProp_GProps vol_props, area_props;
        BRepGProp::VolumeProperties(shape, vol_props);
        BRepGProp::SurfaceProperties(shape, area_props);
        out_report->volume_mm3 = vol_props.Mass();
        out_report->surface_area_mm2 = area_props.Mass();

        TopTools_IndexedMapOfShape solids, faces, edges, verts;
        TopExp::MapShapes(shape, TopAbs_SOLID, solids);
        TopExp::MapShapes(shape, TopAbs_FACE, faces);
        TopExp::MapShapes(shape, TopAbs_EDGE, edges);
        TopExp::MapShapes(shape, TopAbs_VERTEX, verts);
        out_report->solid_count = static_cast<uint32_t>(solids.Extent());
        out_report->face_count = static_cast<uint32_t>(faces.Extent());
        out_report->edge_count = static_cast<uint32_t>(edges.Extent());
        out_report->vertex_count = static_cast<uint32_t>(verts.Extent());
        out_report->mesh_vertex_count = static_cast<uint32_t>(mesh.positions.size() / 3);
        out_report->mesh_triangle_count = static_cast<uint32_t>(mesh.indices.size() / 3);

        Bnd_Box box;
        BRepBndLib::Add(shape, box);
        if (!box.IsVoid()) {
            double xmin, ymin, zmin, xmax, ymax, zmax;
            box.Get(xmin, ymin, zmin, xmax, ymax, zmax);
            out_report->bbox_min[0] = xmin;
            out_report->bbox_min[1] = ymin;
            out_report->bbox_min[2] = zmin;
            out_report->bbox_max[0] = xmax;
            out_report->bbox_max[1] = ymax;
            out_report->bbox_max[2] = zmax;
        }
    }
    if (out_mesh) {
        fill_c_mesh(mesh, out_mesh);
    }
}

int32_t write_step_if_requested(const TopoDS_Shape& shape, const char* step_out_path) {
    if (!step_out_path || step_out_path[0] == '\0') return 0;
    Interface_Static::SetCVal("write.step.schema", "AP242DIS");
    Interface_Static::SetCVal("write.step.unit", "MM");
    STEPControl_Writer writer;
    if (writer.Transfer(shape, STEPControl_AsIs) != IFSelect_RetDone) return -2;
    if (writer.Write(step_out_path) != IFSelect_RetDone) return -3;
    return 0;
}

} // namespace

extern "C" {

void tcad_occt_mesh_free(tcad_occt_mesh_t* mesh) {
    if (!mesh) return;
    std::free(mesh->positions);
    std::free(mesh->normals);
    std::free(mesh->face_ids);
    std::free(mesh->indices);
    std::free(mesh->edge_positions);
    std::memset(mesh, 0, sizeof(*mesh));
}

int32_t tcad_occt_build_housing(
    double width_mm,
    double depth_mm,
    double height_mm,
    double fillet_r_mm,
    double pocket_depth_mm,
    double hole_r_mm,
    double deflection_mm,
    const char* step_out_path,
    tcad_occt_report_t* out_report,
    tcad_occt_mesh_t* out_mesh
) {
    try {
        if (width_mm <= 4.0 || depth_mm <= 4.0 || height_mm <= 2.0) return -1;

        // 1. Base block
        TopoDS_Shape body = BRepPrimAPI_MakeBox(gp_Pnt(0.0, 0.0, 0.0), width_mm, depth_mm, height_mm).Shape();

        // 2. 3D rolling-ball fillets on the four vertical outer edges
        if (fillet_r_mm > 0.1 && fillet_r_mm < 0.45 * std::min(width_mm, depth_mm)) {
            BRepFilletAPI_MakeFillet fil(body);
            for (TopExp_Explorer exp(body, TopAbs_EDGE); exp.More(); exp.Next()) {
                const TopoDS_Edge e = TopoDS::Edge(exp.Current());
                TopoDS_Vertex v1, v2;
                TopExp::Vertices(e, v1, v2);
                const gp_Pnt p1 = BRep_Tool::Pnt(v1);
                const gp_Pnt p2 = BRep_Tool::Pnt(v2);
                const bool is_vertical = (std::abs(p1.X() - p2.X()) < 1e-6) &&
                                         (std::abs(p1.Y() - p2.Y()) < 1e-6) &&
                                         (std::abs(p1.Z() - p2.Z()) > 1e-3);
                if (is_vertical) {
                    fil.Add(fillet_r_mm, e);
                }
            }
            fil.Build();
            if (!fil.IsDone()) return -10;
            body = fil.Shape();
        }

        // 3. Boolean cut: blind rectangular PCB cavity on CapTop
        const double px = width_mm * 0.30;
        const double py = depth_mm * 0.24;
        const double pw = width_mm * 0.40;
        const double pd = depth_mm * 0.52;
        if (pocket_depth_mm > 0.2 && pocket_depth_mm < height_mm - 1.0) {
            TopoDS_Shape pocket_tool = BRepPrimAPI_MakeBox(
                gp_Pnt(px, py, height_mm - pocket_depth_mm), pw, pd, pocket_depth_mm + 2.0
            ).Shape();
            BRepAlgoAPI_Cut cut(body, pocket_tool);
            cut.Build();
            if (!cut.IsDone()) return -11;
            body = cut.Shape();
        }

        // 4. Boolean cut: two cylindrical mounting through-bores
        if (hole_r_mm > 0.2) {
            const double hx1 = width_mm * 0.15;
            const double hx2 = width_mm * 0.85;
            const double hy = depth_mm * 0.50;
            for (double hx : {hx1, hx2}) {
                TopoDS_Shape cyl = BRepPrimAPI_MakeCylinder(
                    gp_Ax2(gp_Pnt(hx, hy, -2.0), gp_Dir(0.0, 0.0, 1.0)),
                    hole_r_mm, height_mm + 4.0
                ).Shape();
                BRepAlgoAPI_Cut cut(body, cyl);
                cut.Build();
                if (!cut.IsDone()) return -12;
                body = cut.Shape();
            }
        }

        // 5. Boolean fuse: PCB standoff boss rising from pocket floor
        if (pocket_depth_mm > 1.0) {
            const double pin_r = std::min(3.5, std::min(pw, pd) * 0.15);
            const double pin_h = pocket_depth_mm * 0.625;
            const double floor_z = height_mm - pocket_depth_mm;
            TopoDS_Shape pin = BRepPrimAPI_MakeCylinder(
                gp_Ax2(gp_Pnt(width_mm * 0.50, depth_mm * 0.50, floor_z - 0.5), gp_Dir(0.0, 0.0, 1.0)),
                pin_r, pin_h + 0.5
            ).Shape();
            BRepAlgoAPI_Fuse fuse(body, pin);
            fuse.Build();
            if (!fuse.IsDone()) return -13;
            body = fuse.Shape();
        }

        const int32_t wrc = write_step_if_requested(body, step_out_path);
        if (wrc != 0) return wrc;
        inspect_shape(body, deflection_mm, out_report, out_mesh);
        return 0;
    } catch (...) {
        return -99;
    }
}

int32_t tcad_occt_build_shelled_enclosure(
    double width_mm,
    double depth_mm,
    double height_mm,
    double fillet_r_mm,
    double wall_thickness_mm,
    double deflection_mm,
    const char* step_out_path,
    tcad_occt_report_t* out_report,
    tcad_occt_mesh_t* out_mesh
) {
    try {
        if (wall_thickness_mm <= 0.1 || wall_thickness_mm >= 0.4 * std::min({width_mm, depth_mm, height_mm})) {
            return -1;
        }
        TopoDS_Shape body = BRepPrimAPI_MakeBox(gp_Pnt(0.0, 0.0, 0.0), width_mm, depth_mm, height_mm).Shape();

        if (fillet_r_mm > 0.1) {
            BRepFilletAPI_MakeFillet fil(body);
            for (TopExp_Explorer exp(body, TopAbs_EDGE); exp.More(); exp.Next()) {
                const TopoDS_Edge e = TopoDS::Edge(exp.Current());
                TopoDS_Vertex v1, v2;
                TopExp::Vertices(e, v1, v2);
                const gp_Pnt p1 = BRep_Tool::Pnt(v1);
                const gp_Pnt p2 = BRep_Tool::Pnt(v2);
                if (std::abs(p1.X() - p2.X()) < 1e-6 && std::abs(p1.Y() - p2.Y()) < 1e-6) {
                    fil.Add(fillet_r_mm, e);
                }
            }
            fil.Build();
            if (!fil.IsDone()) return -10;
            body = fil.Shape();
        }

        // Remove the top face (z == height_mm) for shelling
        TopTools_ListOfShape faces_to_remove;
        for (TopExp_Explorer exp(body, TopAbs_FACE); exp.More(); exp.Next()) {
            const TopoDS_Face f = TopoDS::Face(exp.Current());
            GProp_GProps props;
            BRepGProp::SurfaceProperties(f, props);
            if (std::abs(props.CentreOfMass().Z() - height_mm) < 1e-4) {
                faces_to_remove.Append(f);
            }
        }
        if (faces_to_remove.IsEmpty()) return -14;

        BRepOffsetAPI_MakeThickSolid sheller;
        sheller.MakeThickSolidByJoin(body, faces_to_remove, -wall_thickness_mm, 1e-3);
        if (!sheller.IsDone()) return -15;
        body = sheller.Shape();

        const int32_t wrc = write_step_if_requested(body, step_out_path);
        if (wrc != 0) return wrc;
        inspect_shape(body, deflection_mm, out_report, out_mesh);
        return 0;
    } catch (...) {
        return -99;
    }
}

int32_t tcad_occt_build_revolve_flange(
    double bore_r_mm,
    double outer_r_mm,
    double neck_r_mm,
    double flange_h_mm,
    double total_h_mm,
    double rim_fillet_r_mm,
    double deflection_mm,
    const char* step_out_path,
    tcad_occt_report_t* out_report,
    tcad_occt_mesh_t* out_mesh
) {
    try {
        if (bore_r_mm <= 0.1 || outer_r_mm <= neck_r_mm || neck_r_mm <= bore_r_mm) return -1;
        BRepBuilderAPI_MakePolygon poly;
        poly.Add(gp_Pnt(bore_r_mm, 0.0, 0.0));
        poly.Add(gp_Pnt(outer_r_mm, 0.0, 0.0));
        poly.Add(gp_Pnt(outer_r_mm, 0.0, flange_h_mm));
        poly.Add(gp_Pnt(neck_r_mm + 4.0, 0.0, flange_h_mm));
        poly.Add(gp_Pnt(neck_r_mm, 0.0, total_h_mm));
        poly.Add(gp_Pnt(bore_r_mm, 0.0, total_h_mm));
        poly.Close();
        if (!poly.IsDone()) return -20;

        TopoDS_Face profile = BRepBuilderAPI_MakeFace(poly.Wire(), Standard_True).Face();
        TopoDS_Shape body = BRepPrimAPI_MakeRevol(profile, gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1))).Shape();

        if (rim_fillet_r_mm > 0.1 && rim_fillet_r_mm < 0.45 * flange_h_mm) {
            BRepFilletAPI_MakeFillet fil(body);
            int added = 0;
            for (TopExp_Explorer exp(body, TopAbs_EDGE); exp.More(); exp.Next()) {
                const TopoDS_Edge e = TopoDS::Edge(exp.Current());
                Bnd_Box eb;
                BRepBndLib::Add(e, eb);
                double x0, y0, z0, x1, y1, z1;
                eb.Get(x0, y0, z0, x1, y1, z1);
                if (std::abs(z0 - flange_h_mm) < 1e-3 && std::abs(z1 - flange_h_mm) < 1e-3 &&
                    std::abs(x1 - outer_r_mm) < 0.5) {
                    fil.Add(rim_fillet_r_mm, e);
                    ++added;
                }
            }
            if (added > 0) {
                fil.Build();
                if (fil.IsDone()) body = fil.Shape();
            }
        }

        const int32_t wrc = write_step_if_requested(body, step_out_path);
        if (wrc != 0) return wrc;
        inspect_shape(body, deflection_mm, out_report, out_mesh);
        return 0;
    } catch (...) {
        return -99;
    }
}

int32_t tcad_occt_verify_step_file(
    const char* step_in_path,
    double deflection_mm,
    tcad_occt_report_t* out_report,
    tcad_occt_mesh_t* out_mesh
) {
    try {
        if (!step_in_path || step_in_path[0] == '\0') return -1;
        STEPControl_Reader reader;
        if (reader.ReadFile(step_in_path) != IFSelect_RetDone) return -30;
        reader.TransferRoots();
        TopoDS_Shape shape = reader.OneShape();
        if (shape.IsNull()) return -31;
        inspect_shape(shape, deflection_mm, out_report, out_mesh);
        return 0;
    } catch (...) {
        return -99;
    }
}

} // extern "C"
