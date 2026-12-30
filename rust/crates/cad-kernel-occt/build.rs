use std::path::Path;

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

    let lib_dir = Path::new(&occt_lib);
    let has_tkdestep = lib_dir.join("libTKDESTEP.so").exists()
        || lib_dir.join("libTKDESTEP.a").exists()
        || lib_dir.join("libTKDESTEP.dll.a").exists()
        || lib_dir.join("libTKDESTEP.dylib").exists();

    if has_tkdestep {
        for lib in ["TKDESTEP", "TKDE"] {
            println!("cargo:rustc-link-lib={lib}");
        }
    } else {
        for lib in ["TKSTEP", "TKSTEPAttr", "TKSTEPBase", "TKSTEP209"] {
            println!("cargo:rustc-link-lib={lib}");
        }
    }

    // Reverse dependency order for GNU ld on Linux
    for lib in [
        "TKXSBase", "TKFillet", "TKBO", "TKBool", "TKPrim", "TKMesh",
        "TKTopAlgo", "TKGeomAlgo", "TKBRep", "TKGeomBase", "TKG3d", "TKG2d",
        "TKMath", "TKernel",
    ] {
        println!("cargo:rustc-link-lib={lib}");
    }
    println!("cargo:rerun-if-changed=src/lib.rs");
    println!("cargo:rerun-if-changed=cpp/occt_bridge.hpp");
    println!("cargo:rerun-if-changed=cpp/occt_bridge.cpp");
}
