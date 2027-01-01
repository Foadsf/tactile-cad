// TactileCAD Stateful OpenCASCADE 7.9+ Single-Kernel Modelling Session
// License: LGPL-2.1-only WITH OCCT-exception-1.0

#ifndef _USE_MATH_DEFINES
#define _USE_MATH_DEFINES
#endif
#include <cmath>
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#include "tcad_occt_session.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_BooleanOperation.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepFilletAPI_MakeChamfer.hxx>
#include <BRepFilletAPI_MakeFillet.hxx>
#include <BRepGProp.hxx>
#include <BRepGProp_Face.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepOffsetAPI_MakeThickSolid.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <BRepTools_History.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <GCPnts_UniformDeflection.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <GC_MakeCircle.hxx>
#include <GProp_GProps.hxx>
#include <GeomAbs_CurveType.hxx>
#include <GeomAbs_SurfaceType.hxx>
#include <Interface_Static.hxx>
#include <Poly_Triangulation.hxx>
#include <STEPControl_Reader.hxx>
#include <STEPControl_Writer.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <Standard_Failure.hxx>
#include <TopAbs.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_DataMapOfShapeListOfShape.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopTools_ListOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax2.hxx>
#include <gp_Circ.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Dir.hxx>
#include <gp_Lin.hxx>
#include <gp_Pln.hxx>
#include <gp_Pnt.hxx>
#include <gp_Pnt2d.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <unordered_map>

namespace tcad {

namespace {

std::atomic<uint64_t> g_tmp_seq{1};

std::string unique_temp_step_path(const char* prefix) {
    const uint64_t id = g_tmp_seq.fetch_add(1);
    std::ostringstream os;
    os << prefix << "_" << id << ".step";
    return os.str();
}

// Persistent topological name map keyed by TopoDS_Shape::IsSame via linear/indexed lookup.
struct TopoNameTable {
    std::vector<std::pair<TopoDS_Shape, std::string>> entries;

    void set(const TopoDS_Shape& s, const std::string& name) {
        if (s.IsNull() || name.empty()) return;
        for (auto& [k, v] : entries) {
            if (k.IsSame(s)) { v = name; return; }
        }
        entries.emplace_back(s, name);
    }

    std::string get(const TopoDS_Shape& s) const {
        if (s.IsNull()) return {};
        for (const auto& [k, v] : entries) {
            if (k.IsSame(s)) return v;
        }
        return {};
    }

    TopoDS_Shape find_by_name(const TopoDS_Shape& body, TopAbs_ShapeEnum kind, const std::string& name) const {
        if (body.IsNull() || name.empty()) return {};
        TopTools_IndexedMapOfShape map;
        TopExp::MapShapes(body, kind, map);
        for (int i = 1; i <= map.Extent(); ++i) {
            const TopoDS_Shape& cand = map(i);
            if (get(cand) == name) return cand;
        }
        // Prefix fallback for split sub-shapes (e.g. "F:1:cap_top#1") only when exact match is absent
        std::vector<TopoDS_Shape> prefix_matches;
        const std::string pfx = name + "#";
        for (int i = 1; i <= map.Extent(); ++i) {
            const TopoDS_Shape& cand = map(i);
            const std::string n = get(cand);
            if (n.rfind(pfx, 0) == 0) prefix_matches.push_back(cand);
        }
        if (prefix_matches.size() == 1) return prefix_matches.front();
        return {};
    }

    // Prune entries that are no longer in `body`
    void prune_to(const TopoDS_Shape& body) {
        TopTools_IndexedMapOfShape faces, edges;
        TopExp::MapShapes(body, TopAbs_FACE, faces);
        TopExp::MapShapes(body, TopAbs_EDGE, edges);
        std::vector<std::pair<TopoDS_Shape, std::string>> kept;
        kept.reserve(entries.size());
        for (const auto& [s, name] : entries) {
            if ((s.ShapeType() == TopAbs_FACE && faces.Contains(s)) ||
                (s.ShapeType() == TopAbs_EDGE && edges.Contains(s))) {
                kept.emplace_back(s, name);
            }
        }
        entries = std::move(kept);
    }

    void match_untouched_into(TopoNameTable& next, std::set<std::string>& used_names, const TopoDS_Shape& new_body) const {
        auto assign_unique = [&](const TopoDS_Shape& s, const std::string& base) {
            if (base.empty() || s.IsNull()) return;
            std::string nm = base;
            int suffix = 1;
            while (used_names.count(nm) && next.get(s).empty()) {
                nm = base + "#" + std::to_string(suffix++);
            }
            if (next.get(s).empty()) {
                next.set(s, nm);
                used_names.insert(nm);
            }
        };
        TopTools_IndexedMapOfShape new_edges, new_faces;
        TopExp::MapShapes(new_body, TopAbs_EDGE, new_edges);
        TopExp::MapShapes(new_body, TopAbs_FACE, new_faces);
        for (const auto& [old_s, old_name] : entries) {
            if (old_s.IsNull() || used_names.count(old_name)) continue;
            if (old_s.ShapeType() == TopAbs_EDGE) {
                const TopoDS_Edge oe = TopoDS::Edge(old_s);
                if (BRep_Tool::Degenerated(oe)) continue;
                BRepAdaptor_Curve oc(oe);
                const gp_Pnt oa = oc.Value(oc.FirstParameter());
                const gp_Pnt ob = oc.Value(oc.LastParameter());
                const gp_Pnt om = oc.Value(0.5 * (oc.FirstParameter() + oc.LastParameter()));
                for (int ei = 1; ei <= new_edges.Extent(); ++ei) {
                    const TopoDS_Edge ne = TopoDS::Edge(new_edges(ei));
                    if (!next.get(ne).empty() || BRep_Tool::Degenerated(ne)) continue;
                    BRepAdaptor_Curve nc(ne);
                    const gp_Pnt na = nc.Value(nc.FirstParameter());
                    const gp_Pnt nb = nc.Value(nc.LastParameter());
                    const gp_Pnt nm = nc.Value(0.5 * (nc.FirstParameter() + nc.LastParameter()));
                    const bool same_ends = (oa.Distance(na) < 1e-3 && ob.Distance(nb) < 1e-3) ||
                                           (oa.Distance(nb) < 1e-3 && ob.Distance(na) < 1e-3);
                    if (same_ends && om.Distance(nm) < 1e-3) {
                        assign_unique(ne, old_name);
                        break;
                    }
                }
            } else if (old_s.ShapeType() == TopAbs_FACE) {
                const TopoDS_Face of = TopoDS::Face(old_s);
                GProp_GProps op_g; BRepGProp::SurfaceProperties(of, op_g);
                const gp_Pnt oc = op_g.CentreOfMass();
                const double oa = op_g.Mass();
                for (int fi = 1; fi <= new_faces.Extent(); ++fi) {
                    const TopoDS_Face nf = TopoDS::Face(new_faces(fi));
                    if (!next.get(nf).empty()) continue;
                    GProp_GProps np_g; BRepGProp::SurfaceProperties(nf, np_g);
                    if (oc.Distance(np_g.CentreOfMass()) < 1e-3 && std::abs(oa - np_g.Mass()) < 1e-2) {
                        assign_unique(nf, old_name);
                        break;
                    }
                }
            }
        }
    }

    // Propagate names through any BRepBuilderAPI_MakeShape (Boolean, Fillet, Chamfer, Shell, Prism)
    template <typename OpT>
    void propagate_from_op(OpT& op, const TopoDS_Shape& new_body) {
        TopoNameTable next;
        std::set<std::string> used_names;

        auto assign_unique = [&](const TopoDS_Shape& s, const std::string& base) {
            if (base.empty() || s.IsNull()) return;
            std::string nm = base;
            int suffix = 1;
            while (used_names.count(nm) && next.get(s).empty()) {
                nm = base + "#" + std::to_string(suffix++);
            }
            if (next.get(s).empty()) {
                next.set(s, nm);
                used_names.insert(nm);
            }
        };

        for (const auto& [old_s, old_name] : entries) {
            if (old_s.IsNull()) continue;
            const TopTools_ListOfShape& mod = op.Modified(old_s);
            if (!mod.IsEmpty()) {
                for (TopTools_ListIteratorOfListOfShape it(mod); it.More(); it.Next()) {
                    if (it.Value().ShapeType() == old_s.ShapeType()) {
                        assign_unique(it.Value(), old_name);
                    }
                }
            } else if (!op.IsDeleted(old_s)) {
                assign_unique(old_s, old_name);
            }
        }
        next.prune_to(new_body);
        match_untouched_into(next, used_names, new_body);
        entries = std::move(next.entries);
    }

    void propagate_from_history(const Handle(BRepTools_History)& hist, const TopoDS_Shape& new_body) {
        if (hist.IsNull()) {
            prune_to(new_body);
            return;
        }
        TopoNameTable next;
        std::set<std::string> used_names;
        auto assign_unique = [&](const TopoDS_Shape& s, const std::string& base) {
            if (base.empty() || s.IsNull()) return;
            std::string nm = base;
            int suffix = 1;
            while (used_names.count(nm) && next.get(s).empty()) {
                nm = base + "#" + std::to_string(suffix++);
            }
            if (next.get(s).empty()) {
                next.set(s, nm);
                used_names.insert(nm);
            }
        };

        for (const auto& [old_s, old_name] : entries) {
            if (old_s.IsNull()) continue;
            if (BRepTools_History::IsSupportedType(old_s)) {
                const TopTools_ListOfShape& mod = hist->Modified(old_s);
                if (!mod.IsEmpty()) {
                    for (TopTools_ListIteratorOfListOfShape it(mod); it.More(); it.Next()) {
                        if (it.Value().ShapeType() == old_s.ShapeType()) {
                            assign_unique(it.Value(), old_name);
                        }
                    }
                    continue;
                }
                if (hist->IsRemoved(old_s)) continue;
            }
            assign_unique(old_s, old_name);
        }
        next.prune_to(new_body);
        match_untouched_into(next, used_names, new_body);
        entries = std::move(next.entries);
    }

