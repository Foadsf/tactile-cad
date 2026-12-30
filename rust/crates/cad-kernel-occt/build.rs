fn main() {
    let occt_inc = std::env::var("OCCT_INCLUDE_DIR")
        .unwrap_or_else(|_| "/usr/include/opencascade".to_string());
    let occt_lib = std::env::var("OCCT_LIB_DIR")
        .unwrap_or_else(|_| "/usr/lib/x86_64-linux-gnu".to_string());

    cxx_build::bridge("src/lib.rs")
        .file("cpp/occt_bridge.cpp")
        .include("cpp")
        .include(&occt_inc)
        .flag_if_supported("-std=c++17")
        .compile("cad_kernel_occt_bridge");

    println!("cargo:rustc-link-search=native={occt_lib}");
    for lib in [
        "TKernel", "TKMath", "TKG2d", "TKG3d", "TKGeomBase", "TKBRep",
        "TKGeomAlgo", "TKTopAlgo", "TKPrim", "TKBO", "TKFillet",
        "TKMesh", "TKXDE", "TKSTEP", "TKXSBase",
    ] {
        println!("cargo:rustc-link-lib={lib}");
    }
    println!("cargo:rerun-if-changed=src/lib.rs");
    println!("cargo:rerun-if-changed=cpp/occt_bridge.hpp");
    println!("cargo:rerun-if-changed=cpp/occt_bridge.cpp");
}
