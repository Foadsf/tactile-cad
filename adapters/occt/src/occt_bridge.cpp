// TactileCAD OpenCASCADE (OCCT 7.9+/8.x) Production B-Rep Adapter
// License: LGPL-2.1-only WITH OCCT-exception-1.0

#ifndef _USE_MATH_DEFINES
#define _USE_MATH_DEFINES
#endif
#include <cmath>
#include <array>
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#ifndef M_PI_2
#define M_PI_2 1.57079632679489661923
#endif

#include "tcad_occt.h"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <GCPnts_UniformDeflection.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepFilletAPI_MakeChamfer.hxx>
#include <BRepFilletAPI_MakeFillet.hxx>
#include <BRepGProp.hxx>
#include <BRepGProp_Face.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepOffsetAPI_MakePipe.hxx>
#include <BRepOffsetAPI_MakeThickSolid.hxx>
#include <BRepOffsetAPI_ThruSections.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCone.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GC_MakeCircle.hxx>
#include <GProp_GProps.hxx>
#include <HLRAlgo_Projector.hxx>
#include <HLRBRep_Algo.hxx>
#include <HLRBRep_HLRToShape.hxx>
#include <TopoDS_Compound.hxx>
#include <gp_Trsf.hxx>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <Interface_Static.hxx>
#include <Poly_Triangulation.hxx>
#include <STEPControl_Reader.hxx>
#include <STEPControl_Writer.hxx>
#include <STEPCAFControl_Reader.hxx>
#include <STEPCAFControl_Writer.hxx>
#include <TCollection_AsciiString.hxx>
#include <TCollection_HAsciiString.hxx>
#include <TDF_Label.hxx>
#include <TDF_LabelSequence.hxx>
#include <TDocStd_Document.hxx>
#include <XCAFApp_Application.hxx>
#include <XCAFDimTolObjects_DatumObject.hxx>
#include <XCAFDimTolObjects_DimensionObject.hxx>
#include <XCAFDimTolObjects_DimensionType.hxx>
#include <XCAFDimTolObjects_GeomToleranceMatReqModif.hxx>
#include <XCAFDimTolObjects_GeomToleranceObject.hxx>
#include <XCAFDimTolObjects_GeomToleranceType.hxx>
#include <XCAFDimTolObjects_GeomToleranceTypeValue.hxx>
#include <XCAFDoc_Datum.hxx>
#include <XCAFDoc_DimTolTool.hxx>
#include <XCAFDoc_Dimension.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_GeomTolerance.hxx>
#include <XCAFDoc_ShapeTool.hxx>
#include <XCAFDoc_View.hxx>
#include <XCAFDoc_ViewTool.hxx>
#include <XCAFView_Object.hxx>
#include <XCAFView_ProjectionType.hxx>
#include <TopAbs.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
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
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <stdexcept>
#include <string>
#include <variant>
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

namespace {

struct MiniJson;
using MJArr = std::vector<MiniJson>;
using MJObj = std::map<std::string, MiniJson>;
struct MiniJson {
    std::variant<std::nullptr_t, bool, double, std::string, MJArr, MJObj> v{nullptr};
    bool is_obj() const { return std::holds_alternative<MJObj>(v); }
    bool is_arr() const { return std::holds_alternative<MJArr>(v); }
    const MJObj& obj() const { return std::get<MJObj>(v); }
    const MJArr& arr() const { return std::get<MJArr>(v); }
    const std::string& str() const { return std::get<std::string>(v); }
    double num() const { return std::get<double>(v); }
    bool boolean() const { return std::get<bool>(v); }
    bool has(const std::string& k) const { return is_obj() && obj().find(k) != obj().end(); }
    const MiniJson& at(const std::string& k) const { return obj().at(k); }
};

class MiniJsonParser {
    const std::string& s_;
    std::size_t i_{0};
    void ws() { while (i_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[i_]))) ++i_; }
    char pk() { ws(); return i_ < s_.size() ? s_[i_] : '\0'; }
    void ex(char c) { if (pk() != c) throw std::runtime_error("JSON syntax error"); ++i_; }
    std::string pstr() {
        ex('"'); std::string o;
        while (i_ < s_.size()) {
            char c = s_[i_++];
            if (c == '"') return o;
            if (c == '\\' && i_ < s_.size()) { char e = s_[i_++]; o.push_back(e == 'n' ? '\n' : e); }
            else o.push_back(c);
        }
        throw std::runtime_error("Unterminated string");
    }
    double pnum() {
        ws(); char* ep = nullptr;
        double d = std::strtod(s_.c_str() + i_, &ep);
        if (!ep || ep == s_.c_str() + i_) throw std::runtime_error("Bad number");
        i_ = static_cast<std::size_t>(ep - s_.c_str());
        return d;
    }
public:
    explicit MiniJsonParser(const std::string& s) : s_(s) {}
    MiniJson parse() {
        char c = pk();
        if (c == '{') {
            ++i_; MJObj o;
            if (pk() != '}') {
                for (;;) {
                    std::string k = pstr(); ex(':'); o[std::move(k)] = parse();
                    if (pk() == ',') { ++i_; continue; }
                    break;
                }
            }
            ex('}'); return MiniJson{std::move(o)};
        }
        if (c == '[') {
            ++i_; MJArr a;
            if (pk() != ']') {
                for (;;) {
                    a.push_back(parse());
                    if (pk() == ',') { ++i_; continue; }
                    break;
                }
            }
            ex(']'); return MiniJson{std::move(a)};
        }
        if (c == '"') return MiniJson{pstr()};
        if (c == 't') { i_ += 4; return MiniJson{true}; }
        if (c == 'f') { i_ += 5; return MiniJson{false}; }
        if (c == 'n') { i_ += 4; return MiniJson{nullptr}; }
        return MiniJson{pnum()};
    }
};

TopoDS_Shape make_poly_prism(
    const std::vector<std::pair<double, double>>& pts,
    const gp_Pnt& origin,
    const gp_Dir& plane_normal,
    const gp_Dir& extrude_dir,
    double depth,
    bool offset_back = false
) {
    gp_Ax2 ax(origin, plane_normal);
    const gp_Dir ux = ax.XDirection();
    const gp_Dir uy = ax.YDirection();
    const double back = offset_back ? 0.5 : 0.0;
    BRepBuilderAPI_MakePolygon poly;
    for (const auto& [x, y] : pts) {
        gp_Pnt p = origin.Translated(gp_Vec(ux) * x + gp_Vec(uy) * y - gp_Vec(extrude_dir) * back);
        poly.Add(p);
    }
    poly.Close();
    TopoDS_Face face = BRepBuilderAPI_MakeFace(poly.Wire(), Standard_True).Face();
    return BRepPrimAPI_MakePrism(face, gp_Vec(extrude_dir) * (depth + back)).Shape();
}

} // namespace