    void fill_unnamed(const TopoDS_Shape& body, uint32_t fid, const char* tag) {
        TopTools_IndexedMapOfShape faces, edges;
        TopExp::MapShapes(body, TopAbs_FACE, faces);
        TopExp::MapShapes(body, TopAbs_EDGE, edges);
        int fi = 0;
        for (int i = 1; i <= faces.Extent(); ++i) {
            if (get(faces(i)).empty()) {
                set(faces(i), "F:" + std::to_string(fid) + ":" + tag + ":" + std::to_string(fi++));
            }
        }
        int ei = 0;
        for (int i = 1; i <= edges.Extent(); ++i) {
            if (get(edges(i)).empty()) {
                set(edges(i), "E:" + std::to_string(fid) + ":" + tag + ":" + std::to_string(ei++));
            }
        }
    }
};

struct PlaneFrame {
    gp_Pnt origin;
    gp_Dir normal;
    gp_Dir u;
    gp_Dir v;
};

PlaneFrame make_datum_frame(const std::string& plane_mode) {
    if (plane_mode == "XZ") {
        return {gp_Pnt(0, 0, 0), gp_Dir(0, -1, 0), gp_Dir(1, 0, 0), gp_Dir(0, 0, 1)};
    }
    if (plane_mode == "YZ") {
        return {gp_Pnt(0, 0, 0), gp_Dir(1, 0, 0), gp_Dir(0, 1, 0), gp_Dir(0, 0, 1)};
    }
    // Default XY
    return {gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0), gp_Dir(0, 1, 0)};
}

bool compute_planar_face_frame(const TopoDS_Face& face, PlaneFrame& out,
                               double* u_span_out = nullptr, double* v_span_out = nullptr,
                               const TopoDS_Shape* solid_opt = nullptr) {
    BRepAdaptor_Surface surf(face, Standard_True);
    if (surf.GetType() != GeomAbs_Plane) return false;
    const gp_Pln pln = surf.Plane();
    gp_Dir n = pln.Axis().Direction();
    // Use BRepGProp_Face::Normal which respects the face's exact topological orientation
    {
        const double um = 0.5 * (surf.FirstUParameter() + surf.LastUParameter());
        const double vm = 0.5 * (surf.FirstVParameter() + surf.LastVParameter());
        gp_Pnt sp;
        gp_Vec nv;
        BRepGProp_Face gpf(face);
        gpf.Normal(um, vm, sp, nv);
        if (nv.SquareMagnitude() > 1e-12) {
            n = gp_Dir(nv);
        } else if (face.Orientation() == TopAbs_REVERSED) {
            n.Reverse();
        }
    }
    // If the owning solid is provided, verify outwardness geometrically via point classification
    if (solid_opt && !solid_opt->IsNull()) {
        GProp_GProps fp;
        BRepGProp::SurfaceProperties(face, fp);
        const gp_Pnt probe = fp.CentreOfMass().Translated(gp_Vec(n) * 0.05);
        BRepClass3d_SolidClassifier clf(*solid_opt, probe, 1e-4);
        if (clf.State() == TopAbs_IN) {
            n.Reverse();
        }
    }

    // Right-handed screen-aligned basis for ANY planar face (R2 & K2):
    // Looking from +n toward the face with up_ref pointing up on screen:
    //   u = normalize(up_ref x n) -> strictly +X right on screen
    //   v = normalize(n x u)      -> strictly +Y up on screen (and u x v == n)
    gp_Vec up_ref = (std::abs(n.Z()) < 0.99)
        ? gp_Vec(0.0, 0.0, 1.0)
        : ((n.Z() > 0.0) ? gp_Vec(0.0, 1.0, 0.0) : gp_Vec(0.0, -1.0, 0.0));
    gp_Vec u_vec = up_ref.Crossed(gp_Vec(n));
    if (u_vec.SquareMagnitude() < 1e-12) {
        u_vec = gp_Vec(1.0, 0.0, 0.0);
    } else {
        u_vec.Normalize();
    }
    gp_Vec v_vec = gp_Vec(n).Crossed(u_vec);
    v_vec.Normalize();

    // Project all boundary vertices & curve samples onto (u, v) to place origin at the face's
    // screen bottom-left corner so [0..u_span] x [0..v_span] covers the entire face (R2 & K2).
    const gp_Pnt p_ref = pln.Location();
    double min_u = 1e18, max_u = -1e18, min_v = 1e18, max_v = -1e18;
    auto acc_pt = [&](const gp_Pnt& p) {
        const gp_Vec d(p_ref, p);
        const double uu = d.Dot(u_vec);
        const double vv = d.Dot(v_vec);
        min_u = std::min(min_u, uu); max_u = std::max(max_u, uu);
        min_v = std::min(min_v, vv); max_v = std::max(max_v, vv);
    };
    for (TopExp_Explorer ee(face, TopAbs_EDGE); ee.More(); ee.Next()) {
        const TopoDS_Edge edge = TopoDS::Edge(ee.Current());
        if (BRep_Tool::Degenerated(edge)) continue;
        BRepAdaptor_Curve crv(edge);
        const double t0 = crv.FirstParameter(), t1 = crv.LastParameter();
        const int nsamples = (crv.GetType() == GeomAbs_Line) ? 2 : 32;
        for (int k = 0; k <= nsamples; ++k) {
            const double t = t0 + (t1 - t0) * (static_cast<double>(k) / nsamples);
            acc_pt(crv.Value(t));
        }
    }
    if (min_u > max_u) {
        GProp_GProps props;
        BRepGProp::SurfaceProperties(face, props);
        acc_pt(props.CentreOfMass());
    }
    out.origin = p_ref.Translated(u_vec * min_u + v_vec * min_v);
    out.normal = n;
    out.u = gp_Dir(u_vec);
    out.v = gp_Dir(v_vec);
    if (u_span_out) *u_span_out = std::max(0.0, max_u - min_u);
    if (v_span_out) *v_span_out = std::max(0.0, max_v - min_v);
    return true;
}

gp_Pnt plane_to_3d(const PlaneFrame& f, double u, double v, double lift = 0.0) {
    return f.origin.Translated(gp_Vec(f.u) * u + gp_Vec(f.v) * v + gp_Vec(f.normal) * lift);
}

struct WireCurveSeg {
    bool is_arc{false};
    Vec2 a{0.0, 0.0};
    Vec2 b{0.0, 0.0};
    Vec2 mid{0.0, 0.0}; // through-point on arc
};

struct WireLoopSpec {
    bool is_circle{false};
    double cx{0.0}, cy{0.0}, r{0.0};
    std::vector<Vec2> poly;
    std::vector<WireCurveSeg> curves; // non-empty for Slots and mixed Line+Arc chains
    double corner_radius{0.0};
};

// Extract closed loops from SketchData; returns false with plain-language reason if open or empty.
bool extract_sketch_loops(const SketchData& sk, std::vector<WireLoopSpec>& out_loops, std::string& err) {
    out_loops.clear();
    std::unordered_map<uint32_t, Vec2> pts;
    for (const auto& p : sk.points) pts[p.id] = {p.x, p.y};

    struct Seg { uint32_t a, b; bool is_arc{false}; Vec2 mid{0.0, 0.0}; bool used{false}; };
    std::vector<Seg> line_segs;

    for (const auto& e : sk.entities) {
        if (e.construction) continue; // Construction geometry never forms extruded profiles
        if (e.kind == "Circle") {
            auto it = pts.find(e.p0);
            if (it == pts.end() || e.radius <= 1e-4) {
                err = "Circle has invalid radius or center";
                return false;
            }
            WireLoopSpec ls;
            ls.is_circle = true;
            ls.cx = it->second.x;
            ls.cy = it->second.y;
            ls.r = e.radius;
            out_loops.push_back(ls);
        } else if (e.kind == "Rect") {
            auto i0 = pts.find(e.p0), i1 = pts.find(e.p1), i2 = pts.find(e.p2), i3 = pts.find(e.p3);
            if (i0 == pts.end() || i1 == pts.end() || i2 == pts.end() || i3 == pts.end()) {
                err = "Rectangle is missing corner points";
                return false;
            }
            WireLoopSpec ls;
            ls.poly = {i0->second, i1->second, i2->second, i3->second};
            if (std::abs(polygon_signed_area_2d(ls.poly)) < 1e-6) {
                err = "Rectangle has zero area";
                return false;
            }
            if (polygon_signed_area_2d(ls.poly) < 0.0) std::reverse(ls.poly.begin(), ls.poly.end());
            out_loops.push_back(ls);
        } else if (e.kind == "Slot") {
            auto i0 = pts.find(e.p0), i1 = pts.find(e.p1);
            if (i0 == pts.end() || i1 == pts.end() || e.radius <= 1e-4) {
                err = "Slot has invalid centers or radius";
                return false;
            }
            const Vec2 c0 = i0->second, c1 = i1->second;
            const double len = c0.dist(c1);
            if (len < 1e-4) {
                WireLoopSpec ls;
                ls.is_circle = true; ls.cx = c0.x; ls.cy = c0.y; ls.r = e.radius;
                out_loops.push_back(ls);
            } else {
                const Vec2 dir = (c1 - c0) * (1.0 / len);
                const Vec2 perp{-dir.y, dir.x}; // CCW left normal
                const double r = e.radius;
                const Vec2 p_bot0 = c0 - perp * r;
                const Vec2 p_bot1 = c1 - perp * r;
                const Vec2 p_top1 = c1 + perp * r;
                const Vec2 p_top0 = c0 + perp * r;
                const Vec2 mid_r = c1 + dir * r;
                const Vec2 mid_l = c0 - dir * r;
                WireLoopSpec ls;
                ls.curves = {
                    {false, p_bot0, p_bot1, {}},
                    {true,  p_bot1, p_top1, mid_r},
                    {false, p_top1, p_top0, {}},
                    {true,  p_top0, p_bot0, mid_l},
                };
                ls.poly = {p_bot0, p_bot1, mid_r, p_top1, p_top0, mid_l};
                out_loops.push_back(std::move(ls));
            }
        } else if (e.kind == "Line") {
            if (pts.count(e.p0) && pts.count(e.p1) && e.p0 != e.p1) {
                if (pts[e.p0].dist(pts[e.p1]) > 1e-5) {
                    line_segs.push_back({e.p0, e.p1, false, {}, false});
                }
            }
        } else if (e.kind == "Arc") {
            if (pts.count(e.p0) && pts.count(e.p1) && e.p0 != e.p1) {
                const Vec2 mid = pts.count(e.p3) ? pts[e.p3] : (pts[e.p0] + pts[e.p1]) * 0.5;
                if (pts[e.p0].dist(pts[e.p1]) > 1e-5) {
                    line_segs.push_back({e.p0, e.p1, true, mid, false});
                }
            }
        }
    }

    if (!line_segs.empty()) {
        std::vector<uint32_t> pt_ids;
        for (const auto& s : line_segs) { pt_ids.push_back(s.a); pt_ids.push_back(s.b); }
        std::sort(pt_ids.begin(), pt_ids.end());
        pt_ids.erase(std::unique(pt_ids.begin(), pt_ids.end()), pt_ids.end());

        std::unordered_map<uint32_t, uint32_t> canon;
        for (uint32_t id : pt_ids) {
            uint32_t rep = id;
            for (const auto& [k, v] : canon) {
                if (pts[id].dist(pts[v]) < 0.05) { rep = v; break; }
            }
            canon[id] = rep;
        }
        std::unordered_map<uint32_t, std::vector<size_t>> adj;
        for (size_t i = 0; i < line_segs.size(); ++i) {
            line_segs[i].a = canon[line_segs[i].a];
            line_segs[i].b = canon[line_segs[i].b];
            adj[line_segs[i].a].push_back(i);
            adj[line_segs[i].b].push_back(i);
        }

        std::vector<uint32_t> open_verts;
        for (const auto& [v, inc] : adj) {
            if (inc.size() % 2 != 0) open_verts.push_back(v);
        }
        if (!open_verts.empty()) {
            double gap = 0.0;
            if (open_verts.size() >= 2) {
                gap = pts[open_verts[0]].dist(pts[open_verts[1]]);
            }
            std::ostringstream os;
            os << std::fixed << std::setprecision(2);
            os << "Profile is open (" << open_verts.size() << " open endpoints, gap " << gap << " mm)";
            err = os.str();
            return false;
        }

        for (size_t i = 0; i < line_segs.size(); ++i) {
            if (line_segs[i].used) continue;
            std::vector<WireCurveSeg> csegs;
            std::vector<Vec2> approx_poly;
            bool has_arc = false;
            const uint32_t start_v = line_segs[i].a;
            uint32_t cur_v = line_segs[i].b;
            line_segs[i].used = true;
            csegs.push_back({line_segs[i].is_arc, pts[start_v], pts[cur_v], line_segs[i].mid});
            approx_poly.push_back(pts[start_v]);
            if (line_segs[i].is_arc) { has_arc = true; approx_poly.push_back(line_segs[i].mid); }
            approx_poly.push_back(pts[cur_v]);

            int guard = 0;
            while (cur_v != start_v && guard++ < 1000) {
                bool stepped = false;
                for (size_t si : adj[cur_v]) {
                    if (line_segs[si].used) continue;
                    line_segs[si].used = true;
                    const uint32_t next_v = (line_segs[si].a == cur_v) ? line_segs[si].b : line_segs[si].a;
                    csegs.push_back({line_segs[si].is_arc, pts[cur_v], pts[next_v], line_segs[si].mid});
                    if (line_segs[si].is_arc) { has_arc = true; approx_poly.push_back(line_segs[si].mid); }
                    if (next_v != start_v) approx_poly.push_back(pts[next_v]);
                    cur_v = next_v;
                    stepped = true;
                    break;
                }
                if (!stepped) break;
            }
            if (cur_v != start_v || approx_poly.size() < 3) {
                err = "Profile could not be closed into a valid loop";
                return false;
            }
            const double sarea = polygon_signed_area_2d(approx_poly);
            if (std::abs(sarea) < 1e-6) {
                err = "Closed profile has zero area";
                return false;
            }
            WireLoopSpec ls;
            if (sarea < 0.0) {
                std::reverse(approx_poly.begin(), approx_poly.end());
                std::reverse(csegs.begin(), csegs.end());
                for (auto& cs : csegs) std::swap(cs.a, cs.b);
            }
            ls.poly = std::move(approx_poly);
            if (has_arc) ls.curves = std::move(csegs);
            out_loops.push_back(std::move(ls));
        }
    }

    if (out_loops.empty()) {
        err = "Sketch has no closed profile to extrude";
        return false;
    }
    return true;
}

// Build a closed TopoDS_Wire on `frame` at lift offset, returning its profile edges & corner vertices
// in deterministic order for OCCT history naming.
bool build_loop_wire(
    const WireLoopSpec& spec,
    const PlaneFrame& frame,
    double lift,
    TopoDS_Wire& out_wire,
    std::vector<TopoDS_Edge>& out_edges,
    std::vector<TopoDS_Vertex>& out_verts,
    std::string& err)
{
    out_edges.clear();
    out_verts.clear();
    if (spec.is_circle) {
        if (spec.r <= 1e-4) { err = "Circle radius must be positive"; return false; }
        const gp_Pnt center = plane_to_3d(frame, spec.cx, spec.cy, lift);
        gp_Ax2 ax(center, frame.normal, frame.u);
        Handle(Geom_Circle) gc = GC_MakeCircle(ax, spec.r).Value();
        TopoDS_Edge e = BRepBuilderAPI_MakeEdge(gc).Edge();
        BRepBuilderAPI_MakeWire mw(e);
        if (!mw.IsDone()) { err = "Failed to build circular wire"; return false; }
        out_wire = mw.Wire();
        out_edges.push_back(e);
        return true;
    }

    if (!spec.curves.empty()) {
        BRepBuilderAPI_MakeWire mw;
        for (const auto& seg : spec.curves) {
            const gp_Pnt pa = plane_to_3d(frame, seg.a.x, seg.a.y, lift);
            const gp_Pnt pb = plane_to_3d(frame, seg.b.x, seg.b.y, lift);
            if (pa.Distance(pb) < 1e-5) continue;
            TopoDS_Edge e;
            if (seg.is_arc) {
                const gp_Pnt pm = plane_to_3d(frame, seg.mid.x, seg.mid.y, lift);
                GC_MakeArcOfCircle ma(pa, pm, pb);
                if (!ma.IsDone()) e = BRepBuilderAPI_MakeEdge(pa, pb).Edge();
                else e = BRepBuilderAPI_MakeEdge(ma.Value()).Edge();
            } else {
                e = BRepBuilderAPI_MakeEdge(pa, pb).Edge();
            }
            mw.Add(e);
            out_edges.push_back(e);
        }
        if (!mw.IsDone()) { err = "Failed to build closed arc/line wire"; return false; }
        out_wire = mw.Wire();
        return true;
    }

    const auto& poly = spec.poly;
    if (poly.size() < 3) { err = "Polygon needs at least 3 vertices"; return false; }

    // Support true tangent-arc rounded corners (fixes C2 for PCB pocket!)
    if (spec.corner_radius > 1e-4) {
        const size_t n = poly.size();
        BRepBuilderAPI_MakeWire mw;
        struct CornerArc { Vec2 t_in, t_out, mid; bool valid{false}; };
        std::vector<CornerArc> arcs(n);
        for (size_t i = 0; i < n; ++i) {
            const Vec2& p_prev = poly[(i + n - 1) % n];
            const Vec2& p_cur  = poly[i];
            const Vec2& p_next = poly[(i + 1) % n];
            const Vec2 d1 = p_prev - p_cur;
            const Vec2 d2 = p_next - p_cur;
            const double l1 = d1.len(), l2 = d2.len();
            if (l1 < 1e-4 || l2 < 1e-4) continue;
            const Vec2 u1 = d1 * (1.0 / l1), u2 = d2 * (1.0 / l2);
            const double cos_ang = std::clamp(u1.dot(u2), -0.9999, 0.9999);
            const double half_ang = 0.5 * std::acos(cos_ang);
            const double tan_h = std::tan(half_ang);
            if (tan_h < 1e-4) continue;
            const double max_trim = 0.45 * std::min(l1, l2);
            const double r = std::min(spec.corner_radius, max_trim * tan_h);
            const double trim = r / tan_h;
            const Vec2 tin = p_cur + u1 * trim;
            const Vec2 tout = p_cur + u2 * trim;
            const Vec2 bis = (u1 + u2).norm();
            const double dist_c = r / std::sin(half_ang);
            const Vec2 center = p_cur + bis * dist_c;
            const Vec2 mid = center - bis * r;
            arcs[i] = {tin, tout, mid, r > 1e-4};
        }
        for (size_t i = 0; i < n; ++i) {
            const size_t j = (i + 1) % n;
            const Vec2 seg_a = arcs[i].valid ? arcs[i].t_out : poly[i];
            const Vec2 seg_b = arcs[j].valid ? arcs[j].t_in : poly[j];
            if (seg_a.dist(seg_b) > 1e-5) {
                TopoDS_Edge e = BRepBuilderAPI_MakeEdge(plane_to_3d(frame, seg_a.x, seg_a.y, lift),
                                                        plane_to_3d(frame, seg_b.x, seg_b.y, lift)).Edge();
                mw.Add(e);
                out_edges.push_back(e);
            }
            if (arcs[j].valid) {
                Handle(Geom_TrimmedCurve) arc = GC_MakeArcOfCircle(
                    plane_to_3d(frame, arcs[j].t_in.x, arcs[j].t_in.y, lift),
                    plane_to_3d(frame, arcs[j].mid.x, arcs[j].mid.y, lift),
                    plane_to_3d(frame, arcs[j].t_out.x, arcs[j].t_out.y, lift)
                ).Value();
                TopoDS_Edge ae = BRepBuilderAPI_MakeEdge(arc).Edge();
                mw.Add(ae);
                out_edges.push_back(ae);
            }
        }
        if (!mw.IsDone()) { err = "Failed to build rounded polygon wire"; return false; }
        out_wire = mw.Wire();
        return true;
    }

    BRepBuilderAPI_MakePolygon mp;
    for (const auto& pt : poly) {
        mp.Add(plane_to_3d(frame, pt.x, pt.y, lift));
    }
    mp.Close();
    if (!mp.IsDone()) { err = "Failed to build polygon wire"; return false; }
    out_wire = mp.Wire();

    // Collect edges and vertices in polygon order
    for (TopExp_Explorer ee(out_wire, TopAbs_EDGE); ee.More(); ee.Next()) {
        out_edges.push_back(TopoDS::Edge(ee.Current()));
    }
    // Extract ordered vertices corresponding to poly[0..n-1]
    TopTools_IndexedMapOfShape vmap;
    TopExp::MapShapes(out_wire, TopAbs_VERTEX, vmap);
    for (const auto& pt : poly) {
        const gp_Pnt target = plane_to_3d(frame, pt.x, pt.y, lift);
        TopoDS_Vertex best;
        double best_d = 1e9;
        for (int vi = 1; vi <= vmap.Extent(); ++vi) {
            const TopoDS_Vertex v = TopoDS::Vertex(vmap(vi));
            const double d = BRep_Tool::Pnt(v).Distance(target);
            if (d < best_d) { best_d = d; best = v; }
        }
        if (!best.IsNull()) out_verts.push_back(best);
    }
    return true;
}

double shape_volume(const TopoDS_Shape& shape) {
    if (shape.IsNull()) return 0.0;
    GProp_GProps props;
    BRepGProp::VolumeProperties(shape, props);
    return props.Mass();
}

int count_solids(const TopoDS_Shape& shape) {
    if (shape.IsNull()) return 0;
    TopTools_IndexedMapOfShape solids;
    TopExp::MapShapes(shape, TopAbs_SOLID, solids);
    return solids.Extent();
}

bool validate_solid_shape(const TopoDS_Shape& shape, std::string& err) {
    if (shape.IsNull()) { err = "Operation produced empty geometry"; return false; }
    const int ns = count_solids(shape);
    if (ns < 1) { err = "Operation did not produce a closed solid"; return false; }
    BRepCheck_Analyzer chk(shape);
    if (!chk.IsValid()) { err = "Operation produced invalid geometry"; return false; }
    const double vol = shape_volume(shape);
    if (!std::isfinite(vol) || vol <= 1e-6) { err = "Operation resulted in zero or negative volume"; return false; }
    return true;
}

double loop_unsigned_area_2d(const WireLoopSpec& s) {
    if (s.is_circle) return M_PI * s.r * s.r;
    return std::abs(polygon_signed_area_2d(s.poly));
}

Vec2 loop_sample_point_2d(const WireLoopSpec& s) {
    if (s.is_circle) return {s.cx + s.r, s.cy};
    if (!s.poly.empty()) return s.poly[0];
    return {0.0, 0.0};
}

bool point_strictly_inside_loop_2d(const Vec2& pt, const WireLoopSpec& outer) {
    if (outer.is_circle) {
        const double d = std::hypot(pt.x - outer.cx, pt.y - outer.cy);
        return d < outer.r - 1e-4;
    }
    // Ray-casting point-in-polygon
    const auto& poly = outer.poly;
    if (poly.size() < 3) return false;
    bool inside = false;
    const size_t n = poly.size();
    for (size_t i = 0, j = n - 1; i < n; j = i++) {
        const double xi = poly[i].x, yi = poly[i].y;
        const double xj = poly[j].x, yj = poly[j].y;
        const bool intersect = ((yi > pt.y) != (yj > pt.y)) &&
            (pt.x < (xj - xi) * (pt.y - yi) / ((yj - yi) + 1e-18) + xi);
        if (intersect) inside = !inside;
    }
    return inside;
}

// Compute extent of `body` along a direction from `origin` so CutThrough penetrates cleanly
double through_extent_along(const TopoDS_Shape& body, const gp_Pnt& origin, const gp_Dir& dir) {
    Bnd_Box bb;
    BRepBndLib::Add(body, bb);
    if (bb.IsVoid()) return 100.0;
    double x0, y0, z0, x1, y1, z1;
    bb.Get(x0, y0, z0, x1, y1, z1);
    const double xs[2] = {x0, x1}, ys[2] = {y0, y1}, zs[2] = {z0, z1};
    double max_proj = 10.0;
    for (double x : xs) for (double y : ys) for (double z : zs) {
        const double p = gp_Vec(origin, gp_Pnt(x, y, z)).Dot(gp_Vec(dir));
        max_proj = std::max(max_proj, p);
    }
    const double diag = std::sqrt((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0) + (z1 - z0) * (z1 - z0));
    return std::max(max_proj, diag) + 6.0;
}

} // namespace

