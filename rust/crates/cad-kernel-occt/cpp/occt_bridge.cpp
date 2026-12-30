#include "cad-kernel-occt/src/lib.rs.h"

#include <BRepAlgoAPI_Cut.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepGProp_Face.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRep_Tool.hxx>
#include <Poly_Triangulation.hxx>
#include <STEPControl_Writer.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Ax2.hxx>
#include <gp_Pnt.hxx>
#include <gp_Pnt2d.hxx>
#include <gp_Vec.hxx>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <utility>

std::unique_ptr<OcctPartHandle> make_prism_with_holes(
    rust::Slice<const double> poly_xy,
    rust::Slice<const double> holes_xyr,
    double height_mm)
{
    BRepBuilderAPI_MakePolygon poly;
    for (size_t i = 0; i + 1 < poly_xy.size(); i += 2) {
        poly.Add(gp_Pnt(poly_xy[i], poly_xy[i + 1], 0.0));
    }
    poly.Close();

    TopoDS_Face face = BRepBuilderAPI_MakeFace(poly.Wire());
    TopoDS_Shape solid = BRepPrimAPI_MakePrism(face, gp_Vec(0.0, 0.0, height_mm)).Shape();

    for (size_t i = 0; i + 2 < holes_xyr.size(); i += 3) {
        gp_Ax2 ax(gp_Pnt(holes_xyr[i], holes_xyr[i + 1], -1.0), gp_Dir(0.0, 0.0, 1.0));
        TopoDS_Shape cyl = BRepPrimAPI_MakeCylinder(ax, holes_xyr[i + 2], height_mm + 2.0).Shape();
        solid = BRepAlgoAPI_Cut(solid, cyl).Shape();
    }
    return std::make_unique<OcctPartHandle>(solid);
}

OcctMeshOut tessellate_part(const OcctPartHandle& handle, double deflection_mm) {
    OcctMeshOut out;
    BRepMesh_IncrementalMesh mesher(handle.shape, deflection_mm, Standard_False, 0.25, Standard_True);
    mesher.Perform();

    uint32_t face_id = 0;
    for (TopExp_Explorer exp(handle.shape, TopAbs_FACE); exp.More(); exp.Next()) {
        ++face_id;
        TopoDS_Face face = TopoDS::Face(exp.Current());
        TopLoc_Location loc;
        Handle(Poly_Triangulation) tri = BRep_Tool::Triangulation(face, loc);
        if (tri.IsNull()) continue;

        BRepGProp_Face prop(face);
        const uint32_t base = static_cast<uint32_t>(out.positions.size() / 3);
        const gp_Trsf trsf = loc.Transformation();
        const bool reversed = (face.Orientation() == TopAbs_REVERSED);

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
    return out;
}

rust::String export_part_step_ap242(const OcctPartHandle& handle, rust::Str /*part_name*/) {
    STEPControl_Writer writer;
    writer.Transfer(handle.shape, STEPControl_AsIs);
    const auto tmp = std::filesystem::temp_directory_path() / "tcad_occt_cxx_export.step";
    const std::string tmp_s = tmp.string();
    writer.Write(tmp_s.c_str());
    std::ifstream ifs(tmp_s, std::ios::binary);
    std::ostringstream oss;
    oss << ifs.rdbuf();
    ifs.close();
    std::error_code ec;
    std::filesystem::remove(tmp, ec);
    return rust::String(oss.str());
}
