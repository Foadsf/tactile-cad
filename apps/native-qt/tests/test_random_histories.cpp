// N2: Randomized Parametric History Fuzzer (>= 200 parts of 3..8 features via DocumentSession)
// After every step checks:
//  - valid closed manifold solid
//  - succeeded feature changed the part; failed feature left volume unchanged and gave plain reason
//  - undo then redo gives identical volume to 0.001%
//  - suppress then restore gives identical volume to 0.001%
//  - save and reopen (.tcad) gives identical volume to 0.001%
//  - STEP export and re-import gives identical volume to 0.001%
//
// Usage:
//   test_random_histories.exe [--seed N] [--count N]
//   Env overrides: TCAD_N2_SEED, TCAD_N2_COUNT

#include "document_session.hpp"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <random>
#include <string>
#include <vector>

using namespace tcad;
using namespace tcad_studio;

namespace {

bool vol_close(double a, double b, double rel_tol = 1e-5) { // 0.001% = 1e-5
    if (std::fabs(b) < 1e-6) return std::fabs(a) < 1e-4;
    return std::fabs(a - b) <= std::fabs(b) * rel_tol + 1e-4;
}

bool has_raw_kernel_jargon(const std::string& msg) {
    return msg.find("BRep_API") != std::string::npos ||
           msg.find("StdFail") != std::string::npos ||
           msg.find("command not done") != std::string::npos ||
           msg.find("Standard_") != std::string::npos;
}

} // namespace

