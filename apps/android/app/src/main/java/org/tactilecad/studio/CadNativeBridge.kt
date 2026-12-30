package org.tactilecad.studio

object CadNativeBridge {
    init {
        System.loadLibrary("tactile_cad_jni")
    }

    external fun nativeEvalProject(tcadJson: String, tol: Double): String
    external fun nativeSolveSketchGraph(sketchJson: String): String
    external fun nativeExportArtifact(tcadJson: String, fmt: String, tol: Double): ByteArray
    external fun nativeSolveHudLayout(
        w: Double, h: Double, dpi: Double,
        modality: Int, handedness: Int, fsmState: Int, detent: Int,
        hasHinge: Int, hx: Double, hy: Double, hw: Double, hh: Double,
        hasTouch: Int, tx: Double, ty: Double
    ): String
}