int32_t tcad_occt_eval_project(
    const char* tcad_json,
    double deflection_mm,
    const char* step_out_path,
    tcad_occt_report_t* out_report,
    tcad_occt_mesh_t* out_mesh
) {
    try {
        if (!tcad_json || tcad_json[0] == '\0') return -1;
        const std::string jstr(tcad_json);
        MiniJsonParser parser(jstr);
        const MiniJson root = parser.parse();
        if (!root.has("features") || !root.at("features").is_arr()) return -2;

        const auto& feats = root.at("features").arr();
        std::size_t limit = feats.size();
        if (root.has("rollback_count")) {
            limit = std::min(limit, static_cast<std::size_t>(std::max(0.0, root.at("rollback_count").num())));
        }
        if (limit == 0) return -3;

        TopoDS_Shape body;
        bool has_body = false;
        double base_h = 18.0;
        double base_min_span = 40.0;
        std::map<uint32_t, double> pocket_floor_z;
        std::map<uint32_t, double> boss_top_z;
        int32_t fillet_clamped = 0;
        double applied_fillet = 0.0;
        uint32_t tracked_lineage_edges = 0;
        std::vector<TopoDS_Shape> tracked_edges;

        auto read_pts = [](const MiniJson& fv) {
            std::vector<std::pair<double, double>> pts;
            if (fv.has("profile_pts") && fv.at("profile_pts").is_arr()) {
                for (const auto& pv : fv.at("profile_pts").arr()) {
                    if (pv.is_arr() && pv.arr().size() >= 2)
                        pts.emplace_back(pv.arr()[0].num(), pv.arr()[1].num());
                }
            }
            return pts;
        };

        for (std::size_t i = 0; i < limit; ++i) {
            const auto& fv = feats[i];
            if (!fv.is_obj()) continue;
            if (fv.has("suppressed") && fv.at("suppressed").boolean()) continue;
            const std::string type = fv.has("type") ? fv.at("type").str() : "";
            const uint32_t fid = fv.has("id") ? static_cast<uint32_t>(fv.at("id").num()) : static_cast<uint32_t>(i + 1);

            if (type == "BaseExtrude") {
                const auto pts = read_pts(fv);
                if (pts.size() < 3) return -10;
                base_h = fv.has("height_or_depth") ? fv.at("height_or_depth").num() : 18.0;
                double x0 = 1e18, y0 = 1e18, x1 = -1e18, y1 = -1e18;
                for (const auto& [x, y] : pts) {
                    x0 = std::min(x0, x); x1 = std::max(x1, x);
                    y0 = std::min(y0, y); y1 = std::max(y1, y);
                }
                base_min_span = std::max(2.0, std::min(x1 - x0, y1 - y0));
                body = make_poly_prism(pts, gp_Pnt(0.0, 0.0, 0.0), gp_Dir(0.0, 0.0, 1.0), gp_Dir(0.0, 0.0, 1.0), base_h, false);
                has_body = true;
                tracked_edges.clear();
                for (TopExp_Explorer eexp(body, TopAbs_EDGE); eexp.More(); eexp.Next()) {
                    tracked_edges.push_back(eexp.Current());
                }
                tracked_lineage_edges = static_cast<uint32_t>(tracked_edges.size());
            } else if (type == "BaseRevolve") {
                const auto pts = read_pts(fv);
                if (pts.size() < 3) return -11;
                BRepBuilderAPI_MakePolygon poly;
                for (const auto& [r, z] : pts) poly.Add(gp_Pnt(r, 0.0, z));
                poly.Close();
                TopoDS_Face prof = BRepBuilderAPI_MakeFace(poly.Wire(), Standard_True).Face();
                body = BRepPrimAPI_MakeRevol(prof, gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1))).Shape();
                has_body = true;
            } else if (type == "CornerFillet" && has_body) {
                double req_r = 0.0;
                if (fv.has("corner_radii") && fv.at("corner_radii").is_arr() && !fv.at("corner_radii").arr().empty()) {
                    const auto& first_r = fv.at("corner_radii").arr()[0];
                    if (first_r.is_arr() && first_r.arr().size() >= 2) req_r = first_r.arr()[1].num();
                } else if (fv.has("radius")) {
                    req_r = fv.at("radius").num();
                }
                const bool as_chamfer = fv.has("as_chamfer") && fv.at("as_chamfer").boolean();
                const std::string edge_mode = fv.has("edge_filter_mode") ? fv.at("edge_filter_mode").str() : "all_vertical";
                std::vector<gp_Pnt> sel_mids;
                if (fv.has("selected_edge_midpoints") && fv.at("selected_edge_midpoints").is_arr()) {
                    for (const auto& mv : fv.at("selected_edge_midpoints").arr()) {
                        if (mv.is_arr() && mv.arr().size() >= 3) {
                            sel_mids.emplace_back(mv.arr()[0].num(), mv.arr()[1].num(), mv.arr()[2].num());
                        }
                    }
                }
                const double max_safe = std::max(0.5, (edge_mode == "all_vertical" ? 0.42 * base_min_span : 0.35 * std::min(base_min_span, base_h)));
                double eff_r = req_r;
                if (eff_r > max_safe) {
                    eff_r = max_safe;
                    fillet_clamped = 1;
                }
                applied_fillet = eff_r;
                if (eff_r > 0.1) {
                    TopTools_IndexedMapOfShape all_edges;
                    TopExp::MapShapes(body, TopAbs_EDGE, all_edges);
                    std::vector<TopoDS_Edge> target_edges;
                    if (edge_mode == "selected_edge" && !sel_mids.empty()) {
                        for (const auto& qpt : sel_mids) {
                            double best_d2 = 1e18;
                            int best_idx = -1;
                            for (int eidx = 1; eidx <= all_edges.Extent(); ++eidx) {
                                const TopoDS_Edge e = TopoDS::Edge(all_edges(eidx));
                                if (BRep_Tool::Degenerated(e)) continue;
                                BRepAdaptor_Curve crv(e);
                                const double umid = 0.5 * (crv.FirstParameter() + crv.LastParameter());
                                const gp_Pnt mid = crv.Value(umid);
                                const double d2 = mid.SquareDistance(qpt);
                                if (d2 < best_d2) { best_d2 = d2; best_idx = eidx; }
                            }
                            if (best_idx > 0 && best_d2 < 400.0) {
                                target_edges.push_back(TopoDS::Edge(all_edges(best_idx)));
                            }
                        }
                    } else if (edge_mode == "top_rim") {
                        Bnd_Box bb; BRepBndLib::Add(body, bb);
                        double bx0, by0, bz0, bx1, by1, bz1; bb.Get(bx0, by0, bz0, bx1, by1, bz1);
                        for (int eidx = 1; eidx <= all_edges.Extent(); ++eidx) {
                            const TopoDS_Edge e = TopoDS::Edge(all_edges(eidx));
                            if (BRep_Tool::Degenerated(e)) continue;
                            BRepAdaptor_Curve crv(e);
                            const gp_Pnt p1 = crv.Value(crv.FirstParameter());
                            const gp_Pnt p2 = crv.Value(crv.LastParameter());
                            const gp_Pnt pm = crv.Value(0.5 * (crv.FirstParameter() + crv.LastParameter()));
                            if (std::abs(p1.Z() - bz1) < 1e-3 && std::abs(p2.Z() - bz1) < 1e-3 && std::abs(pm.Z() - bz1) < 1e-3) {
                                target_edges.push_back(e);
                            }
                        }
                    } else {
                        for (int eidx = 1; eidx <= all_edges.Extent(); ++eidx) {
                            const TopoDS_Edge e = TopoDS::Edge(all_edges(eidx));
                            TopoDS_Vertex v1, v2;
                            TopExp::Vertices(e, v1, v2);
                            const gp_Pnt p1 = BRep_Tool::Pnt(v1), p2 = BRep_Tool::Pnt(v2);
                            const bool is_vert = std::abs(p1.X() - p2.X()) < 1e-5 &&
                                                 std::abs(p1.Y() - p2.Y()) < 1e-5 &&
                                                 std::abs(p1.Z() - p2.Z()) > 1e-3;
                            if (is_vert) target_edges.push_back(e);
                        }
                    }

                    if (!target_edges.empty()) {
                        if (as_chamfer) {
                            BRepFilletAPI_MakeChamfer ch(body);
                            for (const auto& e : target_edges) ch.Add(eff_r, e);
                            ch.Build();
                            if (ch.IsDone()) {
                                std::vector<TopoDS_Shape> next_tracked;
                                for (const auto& te : tracked_edges) {
                                    const TopTools_ListOfShape& mod = ch.Modified(te);
                                    const TopTools_ListOfShape& gen = ch.Generated(te);
                                    if (!mod.IsEmpty()) { for (const auto& s : mod) next_tracked.push_back(s); }
                                    else if (!gen.IsEmpty()) { for (const auto& s : gen) next_tracked.push_back(s); }
                                    else if (!ch.IsDeleted(te)) next_tracked.push_back(te);
                                }
                                tracked_edges = std::move(next_tracked);
                                tracked_lineage_edges = static_cast<uint32_t>(tracked_edges.size());
                                body = ch.Shape();
                            } else fillet_clamped = 1;
                        } else {
                            BRepFilletAPI_MakeFillet fil(body);
                            for (const auto& e : target_edges) fil.Add(eff_r, e);
                            fil.Build();
                            if (fil.IsDone()) {
                                std::vector<TopoDS_Shape> next_tracked;
                                for (const auto& te : tracked_edges) {
                                    const TopTools_ListOfShape& mod = fil.Modified(te);
                                    const TopTools_ListOfShape& gen = fil.Generated(te);
                                    if (!mod.IsEmpty()) { for (const auto& s : mod) next_tracked.push_back(s); }
                                    else if (!gen.IsEmpty()) { for (const auto& s : gen) next_tracked.push_back(s); }
                                    else if (!fil.IsDeleted(te)) next_tracked.push_back(te);
                                }
                                tracked_edges = std::move(next_tracked);
                                tracked_lineage_edges = static_cast<uint32_t>(tracked_edges.size());
                                body = fil.Shape();
                            } else fillet_clamped = 1;
                        }
                    }
                }
            } else if (type == "ThroughHole" && has_body) {
                double cx = 0.0, cy = 0.0;
                if (fv.has("circle_center") && fv.at("circle_center").is_arr() && fv.at("circle_center").arr().size() >= 2) {
                    cx = fv.at("circle_center").arr()[0].num();
                    cy = fv.at("circle_center").arr()[1].num();
                }
                const double r = fv.has("radius") ? fv.at("radius").num() : 4.0;
                if (r > 0.1) {
                    TopoDS_Shape cyl = BRepPrimAPI_MakeCylinder(
                        gp_Ax2(gp_Pnt(cx, cy, -2.0), gp_Dir(0.0, 0.0, 1.0)), r, base_h + 4.0
                    ).Shape();
                    BRepAlgoAPI_Cut cut(body, cyl);
                    cut.Build();
                    if (cut.IsDone()) body = cut.Shape();
                }
            } else if ((type == "FacePocket" || type == "FaceBoss") && has_body) {
                const bool is_pocket = (type == "FacePocket");
                const double h_or_d = fv.has("height_or_depth") ? fv.at("height_or_depth").num() : 6.0;
                const std::string tag = fv.has("host_face_tag") ? fv.at("host_face_tag").str() : "CapTop";
                double host_z = base_h;
                gp_Pnt host_origin(0.0, 0.0, host_z);
                gp_Dir host_normal(0.0, 0.0, 1.0);
                bool custom_plane = false;

                if (tag == "CapBottom") {
                    host_z = 0.0;
                    host_origin = gp_Pnt(0.0, 0.0, 0.0);
                    host_normal = gp_Dir(0.0, 0.0, -1.0);
                } else if (tag.rfind("PocketFloor:", 0) == 0) {
                    const uint32_t pid = static_cast<uint32_t>(std::stoul(tag.substr(12)));
                    if (pocket_floor_z.count(pid)) host_z = pocket_floor_z[pid];
                    host_origin = gp_Pnt(0.0, 0.0, host_z);
                } else if (tag.rfind("BossCap:", 0) == 0) {
                    const uint32_t bid = static_cast<uint32_t>(std::stoul(tag.substr(8)));
                    if (boss_top_z.count(bid)) host_z = boss_top_z[bid];
                    host_origin = gp_Pnt(0.0, 0.0, host_z);
                } else if (tag == "CustomPlane" && fv.has("wp_origin") && fv.has("wp_normal")) {
                    const auto& o = fv.at("wp_origin").arr();
                    const auto& n = fv.at("wp_normal").arr();
                    host_origin = gp_Pnt(o[0].num(), o[1].num(), o[2].num());
                    host_normal = gp_Dir(n[0].num(), n[1].num(), n[2].num());
                    custom_plane = true;
                }

                const gp_Dir extrude_dir = is_pocket ? host_normal.Reversed() : host_normal;
                const bool is_circle = fv.has("is_circle_profile") && fv.at("is_circle_profile").boolean();
                TopoDS_Shape tool;
                if (is_circle) {
                    double cx = 0.0, cy = 0.0;
                    if (fv.has("circle_center") && fv.at("circle_center").is_arr() && fv.at("circle_center").arr().size() >= 2) {
                        cx = fv.at("circle_center").arr()[0].num();
                        cy = fv.at("circle_center").arr()[1].num();
                    }
                    const double r = fv.has("radius") ? fv.at("radius").num() : 4.0;
                    gp_Ax2 ax(host_origin, host_normal);
                    gp_Pnt base_p = custom_plane
                        ? host_origin.Translated(gp_Vec(ax.XDirection()) * cx + gp_Vec(ax.YDirection()) * cy - gp_Vec(extrude_dir) * 0.5)
                        : gp_Pnt(cx, cy, host_z).Translated(-gp_Vec(extrude_dir) * 0.5);
                    tool = BRepPrimAPI_MakeCylinder(gp_Ax2(base_p, extrude_dir), r, h_or_d + 0.5).Shape();
                } else {
                    const auto pts = read_pts(fv);
                    if (pts.size() >= 3) {
                        const gp_Pnt p_orig = custom_plane ? host_origin : gp_Pnt(0.0, 0.0, host_z);
                        tool = make_poly_prism(pts, p_orig, host_normal, extrude_dir, h_or_d, true);
                    }
                }
                if (!tool.IsNull()) {
                    if (is_pocket) {
                        BRepAlgoAPI_Cut cut(body, tool);
                        cut.Build();
                        if (cut.IsDone()) {
                            body = cut.Shape();
                            pocket_floor_z[fid] = host_z - h_or_d;
                        }
                    } else {
                        BRepAlgoAPI_Fuse fuse(body, tool);
                        fuse.Build();
                        if (fuse.IsDone()) {
                            body = fuse.Shape();
                            boss_top_z[fid] = host_z + h_or_d;
                        }
                    }
                }
            } else if (type == "Shell" && has_body) {
                const double wall = fv.has("wall_thickness") ? fv.at("wall_thickness").num() : 2.5;
                Bnd_Box bb; BRepBndLib::Add(body, bb);
                double x0, y0, z0, x1, y1, z1; bb.Get(x0, y0, z0, x1, y1, z1);
                TopTools_ListOfShape rem;
                for (TopExp_Explorer exp(body, TopAbs_FACE); exp.More(); exp.Next()) {
                    const TopoDS_Face f = TopoDS::Face(exp.Current());
                    GProp_GProps props; BRepGProp::SurfaceProperties(f, props);
                    if (std::abs(props.CentreOfMass().Z() - z1) < 1e-3) rem.Append(f);
                }
                if (!rem.IsEmpty()) {
                    BRepOffsetAPI_MakeThickSolid sh;
                    sh.MakeThickSolidByJoin(body, rem, -wall, 1e-3);
                    if (sh.IsDone()) body = sh.Shape();
                }
            } else if (type == "PrimitiveBoolean") {
                const std::string pkind = fv.has("prim_kind") ? fv.at("prim_kind").str() : "Box";
                const std::string bop = fv.has("bool_op") ? fv.at("bool_op").str() : "Fuse";
                double ox = 40.0, oy = 25.0, oz = base_h;
                if (fv.has("wp_origin") && fv.at("wp_origin").is_arr() && fv.at("wp_origin").arr().size() >= 3) {
                    ox = fv.at("wp_origin").arr()[0].num();
                    oy = fv.at("wp_origin").arr()[1].num();
                    oz = fv.at("wp_origin").arr()[2].num();
                }
                const double r = fv.has("radius") ? fv.at("radius").num() : 8.0;
                const double h = fv.has("height_or_depth") ? fv.at("height_or_depth").num() : 10.0;
                TopoDS_Shape prim;
                if (pkind == "Cylinder") {
                    prim = BRepPrimAPI_MakeCylinder(gp_Ax2(gp_Pnt(ox, oy, oz - 0.5), gp_Dir(0, 0, 1)), r, h + 0.5).Shape();
                } else if (pkind == "Cone") {
                    prim = BRepPrimAPI_MakeCone(gp_Ax2(gp_Pnt(ox, oy, oz - 0.5), gp_Dir(0, 0, 1)), r, r * 0.35, h + 0.5).Shape();
                } else {
                    prim = BRepPrimAPI_MakeBox(gp_Pnt(ox - r, oy - r, oz - 0.5), 2.0 * r, 2.0 * r, h + 0.5).Shape();
                }
                if (!has_body) {
                    body = prim; has_body = true;
                } else if (bop == "Cut") {
                    BRepAlgoAPI_Cut op(body, prim); op.Build(); if (op.IsDone()) body = op.Shape();
                } else if (bop == "Intersect") {
                    BRepAlgoAPI_Common op(body, prim); op.Build(); if (op.IsDone()) body = op.Shape();
                } else {
                    BRepAlgoAPI_Fuse op(body, prim); op.Build(); if (op.IsDone()) body = op.Shape();
                }
            } else if (type == "Loft") {
                const double h = fv.has("height_or_depth") ? fv.at("height_or_depth").num() : 14.0;
                const double tscale = fv.has("top_scale") ? std::clamp(fv.at("top_scale").num(), 0.15, 2.5) : 0.6;
                double ox = 40.0, oy = 25.0, oz = has_body ? base_h - 0.5 : 0.0;
                if (fv.has("wp_origin") && fv.at("wp_origin").is_arr() && fv.at("wp_origin").arr().size() >= 3) {
                    ox = fv.at("wp_origin").arr()[0].num();
                    oy = fv.at("wp_origin").arr()[1].num();
                    oz = fv.at("wp_origin").arr()[2].num();
                    if (has_body && oz > 0.2) oz -= 0.5;
                }
                auto pts_bot = read_pts(fv);
                if (pts_bot.size() < 3) {
                    const double r = fv.has("radius") ? std::max(2.0, fv.at("radius").num()) : 9.0;
                    pts_bot = {{ox - r, oy - r}, {ox + r, oy - r}, {ox + r, oy + r}, {ox - r, oy + r}};
                }
                std::vector<std::pair<double, double>> pts_top;
                if (fv.has("profile_pts_top") && fv.at("profile_pts_top").is_arr() && fv.at("profile_pts_top").arr().size() >= 3) {
                    for (const auto& pv : fv.at("profile_pts_top").arr()) {
                        if (pv.is_arr() && pv.arr().size() >= 2)
                            pts_top.emplace_back(pv.arr()[0].num(), pv.arr()[1].num());
                    }
                } else {
                    double cx = 0.0, cy = 0.0;
                    for (const auto& [x, y] : pts_bot) { cx += x; cy += y; }
                    cx /= pts_bot.size(); cy /= pts_bot.size();
                    for (const auto& [x, y] : pts_bot) {
                        pts_top.emplace_back(cx + (x - cx) * tscale, cy + (y - cy) * tscale);
                    }
                }
                BRepBuilderAPI_MakePolygon wb, wt;
                for (const auto& [x, y] : pts_bot) wb.Add(gp_Pnt(x, y, oz));
                wb.Close();
                for (const auto& [x, y] : pts_top) wt.Add(gp_Pnt(x, y, oz + h + (has_body ? 0.5 : 0.0)));
                wt.Close();
                BRepOffsetAPI_ThruSections loft(Standard_True, Standard_True);
                loft.AddWire(wb.Wire());
                loft.AddWire(wt.Wire());
                loft.Build();
                if (loft.IsDone()) {
                    TopoDS_Shape lshape = loft.Shape();
                    if (!has_body) { body = lshape; has_body = true; }
                    else { BRepAlgoAPI_Fuse fop(body, lshape); fop.Build(); if (fop.IsDone()) body = fop.Shape(); }
                }
            } else if (type == "Sweep") {
                const double r = fv.has("radius") ? std::max(0.8, fv.at("radius").num()) : 3.0;
                std::vector<gp_Pnt> path;
                if (fv.has("sweep_path_pts") && fv.at("sweep_path_pts").is_arr()) {
                    for (const auto& pv : fv.at("sweep_path_pts").arr()) {
                        if (pv.is_arr() && pv.arr().size() >= 3)
                            path.emplace_back(pv.arr()[0].num(), pv.arr()[1].num(), pv.arr()[2].num());
                    }
                }
                if (path.size() < 2) {
                    const double z0 = has_body ? base_h - 0.5 : 0.0;
                    path = {gp_Pnt(20.0, 25.0, z0), gp_Pnt(20.0, 25.0, z0 + 10.0), gp_Pnt(34.0, 25.0, z0 + 16.0)};
                }
                BRepBuilderAPI_MakePolygon spine;
                for (const auto& p : path) spine.Add(p);
                gp_Vec tangent(path[0], path[1]);
                if (tangent.Magnitude() > 1e-6) {
                    gp_Ax2 sec_ax(path[0], gp_Dir(tangent));
                    Handle(Geom_Circle) circ = GC_MakeCircle(sec_ax, r).Value();
                    TopoDS_Wire sec_w = BRepBuilderAPI_MakeWire(BRepBuilderAPI_MakeEdge(circ).Edge()).Wire();
                    TopoDS_Face sec_f = BRepBuilderAPI_MakeFace(sec_w, Standard_True).Face();
                    BRepOffsetAPI_MakePipe pipe(spine.Wire(), sec_f);
                    pipe.Build();
                    if (pipe.IsDone()) {
                        TopoDS_Shape pshape = pipe.Shape();
                        if (!has_body) { body = pshape; has_body = true; }
                        else { BRepAlgoAPI_Fuse fop(body, pshape); fop.Build(); if (fop.IsDone()) body = fop.Shape(); }
                    }
                }
            } else if ((type == "LinearPattern" || type == "CircularPattern") && has_body) {
                const uint32_t cnt = fv.has("pattern_count") ? static_cast<uint32_t>(std::clamp(fv.at("pattern_count").num(), 2.0, 12.0)) : 3u;
                const double spacing = fv.has("pattern_spacing_mm") ? fv.at("pattern_spacing_mm").num() : 20.0;
                const double r = fv.has("radius") ? std::max(1.2, fv.at("radius").num()) : 3.0;
                const double h = fv.has("height_or_depth") ? std::max(1.5, fv.at("height_or_depth").num()) : 6.0;
                gp_Pnt org(40.0, 25.0, base_h - 0.5);
                if (fv.has("pattern_origin") && fv.at("pattern_origin").is_arr() && fv.at("pattern_origin").arr().size() >= 3) {
                    const auto& a = fv.at("pattern_origin").arr();
                    org = gp_Pnt(a[0].num(), a[1].num(), a[2].num() > 0.2 ? a[2].num() - 0.5 : base_h - 0.5);
                }
                gp_Vec ax(1.0, 0.0, 0.0);
                if (fv.has("pattern_axis") && fv.at("pattern_axis").is_arr() && fv.at("pattern_axis").arr().size() >= 3) {
                    const auto& a = fv.at("pattern_axis").arr();
                    ax = gp_Vec(a[0].num(), a[1].num(), a[2].num());
                }
                if (ax.Magnitude() < 1e-6) ax = gp_Vec(0.0, 0.0, 1.0);
                ax.Normalize();
                if (type == "LinearPattern") {
                    TopoDS_Shape seed = BRepPrimAPI_MakeCylinder(gp_Ax2(org, gp_Dir(0, 0, 1)), r, h + 0.5).Shape();
                    for (uint32_t k = 0; k < cnt; ++k) {
                        gp_Trsf tr; tr.SetTranslation(ax * (spacing * static_cast<double>(k)));
                        TopoDS_Shape inst = BRepBuilderAPI_Transform(seed, tr, Standard_True).Shape();
                        BRepAlgoAPI_Fuse fop(body, inst); fop.Build(); if (fop.IsDone()) body = fop.Shape();
                    }
                } else {
                    const double orbit = std::max(5.0, spacing);
                    TopoDS_Shape seed = BRepPrimAPI_MakeCylinder(gp_Ax2(gp_Pnt(org.X() + orbit, org.Y(), org.Z()), gp_Dir(0, 0, 1)), r, h + 0.5).Shape();
                    const gp_Ax1 rot_ax(org, gp_Dir(0.0, 0.0, 1.0));
                    for (uint32_t k = 0; k < cnt; ++k) {
                        gp_Trsf tr; tr.SetRotation(rot_ax, (2.0 * M_PI * static_cast<double>(k)) / static_cast<double>(cnt));
                        TopoDS_Shape inst = BRepBuilderAPI_Transform(seed, tr, Standard_True).Shape();
                        BRepAlgoAPI_Fuse fop(body, inst); fop.Build(); if (fop.IsDone()) body = fop.Shape();
                    }
                }
            } else if (type == "Mirror" && has_body) {
                gp_Pnt org(0.0, 0.0, 0.0);
                if (fv.has("pattern_origin") && fv.at("pattern_origin").is_arr() && fv.at("pattern_origin").arr().size() >= 3) {
                    const auto& a = fv.at("pattern_origin").arr();
                    org = gp_Pnt(a[0].num(), a[1].num(), a[2].num());
                }
                gp_Vec nrm(1.0, 0.0, 0.0);
                if (fv.has("pattern_axis") && fv.at("pattern_axis").is_arr() && fv.at("pattern_axis").arr().size() >= 3) {
                    const auto& a = fv.at("pattern_axis").arr();
                    nrm = gp_Vec(a[0].num(), a[1].num(), a[2].num());
                }
                if (nrm.Magnitude() < 1e-6) nrm = gp_Vec(1.0, 0.0, 0.0);
                gp_Trsf tr;
                tr.SetMirror(gp_Ax2(org, gp_Dir(nrm)));
                TopoDS_Shape mirrored = BRepBuilderAPI_Transform(body, tr, Standard_True).Shape();
                BRepAlgoAPI_Fuse fop(body, mirrored);
                fop.Build();
                if (fop.IsDone()) body = fop.Shape();
            }
        }

        if (!has_body || body.IsNull()) return -40;

        // Multi-body assembly support: evaluate extra bodies & rigid mates into a TopoDS_Compound
        if (root.has("bodies") && root.at("bodies").is_arr() && !root.at("bodies").arr().empty()) {
            std::map<uint32_t, gp_Vec> mate_shift;
            if (root.has("mates") && root.at("mates").is_arr()) {
                for (const auto& mv : root.at("mates").arr()) {
                    if (!mv.is_obj()) continue;
                    const uint32_t bid = mv.has("body_b") ? static_cast<uint32_t>(mv.at("body_b").num()) : 1u;
                    const double off = mv.has("offset_mm") ? mv.at("offset_mm").num() : 0.0;
                    gp_Pnt aa(0, 0, 0), ab(0, 0, 0);
                    gp_Vec ax(0, 0, 1);
                    if (mv.has("anchor_a") && mv.at("anchor_a").is_arr() && mv.at("anchor_a").arr().size() >= 3) {
                        const auto& a = mv.at("anchor_a").arr(); aa = gp_Pnt(a[0].num(), a[1].num(), a[2].num());
                    }
                    if (mv.has("anchor_b") && mv.at("anchor_b").is_arr() && mv.at("anchor_b").arr().size() >= 3) {
                        const auto& a = mv.at("anchor_b").arr(); ab = gp_Pnt(a[0].num(), a[1].num(), a[2].num());
                    }
                    if (mv.has("axis") && mv.at("axis").is_arr() && mv.at("axis").arr().size() >= 3) {
                        const auto& a = mv.at("axis").arr(); ax = gp_Vec(a[0].num(), a[1].num(), a[2].num());
                    }
                    if (ax.Magnitude() > 1e-6) ax.Normalize();
                    mate_shift[bid] = gp_Vec(ab, aa) + ax * off;
                }
            }
            BRep_Builder builder;
            TopoDS_Compound comp;
            builder.MakeCompound(comp);
            builder.Add(comp, body);
            for (const auto& bv : root.at("bodies").arr()) {
                if (!bv.is_obj()) continue;
                const uint32_t bid = bv.has("id") ? static_cast<uint32_t>(bv.at("id").num()) : 1u;
                const std::string pkind = bv.has("prim_kind") ? bv.at("prim_kind").str() : "Box";
                gp_Pnt pos(0, 0, base_h);
                if (bv.has("position") && bv.at("position").is_arr() && bv.at("position").arr().size() >= 3) {
                    const auto& a = bv.at("position").arr(); pos = gp_Pnt(a[0].num(), a[1].num(), a[2].num());
                }
                double sx = 20.0, sy = 20.0, sz = 10.0;
                if (bv.has("size") && bv.at("size").is_arr() && bv.at("size").arr().size() >= 3) {
                    const auto& a = bv.at("size").arr(); sx = a[0].num(); sy = a[1].num(); sz = a[2].num();
                }
                if (mate_shift.count(bid)) pos.Translate(mate_shift[bid]);
                TopoDS_Shape sub;
                if (pkind == "Cylinder") {
                    sub = BRepPrimAPI_MakeCylinder(gp_Ax2(pos, gp_Dir(0, 0, 1)), std::max(1.0, sx), std::max(1.0, sz)).Shape();
                } else if (pkind == "Cone") {
                    sub = BRepPrimAPI_MakeCone(gp_Ax2(pos, gp_Dir(0, 0, 1)), std::max(1.0, sx), std::max(0.5, sy), std::max(1.0, sz)).Shape();
                } else {
                    sub = BRepPrimAPI_MakeBox(pos, std::max(1.0, sx), std::max(1.0, sy), std::max(1.0, sz)).Shape();
                }
                builder.Add(comp, sub);
            }
            body = comp;
        }

        const int32_t wrc = write_step_if_requested(body, step_out_path);
        if (wrc != 0) return wrc;
        inspect_shape(body, deflection_mm, out_report, out_mesh);
        if (out_report) {
            out_report->fillet_clamped = fillet_clamped;
            out_report->applied_fillet_mm = applied_fillet;
            out_report->tracked_lineage_edges = tracked_lineage_edges;
        }
        return 0;
    } catch (...) {
        return -99;
    }
}

