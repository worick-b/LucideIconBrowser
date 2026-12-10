package com.worickb.lucidebrowser;

import android.app.Activity;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.graphics.Insets;
import android.opengl.GLSurfaceView;
import android.os.Build;
import android.os.Bundle;
import android.text.InputType;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.WindowInsets;
import android.view.inputmethod.BaseInputConnection;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;
import android.view.inputmethod.InputMethodManager;

import javax.microedition.khronos.egl.EGLConfig;
import javax.microedition.khronos.opengles.GL10;

public class MainActivity extends Activity {

    private static final int TOUCH_DOWN = 0;
    private static final int TOUCH_UP   = 1;
    private static final int TOUCH_MOVE = 2;

    private static final int KEY_BACKSPACE = 1;
    private static final int KEY_ENTER     = 2;

    private KtuiGLSurfaceView glView;
    private int topInsetPx = 0;
    private int bottomInsetPx = 0;

    static {
        System.loadLibrary("lucidebrowser");
    }

    public native void nativeInit(float density);
    public native void nativeDestroy();
    public native void nativeResize(int w, int h, int topInset, int bottomInset);
    public native int nativeRender();
    public native void nativeTouch(int action, int x, int y);
    public native void nativeTextCommit(String text);
    public native void nativeKeySpecial(int code);

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);

        glView = new KtuiGLSurfaceView(this);
        setContentView(glView);

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.KITKAT_WATCH) {
            glView.setOnApplyWindowInsetsListener((v, insets) -> {
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
                    Insets sysBars = insets.getInsets(
                        WindowInsets.Type.systemBars() | WindowInsets.Type.ime()
                    );
                    topInsetPx = sysBars.top;
                    bottomInsetPx = sysBars.bottom;
                } else {
                    @SuppressWarnings("deprecation")
                    int top = insets.getSystemWindowInsetTop();
                    @SuppressWarnings("deprecation")
                    int bottom = insets.getSystemWindowInsetBottom();
                    topInsetPx = top;
                    bottomInsetPx = bottom;
                }

                final int w = v.getWidth();
                final int h = v.getHeight();
                if (w > 0 && h > 0) {
                    glView.queueEvent(() -> nativeResize(w, h, topInsetPx, bottomInsetPx));
                    glView.requestRender();
                }
                return insets;
            });
        }
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (glView != null) {
            glView.onResume();
        }
    }

    @Override
    protected void onPause() {
        if (glView != null) {
            glView.cancelPendingRedraw();
            glView.onPause();
        }
        super.onPause();
    }

    @Override
    protected void onDestroy() {
        if (glView != null) {
            glView.queueEvent(this::nativeDestroy);
        }
        super.onDestroy();
    }

    // --- Métodos chamados pelo C++ via JNI ---

    public void requestRenderFromNative() {
        if (glView != null) {
            glView.requestRender();
        }
    }

    public void setKeyboardVisible(final boolean show) {
        runOnUiThread(() -> {
            InputMethodManager imm = (InputMethodManager) getSystemService(Context.INPUT_METHOD_SERVICE);
            if (imm == null || glView == null) return;
            if (show) {
                glView.requestFocus();
                imm.showSoftInput(glView, InputMethodManager.SHOW_IMPLICIT);
            } else {
                imm.hideSoftInputFromWindow(glView.getWindowToken(), 0);
            }
        });
    }

    public void copyToClipboardFromNative(final String text) {
        runOnUiThread(() -> {
            ClipboardManager clipboard = (ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE);
            if (clipboard != null) {
                ClipData clip = ClipData.newPlainText("KTUI Icon", text);
                clipboard.setPrimaryClip(clip);
            }
        });
    }

    // --- View OpenGL ES 3.0 com suporte a toque e teclado virtual ---

    private class KtuiGLSurfaceView extends GLSurfaceView implements GLSurfaceView.Renderer {

        private final Runnable redrawRunnable = this::requestRender;

        public KtuiGLSurfaceView(Context context) {
            super(context);
            setEGLContextClientVersion(3);
            setEGLConfigChooser(8, 8, 8, 8, 16, 8);
            setPreserveEGLContextOnPause(true);
            setRenderer(this);
            setRenderMode(RENDERMODE_WHEN_DIRTY);

            setFocusable(true);
            setFocusableInTouchMode(true);
        }

        public void cancelPendingRedraw() {
            removeCallbacks(redrawRunnable);
        }

        @Override
        public void onSurfaceCreated(GL10 gl, EGLConfig config) {
            float density = getResources().getDisplayMetrics().density;
            nativeInit(density);
        }

        @Override
        public void onSurfaceChanged(GL10 gl, int width, int height) {
            nativeResize(width, height, topInsetPx, bottomInsetPx);
        }

        @Override
        public void onDrawFrame(GL10 gl) {
            removeCallbacks(redrawRunnable);
            int nextDelayMs = nativeRender();
            if (nextDelayMs > 0) {
                postDelayed(redrawRunnable, nextDelayMs);
            }
        }

        @Override
        public boolean onTouchEvent(MotionEvent event) {
            final int x = (int) event.getX();
            final int y = (int) event.getY();
            final int action;

            switch (event.getActionMasked()) {
                case MotionEvent.ACTION_DOWN:
                    action = TOUCH_DOWN;
                    break;
                case MotionEvent.ACTION_UP:
                case MotionEvent.ACTION_CANCEL:
                    action = TOUCH_UP;
                    break;
                case MotionEvent.ACTION_MOVE:
                    action = TOUCH_MOVE;
                    break;
                default:
                    action = -1;
                    break;
            }

            if (action >= 0) {
                queueEvent(() -> nativeTouch(action, x, y));
                requestRender();
            }
            return true;
        }

        @Override
        public boolean onCheckIsTextEditor() {
            return true;
        }

        @Override
        public InputConnection onCreateInputConnection(EditorInfo outAttrs) {
            outAttrs.inputType = InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS;
            outAttrs.imeOptions = EditorInfo.IME_ACTION_DONE | EditorInfo.IME_FLAG_NO_EXTRACT_UI;

            return new BaseInputConnection(this, false) {
                @Override
                public boolean commitText(CharSequence text, int newCursorPosition) {
                    if (text != null && text.length() > 0) {
                        final String str = text.toString();
                        queueEvent(() -> nativeTextCommit(str));
                        requestRender();
                    }
                    return true;
                }

                @Override
                public boolean deleteSurroundingText(int beforeLength, int afterLength) {
                    if (beforeLength > 0) {
                        final int count = beforeLength;
                        queueEvent(() -> {
                            for (int i = 0; i < count; i++) {
                                nativeKeySpecial(KEY_BACKSPACE);
                            }
                        });
                        requestRender();
                    }
                    return true;
                }

                @Override
                public boolean sendKeyEvent(KeyEvent event) {
                    if (event.getAction() == KeyEvent.ACTION_DOWN) {
                        if (event.getKeyCode() == KeyEvent.KEYCODE_DEL) {
                            queueEvent(() -> nativeKeySpecial(KEY_BACKSPACE));
                            requestRender();
                            return true;
                        } else if (event.getKeyCode() == KeyEvent.KEYCODE_ENTER) {
                            queueEvent(() -> nativeKeySpecial(KEY_ENTER));
                            requestRender();
                            return true;
                        }
                    }
                    return super.sendKeyEvent(event);
                }
            };
        }
    }
}
