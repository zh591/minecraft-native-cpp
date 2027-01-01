package com.mcnative.client;

import android.app.Activity;
import android.content.Context;
import android.content.res.AssetManager;
import android.graphics.Color;
import android.opengl.GLSurfaceView;
import android.os.Build;
import android.os.Bundle;
import android.text.Editable;
import android.text.InputType;
import android.text.TextWatcher;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;
import android.view.inputmethod.InputConnectionWrapper;
import android.view.inputmethod.InputMethodManager;
import android.view.inputmethod.SurroundingText;
import android.widget.EditText;
import android.widget.FrameLayout;

import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.util.Locale;

import javax.microedition.khronos.egl.EGLConfig;
import javax.microedition.khronos.opengles.GL10;

public class MainActivity extends Activity {
    static {
        System.loadLibrary("mc_native");
    }

    private GLSurfaceView glView;
    private ImeBridgeEditText imeEdit;
    private boolean nativeReady = false;
    private String liveComposing = "";
    private boolean internalEditing = false;
    private boolean imeVisible = false;
    private int lastImeInsetRender = -1;
    private int renderW = 1280;
    private int renderH = 720;

    private native void nativeInit(AssetManager assetMgr, String filesDir, int width, int height);
    private native void nativeResize(int width, int height);
    private native void nativeFrame();
    private native void nativeTouch(int action, int pointerId, float x, float y);
    private native void nativeKey(int keyCode, boolean down);
    private native void nativeTextCommit(String utf8Text);
    private native void nativeSetImeInset(int insetPx);
    private native void nativePause();
    private native void nativeDestroy();

    private void updateImeInsetFromView(int viewImeBottomPx) {
        if (!nativeReady || glView == null) return;
        int vh = Math.max(1, glView.getHeight());
        int inset = Math.max(0, (int) Math.round((double) viewImeBottomPx * (double) renderH / (double) vh));
        if (inset != lastImeInsetRender) {
            lastImeInsetRender = inset;
            nativeSetImeInset(inset);
        }
    }

    private void emitKeyTap(int keyCode) {
        nativeKey(keyCode, true);
        nativeKey(keyCode, false);
    }

    private void emitBackspaces(int count) {
        int n = Math.min(Math.max(count, 1), 64);
        for (int i = 0; i < n; i++) {
            emitKeyTap(KeyEvent.KEYCODE_DEL);
        }
    }

    private void forwardCommittedText(String text) {
        if (text == null || text.isEmpty()) return;
        StringBuilder seg = new StringBuilder();
        for (int i = 0; i < text.length(); i++) {
            char ch = text.charAt(i);
            if (ch == '\n' || ch == '\r') {
                if (seg.length() > 0) {
                    nativeTextCommit(seg.toString());
                    seg.setLength(0);
                }
                emitKeyTap(KeyEvent.KEYCODE_ENTER);
            } else {
                seg.append(ch);
            }
        }
        if (seg.length() > 0) {
            nativeTextCommit(seg.toString());
        }
    }

    // Codepoint-safe diff sync: streams composing text (digits, English, Pinyin) into the native field
    // in real time so users never wait for keyboard dismissal and closing causes zero duplication.
    private void syncLiveText(String prev, String next) {
        if (prev == null) prev = "";
        if (next == null) next = "";
        if (prev.equals(next)) return;

        int pi = 0, ni = 0, lcpCp = 0;
        while (pi < prev.length() && ni < next.length()) {
            int pcp = prev.codePointAt(pi);
            int ncp = next.codePointAt(ni);
            if (pcp != ncp) break;
            pi += Character.charCount(pcp);
            ni += Character.charCount(ncp);
            lcpCp++;
        }
        int prevTotalCp = prev.codePointCount(0, prev.length());
        int delCp = prevTotalCp - lcpCp;
        if (delCp > 0) {
            emitBackspaces(delCp);
        }
        String suffix = next.substring(ni);
        if (!suffix.isEmpty()) {
            forwardCommittedText(suffix);
        }
    }