size_t tcad_occt_export_hlr_svg(
    const char* tcad_json,
    char* out_buf,
    size_t out_buf_cap,
    uint32_t* out_visible_edges,
    uint32_t* out_hidden_edges
) {
    try {
        if (!tcad_json || tcad_json[0] == '\0') return 0;
        // Build shape into a temp STEP or evaluate via tcad_occt_eval_project-compatible path
        // Re-evaluate primary BaseExtrude + Pocket/Hole/Fillet via STEP round-trip or direct HLR
        const std::string tmp_step = "tcad_hlr_tmp.step";
        tcad_occt_report_t rep{};
        if (tcad_occt_eval_project(tcad_json, 0.08, tmp_step.c_str(), &rep, nullptr) != 0) return 0;
        STEPControl_Reader reader;
        if (reader.ReadFile(tmp_step.c_str()) != IFSelect_RetDone) return 0;
        reader.TransferRoots();
        TopoDS_Shape shape = reader.OneShape();
        std::remove(tmp_step.c_str());
        if (shape.IsNull()) return 0;

        struct Seg2 { double x0, y0, x1, y1; bool hidden; };
        auto project_view = [&](const gp_Ax2& view_ax, std::vector<Seg2>& out_segs, uint32_t& vis_cnt, uint32_t& hid_cnt) {
            Handle(HLRBRep_Algo) hlr = new HLRBRep_Algo();
            hlr->Add(shape);
            hlr->Projector(HLRAlgo_Projector(view_ax));
            hlr->Update();
            hlr->Hide();
            HLRBRep_HLRToShape shapes(hlr);

            auto sample_comp = [&](const TopoDS_Shape& comp, bool is_hidden) {
                if (comp.IsNull()) return;
                for (TopExp_Explorer exp(comp, TopAbs_EDGE); exp.More(); exp.Next()) {
                    const TopoDS_Edge e = TopoDS::Edge(exp.Current());
                    if (BRep_Tool::Degenerated(e)) continue;
                    BRepAdaptor_Curve crv(e);
                    GCPnts_UniformDeflection sampler(crv, 0.25);
                    if (sampler.IsDone() && sampler.NbPoints() >= 2) {
                        if (is_hidden) ++hid_cnt; else ++vis_cnt;
                        for (int k = 1; k < sampler.NbPoints(); ++k) {
                            const gp_Pnt a = sampler.Value(k), b = sampler.Value(k + 1);
                            out_segs.push_back({a.X(), a.Y(), b.X(), b.Y(), is_hidden});
                        }
                    }
                }
            };
            sample_comp(shapes.VCompound(), false);
            sample_comp(shapes.OutLineVCompound(), false);
            sample_comp(shapes.HCompound(), true);
            sample_comp(shapes.OutLineHCompound(), true);
        };

        std::vector<Seg2> top_s, front_s, right_s;
        uint32_t vis = 0, hid = 0;
        project_view(gp_Ax2(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0)), top_s, vis, hid);
        project_view(gp_Ax2(gp_Pnt(0, 0, 0), gp_Dir(0, -1, 0), gp_Dir(1, 0, 0)), front_s, vis, hid);
        project_view(gp_Ax2(gp_Pnt(0, 0, 0), gp_Dir(1, 0, 0), gp_Dir(0, 1, 0)), right_s, vis, hid);

        if (out_visible_edges) *out_visible_edges = vis;
        if (out_hidden_edges) *out_hidden_edges = hid;

        auto bounds = [](const std::vector<Seg2>& segs) {
            double x0 = 1e18, y0 = 1e18, x1 = -1e18, y1 = -1e18;
            for (const auto& s : segs) {
                x0 = std::min({x0, s.x0, s.x1}); x1 = std::max({x1, s.x0, s.x1});
                y0 = std::min({y0, s.y0, s.y1}); y1 = std::max({y1, s.y0, s.y1});
            }
            if (x0 > x1) { x0 = y0 = 0.0; x1 = y1 = 50.0; }
            return std::array<double, 4>{x0, y0, x1, y1};
        };
        const auto bt = bounds(top_s), bf = bounds(front_s), br = bounds(right_s);
        const double wt = std::max(1.0, bt[2] - bt[0]), ht = std::max(1.0, bt[3] - bt[1]);
        const double wf = std::max(1.0, bf[2] - bf[0]), hf = std::max(1.0, bf[3] - bf[1]);
        const double wr = std::max(1.0, br[2] - br[0]);
        const double gap = 20.0, pad = 16.0;
        const double tw = 2.0 * pad + std::max(wt, wf) + gap + wr;
        const double th = 2.0 * pad + ht + gap + hf + 12.0;

        std::ostringstream os;
        os << std::fixed << std::setprecision(3);
        os << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
           << "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" << tw << "mm\" height=\"" << th
           << "mm\" viewBox=\"0 0 " << tw << " " << th << "\">\n"
           << "  <title>TactileCAD OpenCASCADE HLR 3-View Engineering Blueprint</title>\n"
           << "  <rect x=\"0\" y=\"0\" width=\"" << tw << "\" height=\"" << th << "\" fill=\"#f7f9fc\"/>\n";
        auto emit_view = [&](const std::vector<Seg2>& segs, const std::array<double, 4>& b, double ox, double oy, const char* lbl) {
            os << "  <g data-view=\"" << lbl << "\">\n";
            os << "    <g stroke=\"#64748b\" stroke-width=\"0.28\" stroke-dasharray=\"1.8 1.2\" fill=\"none\">\n";
            for (const auto& s : segs) if (s.hidden)
                os << "      <line x1=\"" << (ox + s.x0 - b[0]) << "\" y1=\"" << (oy + b[3] - s.y0)
                   << "\" x2=\"" << (ox + s.x1 - b[0]) << "\" y2=\"" << (oy + b[3] - s.y1) << "\"/>\n";
            os << "    </g>\n    <g stroke=\"#123a63\" stroke-width=\"0.42\" stroke-linecap=\"round\" fill=\"none\">\n";
            for (const auto& s : segs) if (!s.hidden)
                os << "      <line x1=\"" << (ox + s.x0 - b[0]) << "\" y1=\"" << (oy + b[3] - s.y0)
                   << "\" x2=\"" << (ox + s.x1 - b[0]) << "\" y2=\"" << (oy + b[3] - s.y1) << "\"/>\n";
            os << "    </g>\n  </g>\n";
        };
        emit_view(top_s, bt, pad, pad, "TOP");
        emit_view(front_s, bf, pad, pad + ht + gap, "FRONT");
        emit_view(right_s, br, pad + std::max(wt, wf) + gap, pad + ht + gap, "RIGHT");
        os << "</svg>\n";
        const std::string res = os.str();
        if (out_buf && out_buf_cap > 0) {
            const size_t n = std::min(res.size(), out_buf_cap - 1);
            std::memcpy(out_buf, res.data(), n);
            out_buf[n] = '\0';
        }
        return res.size();
    } catch (...) {
        return 0;
    }
}