struct OcctModelSession::Impl {
    TopoDS_Shape shape;
    TopoNameTable names;
    OcctBuildOutcome outcome;
    std::unordered_map<uint32_t, TopoDS_Face> pick_to_face;
    std::unordered_map<uint32_t, TopoDS_Edge> pick_to_edge;
    std::unordered_map<uint32_t, std::string> pick_to_ref;
    std::unordered_map<std::string, uint32_t> ref_to_pick;

    void populate_outcome_and_tessellate(double deflection_mm) {
        pick_to_face.clear();
        pick_to_edge.clear();
        pick_to_ref.clear();
        ref_to_pick.clear();
        outcome.faces.clear();
        outcome.edges.clear();
        outcome.vertices.clear();
        outcome.indices.clear();
        outcome.edge_segments.clear();

        if (shape.IsNull()) {
            outcome.has_shape = false;
            outcome.valid = false;
            outcome.volume_mm3 = 0.0;
            outcome.area_mm2 = 0.0;
            outcome.solid_count = 0;
            outcome.face_count = 0;
            outcome.cylindrical_face_count = 0;
            outcome.planar_face_count = 0;
            outcome.edge_count = 0;
            return;
        }

        outcome.has_shape = true;
        BRepCheck_Analyzer chk(shape);
        outcome.valid = chk.IsValid() ? true : false;

        GProp_GProps vp, ap;
        BRepGProp::VolumeProperties(shape, vp);
        BRepGProp::SurfaceProperties(shape, ap);
        outcome.volume_mm3 = vp.Mass();
        outcome.area_mm2 = ap.Mass();
        outcome.solid_count = count_solids(shape);

        Bnd_Box bb;
        BRepBndLib::Add(shape, bb);
        if (!bb.IsVoid()) {
            bb.Get(outcome.bbox_min[0], outcome.bbox_min[1], outcome.bbox_min[2],
                   outcome.bbox_max[0], outcome.bbox_max[1], outcome.bbox_max[2]);
        }

        const double tol = std::max(deflection_mm, 1e-4);
        BRepMesh_IncrementalMesh mesher(shape, tol, Standard_False, 0.25, Standard_True);
        mesher.Perform();

        TopTools_IndexedMapOfShape fmap, emap;
        TopExp::MapShapes(shape, TopAbs_FACE, fmap);
        TopExp::MapShapes(shape, TopAbs_EDGE, emap);

        outcome.face_count = fmap.Extent();
        outcome.edge_count = emap.Extent();
        outcome.cylindrical_face_count = 0;
        outcome.planar_face_count = 0;

        for (int fi = 1; fi <= fmap.Extent(); ++fi) {
            const TopoDS_Face face = TopoDS::Face(fmap(fi));
            const uint32_t fpick = (4u << 28) | static_cast<uint32_t>(fi);
            std::string ref = names.get(face);
            if (ref.empty()) {
                ref = "F:anon:" + std::to_string(fi);
                names.set(face, ref);
            }
            pick_to_face[fpick] = face;
            pick_to_ref[fpick] = ref;
            ref_to_pick[ref] = fpick;

            OcctFaceInfo info;
            info.pick_id = fpick;
            info.ref_id = ref;
            GProp_GProps fp;
            BRepGProp::SurfaceProperties(face, fp);
            info.area_mm2 = fp.Mass();
            const gp_Pnt c = fp.CentreOfMass();
            info.centroid[0] = c.X(); info.centroid[1] = c.Y(); info.centroid[2] = c.Z();

            BRepAdaptor_Surface surf(face, Standard_True);
            if (surf.GetType() == GeomAbs_Plane) {
                ++outcome.planar_face_count;
                info.is_planar = true;
                PlaneFrame pf;
                double us = 0.0, vs = 0.0;
                if (compute_planar_face_frame(face, pf, &us, &vs, &shape)) {
                    info.origin[0] = pf.origin.X(); info.origin[1] = pf.origin.Y(); info.origin[2] = pf.origin.Z();
                    info.normal[0] = pf.normal.X(); info.normal[1] = pf.normal.Y(); info.normal[2] = pf.normal.Z();
                    info.u_dir[0] = pf.u.X(); info.u_dir[1] = pf.u.Y(); info.u_dir[2] = pf.u.Z();
                    info.v_dir[0] = pf.v.X(); info.v_dir[1] = pf.v.Y(); info.v_dir[2] = pf.v.Z();
                    info.u_span = us;
                    info.v_span = vs;
                }
            } else if (surf.GetType() == GeomAbs_Cylinder) {
                ++outcome.cylindrical_face_count;
                info.is_cylindrical = true;
                const gp_Cylinder cyl = surf.Cylinder();
                info.radius_mm = cyl.Radius();
                const gp_Pnt ao = cyl.Axis().Location();
                const gp_Dir ad = cyl.Axis().Direction();
                info.axis_origin[0] = ao.X(); info.axis_origin[1] = ao.Y(); info.axis_origin[2] = ao.Z();
                info.axis_dir[0] = ad.X(); info.axis_dir[1] = ad.Y(); info.axis_dir[2] = ad.Z();
            }
            outcome.faces.push_back(info);

            // Tessellate face triangles with exact BRepGProp_Face analytical normals
            TopLoc_Location loc;
            Handle(Poly_Triangulation) tri = BRep_Tool::Triangulation(face, loc);
            if (tri.IsNull()) continue;
            BRepGProp_Face gprop_face(face);
            const gp_Trsf trsf = loc.Transformation();
            const bool reversed = (face.Orientation() == TopAbs_REVERSED);
            const uint32_t base = static_cast<uint32_t>(outcome.vertices.size());

            for (int ni = 1; ni <= tri->NbNodes(); ++ni) {
                const gp_Pnt p = tri->Node(ni).Transformed(trsf);
                gp_Vec nv(0.0, 0.0, 1.0);
                if (tri->HasUVNodes()) {
                    const gp_Pnt2d uv = tri->UVNode(ni);
                    gp_Pnt sp;
                    gprop_face.Normal(uv.X(), uv.Y(), sp, nv);
                    if (nv.SquareMagnitude() > 1e-18) {
                        nv.Normalize();
                        nv.Transform(trsf);
                        if (nv.SquareMagnitude() > 1e-18) nv.Normalize();
                    }
                }
                GpuVertex gv;
                gv.position = {static_cast<float>(p.X()), static_cast<float>(p.Y()), static_cast<float>(p.Z())};
                gv.normal   = {static_cast<float>(nv.X()), static_cast<float>(nv.Y()), static_cast<float>(nv.Z())};
                gv.pick_id  = fpick;
                outcome.vertices.push_back(gv);
            }
            for (int ti = 1; ti <= tri->NbTriangles(); ++ti) {
                int n1 = 0, n2 = 0, n3 = 0;
                tri->Triangle(ti).Get(n1, n2, n3);
                if (reversed) std::swap(n2, n3);
                outcome.indices.push_back(base + static_cast<uint32_t>(n1 - 1));
                outcome.indices.push_back(base + static_cast<uint32_t>(n2 - 1));
                outcome.indices.push_back(base + static_cast<uint32_t>(n3 - 1));
            }
        }

        // Edges: every sampled polyline segment of edge `ei` receives the SAME `epick`!
        // Skip internal cylindrical/periodic seam edges (BRep_Tool::IsClosed) so holes don't show fake vertical seams.
        TopTools_IndexedDataMapOfShapeListOfShape edge_to_faces;
        TopExp::MapShapesAndAncestors(shape, TopAbs_EDGE, TopAbs_FACE, edge_to_faces);
        for (int ei = 1; ei <= emap.Extent(); ++ei) {
            const TopoDS_Edge edge = TopoDS::Edge(emap(ei));
            if (BRep_Tool::Degenerated(edge)) continue;
            bool is_seam = false;
            if (edge_to_faces.Contains(edge)) {
                const TopTools_ListOfShape& flist = edge_to_faces.FindFromKey(edge);
                for (TopTools_ListIteratorOfListOfShape fit(flist); fit.More(); fit.Next()) {
                    if (BRep_Tool::IsClosed(edge, TopoDS::Face(fit.Value()))) {
                        is_seam = true;
                        break;
                    }
                }
            }
            if (is_seam) continue;
            const uint32_t epick = (2u << 28) | static_cast<uint32_t>(ei);
            std::string ref = names.get(edge);
            if (ref.empty()) {
                ref = "E:anon:" + std::to_string(ei);
                names.set(edge, ref);
            }
            pick_to_edge[epick] = edge;
            pick_to_ref[epick] = ref;
            ref_to_pick[ref] = epick;

            BRepAdaptor_Curve crv(edge);
            const double u0 = crv.FirstParameter(), u1 = crv.LastParameter();
            const gp_Pnt p0 = crv.Value(u0);
            const gp_Pnt p1 = crv.Value(u1);
            const gp_Pnt pm = crv.Value(0.5 * (u0 + u1));

            OcctEdgeInfo einfo;
            einfo.pick_id = epick;
            einfo.ref_id = ref;
            einfo.is_linear = (crv.GetType() == GeomAbs_Line);
            einfo.is_circular = (crv.GetType() == GeomAbs_Circle);
            einfo.p0[0] = p0.X(); einfo.p0[1] = p0.Y(); einfo.p0[2] = p0.Z();
            einfo.p1[0] = p1.X(); einfo.p1[1] = p1.Y(); einfo.p1[2] = p1.Z();
            einfo.midpoint[0] = pm.X(); einfo.midpoint[1] = pm.Y(); einfo.midpoint[2] = pm.Z();
            try {
                einfo.length_mm = GCPnts_AbscissaPoint::Length(crv);
            } catch (const Standard_Failure&) {
                einfo.length_mm = p0.Distance(p1);
            }
            if (einfo.is_circular) {
                const gp_Circ c = crv.Circle();
                einfo.radius_mm = c.Radius();
                einfo.center[0] = c.Location().X();
                einfo.center[1] = c.Location().Y();
                einfo.center[2] = c.Location().Z();
            }
            outcome.edges.push_back(einfo);

            GCPnts_UniformDeflection sampler(crv, tol);
            if (sampler.IsDone() && sampler.NbPoints() >= 2) {
                for (int k = 1; k < sampler.NbPoints(); ++k) {
                    const gp_Pnt a = sampler.Value(k);
                    const gp_Pnt b = sampler.Value(k + 1);
                    OcctEdgeSegment seg;
                    seg.p0[0] = static_cast<float>(a.X()); seg.p0[1] = static_cast<float>(a.Y()); seg.p0[2] = static_cast<float>(a.Z());
                    seg.p1[0] = static_cast<float>(b.X()); seg.p1[1] = static_cast<float>(b.Y()); seg.p1[2] = static_cast<float>(b.Z());
                    seg.pick_id = epick;
                    outcome.edge_segments.push_back(seg);
                }
            }
        }
    }
};

