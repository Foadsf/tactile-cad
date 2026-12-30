package org.tactilecad.studio

object CadNativeBridge {
    init {
        System.loadLibrary("tactile_cad_jni")
    }

    external fun nativeEvalProject(tcadJson: String, tol: Double): String
    external fun nativeSolveSketchGraph(sketchJson: String): String
    external fun nativeExportArtifact(tcadJson: String, fmt: String, tol: Double): ByteArray
}
