package org.tactilecad.studio

import android.annotation.SuppressLint
import android.content.Context
import android.content.Intent
import android.graphics.Color
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.os.VibrationEffect
import android.os.Vibrator
import android.os.VibratorManager
import android.util.Base64
import android.view.MotionEvent
import android.webkit.JavascriptInterface
import android.webkit.ValueCallback
import android.webkit.WebChromeClient
import android.webkit.WebResourceRequest
import android.webkit.WebResourceResponse
import android.webkit.WebSettings
import android.webkit.WebView
import android.webkit.WebViewClient
import androidx.activity.result.contract.ActivityResultContracts
import androidx.appcompat.app.AppCompatActivity
import androidx.core.view.WindowCompat
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.lifecycleScope
import androidx.lifecycle.repeatOnLifecycle
import androidx.webkit.WebViewAssetLoader
import androidx.window.layout.FoldingFeature
import androidx.window.layout.WindowInfoTracker
import kotlinx.coroutines.launch
import java.util.concurrent.atomic.AtomicReference

class MainActivity : AppCompatActivity() {

    private lateinit var webView: WebView
    private val foldHingeJson = AtomicReference<String>("null")
    private var lastStylusMs: Long = 0L
    private var lastStylusPushMs: Long = 0L
    private var fileChooserCallback: ValueCallback<Array<Uri>>? = null
    private var pendingSaveBytes: ByteArray? = null

    private val openFileLauncher = registerForActivityResult(
        ActivityResultContracts.OpenDocument()
    ) { uri: Uri? ->
        val cb = fileChooserCallback
        fileChooserCallback = null
        cb?.onReceiveValue(if (uri != null) arrayOf(uri) else null)
    }

    private val saveFileLauncher = registerForActivityResult(
        ActivityResultContracts.StartActivityForResult()
    ) { result ->
        val uri = result.data?.data
        val bytes = pendingSaveBytes
        pendingSaveBytes = null
        if (result.resultCode == RESULT_OK && uri != null && bytes != null) {
            try {
                contentResolver.openOutputStream(uri)?.use { it.write(bytes) }
            } catch (_: Exception) {
            }
        }
    }

    @SuppressLint("SetJavaScriptEnabled")
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        WindowCompat.setDecorFitsSystemWindows(window, false)

        val assetLoader = WebViewAssetLoader.Builder()
            .addPathHandler("/assets/", WebViewAssetLoader.AssetsPathHandler(this))
            .build()

        webView = WebView(this).apply {
            setBackgroundColor(Color.parseColor("#EDF2F7"))
            settings.javaScriptEnabled = true
            settings.domStorageEnabled = true
            settings.databaseEnabled = true
            settings.allowFileAccess = false
            settings.allowContentAccess = true
            settings.mediaPlaybackRequiresUserGesture = false
            settings.cacheMode = WebSettings.LOAD_DEFAULT
            settings.useWideViewPort = true
            settings.loadWithOverviewMode = true
            settings.setSupportZoom(false)

            addJavascriptInterface(AndroidCadJsBridge(), "AndroidCadBridge")

            webViewClient = object : WebViewClient() {
                override fun shouldInterceptRequest(
                    view: WebView,
                    request: WebResourceRequest
                ): WebResourceResponse? {
                    val uri = request.url
                    // Map root-relative /tcad_wasm.wasm and /icons/* to /assets/* offline!
                    val path = uri.path ?: ""
                    if (uri.host == "appassets.androidplatform.net" && !path.startsWith("/assets/")) {
                        val remapped = uri.buildUpon().path("/assets$path").build()
                        return assetLoader.shouldInterceptRequest(remapped)
                    }
                    return assetLoader.shouldInterceptRequest(uri)
                }
            }

            webChromeClient = object : WebChromeClient() {
                override fun onShowFileChooser(
                    webView: WebView?,
                    filePathCallback: ValueCallback<Array<Uri>>?,
                    fileChooserParams: FileChooserParams?
                ): Boolean {
                    fileChooserCallback?.onReceiveValue(null)
                    fileChooserCallback = filePathCallback
                    openFileLauncher.launch(arrayOf("*/*"))
                    return true
                }
            }
        }

        setContentView(webView)
        webView.loadUrl("https://appassets.androidplatform.net/assets/tactile-cad-mvp.html")