    // Custom IME bridge: handles real-time setComposingText, commitText, finishComposingText,
    // deleteSurroundingText / CodePoints, cursor spacebar swipe (setSelection), and arrow keys.
    private final class ImeBridgeEditText extends EditText {
        ImeBridgeEditText(Context context) {
            super(context);
        }

        private String getEditableString() {
            Editable ed = getText();
            return ed != null ? ed.toString() : "";
        }

        private int editableLen() {
            Editable ed = getText();
            return ed != null ? ed.length() : 0;
        }

        private void clearEditableAndLive() {
            internalEditing = true;
            try {
                Editable ed = getText();
                if (ed != null && ed.length() > 0) {
                    ed.clear();
                }
                liveComposing = "";
            } finally {
                internalEditing = false;
            }
        }

        @Override
        public InputConnection onCreateInputConnection(EditorInfo outAttrs) {
            outAttrs.inputType = InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS;
            outAttrs.imeOptions = EditorInfo.IME_ACTION_DONE
                    | EditorInfo.IME_FLAG_NO_FULLSCREEN
                    | EditorInfo.IME_FLAG_NO_EXTRACT_UI;
            InputConnection base = super.onCreateInputConnection(outAttrs);
            if (base == null) return null;
            return new InputConnectionWrapper(base, true) {
                @Override
                public CharSequence getTextBeforeCursor(int n, int flags) {
                    if (liveComposing.isEmpty() && editableLen() == 0 && n > 0) {
                        return " ";
                    }
                    return super.getTextBeforeCursor(n, flags);
                }

                @Override
                public CharSequence getTextAfterCursor(int n, int flags) {
                    if (liveComposing.isEmpty() && editableLen() == 0 && n > 0) {
                        return " ";
                    }
                    return super.getTextAfterCursor(n, flags);
                }

                @Override
                public SurroundingText getSurroundingText(int beforeLength, int afterLength, int flags) {
                    if (Build.VERSION.SDK_INT >= 31 && liveComposing.isEmpty() && editableLen() == 0) {
                        // Cursor centered between two sentinel spaces so both backspace and left/right
                        // spacebar cursor-swipe work reliably on Gboard and OEM keyboards.
                        return new SurroundingText("  ", 1, 1, -1);
                    }
                    return super.getSurroundingText(beforeLength, afterLength, flags);
                }

                @Override
                public boolean setSelection(int start, int end) {
                    if (liveComposing.isEmpty() && editableLen() == 0) {
                        if (start == end && start < 1) {
                            emitKeyTap(KeyEvent.KEYCODE_DPAD_LEFT);
                        } else if (start == end && start > 1) {
                            emitKeyTap(KeyEvent.KEYCODE_DPAD_RIGHT);
                        }
                        return true;
                    }
                    return super.setSelection(start, end);
                }

                @Override
                public boolean setComposingText(CharSequence text, int newCursorPosition) {
                    boolean ok = super.setComposingText(text, newCursorPosition);
                    String cur = getEditableString();
                    syncLiveText(liveComposing, cur);
                    liveComposing = cur;
                    return ok;
                }

                @Override
                public boolean commitText(CharSequence text, int newCursorPosition) {
                    String s = text != null ? text.toString() : "";
                    boolean ok = super.commitText(s, newCursorPosition);
                    String cur = getEditableString();
                    syncLiveText(liveComposing, cur);
                    clearEditableAndLive();
                    return ok;
                }

                @Override
                public boolean finishComposingText() {
                    boolean ok = super.finishComposingText();
                    String cur = getEditableString();
                    syncLiveText(liveComposing, cur);
                    clearEditableAndLive();
                    return ok;
                }

                @Override
                public boolean deleteSurroundingText(int beforeLength, int afterLength) {
                    if (!liveComposing.isEmpty() || editableLen() > 0) {
                        String beforeStr = getEditableString();
                        int prevCp = beforeStr.codePointCount(0, beforeStr.length());
                        boolean ok = super.deleteSurroundingText(beforeLength, afterLength);
                        String cur = getEditableString();
                        syncLiveText(liveComposing, cur);
                        liveComposing = cur;
                        if (beforeLength > prevCp) {
                            emitBackspaces(beforeLength - prevCp);
                        }
                        return ok;
                    }
                    if (beforeLength > 0) {
                        emitBackspaces(beforeLength);
                        return true;
                    }
                    return super.deleteSurroundingText(beforeLength, afterLength);
                }

                @Override
                public boolean deleteSurroundingTextInCodePoints(int beforeLength, int afterLength) {
                    if (!liveComposing.isEmpty() || editableLen() > 0) {
                        String beforeStr = getEditableString();
                        int prevCp = beforeStr.codePointCount(0, beforeStr.length());
                        boolean ok = super.deleteSurroundingTextInCodePoints(beforeLength, afterLength);
                        String cur = getEditableString();
                        syncLiveText(liveComposing, cur);
                        liveComposing = cur;
                        if (beforeLength > prevCp) {
                            emitBackspaces(beforeLength - prevCp);
                        }
                        return ok;
                    }
                    if (beforeLength > 0) {
                        emitBackspaces(beforeLength);
                        return true;
                    }
                    return super.deleteSurroundingTextInCodePoints(beforeLength, afterLength);
                }

                @Override
                public boolean sendKeyEvent(KeyEvent event) {
                    int kc = event.getKeyCode();
                    int act = event.getAction();
                    boolean down = act == KeyEvent.ACTION_DOWN;
                    boolean up = act == KeyEvent.ACTION_UP;
                    if (kc == KeyEvent.KEYCODE_DEL) {
                        if (liveComposing.isEmpty() && editableLen() == 0) {
                            if (down || up) nativeKey(kc, down);
                            return true;
                        }
                        boolean ok = super.sendKeyEvent(event);
                        String cur = getEditableString();
                        syncLiveText(liveComposing, cur);
                        liveComposing = cur;
                        return ok;
                    }
                    if (kc == KeyEvent.KEYCODE_FORWARD_DEL ||
                        kc == KeyEvent.KEYCODE_ENTER ||
                        kc == KeyEvent.KEYCODE_NUMPAD_ENTER ||
                        kc == KeyEvent.KEYCODE_ESCAPE ||
                        kc == KeyEvent.KEYCODE_DPAD_LEFT ||
                        kc == KeyEvent.KEYCODE_DPAD_RIGHT ||
                        kc == KeyEvent.KEYCODE_MOVE_HOME ||
                        kc == KeyEvent.KEYCODE_MOVE_END) {
                        if (down || up) nativeKey(kc, down);
                        return true;
                    }
                    // Gboard English sends ?123 digits/symbols via sendKeyEvent(KeyEvent) instead of commitText
                    if (act == KeyEvent.ACTION_MULTIPLE) {
                        String chars = event.getCharacters();
                        if (chars != null && !chars.isEmpty()) {
                            forwardCommittedText(chars);
                            return true;
                        }
                    }
                    int uc = event.getUnicodeChar();
                    if (uc >= 32 && uc != 127) {
                        if (down) {
                            if (!liveComposing.isEmpty() || editableLen() > 0) {
                                clearEditableAndLive();
                            }
                            forwardCommittedText(new String(Character.toChars(uc)));
                        }
                        return true;
                    }
                    return super.sendKeyEvent(event);
                }
            };
        }
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        getWindow().clearFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN);
        getWindow().setStatusBarColor(Color.TRANSPARENT);
        getWindow().setNavigationBarColor(Color.TRANSPARENT);
        if (Build.VERSION.SDK_INT >= 29) {
            getWindow().setNavigationBarContrastEnforced(false);
        }
        WindowManager.LayoutParams lp = getWindow().getAttributes();
        if (Build.VERSION.SDK_INT >= 30) {
            lp.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS;
            getWindow().setAttributes(lp);
            getWindow().setDecorFitsSystemWindows(false);
        } else if (Build.VERSION.SDK_INT >= 28) {
            lp.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
            getWindow().setAttributes(lp);
        }

