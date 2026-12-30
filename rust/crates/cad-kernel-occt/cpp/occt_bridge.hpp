#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "rust/cxx.h"

struct OcctMeshOut {
    std::vector<float> positions;
    std::vector<float> normals;
    std::vector<uint32_t> face_ids;
    std::vector<uint32_t> indices;
};

class OcctPartHandle;

std::unique_ptr<OcctPartHandle> make_prism_with_holes(
    rust::Slice<const double> poly_xy,
    rust::Slice<const double> holes_xyr,
    double height_mm);

OcctMeshOut tessellate_part(const OcctPartHandle& handle, double deflection_mm);
rust::String export_part_step_ap242(const OcctPartHandle& handle, rust::Str part_name);