OcctModelSession::OcctModelSession() : impl_(std::make_unique<Impl>()) {}
OcctModelSession::~OcctModelSession() = default;

const OcctBuildOutcome& OcctModelSession::last_outcome() const {
    return impl_->outcome;
}

OcctBuildOutcome OcctModelSession::evaluate(const ProjectDocument& doc, double deflection_mm) {
    impl_->outcome = OcctBuildOutcome{};
    TopoDS_Shape body;
    TopoNameTable names;
    bool has_body = false;

    const size_t limit = std::min(doc.rollback_count, doc.features.size());
    std::map<uint32_t, double> legacy_pocket_floor_z;
    std::map<uint32_t, double> legacy_boss_top_z;
    std::map<uint32_t, std::pair<TopoDS_Shape, bool>> feature_tools;
    std::map<std::string, PlaneFrame> datum_plane_frames;
    double legacy_base_h = 18.0;

    for (size_t i = 0; i < limit; ++i) {
        const FeatureNode& fn = doc.features[i];
        OcctFeatureStatus st;
        st.feature_id = fn.id;
        st.suppressed = fn.suppressed;
        st.ok = true;

        if (fn.suppressed) {
            impl_->outcome.feature_statuses.push_back(st);
            continue;
        }

        const TopoDS_Shape prev_body = body;
        const TopoNameTable prev_names = names;
        const bool prev_has_body = has_body;

        auto fail_feature = [&](const std::string& reason) {
            body = prev_body;
            names = prev_names;
            has_body = prev_has_body;
            st.ok = false;
            st.message = reason;
            impl_->outcome.any_feature_failed = true;
            if (impl_->outcome.first_error.empty()) impl_->outcome.first_error = reason;
        };

        try {
            if (fn.type == FeatureType::ImportStep) {
                if (fn.step_data.empty()) {
                    fail_feature("Imported STEP feature has no STEP geometry data");
                } else {
                    const std::string tmp = unique_temp_step_path("tcad_imp");
                    {
                        std::ofstream ofs(tmp, std::ios::binary);
                        ofs.write(fn.step_data.data(), static_cast<std::streamsize>(fn.step_data.size()));
                    }
                    STEPControl_Reader reader;
                    const IFSelect_ReturnStatus rstat = reader.ReadFile(tmp.c_str());
                    std::remove(tmp.c_str());
                    if (rstat != IFSelect_RetDone) {
                        fail_feature("Could not read STEP file");
                    } else {
                        reader.TransferRoots();
                        TopoDS_Shape imported = reader.OneShape();
                        std::string verr;
                        if (!validate_solid_shape(imported, verr)) {
                            fail_feature("Imported STEP is not a valid solid: " + verr);
                        } else if (!has_body) {
                            body = imported;
                            has_body = true;
                            names.entries.clear();
                            names.fill_unnamed(body, fn.id, "step");
                        } else {
                            BRepAlgoAPI_Fuse fuse(body, imported);
                            fuse.Build();
                            std::string verr2;
                            if (!fuse.IsDone() || !validate_solid_shape(fuse.Shape(), verr2)) {
                                fail_feature("Could not combine imported STEP with current part");
                            } else {
                                body = fuse.Shape();
                                names.propagate_from_op(fuse, body);
                                names.fill_unnamed(body, fn.id, "step");
                            }
                        }
                    }
                }
            } else if (fn.type == FeatureType::SketchExtrude || fn.type == FeatureType::BaseExtrude) {
                const bool is_cut = (fn.type == FeatureType::SketchExtrude) &&
                                    (fn.extrude_op == "CutBlind" || fn.extrude_op == "CutThrough");
                const bool is_through = (fn.type == FeatureType::SketchExtrude) && (fn.extrude_op == "CutThrough");
                const double depth = fn.height_or_depth;
                if (!is_through && depth <= 1e-4) {
                    fail_feature("Extrude depth must be greater than zero");
                } else if (is_cut && !has_body) {
                    fail_feature("Cannot cut when there is no solid body");
                } else {
                    // Resolve sketch plane frame
                    PlaneFrame frame = make_datum_frame(fn.has_sketch ? fn.sketch.plane_mode : "XY");
                    bool plane_ok = true;
                    if (fn.has_sketch && fn.sketch.plane_mode == "DatumPlane") {
                        auto it = datum_plane_frames.find(fn.sketch.host_face_ref);
                        if (it == datum_plane_frames.end()) {
                            fail_feature("Referenced datum plane no longer exists");
                            plane_ok = false;
                        } else {
                            frame = it->second;
                        }
                    } else if (fn.has_sketch && fn.sketch.plane_mode == "Face") {
                        if (!has_body) {
                            fail_feature("Sketch host face requires an existing solid");
                            plane_ok = false;
                        } else {
                            TopoDS_Shape host_s = names.find_by_name(body, TopAbs_FACE, fn.sketch.host_face_ref);
                            if (host_s.IsNull()) {
                                fail_feature("Sketch host face no longer exists");
                                plane_ok = false;
                            } else if (!compute_planar_face_frame(TopoDS::Face(host_s), frame, nullptr, nullptr, &body)) {
                                fail_feature("Sketch host face is not planar");
                                plane_ok = false;
                            }
                        }
                    }

                    if (plane_ok) {
                        std::vector<WireLoopSpec> loops;
                        std::string lerr;
                        bool loops_ok = false;
                        if (fn.has_sketch) {
                            loops_ok = extract_sketch_loops(fn.sketch, loops, lerr);
                        } else if (!fn.profile_pts.empty()) {
                            WireLoopSpec ls;
                            ls.poly = fn.profile_pts;
                            if (polygon_signed_area_2d(ls.poly) < 0.0) std::reverse(ls.poly.begin(), ls.poly.end());
                            ls.corner_radius = fn.corner_radius;
                            loops.push_back(ls);
                            loops_ok = true;
                        } else {
                            lerr = "Feature has no profile to extrude";
                        }

                        if (!loops_ok) {
                            fail_feature(lerr);
                        } else {
                            const gp_Dir ext_dir = is_cut ? frame.normal.Reversed() : frame.normal;
                            const double lift = is_cut ? 0.5 : 0.0;
                            const double ext_len = is_through
                                ? (through_extent_along(body, frame.origin, ext_dir) + lift)
                                : (depth + lift);
                            const double vol_before_feat = prev_has_body ? shape_volume(body) : 0.0;

                            // Compute nested loop hierarchy (R1 & K1):
                            // Even depth (0, 2, ...) = solid outer wire; odd depth (1, 3, ...) = void hole inside direct parent.
                            const size_t nloops = loops.size();
                            std::vector<double> areas(nloops, 0.0);
                            std::vector<int> depth_of(nloops, 0);
                            std::vector<int> parent_of(nloops, -1);
                            for (size_t li = 0; li < nloops; ++li) areas[li] = loop_unsigned_area_2d(loops[li]);
                            for (size_t li = 0; li < nloops; ++li) {
                                const Vec2 probe = loop_sample_point_2d(loops[li]);
                                double best_parent_area = 1e30;
                                for (size_t lj = 0; lj < nloops; ++lj) {
                                    if (li == lj) continue;
                                    if (areas[lj] <= areas[li] + 1e-4) continue;
                                    if (point_strictly_inside_loop_2d(probe, loops[lj])) {
                                        depth_of[li]++;
                                        if (areas[lj] < best_parent_area) {
                                            best_parent_area = areas[lj];
                                            parent_of[li] = static_cast<int>(lj);
                                        }
                                    }
                                }
                            }

                            const gp_Pln face_pln(gp_Ax3(plane_to_3d(frame, 0.0, 0.0, lift), frame.normal, frame.u));
                            bool all_loops_ok = true;
                            for (size_t li = 0; li < nloops && all_loops_ok; ++li) {
                                if (depth_of[li] % 2 != 0) continue; // odd-depth loops are holes inside their even parent

                                TopoDS_Wire w;
                                std::vector<TopoDS_Edge> pedges;
                                std::vector<TopoDS_Vertex> pverts;
                                std::string werr;
                                if (!build_loop_wire(loops[li], frame, lift, w, pedges, pverts, werr)) {
                                    fail_feature(werr);
                                    all_loops_ok = false;
                                    break;
                                }
                                BRepBuilderAPI_MakeFace mf(face_pln, w, Standard_True);
                                // Add all direct odd-depth hole loops as reversed inner wires
                                for (size_t ci = 0; ci < nloops; ++ci) {
                                    if (parent_of[ci] == static_cast<int>(li) && (depth_of[ci] % 2 == 1)) {
                                        TopoDS_Wire hw;
                                        std::vector<TopoDS_Edge> he;
                                        std::vector<TopoDS_Vertex> hv;
                                        std::string herr;
                                        if (!build_loop_wire(loops[ci], frame, lift, hw, he, hv, herr)) {
                                            fail_feature(herr);
                                            all_loops_ok = false;
                                            break;
                                        }
                                        mf.Add(TopoDS::Wire(hw.Reversed()));
                                        for (const auto& e : he) pedges.push_back(e);
                                    }
                                }
                                if (!all_loops_ok) break;
                                if (!mf.IsDone()) {
                                    fail_feature("Could not form planar face from sketch loop");
                                    all_loops_ok = false;
                                    break;
                                }
                                BRepPrimAPI_MakePrism prism(mf.Face(), gp_Vec(ext_dir) * ext_len);
                                prism.Build();
                                if (!prism.IsDone()) {
                                    fail_feature("Extrude operation failed");
                                    all_loops_ok = false;
                                    break;
                                }
                                TopoDS_Shape tool = prism.Shape();
                                if (feature_tools.count(fn.id) == 0) {
                                    feature_tools[fn.id] = {tool, is_cut};
                                } else {
                                    BRep_Builder bb_t;
                                    TopoDS_Compound cmp;
                                    bb_t.MakeCompound(cmp);
                                    bb_t.Add(cmp, feature_tools[fn.id].first);
                                    bb_t.Add(cmp, tool);
                                    feature_tools[fn.id] = {cmp, is_cut};
                                }

                                // Record tool's semantic names BEFORE boolean
                                TopoNameTable tool_names;
                                if (!prism.FirstShape().IsNull()) tool_names.set(prism.FirstShape(), "F:" + std::to_string(fn.id) + ":cap_bottom");
                                if (!prism.LastShape().IsNull())  tool_names.set(prism.LastShape(),  "F:" + std::to_string(fn.id) + ":cap_top");
                                for (size_t ei = 0; ei < pedges.size(); ++ei) {
                                    const TopTools_ListOfShape& gen = prism.Generated(pedges[ei]);
                                    int gk = 0;
                                    for (TopTools_ListIteratorOfListOfShape it(gen); it.More(); it.Next()) {
                                        if (it.Value().ShapeType() == TopAbs_FACE) {
                                            std::string wn = "F:" + std::to_string(fn.id) + ":wall:" + std::to_string(li) + ":" + std::to_string(ei);
                                            if (gk++ > 0) wn += "#" + std::to_string(gk);
                                            tool_names.set(it.Value(), wn);
                                        }
                                    }
                                }
                                for (size_t vi = 0; vi < pverts.size(); ++vi) {
                                    const TopTools_ListOfShape& gen = prism.Generated(pverts[vi]);
                                    for (TopTools_ListIteratorOfListOfShape it(gen); it.More(); it.Next()) {
                                        if (it.Value().ShapeType() == TopAbs_EDGE) {
                                            tool_names.set(it.Value(), "E:" + std::to_string(fn.id) + ":vert:" + std::to_string(li) + ":" + std::to_string(vi));
                                        }
                                    }
                                }

                                if (!has_body) {
                                    body = tool;
                                    has_body = true;
                                    names = std::move(tool_names);
                                    names.fill_unnamed(body, fn.id, "ext");
                                    legacy_base_h = depth;
                                } else if (is_cut) {
                                    BRepAlgoAPI_Cut cut(body, tool);
                                    cut.Build();
                                    std::string verr;
                                    if (!cut.IsDone() || !validate_solid_shape(cut.Shape(), verr)) {
                                        fail_feature("Cut operation failed: " + verr);
                                        all_loops_ok = false;
                                        break;
                                    }
                                    body = cut.Shape();
                                    names.propagate_from_op(cut, body);
                                    tool_names.propagate_from_op(cut, body);
                                    for (const auto& [ts, tname] : tool_names.entries) {
                                        if (names.get(ts).empty()) names.set(ts, tname);
                                    }
                                    names.fill_unnamed(body, fn.id, "cut");
                                } else {
                                    BRepAlgoAPI_Fuse fuse(body, tool);
                                    fuse.Build();
                                    std::string verr;
                                    if (!fuse.IsDone() || !validate_solid_shape(fuse.Shape(), verr)) {
                                        fail_feature("Boss extrude failed: " + verr);
                                        all_loops_ok = false;
                                        break;
                                    }
                                    body = fuse.Shape();
                                    names.propagate_from_op(fuse, body);
                                    tool_names.propagate_from_op(fuse, body);
                                    for (const auto& [ts, tname] : tool_names.entries) {
                                        if (names.get(ts).empty()) names.set(ts, tname);
                                    }
                                    names.fill_unnamed(body, fn.id, "boss");
                                }
                            }

                            // R3: A cut that removes nothing, or an extrude that adds nothing, must fail with reason!
                            if (all_loops_ok && prev_has_body) {
                                const double vol_after_feat = shape_volume(body);
                                if (is_cut && (vol_before_feat - vol_after_feat) < 1e-4) {
                                    fail_feature("Cut missed the part: no material was removed");
                                } else if (!is_cut && (vol_after_feat - vol_before_feat) < 1e-4) {
                                    fail_feature("Extrude added no material: profile lies inside the existing part");
                                }
                            }
                        }
                    }
                }
            } else if (fn.type == FeatureType::BaseRevolve) {
                if (fn.profile_pts.size() < 3) {
                    fail_feature("Revolve profile needs at least 3 points");
                } else {
                    BRepBuilderAPI_MakePolygon poly;
                    for (const auto& p : fn.profile_pts) poly.Add(gp_Pnt(p.x, 0.0, p.y));
                    poly.Close();
                    TopoDS_Face prof = BRepBuilderAPI_MakeFace(poly.Wire(), Standard_True).Face();
                    const double ang_deg = std::clamp(fn.revolve_angle_deg, 1.0, 360.0);
                    TopoDS_Shape rev = (ang_deg >= 359.99)
                        ? BRepPrimAPI_MakeRevol(prof, gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1))).Shape()
                        : BRepPrimAPI_MakeRevol(prof, gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1)), ang_deg * M_PI / 180.0).Shape();
                    std::string verr;
                    if (!validate_solid_shape(rev, verr)) {
                        fail_feature("Revolve failed: " + verr);
                    } else {
                        body = rev;
                        has_body = true;
                        names.entries.clear();
                        names.fill_unnamed(body, fn.id, "rev");
                    }
                }
            } else if (fn.type == FeatureType::ThroughHole) {
                if (!has_body) {
                    fail_feature("Through hole requires an existing solid");
                } else if (fn.radius <= 1e-4) {
                    fail_feature("Hole radius must be greater than zero");
                } else {
                    const double ext = through_extent_along(body, gp_Pnt(fn.circle_center.x, fn.circle_center.y, -2.0), gp_Dir(0, 0, 1));
                    TopoDS_Shape cyl = BRepPrimAPI_MakeCylinder(
                        gp_Ax2(gp_Pnt(fn.circle_center.x, fn.circle_center.y, -2.0), gp_Dir(0, 0, 1)),
                        fn.radius, ext + 4.0
                    ).Shape();
                    feature_tools[fn.id] = {cyl, true};
                    BRepAlgoAPI_Cut cut(body, cyl);
                    cut.Build();
                    std::string verr;
                    if (!cut.IsDone() || !validate_solid_shape(cut.Shape(), verr)) {
                        fail_feature("Through hole failed: " + verr);
                    } else {
                        body = cut.Shape();
                        names.propagate_from_op(cut, body);
                        names.fill_unnamed(body, fn.id, "hole");
                    }
                }
            } else if (fn.type == FeatureType::FacePocket || fn.type == FeatureType::FaceBoss) {
                if (!has_body) {
                    fail_feature("Feature requires an existing solid");
                } else {
                    const bool is_pocket = (fn.type == FeatureType::FacePocket);
                    double host_z = legacy_base_h;
                    PlaneFrame frame = make_datum_frame("XY");
                    frame.origin = gp_Pnt(0.0, 0.0, host_z);

                    if (fn.host_face_tag == "CapBottom") {
                        frame.origin = gp_Pnt(0, 0, 0);
                        frame.normal = gp_Dir(0, 0, -1);
                        frame.v = gp_Dir(0, -1, 0);
                    } else if (fn.host_face_tag.rfind("PocketFloor:", 0) == 0) {
                        const uint32_t pid = static_cast<uint32_t>(std::stoul(fn.host_face_tag.substr(12)));
                        if (legacy_pocket_floor_z.count(pid)) host_z = legacy_pocket_floor_z[pid];
                        frame.origin = gp_Pnt(0, 0, host_z);
                    } else if (fn.host_face_tag.rfind("BossCap:", 0) == 0) {
                        const uint32_t bid = static_cast<uint32_t>(std::stoul(fn.host_face_tag.substr(8)));
                        if (legacy_boss_top_z.count(bid)) host_z = legacy_boss_top_z[bid];
                        frame.origin = gp_Pnt(0, 0, host_z);
                    } else if (fn.host_face_tag == "CustomPlane") {
                        frame.origin = gp_Pnt(fn.wp_origin.x, fn.wp_origin.y, fn.wp_origin.z);
                        frame.normal = gp_Dir(fn.wp_normal.x, fn.wp_normal.y, fn.wp_normal.z);
                        gp_Ax2 ax(frame.origin, frame.normal);
                        frame.u = ax.XDirection();
                        frame.v = ax.YDirection();
                    }

                    WireLoopSpec ls;
                    if (fn.is_circle_profile) {
                        ls.is_circle = true;
                        ls.cx = fn.circle_center.x;
                        ls.cy = fn.circle_center.y;
                        ls.r = fn.radius;
                    } else {
                        ls.poly = fn.profile_pts;
                        if (polygon_signed_area_2d(ls.poly) < 0.0) std::reverse(ls.poly.begin(), ls.poly.end());
                        ls.corner_radius = fn.corner_radius; // Fixes C2!
                    }
                    const gp_Dir ext_dir = is_pocket ? frame.normal.Reversed() : frame.normal;
                    const double lift = is_pocket ? 0.5 : -0.5;
                    TopoDS_Wire w;
                    std::vector<TopoDS_Edge> pe;
                    std::vector<TopoDS_Vertex> pv;
                    std::string werr;
                    if (!build_loop_wire(ls, frame, lift, w, pe, pv, werr)) {
                        fail_feature(werr);
                    } else {
                        TopoDS_Face mf = BRepBuilderAPI_MakeFace(w, Standard_True).Face();
                        BRepPrimAPI_MakePrism prism(mf, gp_Vec(ext_dir) * (fn.height_or_depth + 0.5));
                        prism.Build();
                        if (!prism.IsDone()) {
                            fail_feature("Prism build failed");
                        } else if (is_pocket) {
                            BRepAlgoAPI_Cut cut(body, prism.Shape());
                            cut.Build();
                            std::string verr;
                            if (!cut.IsDone() || !validate_solid_shape(cut.Shape(), verr)) {
                                fail_feature("Pocket cut failed: " + verr);
                            } else {
                                body = cut.Shape();
                                legacy_pocket_floor_z[fn.id] = host_z - fn.height_or_depth;
                                names.propagate_from_op(cut, body);
                                names.fill_unnamed(body, fn.id, "pocket");
                            }
                        } else {
                            BRepAlgoAPI_Fuse fuse(body, prism.Shape());
                            fuse.Build();
                            std::string verr;
                            if (!fuse.IsDone() || !validate_solid_shape(fuse.Shape(), verr)) {
                                fail_feature("Boss fuse failed: " + verr);
                            } else {
                                body = fuse.Shape();
                                legacy_boss_top_z[fn.id] = host_z + fn.height_or_depth;
                                names.propagate_from_op(fuse, body);
                                names.fill_unnamed(body, fn.id, "boss");
                            }
                        }
                    }
                }
            } else if (fn.type == FeatureType::CornerFillet) {
                if (!has_body) {
                    fail_feature("Fillet/chamfer requires an existing solid");
                } else {
                    double req_r = fn.radius;
                    if (!fn.corner_radii.empty() && fn.corner_radii[0].second > 0.0) {
                        req_r = fn.corner_radii[0].second;
                    }
                    if (req_r <= 1e-4) {
                        fail_feature(fn.as_chamfer ? "Chamfer size must be greater than zero" : "Fillet radius must be greater than zero");
                    } else {
                        std::vector<TopoDS_Edge> target_edges;
                        bool refs_ok = true;
                        if (!fn.target_refs.empty()) {
                            for (const auto& er : fn.target_refs) {
                                TopoDS_Shape es = names.find_by_name(body, TopAbs_EDGE, er);
                                if (es.IsNull()) {
                                    fail_feature("Referenced edge no longer exists (" + er + ")");
                                    refs_ok = false;
                                    break;
                                }
                                target_edges.push_back(TopoDS::Edge(es));
                            }
                        } else if (fn.edge_filter_mode == "all_vertical") {
                            // Legacy preset support (Sensor Housing / Shelled Enclosure examples)
                            TopTools_IndexedMapOfShape emap;
                            TopExp::MapShapes(body, TopAbs_EDGE, emap);
                            for (int ei = 1; ei <= emap.Extent(); ++ei) {
                                const TopoDS_Edge e = TopoDS::Edge(emap(ei));
                                TopoDS_Vertex v1, v2;
                                TopExp::Vertices(e, v1, v2);
                                const gp_Pnt p1 = BRep_Tool::Pnt(v1), p2 = BRep_Tool::Pnt(v2);
                                if (std::abs(p1.X() - p2.X()) < 1e-5 &&
                                    std::abs(p1.Y() - p2.Y()) < 1e-5 &&
                                    std::abs(p1.Z() - p2.Z()) > 1e-3) {
                                    target_edges.push_back(e);
                                }
                            }
                        } else {
                            fail_feature("No edges selected for fillet/chamfer");
                            refs_ok = false;
                        }

                        if (refs_ok && target_edges.empty()) {
                            fail_feature("No matching edges found for fillet/chamfer");
                            refs_ok = false;
                        }

                        if (refs_ok) {
                            const double prev_vol = shape_volume(body);
                            if (fn.as_chamfer) {
                                BRepFilletAPI_MakeChamfer ch(body);
                                for (const auto& e : target_edges) ch.Add(req_r, e);
                                ch.Build();
                                std::string verr;
                                if (!ch.IsDone() || !validate_solid_shape(ch.Shape(), verr) || count_solids(ch.Shape()) != 1) {
                                    std::ostringstream os;
                                    os << std::fixed << std::setprecision(1)
                                       << "Chamfer distance " << req_r << " mm is too large for the selected edge(s)";
                                    fail_feature(os.str());
                                } else {
                                    const double new_vol = shape_volume(ch.Shape());
                                    if (std::abs(new_vol - prev_vol) < 1e-5) {
                                        fail_feature("Chamfer did not change the solid");
                                    } else {
                                        body = ch.Shape();
                                        names.propagate_from_op(ch, body);
                                        names.fill_unnamed(body, fn.id, "chamfer");
                                    }
                                }
                            } else {
                                BRepFilletAPI_MakeFillet fil(body);
                                for (const auto& e : target_edges) fil.Add(req_r, e);
                                fil.Build();
                                std::string verr;
                                if (!fil.IsDone() || !validate_solid_shape(fil.Shape(), verr) || count_solids(fil.Shape()) != 1) {
                                    std::ostringstream os;
                                    os << std::fixed << std::setprecision(1)
                                       << "Fillet radius " << req_r << " mm is too large for the selected edge(s)";
                                    fail_feature(os.str());
                                } else {
                                    const double new_vol = shape_volume(fil.Shape());
                                    if (std::abs(new_vol - prev_vol) < 1e-5) {
                                        fail_feature("Fillet did not change the solid");
                                    } else {
                                        body = fil.Shape();
                                        names.propagate_from_op(fil, body);
                                        names.fill_unnamed(body, fn.id, "fillet");
                                    }
                                }
                            }
                        }
                    }
                }
            } else if (fn.type == FeatureType::FaceOffset) {
                if (!has_body) {
                    fail_feature("Push/Pull requires an existing solid");
                } else if (fn.target_refs.empty()) {
                    fail_feature("No face selected for Push/Pull");
                } else if (std::abs(fn.offset_mm) < 1e-5) {
                    // No-op offset of 0 mm keeps shape cleanly
                } else {
                    TopoDS_Shape fs = names.find_by_name(body, TopAbs_FACE, fn.target_refs[0]);
                    if (fs.IsNull()) {
                        fail_feature("Selected face for Push/Pull no longer exists");
                    } else {
                        const TopoDS_Face face = TopoDS::Face(fs);
                        PlaneFrame pf;
                        if (!compute_planar_face_frame(face, pf, nullptr, nullptr, &body)) {
                            fail_feature("Push/Pull only supports planar faces");
                        } else {
                            const gp_Vec nvec(pf.normal);
                            TopoDS_Shape op_res;
                            bool op_ok = false;
                            if (fn.offset_mm > 0.0) {
                                BRepPrimAPI_MakePrism prism(face, nvec * fn.offset_mm);
                                prism.Build();
                                if (prism.IsDone()) {
                                    const TopoDS_Shape moved_cap = prism.LastShape();
                                    BRepAlgoAPI_Fuse fuse(body, prism.Shape());
                                    fuse.Build();
                                    std::string verr;
                                    if (fuse.IsDone() && validate_solid_shape(fuse.Shape(), verr)) {
                                        op_res = fuse.Shape();
                                        names.propagate_from_op(fuse, op_res);
                                        // Rebind the original face ref to the moved cap face!
                                        const TopTools_ListOfShape& cap_mod = fuse.Modified(moved_cap);
                                        if (!cap_mod.IsEmpty()) {
                                            names.set(cap_mod.First(), fn.target_refs[0]);
                                        } else {
                                            names.set(moved_cap, fn.target_refs[0]);
                                        }
                                        op_ok = true;
                                    }
                                }
                            } else {
                                const double dist = std::abs(fn.offset_mm);
                                const double eps = 0.05;
                                gp_Trsf shift;
                                shift.SetTranslation(nvec * eps);
                                TopoDS_Shape shifted_face = BRepBuilderAPI_Transform(face, shift, Standard_True).Shape();
                                BRepPrimAPI_MakePrism prism(shifted_face, -nvec * (dist + eps));
                                prism.Build();
                                if (prism.IsDone()) {
                                    const TopoDS_Shape moved_cap = prism.LastShape();
                                    BRepAlgoAPI_Cut cut(body, prism.Shape());
                                    cut.Build();
                                    std::string verr;
                                    if (cut.IsDone() && validate_solid_shape(cut.Shape(), verr)) {
                                        op_res = cut.Shape();
                                        names.propagate_from_op(cut, op_res);
                                        const TopTools_ListOfShape& cap_mod = cut.Modified(moved_cap);
                                        if (!cap_mod.IsEmpty()) {
                                            names.set(cap_mod.First(), fn.target_refs[0]);
                                        } else {
                                            names.set(moved_cap, fn.target_refs[0]);
                                        }
                                        op_ok = true;
                                    }
                                }
                            }
                            if (!op_ok) {
                                fail_feature("Push/Pull distance exceeds the available thickness of the part");
                            } else {
                                // Unify coplanar side walls so the extruded strip merges seamlessly
                                ShapeUpgrade_UnifySameDomain unify(op_res, Standard_True, Standard_True, Standard_False);
                                unify.Build();
                                std::string uerr;
                                if (validate_solid_shape(unify.Shape(), uerr)) {
                                    body = unify.Shape();
                                    names.propagate_from_history(unify.History(), body);
                                } else {
                                    body = op_res;
                                }
                                names.fill_unnamed(body, fn.id, "pushpull");
                            }
                        }
                    }
                }
            } else if (fn.type == FeatureType::Shell) {
                if (!has_body) {
                    fail_feature("Shell requires an existing solid");
                } else if (fn.wall_thickness <= 1e-4) {
                    fail_feature("Shell wall thickness must be greater than zero");
                } else {
                    TopTools_ListOfShape open_faces;
                    bool refs_ok = true;
                    if (!fn.target_refs.empty()) {
                        for (const auto& fr : fn.target_refs) {
                            TopoDS_Shape fs = names.find_by_name(body, TopAbs_FACE, fr);
                            if (fs.IsNull()) {
                                fail_feature("Selected face to open for Shell no longer exists");
                                refs_ok = false;
                                break;
                            }
                            open_faces.Append(fs);
                        }
                    } else {
                        // Legacy example preset support (Shelled Enclosure)
                        Bnd_Box bb; BRepBndLib::Add(body, bb);
                        double x0, y0, z0, x1, y1, z1; bb.Get(x0, y0, z0, x1, y1, z1);
                        for (TopExp_Explorer exp(body, TopAbs_FACE); exp.More(); exp.Next()) {
                            const TopoDS_Face f = TopoDS::Face(exp.Current());
                            GProp_GProps props; BRepGProp::SurfaceProperties(f, props);
                            if (std::abs(props.CentreOfMass().Z() - z1) < 1e-3) open_faces.Append(f);
                        }
                    }
                    if (refs_ok) {
                        if (open_faces.IsEmpty()) {
                            fail_feature("No face selected to open for Shell");
                        } else {
                            const double prev_vol = shape_volume(body);
                            BRepOffsetAPI_MakeThickSolid sh;
                            sh.MakeThickSolidByJoin(body, open_faces, -fn.wall_thickness, 1e-3);
                            std::string verr;
                            if (!sh.IsDone() || !validate_solid_shape(sh.Shape(), verr)) {
                                fail_feature("Shell failed: wall thickness may be too large for this part");
                            } else {
                                const double new_vol = shape_volume(sh.Shape());
                                if (new_vol >= prev_vol - 1e-4) {
                                    fail_feature("Shell wall thickness is too large to hollow this part");
                                } else {
                                    body = sh.Shape();
                                    names.propagate_from_op(sh, body);
                                    names.fill_unnamed(body, fn.id, "shell");
                                }
                            }
                        }
                    }
                }
            } else if (fn.type == FeatureType::DatumPlane) {
                PlaneFrame base_f = make_datum_frame(fn.host_face_tag.empty() ? "XY" : fn.host_face_tag);
                bool ok_p = true;
                if (fn.host_face_tag == "Face" && !fn.target_refs.empty()) {
                    if (!has_body) {
                        fail_feature("Offset datum plane requires an existing solid");
                        ok_p = false;
                    } else {
                        TopoDS_Shape fs = names.find_by_name(body, TopAbs_FACE, fn.target_refs[0]);
                        if (fs.IsNull() || !compute_planar_face_frame(TopoDS::Face(fs), base_f, nullptr, nullptr, &body)) {
                            fail_feature("Selected face for Datum Plane no longer exists or is not planar");
                            ok_p = false;
                        }
                    }
                }
                if (ok_p) {
                    base_f.origin = base_f.origin.Translated(gp_Vec(base_f.normal) * fn.offset_mm);
                    const std::string pref = "P:" + std::to_string(fn.id);
                    datum_plane_frames[pref] = base_f;
                    OcctDatumPlaneInfo dpi;
                    dpi.feature_id = fn.id;
                    dpi.ref_id = pref;
                    dpi.name = fn.name;
                    dpi.origin[0] = base_f.origin.X(); dpi.origin[1] = base_f.origin.Y(); dpi.origin[2] = base_f.origin.Z();
                    dpi.normal[0] = base_f.normal.X(); dpi.normal[1] = base_f.normal.Y(); dpi.normal[2] = base_f.normal.Z();
                    dpi.u_dir[0] = base_f.u.X(); dpi.u_dir[1] = base_f.u.Y(); dpi.u_dir[2] = base_f.u.Z();
                    dpi.v_dir[0] = base_f.v.X(); dpi.v_dir[1] = base_f.v.Y(); dpi.v_dir[2] = base_f.v.Z();
                    impl_->outcome.datum_planes.push_back(dpi);
                }
            } else if (fn.type == FeatureType::SketchRevolve) {
                const bool is_cut = (fn.extrude_op == "Cut");
                const double ang_deg = std::clamp(fn.revolve_angle_deg, 1.0, 360.0);
                if (is_cut && !has_body) {
                    fail_feature("Cannot revolve cut when there is no solid body");
                } else {
                    PlaneFrame frame = make_datum_frame(fn.has_sketch ? fn.sketch.plane_mode : "XY");
                    bool plane_ok = true;
                    if (fn.has_sketch && fn.sketch.plane_mode == "DatumPlane") {
                        auto it = datum_plane_frames.find(fn.sketch.host_face_ref);
                        if (it == datum_plane_frames.end()) { fail_feature("Datum plane no longer exists"); plane_ok = false; }
                        else frame = it->second;
                    } else if (fn.has_sketch && fn.sketch.plane_mode == "Face") {
                        TopoDS_Shape hs = names.find_by_name(body, TopAbs_FACE, fn.sketch.host_face_ref);
                        if (hs.IsNull() || !compute_planar_face_frame(TopoDS::Face(hs), frame, nullptr, nullptr, &body)) {
                            fail_feature("Revolve host face no longer exists or is not planar");
                            plane_ok = false;
                        }
                    }
                    if (plane_ok) {
                        std::vector<WireLoopSpec> loops;
                        std::string lerr;
                        if (!extract_sketch_loops(fn.sketch, loops, lerr)) {
                            fail_feature(lerr);
                        } else {
                            gp_Pnt ax_origin = frame.origin;
                            gp_Dir ax_dir = frame.v;
                            if (fn.revolve_axis == "X") ax_dir = frame.u;
                            else if (fn.revolve_axis == "Z") ax_dir = gp_Dir(0, 0, 1);
                            else if (fn.revolve_axis.rfind("Line:", 0) == 0) {
                                const uint32_t lid = static_cast<uint32_t>(std::stoul(fn.revolve_axis.substr(5)));
                                std::unordered_map<uint32_t, Vec2> pmap;
                                for (const auto& pt : fn.sketch.points) pmap[pt.id] = {pt.x, pt.y};
                                for (const auto& en : fn.sketch.entities) {
                                    if (en.id == lid && en.kind == "Line" && pmap.count(en.p0) && pmap.count(en.p1)) {
                                        const gp_Pnt p0 = plane_to_3d(frame, pmap[en.p0].x, pmap[en.p0].y, 0.0);
                                        const gp_Pnt p1 = plane_to_3d(frame, pmap[en.p1].x, pmap[en.p1].y, 0.0);
                                        if (p0.Distance(p1) > 1e-4) {
                                            ax_origin = p0;
                                            ax_dir = gp_Dir(gp_Vec(p0, p1));
                                        }
                                        break;
                                    }
                                }
                            }
                            const gp_Ax1 rev_ax(ax_origin, ax_dir);
                            const gp_Pln face_pln(gp_Ax3(frame.origin, frame.normal, frame.u));
                            bool rev_ok = true;
                            for (size_t li = 0; li < loops.size() && rev_ok; ++li) {
                                TopoDS_Wire w;
                                std::vector<TopoDS_Edge> pe;
                                std::vector<TopoDS_Vertex> pv;
                                std::string werr;
                                if (!build_loop_wire(loops[li], frame, 0.0, w, pe, pv, werr)) {
                                    fail_feature(werr); rev_ok = false; break;
                                }
                                BRepBuilderAPI_MakeFace mf(face_pln, w, Standard_True);
                                if (!mf.IsDone()) { fail_feature("Could not form face for Revolve"); rev_ok = false; break; }
                                TopoDS_Shape tool = (ang_deg >= 359.99)
                                    ? BRepPrimAPI_MakeRevol(mf.Face(), rev_ax).Shape()
                                    : BRepPrimAPI_MakeRevol(mf.Face(), rev_ax, ang_deg * M_PI / 180.0).Shape();
                                std::string verr;
                                if (!validate_solid_shape(tool, verr)) {
                                    fail_feature("Revolve failed: profile may cross the revolve axis");
                                    rev_ok = false; break;
                                }
                                feature_tools[fn.id] = {tool, is_cut};
                                if (!has_body) {
                                    body = tool; has_body = true;
                                    names.entries.clear();
                                    names.fill_unnamed(body, fn.id, "rev");
                                } else if (is_cut) {
                                    BRepAlgoAPI_Cut cut(body, tool); cut.Build();
                                    if (!cut.IsDone() || !validate_solid_shape(cut.Shape(), verr)) {
                                        fail_feature("Revolve cut failed: " + verr); rev_ok = false; break;
                                    }
                                    body = cut.Shape();
                                    names.propagate_from_op(cut, body);
                                    names.fill_unnamed(body, fn.id, "revcut");
                                } else {
                                    BRepAlgoAPI_Fuse fuse(body, tool); fuse.Build();
                                    if (!fuse.IsDone() || !validate_solid_shape(fuse.Shape(), verr)) {
                                        fail_feature("Revolve boss failed: " + verr); rev_ok = false; break;
                                    }
                                    body = fuse.Shape();
                                    names.propagate_from_op(fuse, body);
                                    names.fill_unnamed(body, fn.id, "revboss");
                                }
                            }
                        }
                    }
                }
            } else if (fn.type == FeatureType::LinearPattern) {
                if (!has_body) {
                    fail_feature("Linear pattern requires an existing solid");
                } else {
                    uint32_t tfid = fn.pattern_target_id;
                    if (tfid == 0 && !feature_tools.empty()) tfid = feature_tools.rbegin()->first;
                    auto it = feature_tools.find(tfid);
                    if (it == feature_tools.end()) {
                        fail_feature("Linear pattern target feature cannot be patterned");
                    } else {
                        const TopoDS_Shape& src_tool = it->second.first;
                        const bool is_cut = it->second.second;
                        const uint32_t cx = std::max<uint32_t>(1, fn.pattern_count);
                        const uint32_t cy = std::max<uint32_t>(1, fn.pattern_count_y);
                        const gp_Vec ax_x(fn.pattern_axis.x, fn.pattern_axis.y, fn.pattern_axis.z);
                        const gp_Vec ax_y(fn.pattern_axis_y.x, fn.pattern_axis_y.y, fn.pattern_axis_y.z);
                        BRep_Builder bld;
                        TopoDS_Compound copies;
                        bld.MakeCompound(copies);
                        int added = 0;
                        for (uint32_t ix = 0; ix < cx; ++ix) {
                            for (uint32_t iy = 0; iy < cy; ++iy) {
                                if (ix == 0 && iy == 0) continue;
                                gp_Trsf tr;
                                tr.SetTranslation(ax_x * (fn.pattern_spacing_mm * ix) + ax_y * (fn.pattern_spacing_y_mm * iy));
                                TopoDS_Shape cp = BRepBuilderAPI_Transform(src_tool, tr, Standard_True).Shape();
                                bld.Add(copies, cp);
                                ++added;
                            }
                        }
                        if (added > 0) {
                            std::string verr;
                            if (is_cut) {
                                BRepAlgoAPI_Cut cut(body, copies); cut.Build();
                                if (!cut.IsDone() || !validate_solid_shape(cut.Shape(), verr)) {
                                    fail_feature("Linear pattern cut failed: " + verr);
                                } else {
                                    body = cut.Shape();
                                    names.propagate_from_op(cut, body);
                                    names.fill_unnamed(body, fn.id, "linpat");
                                }
                            } else {
                                BRepAlgoAPI_Fuse fuse(body, copies); fuse.Build();
                                if (!fuse.IsDone() || !validate_solid_shape(fuse.Shape(), verr)) {
                                    fail_feature("Linear pattern boss failed: " + verr);
                                } else {
                                    body = fuse.Shape();
                                    names.propagate_from_op(fuse, body);
                                    names.fill_unnamed(body, fn.id, "linpat");
                                }
                            }
                        }
                    }
                }
            } else if (fn.type == FeatureType::CircularPattern) {
                if (!has_body) {
                    fail_feature("Circular pattern requires an existing solid");
                } else {
                    uint32_t tfid = fn.pattern_target_id;
                    if (tfid == 0 && !feature_tools.empty()) tfid = feature_tools.rbegin()->first;
                    auto it = feature_tools.find(tfid);
                    if (it == feature_tools.end()) {
                        fail_feature("Circular pattern target feature cannot be patterned");
                    } else {
                        const TopoDS_Shape& src_tool = it->second.first;
                        const bool is_cut = it->second.second;
                        const uint32_t cnt = std::max<uint32_t>(2, fn.pattern_count);
                        const double total_rad = std::clamp(fn.revolve_angle_deg, 1.0, 360.0) * M_PI / 180.0;
                        const double step_rad = (fn.revolve_angle_deg >= 359.99) ? (2.0 * M_PI / cnt) : (total_rad / (cnt - 1));
                        const gp_Ax1 ax(gp_Pnt(fn.pattern_origin.x, fn.pattern_origin.y, fn.pattern_origin.z),
                                        gp_Dir(fn.pattern_axis.x, fn.pattern_axis.y, fn.pattern_axis.z));
                        BRep_Builder bld;
                        TopoDS_Compound copies;
                        bld.MakeCompound(copies);
                        for (uint32_t k = 1; k < cnt; ++k) {
                            gp_Trsf tr;
                            tr.SetRotation(ax, step_rad * k);
                            bld.Add(copies, BRepBuilderAPI_Transform(src_tool, tr, Standard_True).Shape());
                        }
                        std::string verr;
                        if (is_cut) {
                            BRepAlgoAPI_Cut cut(body, copies); cut.Build();
                            if (!cut.IsDone() || !validate_solid_shape(cut.Shape(), verr)) {
                                fail_feature("Circular pattern cut failed: " + verr);
                            } else {
                                body = cut.Shape();
                                names.propagate_from_op(cut, body);
                                names.fill_unnamed(body, fn.id, "circpat");
                            }
                        } else {
                            BRepAlgoAPI_Fuse fuse(body, copies); fuse.Build();
                            if (!fuse.IsDone() || !validate_solid_shape(fuse.Shape(), verr)) {
                                fail_feature("Circular pattern boss failed: " + verr);
                            } else {
                                body = fuse.Shape();
                                names.propagate_from_op(fuse, body);
                                names.fill_unnamed(body, fn.id, "circpat");
                            }
                        }
                    }
                }
            } else if (fn.type == FeatureType::Mirror) {
                if (!has_body) {
                    fail_feature("Mirror requires an existing solid");
                } else {
                    PlaneFrame mplane = make_datum_frame(fn.mirror_plane_mode.empty() ? "YZ" : fn.mirror_plane_mode);
                    bool mp_ok = true;
                    if (fn.mirror_plane_mode == "DatumPlane" && !fn.target_refs.empty()) {
                        auto it = datum_plane_frames.find(fn.target_refs[0]);
                        if (it == datum_plane_frames.end()) { fail_feature("Mirror datum plane no longer exists"); mp_ok = false; }
                        else mplane = it->second;
                    } else if (fn.mirror_plane_mode == "Face" && !fn.target_refs.empty()) {
                        TopoDS_Shape fs = names.find_by_name(body, TopAbs_FACE, fn.target_refs[0]);
                        if (fs.IsNull() || !compute_planar_face_frame(TopoDS::Face(fs), mplane, nullptr, nullptr, &body)) {
                            fail_feature("Mirror face no longer exists or is not planar");
                            mp_ok = false;
                        }
                    }
                    if (mp_ok) {
                        gp_Trsf mtr;
                        mtr.SetMirror(gp_Ax2(mplane.origin, mplane.normal));
                        std::string verr;
                        if (fn.mirror_body) {
                            TopoDS_Shape mir = BRepBuilderAPI_Transform(body, mtr, Standard_True).Shape();
                            BRepAlgoAPI_Fuse fuse(body, mir); fuse.Build();
                            if (!fuse.IsDone() || !validate_solid_shape(fuse.Shape(), verr)) {
                                fail_feature("Mirror body failed: " + verr);
                            } else {
                                body = fuse.Shape();
                                names.propagate_from_op(fuse, body);
                                names.fill_unnamed(body, fn.id, "mirror");
                            }
                        } else {
                            uint32_t tfid = fn.pattern_target_id;
                            if (tfid == 0 && !feature_tools.empty()) tfid = feature_tools.rbegin()->first;
                            auto it = feature_tools.find(tfid);
                            if (it == feature_tools.end()) {
                                fail_feature("Mirror target feature cannot be mirrored");
                            } else {
                                TopoDS_Shape mir_tool = BRepBuilderAPI_Transform(it->second.first, mtr, Standard_True).Shape();
                                if (it->second.second) {
                                    BRepAlgoAPI_Cut cut(body, mir_tool); cut.Build();
                                    if (!cut.IsDone() || !validate_solid_shape(cut.Shape(), verr)) {
                                        fail_feature("Mirror cut feature failed: " + verr);
                                    } else {
                                        body = cut.Shape();
                                        names.propagate_from_op(cut, body);
                                        names.fill_unnamed(body, fn.id, "mirror");
                                    }
                                } else {
                                    BRepAlgoAPI_Fuse fuse(body, mir_tool); fuse.Build();
                                    if (!fuse.IsDone() || !validate_solid_shape(fuse.Shape(), verr)) {
                                        fail_feature("Mirror boss feature failed: " + verr);
                                    } else {
                                        body = fuse.Shape();
                                        names.propagate_from_op(fuse, body);
                                        names.fill_unnamed(body, fn.id, "mirror");
                                    }
                                }
                            }
                        }
                    }
                }
            }
        } catch (const Standard_Failure& ex) {
            const char* msg = ex.GetMessageString();
            fail_feature(msg && msg[0] ? std::string("Geometry error: ") + msg : "Geometry operation failed");
        } catch (const std::exception& ex) {
            fail_feature(std::string("Geometry error: ") + ex.what());
        }

        impl_->outcome.feature_statuses.push_back(st);
    }

    impl_->shape = body;
    impl_->names = names;
    impl_->populate_outcome_and_tessellate(deflection_mm);
    return impl_->outcome;
}