        FrameLayout root = new FrameLayout(this);

        // Cap backing GL framebuffer short edge at 720px while preserving aspect ratio
        // (>3x fill-rate boost on high-DPI phones; hardware scaler displays fullscreen crisply)
        android.util.DisplayMetrics dm = getResources().getDisplayMetrics();
        int physW = Math.max(dm.widthPixels, dm.heightPixels);
        int physH = Math.min(dm.widthPixels, dm.heightPixels);
        if (physH > 720) {
            float sc = 720.0f / (float)physH;
            renderW = Math.max(640, Math.round(physW * sc));
            renderH = 720;
        } else {
            renderW = Math.max(640, physW);
            renderH = Math.max(360, physH);
        }

        glView = new GLSurfaceView(this);
        glView.setEGLContextClientVersion(3);
        glView.setEGLConfigChooser(8, 8, 8, 8, 24, 0);
        glView.setPreserveEGLContextOnPause(true);
        glView.getHolder().setFixedSize(renderW, renderH);
        glView.setRenderer(new GLSurfaceView.Renderer() {
            @Override
            public void onSurfaceCreated(GL10 gl, EGLConfig config) {
                nativeInit(getAssets(), getFilesDir().getAbsolutePath(), renderW, renderH);
                nativeReady = true;
            }

            @Override
            public void onSurfaceChanged(GL10 gl, int width, int height) {
                if (nativeReady) {
                    nativeResize(width > 0 ? width : renderW, height > 0 ? height : renderH);
                }
            }

            @Override
            public void onDrawFrame(GL10 gl) {
                if (nativeReady) {
                    nativeFrame();
                }
            }
        });
        glView.setRenderMode(GLSurfaceView.RENDERMODE_CONTINUOUSLY);
        glView.setOnTouchListener((v, event) -> {
            float sx = (float)renderW / (float)Math.max(1, v.getWidth());
            float sy = (float)renderH / (float)Math.max(1, v.getHeight());
            int masked = event.getActionMasked();
            if (masked == MotionEvent.ACTION_MOVE) {
                int cnt = event.getPointerCount();
                for (int i = 0; i < cnt; i++) {
                    nativeTouch(MotionEvent.ACTION_MOVE, event.getPointerId(i), event.getX(i) * sx, event.getY(i) * sy);
                }
            } else if (masked == MotionEvent.ACTION_DOWN ||
                       masked == MotionEvent.ACTION_UP ||
                       masked == MotionEvent.ACTION_POINTER_DOWN ||
                       masked == MotionEvent.ACTION_POINTER_UP ||
                       masked == MotionEvent.ACTION_CANCEL) {
                int idx = event.getActionIndex();
                if (idx >= 0 && idx < event.getPointerCount()) {
                    nativeTouch(masked, event.getPointerId(idx), event.getX(idx) * sx, event.getY(idx) * sy);
                }
            }
            return true;
        });