int main(int argc, char** argv) {
    uint64_t seed = 20270402ULL;
    int num_parts = 200;

    if (const char* es = std::getenv("TCAD_N2_SEED")) seed = std::strtoull(es, nullptr, 10);
    if (const char* ec = std::getenv("TCAD_N2_COUNT")) num_parts = std::atoi(ec);
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--seed") == 0 && i + 1 < argc) seed = std::strtoull(argv[++i], nullptr, 10);
        else if (std::strcmp(argv[i], "--count") == 0 && i + 1 < argc) num_parts = std::atoi(argv[++i]);
    }

    const auto tmp_dir = std::filesystem::temp_directory_path() / "tcad_n2_fuzz";
    std::filesystem::create_directories(tmp_dir);

    std::cout << "[N2] Running " << num_parts << " random histories (seed=" << seed << ")..." << std::endl;
    std::mt19937_64 rng(seed);
    auto u_int = [&](int a, int b) { return std::uniform_int_distribution<int>(a, b)(rng); };
    auto u_real = [&](double a, double b) {
        return std::round(std::uniform_real_distribution<double>(a, b)(rng) * 2.0) * 0.5;
    };

    int parts_passed = 0;
    int total_steps = 0;
    int succeeded_steps = 0;
    int failed_steps = 0;
    int invariant_failures = 0;

    for (int pi = 0; pi < num_parts; ++pi) {
        DocumentSession sess;
        sess.new_empty();

        // Step 1: Random valid Base feature (Rect, Circle, Slot, Overlapping pair, or Revolve)
        const int base_kind = u_int(0, 4);
        const double bw = u_real(40.0, 90.0), bd = u_real(28.0, 60.0), bh = u_real(10.0, 22.0);
        SketchData bsk;
        bsk.plane_mode = "XY";
        if (base_kind == 0) {
            sketch_add_rect(bsk, 0.0, 0.0, bw, bd, false, false);
            sess.add_sketch_extrude(bsk, "Boss", bh, "BaseRect");
        } else if (base_kind == 1) {
            sketch_add_circle(bsk, bw * 0.5, bd * 0.5, std::min(bw, bd) * 0.45, false, false);
            sess.add_sketch_extrude(bsk, "Boss", bh, "BaseDisc");
        } else if (base_kind == 2) {
            sketch_add_slot(bsk, 10.0, bd * 0.5, bw - 10.0, bd * 0.5, std::min(12.0, bd * 0.35), false, false);
            sess.add_sketch_extrude(bsk, "Boss", bh, "BaseSlot");
        } else if (base_kind == 3) {
            sketch_add_rect(bsk, 0.0, 0.0, bw * 0.7, bd, false, false);
            sketch_add_circle(bsk, bw * 0.7, bd * 0.5, bd * 0.4, false, false);
            sketch_add_circle(bsk, bw * 0.6, bd * 0.5, bd * 0.14, false, false);
            sess.add_sketch_extrude(bsk, "Boss", bh, "BaseOverlapHole");
        } else {
            sketch_add_rect(bsk, 12.0, 0.0, u_real(8.0, 16.0), bh, false, false);
            sess.add_sketch_revolve(bsk, "Y", u_int(0, 1) ? 360.0 : 180.0, "Boss", "BaseRevolve");
        }

        if (!sess.outcome().has_shape || !sess.outcome().valid || sess.outcome().volume_mm3 <= 1e-4) {
            std::cerr << "[N2 FAIL] seed=" << seed << " part=" << pi << " base feature invalid: "
                      << sess.outcome().first_error << std::endl;
            ++invariant_failures;
            break;
        }

        const int target_feats = u_int(3, 8);
        bool part_ok = true;

        for (int fi = 1; fi < target_feats && part_ok; ++fi) {
            const auto prev_oc = sess.outcome();
            const double v_before = prev_oc.volume_mm3;
            const std::size_t n_before = sess.doc().features.size();

            // Pick a random next feature operation
            const int op_kind = u_int(0, 9);
            std::uint32_t new_fid = 0;
            bool is_datum = false;

            auto pick_planar_face = [&]() -> std::string {
                std::vector<std::string> refs;
                for (const auto& f : prev_oc.faces) if (f.is_planar) refs.push_back(f.ref_id);
                if (refs.empty()) return {};
                return refs[static_cast<size_t>(u_int(0, static_cast<int>(refs.size()) - 1))];
            };
            auto pick_edge = [&]() -> std::string {
                if (prev_oc.edges.empty()) return {};
                return prev_oc.edges[static_cast<size_t>(u_int(0, static_cast<int>(prev_oc.edges.size()) - 1))].ref_id;
            };

            const double cx = 0.5 * (prev_oc.bbox_min[0] + prev_oc.bbox_max[0]);
            const double cy = 0.5 * (prev_oc.bbox_min[1] + prev_oc.bbox_max[1]);
            const double sx = std::max(5.0, prev_oc.bbox_max[0] - prev_oc.bbox_min[0]);
            const double sy = std::max(5.0, prev_oc.bbox_max[1] - prev_oc.bbox_min[1]);

            if (op_kind == 0 || op_kind == 1) {
                // Cut Through or Cut Blind on XY base plane (tests S1 direction!) or planar face
                SketchData sk;
                if (op_kind == 0) {
                    sk.plane_mode = "XY";
                    const double r = u_real(2.0, std::max(2.5, std::min(sx, sy) * 0.14));
                    sketch_add_circle(sk, cx + u_real(-sx * 0.25, sx * 0.25), cy + u_real(-sy * 0.25, sy * 0.25), r, false, false);
                } else {
                    const std::string fref = pick_planar_face();
                    if (fref.empty()) continue;
                    sk.plane_mode = "Face";
                    sk.host_face_ref = fref;
                    auto finfo = sess.occt().face_by_ref(fref);
                    const double us = finfo ? std::max(4.0, finfo->u_span) : 20.0;
                    const double vs = finfo ? std::max(4.0, finfo->v_span) : 20.0;
                    const double r = u_real(1.5, std::max(2.0, std::min(us, vs) * 0.22));
                    sketch_add_circle(sk, us * u_real(0.25, 0.75), vs * u_real(0.25, 0.75), r, false, false);
                }
                const bool thru = (u_int(0, 1) == 0);
                const bool flip = (u_int(0, 4) == 0); // 20% intentionally flipped to test clean failure!
                new_fid = sess.add_sketch_extrude(sk, thru ? "CutThrough" : "CutBlind", u_real(2.0, 6.0),
                                                  thru ? "CutThrough" : "CutBlind", flip);
            } else if (op_kind == 2) {
                // Boss extrude on a planar face
                const std::string fref = pick_planar_face();
                if (fref.empty()) continue;
                auto finfo = sess.occt().face_by_ref(fref);
                const double us = finfo ? std::max(4.0, finfo->u_span) : 20.0;
                const double vs = finfo ? std::max(4.0, finfo->v_span) : 20.0;
                SketchData sk;
                sk.plane_mode = "Face";
                sk.host_face_ref = fref;
                const double rw = std::max(2.0, us * u_real(0.18, 0.42));
                const double rh = std::max(2.0, vs * u_real(0.18, 0.42));
                sketch_add_rect(sk, us * 0.25, vs * 0.25, rw, rh, false, false);
                new_fid = sess.add_sketch_extrude(sk, "Boss", u_real(2.0, 8.0), "FaceBoss", false);
            } else if (op_kind == 3) {
                // Fillet or Chamfer on 1 random edge (sometimes oversized to test refusal!)
                const std::string eref = pick_edge();
                if (eref.empty()) continue;
                const double r = (u_int(0, 4) == 0) ? 50.0 : u_real(0.5, 2.5);
                new_fid = sess.add_fillet_or_chamfer({eref}, r, u_int(0, 1) == 1);
            } else if (op_kind == 4) {
                // Push / Pull on random planar face
                const std::string fref = pick_planar_face();
                if (fref.empty()) continue;
                const double off = u_int(0, 1) ? u_real(1.0, 4.0) : -u_real(1.0, 3.0);
                new_fid = sess.add_push_pull(fref, off);
            } else if (op_kind == 5) {
                // Shell opening 1 planar face
                const std::string fref = pick_planar_face();
                if (fref.empty()) continue;
                const double w = u_real(1.0, 2.5);
                new_fid = sess.add_shell({fref}, w);
            } else if (op_kind == 6) {
                // Linear pattern of latest sketch feature
                std::uint32_t tfid = 0;
                for (auto it = sess.doc().features.rbegin(); it != sess.doc().features.rend(); ++it) {
                    if (it->type == FeatureType::SketchExtrude && it->id > 1) { tfid = it->id; break; }
                }
                if (tfid == 0) continue;
                new_fid = sess.add_linear_pattern(tfid, static_cast<uint32_t>(u_int(2, 3)), 1, u_real(8.0, 20.0), 0.0);
            } else if (op_kind == 7) {
                // Circular pattern of latest sketch feature
                std::uint32_t tfid = 0;
                for (auto it = sess.doc().features.rbegin(); it != sess.doc().features.rend(); ++it) {
                    if (it->type == FeatureType::SketchExtrude && it->id > 1) { tfid = it->id; break; }
                }
                if (tfid == 0) continue;
                new_fid = sess.add_circular_pattern(tfid, static_cast<uint32_t>(u_int(2, 4)), {cx, cy, 0.0}, {0.0, 0.0, 1.0}, u_int(0, 1) ? 360.0 : 180.0);
            } else if (op_kind == 8) {
                // Mirror latest sketch feature about MidX or MidY
                std::uint32_t tfid = 0;
                for (auto it = sess.doc().features.rbegin(); it != sess.doc().features.rend(); ++it) {
                    if (it->type == FeatureType::SketchExtrude && it->id > 1) { tfid = it->id; break; }
                }
                if (tfid == 0) continue;
                new_fid = sess.add_mirror(tfid, false, u_int(0, 1) ? "MidX" : "MidY", "");
            } else {
                // Datum plane
                is_datum = true;
                new_fid = sess.add_datum_plane("XY", "", u_real(4.0, 14.0));
            }

            if (new_fid == 0 || sess.doc().features.size() == n_before) continue;
            ++total_steps;

            const auto cur_oc = sess.outcome();
            const double v_after = cur_oc.volume_mm3;

            bool feat_ok = true;
            std::string feat_msg;
            for (const auto& st : cur_oc.feature_statuses) {
                if (st.feature_id == new_fid) { feat_ok = st.ok; feat_msg = st.message; break; }
            }

            // Invariant 1: Displayed shape is ALWAYS a valid closed solid!
            if (!cur_oc.has_shape || !cur_oc.valid || cur_oc.solid_count < 1 || cur_oc.volume_mm3 <= 1e-4) {
                std::cerr << "[N2 FAIL] seed=" << seed << " part=" << pi << " step=" << fi
                          << " op=" << op_kind << " produced invalid shape! valid=" << cur_oc.valid
                          << " solids=" << cur_oc.solid_count << " vol=" << v_after << std::endl;
                ++invariant_failures; part_ok = false; break;
            }

            // Invariant 2: Succeeded solid feature changed part; failed feature did NOT change part & gave plain message!
            if (feat_ok) {
                ++succeeded_steps;
                if (!is_datum && std::fabs(v_after - v_before) < 1e-4) {
                    std::cerr << "[N2 FAIL] seed=" << seed << " part=" << pi << " step=" << fi
                              << " op=" << op_kind << " fid=" << new_fid
                              << " marked OK yet changed volume by 0! (v=" << v_after << ")" << std::endl;
                    ++invariant_failures; part_ok = false; break;
                }
            } else {
                ++failed_steps;
                if (!vol_close(v_after, v_before, 1e-5)) {
                    std::cerr << "[N2 FAIL] seed=" << seed << " part=" << pi << " step=" << fi
                              << " op=" << op_kind << " failed feature altered volume: "
                              << v_before << " -> " << v_after << std::endl;
                    ++invariant_failures; part_ok = false; break;
                }
                if (feat_msg.empty() || has_raw_kernel_jargon(feat_msg)) {
                    std::cerr << "[N2 FAIL] seed=" << seed << " part=" << pi << " step=" << fi
                              << " bad failure message: '" << feat_msg << "'" << std::endl;
                    ++invariant_failures; part_ok = false; break;
                }
            }

            // Invariant 3: Undo then Redo gives same volume to 0.001%
            auto dump_doc = [&](const char* tag) {
                std::cerr << "  [" << tag << "] feats=" << sess.doc().features.size() << " valid=" << sess.outcome().valid << " err='" << sess.outcome().first_error << "'\n";
                for (const auto& fn : sess.doc().features) {
                    std::cerr << "    #" << fn.id << " type=" << static_cast<int>(fn.type) << " name=" << fn.name
                              << " sup=" << fn.suppressed << " op=" << fn.extrude_op << " val=" << fn.height_or_depth
                              << " r=" << fn.radius << " off=" << fn.offset_mm << " w=" << fn.wall_thickness
                              << " refs=" << fn.target_refs.size() << " host='" << fn.sketch.host_face_ref << "'\n";
                }
            };
            if (!sess.undo() || !vol_close(sess.outcome().volume_mm3, v_before, 1e-5)) {
                std::cerr << "[N2 FAIL] seed=" << seed << " part=" << pi << " step=" << fi
                          << " Undo mismatch: got " << sess.outcome().volume_mm3 << " expected " << v_before << std::endl;
                dump_doc("Undo");
                ++invariant_failures; part_ok = false; break;
            }
            if (!sess.redo() || !vol_close(sess.outcome().volume_mm3, v_after, 1e-5)) {
                std::cerr << "[N2 FAIL] seed=" << seed << " part=" << pi << " step=" << fi
                          << " Redo mismatch: got " << sess.outcome().volume_mm3 << " expected " << v_after << std::endl;
                dump_doc("Redo");
                ++invariant_failures; part_ok = false; break;
            }

            // Invariant 4: Suppress then Restore gives same volume to 0.001%
            sess.toggle_suppress(new_fid);
            if (!vol_close(sess.outcome().volume_mm3, v_before, 1e-5)) {
                std::cerr << "[N2 FAIL] seed=" << seed << " part=" << pi << " step=" << fi
                          << " Suppress mismatch: got " << sess.outcome().volume_mm3 << " expected " << v_before << std::endl;
                dump_doc("Suppress");
                ++invariant_failures; part_ok = false; break;
            }
            sess.toggle_suppress(new_fid);
            if (!vol_close(sess.outcome().volume_mm3, v_after, 1e-5)) {
                std::cerr << "[N2 FAIL] seed=" << seed << " part=" << pi << " step=" << fi
                          << " Restore mismatch: got " << sess.outcome().volume_mm3 << " expected " << v_after << std::endl;
                dump_doc("Restore");
                ++invariant_failures; part_ok = false; break;
            }
            // If feature failed, delete it so subsequent random features build on clean history
            if (!feat_ok) sess.delete_feature(new_fid);
        }

        if (!part_ok) {
            if (invariant_failures >= 10) break;
            continue;
        }

        const double v_final = sess.outcome().volume_mm3;

        // Invariant 5: Save and Reopen (.tcad) gives same volume to 0.001%
        const std::string tcad_path = (tmp_dir / ("part_" + std::to_string(pi) + ".tcad")).string();
        std::string io_err;
        if (!sess.save_tcad(tcad_path, io_err)) {
            std::cerr << "[N2 FAIL] seed=" << seed << " part=" << pi << " save_tcad failed: " << io_err << std::endl;
            ++invariant_failures; continue;
        }
        {
            DocumentSession s_reopen;
            if (!s_reopen.open_tcad(tcad_path, io_err) || !vol_close(s_reopen.outcome().volume_mm3, v_final, 1e-5)) {
                std::cerr << "[N2 FAIL] seed=" << seed << " part=" << pi << " save/reopen vol mismatch: "
                          << s_reopen.outcome().volume_mm3 << " vs " << v_final << " err='" << io_err << "'" << std::endl;
                ++invariant_failures; continue;
            }
        }
        std::filesystem::remove(tcad_path);

        // Invariant 6: STEP export and re-import gives same volume to 0.001%
        const std::string step_path = (tmp_dir / ("part_" + std::to_string(pi) + ".step")).string();
        if (!sess.export_step(step_path, io_err)) {
            std::cerr << "[N2 FAIL] seed=" << seed << " part=" << pi << " export_step failed: " << io_err << std::endl;
            ++invariant_failures; continue;
        }
        {
            DocumentSession s_step;
            s_step.new_empty();
            if (!s_step.import_step(step_path, io_err) || !s_step.outcome().valid ||
                !vol_close(s_step.outcome().volume_mm3, v_final, 1e-5)) {
                std::cerr << "[N2 FAIL] seed=" << seed << " part=" << pi << " STEP roundtrip vol mismatch: "
                          << s_step.outcome().volume_mm3 << " vs " << v_final << " err='" << io_err << "'" << std::endl;
                ++invariant_failures; continue;
            }
        }
        std::filesystem::remove(step_path);

        ++parts_passed;
    }

    std::error_code ec;
    std::filesystem::remove_all(tmp_dir, ec);

    std::cout << "[N2 SUMMARY] seed=" << seed
              << " parts_passed=" << parts_passed << "/" << num_parts
              << " steps=" << total_steps
              << " (succeeded=" << succeeded_steps << ", rejected_cleanly=" << failed_steps << ")"
              << " invariant_failures=" << invariant_failures << std::endl;
    return invariant_failures == 0 ? 0 : 1;
}
