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
#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <GCPnts_UniformDeflection.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepFilletAPI_MakeChamfer.hxx>
#include <BRepFilletAPI_MakeFillet.hxx>
#include <BRepGProp.hxx>
#include <BRepGProp_Face.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepOffsetAPI_MakeThickSolid.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCone.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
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
    const gp_Dir& normal,
    double depth,
    bool offset_back = false
) {
    gp_Ax2 ax(origin, normal);
    const gp_Dir ux = ax.XDirection();
    const gp_Dir uy = ax.YDirection();
    const double back = offset_back ? 0.5 : 0.0;
    BRepBuilderAPI_MakePolygon poly;
    for (const auto& [x, y] : pts) {
        gp_Pnt p = origin.Translated(gp_Vec(ux) * x + gp_Vec(uy) * y - gp_Vec(normal) * back);
        poly.Add(p);
    }
    poly.Close();
    TopoDS_Face face = BRepBuilderAPI_MakeFace(poly.Wire(), Standard_True).Face();
    return BRepPrimAPI_MakePrism(face, gp_Vec(normal) * (depth + back)).Shape();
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
                body = make_poly_prism(pts, gp_Pnt(0.0, 0.0, 0.0), gp_Dir(0.0, 0.0, 1.0), base_h, false);
                has_body = true;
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
                const double max_safe = std::max(0.5, 0.42 * base_min_span);
                double eff_r = req_r;
                if (eff_r > max_safe) {
                    eff_r = max_safe;
                    fillet_clamped = 1;
                }
                applied_fillet = eff_r;
                if (eff_r > 0.1) {
                    if (as_chamfer) {
                        TopTools_IndexedDataMapOfShapeListOfShape edge_faces;
                        TopExp::MapShapesAndAncestors(body, TopAbs_EDGE, TopAbs_FACE, edge_faces);
                        BRepFilletAPI_MakeChamfer ch(body);
                        int added = 0;
                        for (int eidx = 1; eidx <= edge_faces.Extent(); ++eidx) {
                            const TopoDS_Edge e = TopoDS::Edge(edge_faces.FindKey(eidx));
                            TopoDS_Vertex v1, v2;
                            TopExp::Vertices(e, v1, v2);
                            const gp_Pnt p1 = BRep_Tool::Pnt(v1), p2 = BRep_Tool::Pnt(v2);
                            const bool is_vert = std::abs(p1.X() - p2.X()) < 1e-5 &&
                                                 std::abs(p1.Y() - p2.Y()) < 1e-5 &&
                                                 std::abs(p1.Z() - p2.Z()) > 1e-3;
                            if (is_vert && !edge_faces(eidx).IsEmpty()) {
                                ch.Add(eff_r, e);
                                ++added;
                            }
                        }
                        if (added > 0) {
                            ch.Build();
                            if (ch.IsDone()) body = ch.Shape();
                            else fillet_clamped = 1;
                        }
                    } else {
                        BRepFilletAPI_MakeFillet fil(body);
                        int added = 0;
                        for (TopExp_Explorer exp(body, TopAbs_EDGE); exp.More(); exp.Next()) {
                            const TopoDS_Edge e = TopoDS::Edge(exp.Current());
                            TopoDS_Vertex v1, v2;
                            TopExp::Vertices(e, v1, v2);
                            const gp_Pnt p1 = BRep_Tool::Pnt(v1), p2 = BRep_Tool::Pnt(v2);
                            const bool is_vert = std::abs(p1.X() - p2.X()) < 1e-5 &&
                                                 std::abs(p1.Y() - p2.Y()) < 1e-5 &&
                                                 std::abs(p1.Z() - p2.Z()) > 1e-3;
                            if (is_vert) { fil.Add(eff_r, e); ++added; }
                        }
                        if (added > 0) {
                            fil.Build();
                            if (fil.IsDone()) body = fil.Shape();
                            else fillet_clamped = 1;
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
                        tool = make_poly_prism(pts, p_orig, extrude_dir, h_or_d, true);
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
            }
        }

        if (!has_body || body.IsNull()) return -40;
        const int32_t wrc = write_step_if_requested(body, step_out_path);
        if (wrc != 0) return wrc;
        inspect_shape(body, deflection_mm, out_report, out_mesh);
        if (out_report) {
            out_report->fillet_clamped = fillet_clamped;
            out_report->applied_fillet_mm = applied_fillet;
        }
        return 0;
    } catch (...) {
        return -99;
    }
}

} // extern "C"