std::optional<OcctFaceInfo> OcctModelSession::face_by_pick_id(uint32_t pick_id) const {
    for (const auto& f : impl_->outcome.faces) if (f.pick_id == pick_id) return f;
    return std::nullopt;
}

std::optional<OcctEdgeInfo> OcctModelSession::edge_by_pick_id(uint32_t pick_id) const {
    for (const auto& e : impl_->outcome.edges) if (e.pick_id == pick_id) return e;
    return std::nullopt;
}

std::optional<OcctFaceInfo> OcctModelSession::face_by_ref(const std::string& ref_id) const {
    for (const auto& f : impl_->outcome.faces) if (f.ref_id == ref_id) return f;
    return std::nullopt;
}

std::optional<OcctEdgeInfo> OcctModelSession::edge_by_ref(const std::string& ref_id) const {
    for (const auto& e : impl_->outcome.edges) if (e.ref_id == ref_id) return e;
    return std::nullopt;
}

std::optional<OcctDatumPlaneInfo> OcctModelSession::datum_plane_by_ref(const std::string& ref_id) const {
    for (const auto& d : impl_->outcome.datum_planes) if (d.ref_id == ref_id) return d;
    return std::nullopt;
}

std::string OcctModelSession::ref_for_pick_id(uint32_t pick_id) const {
    auto it = impl_->pick_to_ref.find(pick_id);
    return (it != impl_->pick_to_ref.end()) ? it->second : "";
}

