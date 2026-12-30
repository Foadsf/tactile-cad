#pragma once
#include <TopoDS_Shape.hxx>
#include <cstdint>
#include <memory>
#include <utility>
#include "rust/cxx.h"

struct OcctMeshOut;

class OcctPartHandle {
public:
    TopoDS_Shape shape;
    explicit OcctPartHandle(TopoDS_Shape s) : shape(std::move(s)) {}
};

std::unique_ptr<OcctPartHandle> make_prism_with_holes(
    rust::Slice<const double> poly_xy,
    rust::Slice<const double> holes_xyr,
    double height_mm);

OcctMeshOut tessellate_part(const OcctPartHandle& handle, double deflection_mm);
rust::String export_part_step_ap242(const OcctPartHandle& handle, rust::Str part_name);
