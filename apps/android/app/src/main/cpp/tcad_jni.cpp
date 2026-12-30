#include "tactile_cad.h"
#include <cstdio>
#include <jni.h>
#include <string>
#include <vector>

extern "C" {

JNIEXPORT jstring JNICALL
Java_org_tactilecad_studio_CadNativeBridge_nativeEvalProject(
    JNIEnv* env, jobject /*thiz*/, jstring j_tcad_json, jdouble tol)
{
    if (!j_tcad_json) return env->NewStringUTF("");
    const char* raw = env->GetStringUTFChars(j_tcad_json, nullptr);
    const size_t need = tcad_eval_project_json(raw, tol, nullptr, 0);
    std::string out;
    if (need > 0) {
        out.resize(need + 1, '\0');
        tcad_eval_project_json(raw, tol, out.data(), out.size());
    }
    env->ReleaseStringUTFChars(j_tcad_json, raw);
    return env->NewStringUTF(out.c_str());
}

JNIEXPORT jstring JNICALL
Java_org_tactilecad_studio_CadNativeBridge_nativeSolveSketchGraph(
    JNIEnv* env, jobject /*thiz*/, jstring j_sketch_json)
{
    if (!j_sketch_json) return env->NewStringUTF("");
    const char* raw = env->GetStringUTFChars(j_sketch_json, nullptr);
    const size_t need = tcad_solve_sketch_graph_json(raw, nullptr, 0);
    std::string out;
    if (need > 0) {
        out.resize(need + 1, '\0');
        tcad_solve_sketch_graph_json(raw, out.data(), out.size());
    }
    env->ReleaseStringUTFChars(j_sketch_json, raw);
    return env->NewStringUTF(out.c_str());
}

JNIEXPORT jbyteArray JNICALL
Java_org_tactilecad_studio_CadNativeBridge_nativeExportArtifact(
    JNIEnv* env, jobject /*thiz*/, jstring j_tcad_json, jstring j_fmt, jdouble tol)
{
    if (!j_tcad_json || !j_fmt) return env->NewByteArray(0);
    const char* raw = env->GetStringUTFChars(j_tcad_json, nullptr);
    const char* fmt = env->GetStringUTFChars(j_fmt, nullptr);
    const size_t need = tcad_export_project_artifact(raw, fmt, tol, nullptr, 0);
    std::vector<uint8_t> buf(need);
    if (need > 0) {
        tcad_export_project_artifact(raw, fmt, tol, buf.data(), buf.size());
    }
    env->ReleaseStringUTFChars(j_tcad_json, raw);
    env->ReleaseStringUTFChars(j_fmt, fmt);

    jbyteArray arr = env->NewByteArray(static_cast<jsize>(buf.size()));
    if (!buf.empty()) {
        env->SetByteArrayRegion(arr, 0, static_cast<jsize>(buf.size()), reinterpret_cast<const jbyte*>(buf.data()));
    }
    return arr;
}

JNIEXPORT jstring JNICALL
Java_org_tactilecad_studio_CadNativeBridge_nativeSolveHudLayout(
    JNIEnv* env, jobject /*thiz*/,
    jdouble w, jdouble h, jdouble dpi,
    jint modality, jint handedness, jint fsm_state, jint detent,
    jint has_hinge, jdouble hx, jdouble hy, jdouble hw, jdouble hh,
    jint has_touch, jdouble tx, jdouble ty)
{
    tcad_viewport_env_t ve{};
    ve.width_px = w; ve.height_px = h;
    ve.dpi_x = dpi; ve.dpi_y = dpi;
    ve.has_fold_hinge = has_hinge ? 1 : 0;
    ve.fold_hinge_px = {hx, hy, hw, hh};
    ve.modality = static_cast<uint8_t>(modality);
    ve.handedness = static_cast<uint8_t>(handedness);
    ve.font_scale = 1.0;

    tcad_hud_query_t q{};
    q.state = static_cast<uint8_t>(fsm_state);
    q.selection_count = (fsm_state == 2 || fsm_state == 3 || fsm_state == 5) ? 1 : 0;
    q.primary_topo_kind = q.selection_count ? 4 : 0;
    q.inspector_detent = static_cast<uint8_t>(detent);
    q.has_touch = has_touch ? 1 : 0;
    q.touch_point_px = {tx, ty};

    tcad_hud_layout_t out{};
    if (tcad_solve_hud_layout(&ve, &q, &out) != 0) return env->NewStringUTF("");
    char buf[1024];
    std::snprintf(
        buf, sizeof(buf),
        "{\"invariants_valid\":%s,\"unobstructed_canvas_ratio\":%.4f,\"loupe_clearance_mm\":%.2f,"
        "\"worst_target_mm\":%.2f,\"short_landscape_rails\":%s,\"numpad_grid_mode\":%u,"
        "\"loupe\":{\"x\":%.2f,\"y\":%.2f,\"w\":%.2f,\"h\":%.2f,\"visible\":%s},"
        "\"numpad\":{\"x\":%.2f,\"y\":%.2f,\"w\":%.2f,\"h\":%.2f,\"visible\":%s}}",
        out.invariants_valid ? "true" : "false",
        out.unobstructed_canvas_ratio,
        out.loupe_clearance_mm,
        out.worst_target_mm,
        out.short_landscape_rails ? "true" : "false",
        static_cast<unsigned>(out.numpad_grid_mode),
        out.loupe.x, out.loupe.y, out.loupe.w, out.loupe.h, out.loupe_visible ? "true" : "false",
        out.numpad.x, out.numpad.y, out.numpad.w, out.numpad.h, out.numpad_visible ? "true" : "false"
    );
    return env->NewStringUTF(buf);
}

} // extern "C"
