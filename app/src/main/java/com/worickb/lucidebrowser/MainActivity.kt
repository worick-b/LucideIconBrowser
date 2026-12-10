package com.worickb.lucidebrowser

import android.app.Activity
import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.opengl.GLSurfaceView
import android.os.Build
import android.os.Bundle
import android.text.InputType
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.View
import android.view.WindowInsets
import android.view.inputmethod.BaseInputConnection
import android.view.inputmethod.EditorInfo
import android.view.inputmethod.InputConnection
import android.view.inputmethod.InputMethodManager
import javax.microedition.khronos.egl.EGLConfig
import javax.microedition.khronos.opengles.GL10

class MainActivity : Activity() {

    private lateinit var glView: KtuiGLSurfaceView
    private var topInsetPx = 0
    private var bottomInsetPx = 0

    companion object {
        init {
            System.loadLibrary("lucidebrowser")
        }
    }

    external fun nativeInit(density: Float)
    external fun nativeResize(w: Int, h: Int, topInset: Int, bottomInset: Int)
    external fun nativeRender(): Int
    external fun nativeTouch(action: Int, x: Int, y: Int)
    external fun nativeTextCommit(text: String)
    external fun nativeKeySpecial(code: Int)

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)

        glView = KtuiGLSurfaceView(this)
        setContentView(glView)

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.KITKAT_WATCH) {
            glView.setOnApplyWindowInsetsListener { v, insets ->
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
                    val sysBars = insets.getInsets(
                        WindowInsets.Type.systemBars() or WindowInsets.Type.ime()
                    )
                    topInsetPx = sysBars.top
                    bottomInsetPx = sysBars.bottom
                } else {
                    @Suppress("DEPRECATION")
                    topInsetPx = insets.systemWindowInsetTop
                    @Suppress("DEPRECATION")
                    bottomInsetPx = insets.systemWindowInsetBottom
                }
                if (v.width > 0 && v.height > 0) {
                    glView.queueEvent {
                        nativeResize(v.width, v.height, topInsetPx, bottomInsetPx)
                    }
                    glView.requestRender()
                }
                insets
            }
        }
    }

    override fun onResume() {
        super.onResume()
        glView.onResume()
    }

    override fun onPause() {
        super.onPause()
        glView.onPause()
    }

    // --- Chamadas vindas do C++ via JNI ---

    fun requestRenderFromNative() {
        glView.requestRender()
    }

    fun setKeyboardVisible(show: Boolean) {
        runOnUiThread {
            val imm = getSystemService(Context.INPUT_METHOD_SERVICE) as? InputMethodManager
            if (show) {
                glView.requestFocus()
                imm?.showSoftInput(glView, InputMethodManager.SHOW_IMPLICIT)
            } else {
                imm?.hideSoftInputFromWindow(glView.windowToken, 0)
            }
        }
    }

    fun copyToClipboardFromNative(text: String) {
        runOnUiThread {
            val clipboard = getSystemService(Context.CLIPBOARD_SERVICE) as? ClipboardManager
            val clip = ClipData.newPlainText("KTUI Icon", text)
            clipboard?.setPrimaryClip(clip)
        }
    }

    // --- View OpenGL ES 3.0 com suporte a toque e teclado virtual ---

    inner class KtuiGLSurfaceView(context: Context) : GLSurfaceView(context), GLSurfaceView.Renderer {

        private val redrawRunnable = Runnable { requestRender() }

        init {
            setEGLContextClientVersion(3)
            setEGLConfigChooser(8, 8, 8, 8, 16, 8) // Stencil 8-bit exigido pelo NanoVG!
            setRenderer(this)
            renderMode = RENDERMODE_WHEN_DIRTY

            isFocusable = true
            isFocusableInTouchMode = true
        }

        override fun onSurfaceCreated(gl: GL10?, config: EGLConfig?) {
            val density = resources.displayMetrics.density
            nativeInit(density)
        }

        override fun onSurfaceChanged(gl: GL10?, width: Int, height: Int) {
            nativeResize(width, height, topInsetPx, bottomInsetPx)
        }

        override fun onDrawFrame(gl: GL10?) {
            removeCallbacks(redrawRunnable)
            val nextDelayMs = nativeRender()
            if (nextDelayMs > 0) {
                postDelayed(redrawRunnable, nextDelayMs.toLong())
            }
        }

        override fun onTouchEvent(event: MotionEvent): Boolean {
            val x = event.x.toInt()
            val y = event.y.toInt()
            val action = when (event.actionMasked) {
                MotionEvent.ACTION_DOWN -> 0
                MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> 1
                MotionEvent.ACTION_MOVE -> 2
                else -> -1
            }
            if (action >= 0) {
                queueEvent { nativeTouch(action, x, y) }
                requestRender()
            }
            return true
        }

        override fun onCheckIsTextEditor(): Boolean = true

        override fun onCreateInputConnection(outAttrs: EditorInfo): InputConnection {
            outAttrs.inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS
            outAttrs.imeOptions = EditorInfo.IME_ACTION_DONE or EditorInfo.IME_FLAG_NO_EXTRACT_UI

            return object : BaseInputConnection(this, false) {
                override fun commitText(text: CharSequence?, newCursorPosition: Int): Boolean {
                    val str = text?.toString() ?: ""
                    if (str.isNotEmpty()) {
                        queueEvent { nativeTextCommit(str) }
                        requestRender()
                    }
                    return true
                }

                override fun deleteSurroundingText(beforeLength: Int, afterLength: Int): Boolean {
                    if (beforeLength > 0) {
                        repeat(beforeLength) {
                            queueEvent { nativeKeySpecial(1) }
                        }
                        requestRender()
                    }
                    return true
                }

                override fun sendKeyEvent(event: KeyEvent): Boolean {
                    if (event.action == KeyEvent.ACTION_DOWN) {
                        when (event.keyCode) {
                            KeyEvent.KEYCODE_DEL -> {
                                queueEvent { nativeKeySpecial(1) }
                                requestRender()
                                return true
                            }
                            KeyEvent.KEYCODE_ENTER -> {
                                queueEvent { nativeKeySpecial(2) }
                                requestRender()
                                return true
                            }
                        }
                    }
                    return super.sendKeyEvent(event)
                }
            }
        }
    }
}