uint32_t OcctModelSession::pick_id_for_ref(const std::string& ref_id) const {
    auto it = impl_->ref_to_pick.find(ref_id);
    return (it != impl_->ref_to_pick.end()) ? it->second : 0u;
}

OcctMeasureResult OcctModelSession::measure_single(const std::string& ref_a) const {
    OcctMeasureResult res;
    if (auto f = face_by_ref(ref_a)) {
        std::ostringstream os, det;
        os << std::fixed << std::setprecision(3);
        det << std::fixed << std::setprecision(2);
        res.valid = true;
        if (f->is_cylindrical) {
            const double dia = 2.0 * f->radius_mm;
            os << "Diameter: " << dia << " mm";
            det << "Radius " << f->radius_mm << " mm | Area " << f->area_mm2 << " mm2";
            res.primary_value = dia;
        } else {
            os << "Area: " << std::setprecision(2) << f->area_mm2 << " mm2";
            det << (f->is_planar ? "Planar face" : "Curved face");
            res.primary_value = f->area_mm2;
            res.primary_unit = "mm2";
        }
        res.summary = os.str();
        res.details = det.str();
        return res;
    }
    if (auto e = edge_by_ref(ref_a)) {
        std::ostringstream os, det;
        os << std::fixed << std::setprecision(3);
        det << std::fixed << std::setprecision(3);
        res.valid = true;
        if (e->is_circular) {
            const double dia = 2.0 * e->radius_mm;
            os << "Diameter: " << dia << " mm | Length: " << e->length_mm << " mm";
            det << "Radius " << e->radius_mm << " mm";
            res.primary_value = dia;
        } else {
            os << "Length: " << e->length_mm << " mm";
            det << (e->is_linear ? "Straight edge" : "Curved edge");
            res.primary_value = e->length_mm;
        }
        res.has_points = true;
        for (int k = 0; k < 3; ++k) { res.pt_a[k] = e->p0[k]; res.pt_b[k] = e->p1[k]; }
        res.summary = os.str();
        res.details = det.str();
        return res;
    }
    return res;
}