static XCAFDimTolObjects_GeomToleranceType map_xcaf_gdt_type(const std::string& s) {
    if (s == "Straightness") return XCAFDimTolObjects_GeomToleranceType_Straightness;
    if (s == "Flatness") return XCAFDimTolObjects_GeomToleranceType_Flatness;
    if (s == "Circularity" || s == "Roundness") return XCAFDimTolObjects_GeomToleranceType_CircularityOrRoundness;
    if (s == "Cylindricity") return XCAFDimTolObjects_GeomToleranceType_Cylindricity;
    if (s == "ProfileOfLine") return XCAFDimTolObjects_GeomToleranceType_ProfileOfLine;
    if (s == "ProfileOfSurface") return XCAFDimTolObjects_GeomToleranceType_ProfileOfSurface;
    if (s == "Perpendicularity") return XCAFDimTolObjects_GeomToleranceType_Perpendicularity;
    if (s == "Angularity") return XCAFDimTolObjects_GeomToleranceType_Angularity;
    if (s == "Parallelism") return XCAFDimTolObjects_GeomToleranceType_Parallelism;
    if (s == "Position") return XCAFDimTolObjects_GeomToleranceType_Position;
    if (s == "Concentricity") return XCAFDimTolObjects_GeomToleranceType_Concentricity;
    if (s == "Coaxiality") return XCAFDimTolObjects_GeomToleranceType_Coaxiality;
    if (s == "Symmetry") return XCAFDimTolObjects_GeomToleranceType_Symmetry;
    if (s == "CircularRunout") return XCAFDimTolObjects_GeomToleranceType_CircularRunout;
    if (s == "TotalRunout") return XCAFDimTolObjects_GeomToleranceType_TotalRunout;
    return XCAFDimTolObjects_GeomToleranceType_Flatness;
}