        lifecycleScope.launch {
            repeatOnLifecycle(Lifecycle.State.STARTED) {
                WindowInfoTracker.getOrCreate(this@MainActivity)
                    .windowLayoutInfo(this@MainActivity)
                    .collect { info ->
                        val fold = info.displayFeatures.filterIsInstance<FoldingFeature>().firstOrNull()
                        if (fold != null && fold.bounds.width() > 0 && fold.bounds.height() > 0) {
                            val b = fold.bounds
                            val d = resources.displayMetrics.density.coerceAtLeast(1f)
                            val json = "{\"x\":${b.left / d},\"y\":${b.top / d},\"w\":${b.width() / d},\"h\":${b.height() / d}}"
                            foldHingeJson.set(json)
                        } else {
                            foldHingeJson.set("null")
                        }
                        runOnUiThread {
                            webView.evaluateJavascript("window.dispatchEvent(new Event('resize'));", null)
                        }
                    }
            }
        }
    }

    override fun dispatchTouchEvent(ev: MotionEvent): Boolean {
        if (handleNativeStylusAndPalm(ev)) return true
        return super.dispatchTouchEvent(ev)
    }

    override fun dispatchGenericMotionEvent(ev: MotionEvent): Boolean {
        handleNativeStylusAndPalm(ev)
        return super.dispatchGenericMotionEvent(ev)
    }

    private fun handleNativeStylusAndPalm(ev: MotionEvent): Boolean {
        if (!::webView.isInitialized || ev.pointerCount <= 0) return false
        val tool = ev.getToolType(0)
        val isStylus = (tool == MotionEvent.TOOL_TYPE_STYLUS || tool == MotionEvent.TOOL_TYPE_ERASER)
        val now = System.currentTimeMillis()
        if (isStylus) {
            lastStylusMs = now
            val tilt = ev.getAxisValue(MotionEvent.AXIS_TILT)
            val orient = ev.getAxisValue(MotionEvent.AXIS_ORIENTATION)
            val tiltX = (Math.sin(tilt.toDouble()) * Math.sin(orient.toDouble()) * 57.2958)
            val tiltY = (Math.sin(tilt.toDouble()) * Math.cos(orient.toDouble()) * 57.2958)
            val pressure = ev.pressure.toDouble().coerceIn(0.0, 1.0)
            val barrel = (ev.buttonState and MotionEvent.BUTTON_STYLUS_PRIMARY) != 0
            val hist = ev.historySize
            if (barrel || (now - lastStylusPushMs >= 32L)) {
                lastStylusPushMs = now
                val js = "window.__TCAD_NATIVE_STYLUS__&&window.__TCAD_NATIVE_STYLUS__({isStylus:true,isPalm:false,pressure:%.3f,tiltX:%.2f,tiltY:%.2f,barrelPressed:%b,historicalCount:%d});"
                    .format(java.util.Locale.US, pressure, tiltX, tiltY, barrel, hist)
                webView.evaluateJavascript(js, null)
            }
            return false
        }
        // Hardware Palm Rejection: suppress large palm contact ellipse (>18 mm) while stylus is active
        val xdpi = resources.displayMetrics.xdpi.coerceAtLeast(96f)
        val majorMm = (ev.touchMajor / xdpi) * 25.4f
        val stylusRecent = (now - lastStylusMs) < 420L
        if (stylusRecent && majorMm > 18.0f) {
            return true
        }
        return false
    }

    inner class AndroidCadJsBridge {
        @JavascriptInterface
        fun evalProject(tcadJson: String, tol: Double): String {
            return try {
                CadNativeBridge.nativeEvalProject(tcadJson, tol)
            } catch (_: Throwable) {
                ""
            }
        }

        @JavascriptInterface
        fun solveSketchGraph(sketchJson: String): String {
            return try {
                CadNativeBridge.nativeSolveSketchGraph(sketchJson)
            } catch (_: Throwable) {
                ""
            }
        }

        @JavascriptInterface
        fun solveHudLayout(
            w: Double, h: Double, dpi: Double,
            modality: Int, handedness: Int, fsmState: Int, detent: Int,
            hasHinge: Int, hx: Double, hy: Double, hw: Double, hh: Double,
            hasTouch: Int, tx: Double, ty: Double
        ): String {
            return try {
                CadNativeBridge.nativeSolveHudLayout(
                    w, h, dpi, modality, handedness, fsmState, detent,
                    hasHinge, hx, hy, hw, hh, hasTouch, tx, ty
                )
            } catch (_: Throwable) {
                ""
            }
        }

        @JavascriptInterface
        fun exportArtifactBase64(tcadJson: String, fmt: String, tol: Double): String {
            return try {
                val bytes = CadNativeBridge.nativeExportArtifact(tcadJson, fmt, tol)
                if (bytes.isEmpty()) "" else Base64.encodeToString(bytes, Base64.NO_WRAP)
            } catch (_: Throwable) {
                ""
            }
        }

        @JavascriptInterface
        fun getFoldHingeJson(): String = foldHingeJson.get()

        @JavascriptInterface
        fun haptic(ms: Int) {
            val dur = ms.coerceIn(4, 60).toLong()
            try {
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
                    val vm = getSystemService(Context.VIBRATOR_MANAGER_SERVICE) as? VibratorManager
                    vm?.defaultVibrator?.vibrate(
                        VibrationEffect.createOneShot(dur, VibrationEffect.DEFAULT_AMPLITUDE)
                    )
                } else {
                    @Suppress("DEPRECATION")
                    val vib = getSystemService(Context.VIBRATOR_SERVICE) as? Vibrator
                    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
                        vib?.vibrate(VibrationEffect.createOneShot(dur, VibrationEffect.DEFAULT_AMPLITUDE))
                    } else {
                        @Suppress("DEPRECATION")
                        vib?.vibrate(dur)
                    }
                }
            } catch (_: Throwable) {
            }
        }

        @JavascriptInterface
        fun saveBase64File(filename: String, mime: String, base64Data: String) {
            try {
                pendingSaveBytes = Base64.decode(base64Data, Base64.DEFAULT)
                val intent = Intent(Intent.ACTION_CREATE_DOCUMENT).apply {
                    addCategory(Intent.CATEGORY_OPENABLE)
                    type = if (mime.isBlank()) "application/octet-stream" else mime
                    putExtra(Intent.EXTRA_TITLE, filename)
                }
                runOnUiThread {
                    saveFileLauncher.launch(intent)
                }
            } catch (_: Throwable) {
            }
        }
    }
}