OcctMeasureResult OcctModelSession::measure_pair(const std::string& ref_a, const std::string& ref_b) const {
    OcctMeasureResult res;
    const uint32_t pa = pick_id_for_ref(ref_a);
    const uint32_t pb = pick_id_for_ref(ref_b);
    if (pa == 0 || pb == 0) return res;

    auto fa = face_by_pick_id(pa);
    auto fb = face_by_pick_id(pb);
    std::ostringstream os, det;
    os << std::fixed << std::setprecision(3);
    det << std::fixed << std::setprecision(3);

    // 1. Two cylindrical faces (e.g. two hole walls -> center-to-center distance!)
    if (fa && fb && fa->is_cylindrical && fb->is_cylindrical) {
        const gp_Pnt o1(fa->axis_origin[0], fa->axis_origin[1], fa->axis_origin[2]);
        const gp_Pnt o2(fb->axis_origin[0], fb->axis_origin[1], fb->axis_origin[2]);
        const gp_Dir d1(fa->axis_dir[0], fa->axis_dir[1], fa->axis_dir[2]);
        const gp_Dir d2(fb->axis_dir[0], fb->axis_dir[1], fb->axis_dir[2]);
        const double dot = std::clamp(std::abs(d1.Dot(d2)), 0.0, 1.0);
        if (dot > 0.9999) {
            const gp_Vec dp(o1, o2);
            const gp_Vec perp = dp - gp_Vec(d1) * dp.Dot(gp_Vec(d1));
            const double cdist = perp.Magnitude();
            res.valid = true;
            res.primary_value = cdist;
            os << "Center-to-Center: " << cdist << " mm";
            det << "Dia " << (2.0 * fa->radius_mm) << " / " << (2.0 * fb->radius_mm) << " mm";
            res.summary = os.str();
            res.details = det.str();
            // Project centroids onto axes for clean witness line
            res.has_points = true;
            const gp_Pnt c1(fa->centroid[0], fa->centroid[1], fa->centroid[2]);
            const gp_Pnt a1 = o1.Translated(gp_Vec(d1) * gp_Vec(o1, c1).Dot(gp_Vec(d1)));
            const gp_Pnt a2 = a1.Translated(perp);
            res.pt_a[0] = a1.X(); res.pt_a[1] = a1.Y(); res.pt_a[2] = a1.Z();
            res.pt_b[0] = a2.X(); res.pt_b[1] = a2.Y(); res.pt_b[2] = a2.Z();
            return res;
        }
    }

    // 2. Two planar faces -> parallel face-to-face distance OR angle
    if (fa && fb && fa->is_planar && fb->is_planar) {
        const gp_Dir n1(fa->normal[0], fa->normal[1], fa->normal[2]);
        const gp_Dir n2(fb->normal[0], fb->normal[1], fb->normal[2]);
        const double dot_raw = std::clamp(n1.Dot(n2), -1.0, 1.0);
        const double abs_dot = std::abs(dot_raw);
        if (abs_dot > 0.9999) {
            const gp_Pnt p1(fa->centroid[0], fa->centroid[1], fa->centroid[2]);
            const gp_Pnt p2(fb->centroid[0], fb->centroid[1], fb->centroid[2]);
            const double dist = std::abs(gp_Vec(p1, p2).Dot(gp_Vec(n1)));
            res.valid = true;
            res.primary_value = dist;
            os << "Face Distance: " << dist << " mm";
            det << "Parallel faces (0.00 deg)";
            res.summary = os.str();
            res.details = det.str();
            res.has_points = true;
            for (int k = 0; k < 3; ++k) { res.pt_a[k] = fa->centroid[k]; res.pt_b[k] = fb->centroid[k]; }
            return res;
        } else {
            const double ang_deg = std::acos(abs_dot) * 180.0 / M_PI;
            res.valid = true;
            res.primary_value = ang_deg;
            res.primary_unit = "deg";
            os << "Angle: " << std::setprecision(2) << ang_deg << " deg";
            det << "Exterior normal angle: " << std::setprecision(2) << (std::acos(dot_raw) * 180.0 / M_PI) << " deg";
            res.summary = os.str();
            res.details = det.str();
            res.has_points = true;
            for (int k = 0; k < 3; ++k) { res.pt_a[k] = fa->centroid[k]; res.pt_b[k] = fb->centroid[k]; }
            return res;
        }
    }

    // 3. General exact minimum distance via BRepExtrema_DistShapeShape
    TopoDS_Shape sa, sb;
    if (impl_->pick_to_face.count(pa)) sa = impl_->pick_to_face.at(pa);
    else if (impl_->pick_to_edge.count(pa)) sa = impl_->pick_to_edge.at(pa);
    if (impl_->pick_to_face.count(pb)) sb = impl_->pick_to_face.at(pb);
    else if (impl_->pick_to_edge.count(pb)) sb = impl_->pick_to_edge.at(pb);
    if (!sa.IsNull() && !sb.IsNull()) {
        try {
            BRepExtrema_DistShapeShape ext(sa, sb);
            ext.Perform();
            if (ext.IsDone() && ext.NbSolution() > 0) {
                const double d = ext.Value();
                const gp_Pnt q1 = ext.PointOnShape1(1);
                const gp_Pnt q2 = ext.PointOnShape2(1);
                res.valid = true;
                res.primary_value = d;
                os << "Distance: " << d << " mm";
                det << "Minimum 3D distance";
                res.summary = os.str();
                res.details = det.str();
                res.has_points = true;
                res.pt_a[0] = q1.X(); res.pt_a[1] = q1.Y(); res.pt_a[2] = q1.Z();
                res.pt_b[0] = q2.X(); res.pt_b[1] = q2.Y(); res.pt_b[2] = q2.Z();
                return res;
            }
        } catch (const Standard_Failure&) {}
    }
    return res;
}

