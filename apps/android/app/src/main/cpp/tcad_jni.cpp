#include "tactile_cad.h"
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

} // extern "C"
