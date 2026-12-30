#include "tcad_occt.h"

#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <string>

static void print_json(const tcad_occt_report_t& r, const char* kind) {
    std::cout << std::fixed << std::setprecision(4)
              << "{\"kernel\":\"OpenCASCADE\",\"kind\":\"" << kind << "\","
              << "\"valid\":" << (r.valid ? "true" : "false") << ","
              << "\"analyzer_valid\":" << (r.shape_valid_analyzer ? "true" : "false") << ","
              << "\"volume_mm3\":" << r.volume_mm3 << ","
              << "\"surface_area_mm2\":" << r.surface_area_mm2 << ","
              << "\"solids\":" << r.solid_count << ","
              << "\"faces\":" << r.face_count << ","
              << "\"edges\":" << r.edge_count << ","
              << "\"vertices\":" << r.vertex_count << ","
              << "\"mesh_vertices\":" << r.mesh_vertex_count << ","
              << "\"mesh_triangles\":" << r.mesh_triangle_count << ","
              << "\"bbox_min\":[" << r.bbox_min[0] << "," << r.bbox_min[1] << "," << r.bbox_min[2] << "],"
              << "\"bbox_max\":[" << r.bbox_max[0] << "," << r.bbox_max[1] << "," << r.bbox_max[2] << "]}\n";
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "Usage:\n"
                  << "  tcad-occt-cli housing [--step out.step] [--w 80 --d 50 --h 18 --fillet 6 --pocket 8 --hole 4]\n"
                  << "  tcad-occt-cli shell [--step out.step] [--w 60 --d 40 --h 20 --fillet 6 --wall 2.5]\n"
                  << "  tcad-occt-cli flange [--step out.step] [--rim-fillet 1.5]\n"
                  << "  tcad-occt-cli verify-step <in.step>\n";
        return 1;
    }

    const std::string cmd = argv[1];
    std::string step_out;
    double w = 80.0, d = 50.0, h = 18.0, fillet = 6.0, pocket = 8.0, hole = 4.0, wall = 2.5, rim = 1.5;
    for (int i = 2; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--step" && i + 1 < argc) step_out = argv[++i];
        else if (a == "--w" && i + 1 < argc) w = std::stod(argv[++i]);
        else if (a == "--d" && i + 1 < argc) d = std::stod(argv[++i]);
        else if (a == "--h" && i + 1 < argc) h = std::stod(argv[++i]);
        else if (a == "--fillet" && i + 1 < argc) fillet = std::stod(argv[++i]);
        else if (a == "--pocket" && i + 1 < argc) pocket = std::stod(argv[++i]);
        else if (a == "--hole" && i + 1 < argc) hole = std::stod(argv[++i]);
        else if (a == "--wall" && i + 1 < argc) wall = std::stod(argv[++i]);
        else if (a == "--rim-fillet" && i + 1 < argc) rim = std::stod(argv[++i]);
    }

    tcad_occt_report_t rep{};
    int32_t rc = -1;
    if (cmd == "housing") {
        rc = tcad_occt_build_housing(w, d, h, fillet, pocket, hole, 0.05, step_out.empty() ? nullptr : step_out.c_str(), &rep, nullptr);
        if (rc == 0) print_json(rep, "housing");
    } else if (cmd == "shell") {
        rc = tcad_occt_build_shelled_enclosure(60.0, 40.0, 20.0, fillet, wall, 0.05, step_out.empty() ? nullptr : step_out.c_str(), &rep, nullptr);
        if (rc == 0) print_json(rep, "shell");
    } else if (cmd == "flange") {
        rc = tcad_occt_build_revolve_flange(10.0, 32.0, 18.0, 6.0, 22.0, rim, 0.05, step_out.empty() ? nullptr : step_out.c_str(), &rep, nullptr);
        if (rc == 0) print_json(rep, "flange");
    } else if (cmd == "verify-step" && argc >= 3) {
        rc = tcad_occt_verify_step_file(argv[2], 0.05, &rep, nullptr);
        if (rc == 0) print_json(rep, "verify-step");
    } else {
        std::cerr << "Unknown command or missing argument: " << cmd << "\n";
        return 1;
    }

    if (rc != 0) {
        std::cerr << "OCCT command failed with code " << rc << "\n";
        return 2;
    }
    return 0;
}