        // Hidden 1x1 EditText acting as an IME bridge (supports English, Digits, & Chinese soft keyboards)
        imeEdit = new ImeBridgeEditText(this);
        imeEdit.setAlpha(0.0f);
        imeEdit.setBackgroundColor(0);
        imeEdit.setTextColor(0);
        imeEdit.setCursorVisible(false);
        imeEdit.setSingleLine(true);
        imeEdit.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
        imeEdit.setImeOptions(EditorInfo.IME_ACTION_DONE
                | EditorInfo.IME_FLAG_NO_FULLSCREEN
                | EditorInfo.IME_FLAG_NO_EXTRACT_UI);
        imeEdit.setOnEditorActionListener((v, actionId, event) -> {
            if (actionId == EditorInfo.IME_ACTION_DONE || actionId == EditorInfo.IME_ACTION_SEND ||
                (event != null && event.getKeyCode() == KeyEvent.KEYCODE_ENTER && event.getAction() == KeyEvent.ACTION_DOWN)) {
                emitKeyTap(KeyEvent.KEYCODE_ENTER);
                return true;
            }
            return false;
        });
        imeEdit.addTextChangedListener(new TextWatcher() {
            @Override
            public void beforeTextChanged(CharSequence s, int start, int count, int after) {}

            @Override
            public void onTextChanged(CharSequence s, int start, int before, int count) {}

            @Override
            public void afterTextChanged(Editable s) {
                if (internalEditing) return;
                String cur = s != null ? s.toString() : "";
                syncLiveText(liveComposing, cur);
                liveComposing = cur;
            }
        });

