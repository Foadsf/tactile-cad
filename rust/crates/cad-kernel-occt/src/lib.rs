//! Isolated LGPL-2.1 adapter wrapping OpenCASCADE 8.x behind a memory-safe `cxx` bridge.
//! Opt-in only; never linked into MIT/Apache core crates unless explicitly enabled.

#[cxx::bridge]
pub mod ffi {
    struct OcctMeshOut {
        positions: Vec<f32>,
        normals: Vec<f32>,
        face_ids: Vec<u32>,
        indices: Vec<u32>,
    }

    unsafe extern "C++" {
        include!("occt_bridge.hpp");

        type OcctPartHandle;

        fn make_prism_with_holes(
            poly_xy: &[f64],
            holes_xyr: &[f64],
            height_mm: f64,
        ) -> UniquePtr<OcctPartHandle>;

        fn tessellate_part(handle: &OcctPartHandle, deflection_mm: f64) -> OcctMeshOut;
        fn export_part_step_ap242(handle: &OcctPartHandle, part_name: &str) -> String;
    }
}