bool OcctModelSession::export_step(const std::string& step_path, std::string& err_out) const {
    if (impl_->shape.IsNull()) {
        err_out = "Nothing to export: the part is empty";
        return false;
    }
    try {
        Interface_Static::SetCVal("write.step.schema", "AP242DIS");
        Interface_Static::SetCVal("write.step.unit", "MM");
        STEPControl_Writer writer;
        if (writer.Transfer(impl_->shape, STEPControl_AsIs) != IFSelect_RetDone) {
            err_out = "STEP transfer failed";
            return false;
        }
        if (writer.Write(step_path.c_str()) != IFSelect_RetDone) {
            err_out = "Could not write STEP file to disk";
            return false;
        }
        return true;
    } catch (const Standard_Failure& ex) {
        err_out = ex.GetMessageString() ? ex.GetMessageString() : "STEP export failed";
        return false;
    }
}

std::string OcctModelSession::export_step_string(std::string& err_out) const {
    const std::string tmp = unique_temp_step_path("tcad_exp");
    if (!export_step(tmp, err_out)) return {};
    std::ifstream ifs(tmp, std::ios::binary);
    std::ostringstream oss;
    oss << ifs.rdbuf();
    ifs.close();
    std::remove(tmp.c_str());
    return oss.str();
}

TessellatedBody OcctModelSession::current_tessellated_body() const {
    TessellatedBody tb;
    tb.vertices = impl_->outcome.vertices;
    tb.triangle_indices = impl_->outcome.indices;
    tb.edge_line_vertices.reserve(impl_->outcome.edge_segments.size() * 2);
    for (const auto& s : impl_->outcome.edge_segments) {
        tb.edge_line_vertices.push_back({{s.p0[0], s.p0[1], s.p0[2]}, s.pick_id});
        tb.edge_line_vertices.push_back({{s.p1[0], s.p1[1], s.p1[2]}, s.pick_id});
    }
    return tb;
}

bool OcctModelSession::validate_step_bytes(const std::string& step_bytes, double& out_vol_mm3, int& out_solids, std::string& err_out) {
    out_vol_mm3 = 0.0;
    out_solids = 0;
    if (step_bytes.empty()) {
        err_out = "STEP file is empty";
        return false;
    }
    const std::string tmp = unique_temp_step_path("tcad_val");
    {
        std::ofstream ofs(tmp, std::ios::binary);
        ofs.write(step_bytes.data(), static_cast<std::streamsize>(step_bytes.size()));
    }
    try {
        STEPControl_Reader reader;
        const IFSelect_ReturnStatus rstat = reader.ReadFile(tmp.c_str());
        std::remove(tmp.c_str());
        if (rstat != IFSelect_RetDone) {
            err_out = "File is not a valid ISO-10303-21 STEP file";
            return false;
        }
        reader.TransferRoots();
        TopoDS_Shape shape = reader.OneShape();
        std::string verr;
        if (!validate_solid_shape(shape, verr)) {
            err_out = verr;
            return false;
        }
        out_solids = count_solids(shape);
        out_vol_mm3 = shape_volume(shape);
        return true;
    } catch (const Standard_Failure& ex) {
        std::remove(tmp.c_str());
        err_out = ex.GetMessageString() ? ex.GetMessageString() : "STEP read failed";
        return false;
    }
}

} // namespace tcad