        root.addView(glView, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));
        FrameLayout.LayoutParams imeLp = new FrameLayout.LayoutParams(1, 1);
        imeLp.gravity = Gravity.TOP | Gravity.START;
        root.addView(imeEdit, imeLp);

        if (Build.VERSION.SDK_INT >= 30) {
            root.setOnApplyWindowInsetsListener((v, insets) -> {
                boolean vis = insets.isVisible(WindowInsets.Type.ime());
                int imeBottom = vis ? insets.getInsets(WindowInsets.Type.ime()).bottom : 0;
                updateImeInsetFromView(imeBottom);
                if (imeVisible && !vis && imeEdit != null) {
                    imeEdit.clearEditableAndLive();
                    imeEdit.clearFocus();
                    applyImmersiveMode();
                }
                imeVisible = vis;
                return v.onApplyWindowInsets(insets);
            });
        }
        root.getViewTreeObserver().addOnGlobalLayoutListener(() -> {
            if (!nativeReady || root == null) return;
            android.graphics.Rect r = new android.graphics.Rect();
            root.getWindowVisibleDisplayFrame(r);
            int fullH = root.getHeight();
            int diff = fullH - r.bottom;
            if (diff > fullH / 6) {
                imeVisible = true;
                updateImeInsetFromView(diff);
            } else if (Build.VERSION.SDK_INT < 30) {
                imeVisible = false;
                updateImeInsetFromView(0);
            }
        });

        setContentView(root);
        applyImmersiveMode();
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        if (nativeReady) {
            int kc = event.getKeyCode();
            int act = event.getAction();
            if (kc == KeyEvent.KEYCODE_DEL ||
                kc == KeyEvent.KEYCODE_FORWARD_DEL ||
                kc == KeyEvent.KEYCODE_ENTER ||
                kc == KeyEvent.KEYCODE_NUMPAD_ENTER ||
                kc == KeyEvent.KEYCODE_DPAD_LEFT ||
                kc == KeyEvent.KEYCODE_DPAD_RIGHT ||
                kc == KeyEvent.KEYCODE_MOVE_HOME ||
                kc == KeyEvent.KEYCODE_MOVE_END) {
                boolean empty = liveComposing.isEmpty() && (imeEdit == null || imeEdit.editableLen() == 0);
                if (kc != KeyEvent.KEYCODE_DEL || empty) {
                    if (act == KeyEvent.ACTION_DOWN) nativeKey(kc, true);
                    else if (act == KeyEvent.ACTION_UP) nativeKey(kc, false);
                    return true;
                }
            }
            if (act == KeyEvent.ACTION_MULTIPLE && event.getCharacters() != null && !event.getCharacters().isEmpty()) {
                forwardCommittedText(event.getCharacters());
                return true;
            }
            int uc = event.getUnicodeChar();
            if (imeEdit != null && imeEdit.hasFocus() && uc >= 32 && uc != 127) {
                if (act == KeyEvent.ACTION_DOWN) {
                    if (!liveComposing.isEmpty() || imeEdit.editableLen() > 0) {
                        imeEdit.clearEditableAndLive();
                    }
                    forwardCommittedText(new String(Character.toChars(uc)));
                }
                return true;
            }
        }
        return super.dispatchKeyEvent(event);
    }

    private void applyImmersiveMode() {
        View decor = getWindow().getDecorView();
        if (Build.VERSION.SDK_INT >= 30) {
            WindowInsetsController c = getWindow().getInsetsController();
            if (c != null) {
                c.hide(WindowInsets.Type.statusBars() | WindowInsets.Type.navigationBars());
                c.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
            }
        } else {
            decor.setSystemUiVisibility(
                    View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                    | View.SYSTEM_UI_FLAG_FULLSCREEN
                    | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                    | View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                    | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                    | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
        }
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) applyImmersiveMode();
    }

    @Override
    protected void onPause() {
        super.onPause();
        if (nativeReady) nativePause();
        glView.onPause();
    }

    @Override
    protected void onResume() {
        super.onResume();
        glView.onResume();
        applyImmersiveMode();
    }

    @Override
    protected void onDestroy() {
        if (nativeReady) {
            nativeDestroy();
            nativeReady = false;
        }
        super.onDestroy();
    }

    @Override
    public void onBackPressed() {
        if (nativeReady) {
            emitKeyTap(KeyEvent.KEYCODE_ESCAPE);
        }
    }

    public void showSoftKeyboard(final boolean show) {
        runOnUiThread(() -> {
            InputMethodManager imm = (InputMethodManager) getSystemService(Context.INPUT_METHOD_SERVICE);
            if (imm == null || imeEdit == null) return;
            Editable ed = imeEdit.getText();
            if (ed != null && ed.length() > 0) ed.clear();
            liveComposing = "";
            if (show) {
                imeEdit.requestFocus();
                if (!imeVisible) {
                    imm.restartInput(imeEdit);
                }
                imm.showSoftInput(imeEdit, InputMethodManager.SHOW_IMPLICIT);
                if (Build.VERSION.SDK_INT >= 30) {
                    WindowInsetsController c = imeEdit.getWindowInsetsController();
                    if (c != null) c.show(WindowInsets.Type.ime());
                }
            } else {
                updateImeInsetFromView(0);
                imm.hideSoftInputFromWindow(imeEdit.getWindowToken(), 0);
                imeEdit.clearFocus();
                applyImmersiveMode();
            }
        });
    }

    public void finishFromNative() {
        runOnUiThread(this::finishAffinity);
    }

    private static boolean isAllowedSkinHost(String host) {
        if (host == null) return false;
        String h = host.toLowerCase(Locale.ROOT);
        return h.equals("textures.minecraft.net") ||
               h.endsWith(".minecraft.net") ||
               h.endsWith(".mojang.com");
    }

    public static byte[] httpGetBytes(String urlStr) {
        HttpURLConnection conn = null;
        try {
            String cur = urlStr;
            for (int hop = 0; hop < 4; hop++) {
                URL url = new URL(cur);
                if (!isAllowedSkinHost(url.getHost())) return null;
                conn = (HttpURLConnection) url.openConnection();
                conn.setInstanceFollowRedirects(false);
                conn.setConnectTimeout(5000);
                conn.setReadTimeout(8000);
                conn.setRequestProperty("User-Agent", "MinecraftNative/26.2 (Android)");
                int code = conn.getResponseCode();
                if (code == 301 || code == 302 || code == 307 || code == 308) {
                    String loc = conn.getHeaderField("Location");
                    conn.disconnect();
                    conn = null;
                    if (loc == null || loc.isEmpty()) return null;
                    cur = new URL(url, loc).toString();
                    continue;
                }
                if (code != 200) return null;
                InputStream is = conn.getInputStream();
                ByteArrayOutputStream bos = new ByteArrayOutputStream();
                byte[] buf = new byte[4096];
                int n;
                int total = 0;
                while ((n = is.read(buf)) > 0) {
                    total += n;
                    if (total > 512 * 1024) return null;
                    bos.write(buf, 0, n);
                }
                return bos.toByteArray();
            }
            return null;
        } catch (Throwable t) {
            return null;
        } finally {
            if (conn != null) conn.disconnect();
        }
    }
}
