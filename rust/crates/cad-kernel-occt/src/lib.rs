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

#[cfg(test)]
mod tests {
    use super::ffi;

    #[test]
    fn prism_with_hole_has_analytical_normals_and_step() {
        let poly = [0.0, 0.0, 40.0, 0.0, 40.0, 30.0, 0.0, 30.0];
        let holes = [20.0, 15.0, 5.0];
        let handle = ffi::make_prism_with_holes(&poly, &holes, 12.0);
        let mesh = ffi::tessellate_part(&handle, 0.05);
        assert!(mesh.positions.len() >= 90, "expected >= 30 vertices");
        assert_eq!(mesh.positions.len(), mesh.normals.len());
        assert!(!mesh.indices.is_empty());

        let mut lateral_normals = 0usize;
        for chunk in mesh.normals.chunks_exact(3) {
            let len = (chunk[0] * chunk[0] + chunk[1] * chunk[1] + chunk[2] * chunk[2]).sqrt();
            assert!((len - 1.0).abs() < 1e-3, "normal must be unit length, got {len}");
            if chunk[0].abs() + chunk[1].abs() > 0.5 {
                lateral_normals += 1;
            }
        }
        assert!(
            lateral_normals >= 12,
            "expected analytical BRepGProp_Face lateral/hole normals (not hardcoded Z), got {lateral_normals}"
        );

        let step = ffi::export_part_step_ap242(&handle, "OcctCxxPlate");
        assert!(step.contains("ISO-10303-21;"));
        assert!(step.contains("CYLINDRICAL_SURFACE"));
    }
}