static TopoDS_Face find_best_face_near(const TopoDS_Shape& shape, const gp_Pnt& anchor, const gp_Dir& normal, bool prefer_cyl) {
    TopoDS_Face best;
    double best_score = 1e18;
    for (TopExp_Explorer exp(shape, TopAbs_FACE); exp.More(); exp.Next()) {
        const TopoDS_Face f = TopoDS::Face(exp.Current());
        GProp_GProps props;
        BRepGProp::SurfaceProperties(f, props);
        const gp_Pnt c = props.CentreOfMass();
        double score = c.Distance(anchor);
        BRepGProp_Face gf(f);
        double u1, u2, v1, v2;
        gf.Bounds(u1, u2, v1, v2);
        gp_Pnt p; gp_Vec n;
        gf.Normal(0.5 * (u1 + u2), 0.5 * (v1 + v2), p, n);
        if (n.Magnitude() > 1e-6) {
            n.Normalize();
            if (!prefer_cyl) {
                const double align = 1.0 - std::abs(n.Dot(gp_Vec(normal)));
                score += 40.0 * align;
            }
        }
        if (score < best_score) { best_score = score; best = f; }
    }
    return best;
}

int32_t tcad_occt_export_pmi_step_ap242(
    const char* tcad_json,
    const char* step_out_path,
    tcad_occt_pmi_report_t* out_report
) {
    try {
        if (!tcad_json || !step_out_path || step_out_path[0] == '\0') return -1;
        if (out_report) std::memset(out_report, 0, sizeof(*out_report));

        // 1. Evaluate the exact OCCT B-Rep solid first
        const std::string tmp_geom = std::string(step_out_path) + ".geom.tmp.step";
        tcad_occt_report_t rep{};
        if (tcad_occt_eval_project(tcad_json, 0.08, tmp_geom.c_str(), &rep, nullptr) != 0) return -2;
        STEPControl_Reader rdr;
        if (rdr.ReadFile(tmp_geom.c_str()) != IFSelect_RetDone) { std::remove(tmp_geom.c_str()); return -3; }
        rdr.TransferRoots();
        TopoDS_Shape body = rdr.OneShape();
        std::remove(tmp_geom.c_str());
        if (body.IsNull()) return -4;

        // 2. Build XCAF Document via XCAFApp_Application so destructor & ViewTool close cleanly
        Handle(XCAFApp_Application) xapp = XCAFApp_Application::GetApplication();
        Handle(TDocStd_Document) xdoc;
        xapp->NewDocument("MDTV-XCAF", xdoc);
        Handle(XCAFDoc_ShapeTool) shapeTool = XCAFDoc_DocumentTool::ShapeTool(xdoc->Main());
        Handle(XCAFDoc_DimTolTool) dimTolTool = XCAFDoc_DocumentTool::DimTolTool(xdoc->Main());
        Handle(XCAFDoc_ViewTool) viewTool = XCAFDoc_DocumentTool::ViewTool(xdoc->Main());

        TDF_Label shapeL = shapeTool->AddShape(body, Standard_False);
        TDF_LabelSequence allShapeLabels;
        allShapeLabels.Append(shapeL);
        TDF_LabelSequence allGdtLabels;

        auto bind_face_label = [&](const gp_Pnt& anchor, const gp_Dir& normal, bool is_fos) -> TDF_Label {
            TopoDS_Face f = find_best_face_near(body, anchor, normal, is_fos);
            if (f.IsNull()) return shapeL;
            TDF_Label sub = shapeTool->AddSubShape(shapeL, f);
            return sub.IsNull() ? shapeL : sub;
        };

        const std::string jstr(tcad_json);
        MiniJsonParser parser(jstr);
        const MiniJson root = parser.parse();
        std::map<std::string, TDF_Label> datum_labels;
        uint32_t n_datums = 0, n_fcfs = 0, n_dims = 0, n_views = 0;

        if (root.has("pmi") && root.at("pmi").is_obj()) {
            const auto& pmi = root.at("pmi");
            auto read_pnt = [](const MiniJson& v, gp_Pnt def) -> gp_Pnt {
                if (!v.is_arr() || v.arr().size() < 3) return def;
                return gp_Pnt(v.arr()[0].num(), v.arr()[1].num(), v.arr()[2].num());
            };
            auto read_dir = [](const MiniJson& v, gp_Dir def) -> gp_Dir {
                if (!v.is_arr() || v.arr().size() < 3) return def;
                const double x = v.arr()[0].num(), y = v.arr()[1].num(), z = v.arr()[2].num();
                if (x * x + y * y + z * z < 1e-12) return def;
                return gp_Dir(x, y, z);
            };

            // Datums
            if (pmi.has("datums") && pmi.at("datums").is_arr()) {
                for (const auto& dv : pmi.at("datums").arr()) {
                    const std::string lbl = dv.has("label") ? dv.at("label").str() : "A";
                    const std::string tag = dv.has("host_face_tag") ? dv.at("host_face_tag").str() : "CapBottom";
                    const bool is_fos = dv.has("is_feature_of_size") && dv.at("is_feature_of_size").boolean();
                    const gp_Pnt pt = dv.has("anchor_pt") ? read_pnt(dv.at("anchor_pt"), gp_Pnt(40, 25, 0)) : gp_Pnt(40, 25, 0);
                    const gp_Dir nr = dv.has("anchor_normal") ? read_dir(dv.at("anchor_normal"), gp_Dir(0, 0, -1)) : gp_Dir(0, 0, -1);

                    TDF_Label datL = dimTolTool->AddDatum();
                    Handle(XCAFDimTolObjects_DatumObject) dObj = new XCAFDimTolObjects_DatumObject();
                    dObj->SetName(new TCollection_HAsciiString(lbl.c_str()));
                    dObj->SetSemanticName(new TCollection_HAsciiString(tag.c_str()));
                    dObj->SetPosition(static_cast<Standard_Integer>(n_datums + 1));
                    dObj->SetPoint(pt);
                    dObj->SetPlane(gp_Ax2(pt, nr));
                    XCAFDoc_Datum::Set(datL)->SetObject(dObj);

                    TDF_LabelSequence targetSeq;
                    targetSeq.Append(bind_face_label(pt, nr, is_fos));
                    dimTolTool->SetDatum(targetSeq, datL);
                    datum_labels[lbl] = datL;
                    allGdtLabels.Append(datL);
                    ++n_datums;
                }
            }

            // Feature Control Frames (Geometric Tolerances)
            if (pmi.has("fcfs") && pmi.at("fcfs").is_arr()) {
                for (const auto& fv : pmi.at("fcfs").arr()) {
                    const std::string nm = fv.has("name") ? fv.at("name").str() : "FCF";
                    const std::string ch = fv.has("characteristic") ? fv.at("characteristic").str() : "Flatness";
                    const double tval = fv.has("tolerance_mm") ? fv.at("tolerance_mm").num() : 0.05;
                    const std::string zs = fv.has("zone_shape") ? fv.at("zone_shape").str() : "None";
                    const std::string mm = fv.has("mat_mod") ? fv.at("mat_mod").str() : "RFS";
                    const bool is_fos = fv.has("is_feature_of_size") && fv.at("is_feature_of_size").boolean();
                    const gp_Pnt pt = fv.has("anchor_pt") ? read_pnt(fv.at("anchor_pt"), gp_Pnt(40, 25, 18)) : gp_Pnt(40, 25, 18);
                    const gp_Dir nr = fv.has("anchor_normal") ? read_dir(fv.at("anchor_normal"), gp_Dir(0, 0, 1)) : gp_Dir(0, 0, 1);

                    TDF_Label tolL = dimTolTool->AddGeomTolerance();
                    Handle(XCAFDimTolObjects_GeomToleranceObject) tObj = new XCAFDimTolObjects_GeomToleranceObject();
                    tObj->SetSemanticName(new TCollection_HAsciiString(nm.c_str()));
                    tObj->SetType(map_xcaf_gdt_type(ch));
                    tObj->SetValue(tval);
                    if (zs == "Diameter") tObj->SetTypeOfValue(XCAFDimTolObjects_GeomToleranceTypeValue_Diameter);
                    else if (zs == "SphericalDiameter") tObj->SetTypeOfValue(XCAFDimTolObjects_GeomToleranceTypeValue_SphericalDiameter);
                    else tObj->SetTypeOfValue(XCAFDimTolObjects_GeomToleranceTypeValue_None);
                    if (mm == "MMC") tObj->SetMaterialRequirementModifier(XCAFDimTolObjects_GeomToleranceMatReqModif_M);
                    else if (mm == "LMC") tObj->SetMaterialRequirementModifier(XCAFDimTolObjects_GeomToleranceMatReqModif_L);
                    else tObj->SetMaterialRequirementModifier(XCAFDimTolObjects_GeomToleranceMatReqModif_None);
                    tObj->SetPoint(pt);
                    tObj->SetPlane(gp_Ax2(pt, nr));
                    XCAFDoc_GeomTolerance::Set(tolL)->SetObject(tObj);

                    dimTolTool->SetGeomTolerance(bind_face_label(pt, nr, is_fos), tolL);
                    if (fv.has("datums") && fv.at("datums").is_arr()) {
                        int pos_idx = 1;
                        for (const auto& drv : fv.at("datums").arr()) {
                            const std::string dl = drv.is_obj() ? (drv.has("label") ? drv.at("label").str() : "") : drv.str();
                            if (datum_labels.count(dl)) {
                                // Bind datum to this geometric tolerance with precedence position
                                TDF_Label drefL = datum_labels[dl];
                                dimTolTool->SetDatumToGeomTol(drefL, tolL);
                                (void)pos_idx;
                                ++pos_idx;
                            }
                        }
                    }
                    allGdtLabels.Append(tolL);
                    ++n_fcfs;
                }
            }

            // Dimensions
            if (pmi.has("dimensions") && pmi.at("dimensions").is_arr()) {
                for (const auto& dv : pmi.at("dimensions").arr()) {
                    const std::string nm = dv.has("name") ? dv.at("name").str() : "Dim";
                    const std::string kind = dv.has("kind") ? dv.at("kind").str() : "Linear";
                    const double nom = dv.has("nominal_mm") ? dv.at("nominal_mm").num() : 10.0;
                    const double tp = dv.has("tol_plus_mm") ? dv.at("tol_plus_mm").num() : 0.1;
                    const double tm = dv.has("tol_minus_mm") ? dv.at("tol_minus_mm").num() : -0.1;
                    const gp_Pnt pt = dv.has("anchor_pt") ? read_pnt(dv.at("anchor_pt"), gp_Pnt(40, 25, 18)) : gp_Pnt(40, 25, 18);

                    TDF_Label dimL = dimTolTool->AddDimension();
                    Handle(XCAFDimTolObjects_DimensionObject) dmObj = new XCAFDimTolObjects_DimensionObject();
                    dmObj->SetSemanticName(new TCollection_HAsciiString(nm.c_str()));
                    if (kind == "Diameter" || kind == "HoleCallout") dmObj->SetType(XCAFDimTolObjects_DimensionType_Size_Diameter);
                    else if (kind == "Radius") dmObj->SetType(XCAFDimTolObjects_DimensionType_Size_Radius);
                    else if (kind == "Angular") dmObj->SetType(XCAFDimTolObjects_DimensionType_Size_Angular);
                    else dmObj->SetType(XCAFDimTolObjects_DimensionType_Size_Thickness);
                    dmObj->SetValue(nom);
                    if (std::abs(tp) > 1e-9 || std::abs(tm) > 1e-9) {
                        dmObj->SetUpperTolValue(tp);
                        dmObj->SetLowerTolValue(tm);
                    }
                    XCAFDoc_Dimension::Set(dimL)->SetObject(dmObj);
                    dimTolTool->SetDimension(bind_face_label(pt, gp_Dir(0, 0, 1), kind == "Diameter" || kind == "HoleCallout"), dimL);
                    allGdtLabels.Append(dimL);
                    ++n_dims;
                }
            }

            // MBD Saved Views
            if (pmi.has("saved_views") && pmi.at("saved_views").is_arr()) {
                for (const auto& vv : pmi.at("saved_views").arr()) {
                    const std::string vn = vv.has("name") ? vv.at("name").str() : "All PMI";
                    const double yaw = (vv.has("yaw_deg") ? vv.at("yaw_deg").num() : 38.0) * M_PI / 180.0;
                    const double pit = (vv.has("pitch_deg") ? vv.at("pitch_deg").num() : 28.0) * M_PI / 180.0;
                    const double zoom = vv.has("zoom") ? vv.at("zoom").num() : 1.0;

                    TDF_Label viewL = viewTool->AddView();
                    Handle(XCAFView_Object) vObj = new XCAFView_Object();
                    vObj->SetName(new TCollection_HAsciiString(vn.c_str()));
                    vObj->SetType(XCAFView_ProjectionType_Parallel);
                    vObj->SetProjectionPoint(gp_Pnt(40.0 + 160.0 * std::cos(pit) * std::cos(yaw),
                                                    25.0 + 160.0 * std::cos(pit) * std::sin(yaw),
                                                    9.0  + 160.0 * std::sin(pit)));
                    vObj->SetViewDirection(gp_Dir(std::cos(pit) * std::cos(yaw),
                                                  std::cos(pit) * std::sin(yaw),
                                                  std::sin(pit)));
                    vObj->SetUpDirection(gp_Dir(0.0, 0.0, 1.0));
                    vObj->SetZoomFactor(zoom);
                    vObj->SetWindowHorizontalSize(120.0);
                    vObj->SetWindowVerticalSize(90.0);
                    XCAFDoc_View::Set(viewL)->SetObject(vObj);
                    viewTool->SetView(allShapeLabels, allGdtLabels, viewL);
                    ++n_views;
                }
            }
        }

        // 3. Export via STEPCAFControl_Writer (AP242 Semantic PMI)
        Interface_Static::SetCVal("write.step.schema", "AP242DIS");
        Interface_Static::SetCVal("write.step.unit", "MM");
        STEPCAFControl_Writer writer;
        writer.SetNameMode(Standard_True);
        writer.SetPropsMode(Standard_True);
        writer.SetDimTolMode(Standard_True);
        const Standard_Boolean xfer_ok = writer.Transfer(xdoc, STEPControl_AsIs);
        const IFSelect_ReturnStatus wstat = xfer_ok ? writer.Write(step_out_path) : IFSelect_RetFail;
        xapp->Close(xdoc);
        if (!xfer_ok) { std::cerr << "[OCCT PMI] xfer_ok=false\n"; return -5; }
        if (wstat != IFSelect_RetDone) { std::cerr << "[OCCT PMI] wstat=" << static_cast<int>(wstat) << "\n"; return -6; }

        if (out_report) {
            out_report->valid = 1;
            out_report->datum_count = n_datums;
            out_report->geom_tol_count = n_fcfs;
            out_report->dimension_count = n_dims;
            out_report->view_count = n_views;
        }
        return 0;
    } catch (const Standard_Failure& ex) {
        std::cerr << "[OCCT PMI EXPORT ERR] " << (ex.GetMessageString() ? ex.GetMessageString() : "Standard_Failure") << "\n";
        return -98;
    } catch (...) {
        return -99;
    }
}

int32_t tcad_occt_verify_pmi_step_file(
    const char* step_in_path,
    tcad_occt_pmi_report_t* out_report
) {
    try {
        if (!step_in_path || step_in_path[0] == '\0') return -1;
        if (out_report) std::memset(out_report, 0, sizeof(*out_report));

        Handle(XCAFApp_Application) xapp = XCAFApp_Application::GetApplication();
        Handle(TDocStd_Document) xdoc;
        xapp->NewDocument("MDTV-XCAF", xdoc);
        STEPCAFControl_Reader reader;
        reader.SetNameMode(Standard_True);
        reader.SetPropsMode(Standard_True);
        reader.SetGDTMode(Standard_True);
        reader.SetViewMode(Standard_True);
        if (reader.ReadFile(step_in_path) != IFSelect_RetDone) { xapp->Close(xdoc); return -2; }
        if (!reader.Transfer(xdoc)) { xapp->Close(xdoc); return -3; }

        Handle(XCAFDoc_DimTolTool) dimTolTool = XCAFDoc_DocumentTool::DimTolTool(xdoc->Main());
        Handle(XCAFDoc_ViewTool) viewTool = XCAFDoc_DocumentTool::ViewTool(xdoc->Main());
        TDF_LabelSequence dats, tols, dims, views;
        dimTolTool->GetDatumLabels(dats);
        dimTolTool->GetGeomToleranceLabels(tols);
        dimTolTool->GetDimensionLabels(dims);
        viewTool->GetViewLabels(views);

        if (out_report) {
            out_report->valid = 1;
            out_report->datum_count = static_cast<uint32_t>(dats.Length());
            out_report->geom_tol_count = static_cast<uint32_t>(tols.Length());
            out_report->dimension_count = static_cast<uint32_t>(dims.Length());
            out_report->view_count = static_cast<uint32_t>(views.Length());
        }
        xapp->Close(xdoc);
        return 0;
    } catch (...) {
        return -99;
    }
}

} // extern "C"
