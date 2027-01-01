#ifdef __ANDROID__
// Android JNI, AAssetManager, soft-keyboard, HTTPS skin fetch, and touch/key event bridge.
#include "platform.hpp"
#include "app_state.hpp"
#include "input_wndproc.hpp"
#include "touch_controls.hpp"

#include <android/asset_manager.h>
#include <android/asset_manager_jni.h>
#include <android/log.h>
#include <jni.h>
#include <unistd.h>

#include <mutex>
#include <string>
#include <vector>

extern bool mc_android_init(int w, int h);
extern void mc_android_resize(int w, int h);
extern void mc_android_frame();
extern void mc_android_shutdown();

namespace {

JavaVM* g_jvm = nullptr;
jobject g_activity_global = nullptr;
jclass g_activity_class = nullptr;
jmethodID g_mid_show_kbd = nullptr;
jmethodID g_mid_finish = nullptr;
jmethodID g_mid_http_get = nullptr;

AAssetManager* g_asset_mgr = nullptr;
AAsset* g_pack_asset = nullptr;
std::mutex g_pack_mtx;

std::string g_files_dir;
std::mutex g_dir_mtx;

struct AndroidEvent {
    enum Type { TOUCH, KEY, TEXT, PAUSE } type = TOUCH;
    int action = 0;
    int pointer_id = 0;
    float x = 0.0f, y = 0.0f;
    int keycode = 0;
    bool down = false;
    std::string text;
};

std::mutex g_evt_mtx;
std::vector<AndroidEvent> g_evt_queue;

struct JniEnvScope {
    JNIEnv* env = nullptr;
    bool attached = false;
    JniEnvScope() {
        if (!g_jvm) return;
        jint rc = g_jvm->GetEnv((void**)&env, JNI_VERSION_1_6);
        if (rc == JNI_EDETACHED) {
            if (g_jvm->AttachCurrentThread(&env, nullptr) == JNI_OK) attached = true;
            else env = nullptr;
        }
    }
    ~JniEnvScope() {
        if (attached && g_jvm) g_jvm->DetachCurrentThread();
    }
};

// Map Android KeyEvent.KEYCODE_* to Win32 VK_* constants used across input_wndproc.cpp
int android_keycode_to_vk(int kc) {
    if (kc >= 29 && kc <= 54) return 'A' + (kc - 29); // KEYCODE_A..Z
    if (kc >= 7 && kc <= 16)  return '0' + (kc - 7);  // KEYCODE_0..9
    switch (kc) {
        case 4:   return VK_ESCAPE;   // KEYCODE_BACK
        case 111: return VK_ESCAPE;   // KEYCODE_ESCAPE
        case 66:  return VK_RETURN;   // KEYCODE_ENTER
        case 160: return VK_RETURN;   // KEYCODE_NUMPAD_ENTER
        case 67:  return VK_BACK;     // KEYCODE_DEL
        case 112: return VK_DELETE;   // KEYCODE_FORWARD_DEL
        case 61:  return VK_TAB;      // KEYCODE_TAB
        case 62:  return VK_SPACE;    // KEYCODE_SPACE
        case 19:  return VK_UP;       // KEYCODE_DPAD_UP
        case 20:  return VK_DOWN;     // KEYCODE_DPAD_DOWN
        case 21:  return VK_LEFT;     // KEYCODE_DPAD_LEFT
        case 22:  return VK_RIGHT;    // KEYCODE_DPAD_RIGHT
        case 122: return VK_HOME;     // KEYCODE_MOVE_HOME
        case 123: return VK_END;      // KEYCODE_MOVE_END
        case 59:  return VK_SHIFT;    // KEYCODE_SHIFT_LEFT
        case 60:  return VK_SHIFT;    // KEYCODE_SHIFT_RIGHT
        case 113: return VK_CONTROL;  // KEYCODE_CTRL_LEFT
        case 114: return VK_CONTROL;  // KEYCODE_CTRL_RIGHT
        case 131: return VK_F1;
        case 132: return VK_F2;
        case 133: return VK_F3;
        case 134: return VK_F4;
        case 135: return VK_F5;
        case 136: return VK_F6;
        case 137: return VK_F7;
        case 138: return VK_F8;
        case 139: return VK_F9;
        case 140: return VK_F10;
        case 141: return VK_F11;
        case 142: return VK_F12;
        default:  return 0;
    }
}

void emit_utf8_chars(const std::string& s) {
    size_t i = 0;
    while (i < s.size()) {
        unsigned char c = (unsigned char)s[i];
        uint32_t cp = 0;
        size_t len = 1;
        if (c < 0x80) { cp = c; len = 1; }
        else if ((c >> 5) == 6) { cp = c & 0x1F; len = 2; }
        else if ((c >> 4) == 14) { cp = c & 0x0F; len = 3; }
        else if ((c >> 3) == 30) { cp = c & 0x07; len = 4; }
        else { i++; continue; }
        if (i + len > s.size()) break;
        for (size_t k = 1; k < len; k++) cp = (cp << 6) | ((unsigned char)s[i + k] & 0x3F);
        i += len;
        if (cp >= 0x20 && cp != 0x7F) on_char_input(cp);
    }
}

} // namespace

namespace mc_plat {

void android_set_app_dirs(const std::string& files_dir) {
    std::lock_guard<std::mutex> l(g_dir_mtx);
    g_files_dir = files_dir;
}

std::string android_files_dir() {
    std::lock_guard<std::mutex> l(g_dir_mtx);
    return g_files_dir;
}

bool android_load_asset_pack(const void*& out_ptr, size_t& out_size) {
    std::lock_guard<std::mutex> l(g_pack_mtx);
    if (!g_asset_mgr) return false;
    if (!g_pack_asset) {
        g_pack_asset = AAssetManager_open(g_asset_mgr, "assets_pack.bin", AASSET_MODE_BUFFER);
        if (!g_pack_asset) {
            __android_log_print(ANDROID_LOG_ERROR, "MC_NATIVE", "Failed to open assets/assets_pack.bin");
            return false;
        }
    }
    const void* buf = AAsset_getBuffer(g_pack_asset);
    off64_t len = AAsset_getLength64(g_pack_asset);
    if (!buf || len <= 0) return false;
    out_ptr = buf;
    out_size = (size_t)len;
    __android_log_print(ANDROID_LOG_INFO, "MC_NATIVE", "[ANDROID] assets_pack.bin mapped size=%lld", (long long)len);
    return true;
}

void android_show_soft_keyboard(bool show) {
    if (!g_activity_global || !g_mid_show_kbd) return;
    JniEnvScope sc;
    if (!sc.env) return;
    sc.env->CallVoidMethod(g_activity_global, g_mid_show_kbd, show ? JNI_TRUE : JNI_FALSE);
    if (sc.env->ExceptionCheck()) sc.env->ExceptionClear();
}

void android_finish_activity() {
    if (!g_activity_global || !g_mid_finish) return;
    JniEnvScope sc;
    if (!sc.env) return;
    sc.env->CallVoidMethod(g_activity_global, g_mid_finish);
    if (sc.env->ExceptionCheck()) sc.env->ExceptionClear();
}

bool android_http_get(const std::string& url, std::vector<uint8_t>& out_bytes) {
    out_bytes.clear();
    if (!g_activity_class || !g_mid_http_get) return false;
    JniEnvScope sc;
    if (!sc.env) return false;
    jstring jurl = sc.env->NewStringUTF(url.c_str());
    if (!jurl) return false;
    jbyteArray jarr = (jbyteArray)sc.env->CallStaticObjectMethod(g_activity_class, g_mid_http_get, jurl);
    sc.env->DeleteLocalRef(jurl);
    if (sc.env->ExceptionCheck()) {
        sc.env->ExceptionClear();
        return false;
    }
    if (!jarr) return false;
    jsize n = sc.env->GetArrayLength(jarr);
    if (n <= 0 || n > 512 * 1024) {
        sc.env->DeleteLocalRef(jarr);
        return false;
    }
    out_bytes.resize((size_t)n);
    sc.env->GetByteArrayRegion(jarr, 0, n, reinterpret_cast<jbyte*>(out_bytes.data()));
    sc.env->DeleteLocalRef(jarr);
    return true;
}

std::string get_clipboard_utf8() {
    return {};
}

} // namespace mc_plat

void mc_android_drain_events() {
    static bool s_drag_active = false;
    static int s_drag_pid = -1;
    static float s_drag_last_y = 0.0f;
    static float s_chat_drag_acc = 0.0f;

    std::vector<AndroidEvent> batch;
    {
        std::lock_guard<std::mutex> l(g_evt_mtx);
        if (g_evt_queue.empty()) return;
        batch.swap(g_evt_queue);
    }
    for (const auto& ev : batch) {
        if (ev.type == AndroidEvent::TOUCH) {
            int act = ev.action & 0xFF;
            int ime_in = g_android_ime_inset.load();
            bool scrollable_ime = (g_chat_open || (g_menu_open && ime_in > 0));
            if (scrollable_ime && act == 0 /* DOWN */) {
                s_drag_active = true;
                s_drag_pid = ev.pointer_id;
                s_drag_last_y = ev.y;
                s_chat_drag_acc = 0.0f;
            } else if (s_drag_active && ev.pointer_id == s_drag_pid && act == 2 /* MOVE */) {
                float dy = ev.y - s_drag_last_y;
                s_drag_last_y = ev.y;
                if (g_chat_open) {
                    s_chat_drag_acc += dy;
                    const float line_step = 18.0f;
                    while (s_chat_drag_acc >= line_step) {
                        g_chat_scroll_offset++;
                        s_chat_drag_acc -= line_step;
                    }
                    while (s_chat_drag_acc <= -line_step) {
                        g_chat_scroll_offset = std::max(0, g_chat_scroll_offset - 1);
                        s_chat_drag_acc += line_step;
                    }
                } else if (g_menu_open && ime_in > 0) {
                    float min_s = -(float)ime_in;
                    float max_s = (float)ime_in * 0.5f;
                    g_android_ime_scroll_y = std::clamp(g_android_ime_scroll_y + dy, min_s, max_s);
                }
            } else if (s_drag_active && ev.pointer_id == s_drag_pid && (act == 1 || act == 3 || act == 6)) {
                s_drag_active = false;
                s_drag_pid = -1;
            }
            g_touch_controls.on_touch(ev.action, ev.pointer_id, ev.x, ev.y);
        } else if (ev.type == AndroidEvent::KEY) {
            int vk = android_keycode_to_vk(ev.keycode);
            if (vk != 0) {
                if (ev.down) on_key_down(vk, false, ev.keycode == 60);
                else on_key_up(vk);
            }
        } else if (ev.type == AndroidEvent::TEXT) {
            emit_utf8_chars(ev.text);
        } else if (ev.type == AndroidEvent::PAUSE) {
            g_touch_controls.reset_all();
            on_window_focus_lost();
        }
    }
}

extern "C" {

JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* vm, void*) {
    g_jvm = vm;
    return JNI_VERSION_1_6;
}

JNIEXPORT void JNICALL
Java_com_mcnative_client_MainActivity_nativeInit(JNIEnv* env, jobject thiz,
                                                 jobject assetMgr, jstring filesDir,
                                                 jint width, jint height) {
    if (g_activity_global) {
        env->DeleteGlobalRef(g_activity_global);
        g_activity_global = nullptr;
    }
    g_activity_global = env->NewGlobalRef(thiz);
    if (!g_activity_class) {
        jclass local = env->GetObjectClass(thiz);
        g_activity_class = (jclass)env->NewGlobalRef(local);
        env->DeleteLocalRef(local);
    }
    g_mid_show_kbd = env->GetMethodID(g_activity_class, "showSoftKeyboard", "(Z)V");
    g_mid_finish   = env->GetMethodID(g_activity_class, "finishFromNative", "()V");
    g_mid_http_get = env->GetStaticMethodID(g_activity_class, "httpGetBytes", "(Ljava/lang/String;)[B");

    g_asset_mgr = AAssetManager_fromJava(env, assetMgr);

    if (filesDir) {
        const char* utf = env->GetStringUTFChars(filesDir, nullptr);
        if (utf) {
            std::string dir(utf);
            env->ReleaseStringUTFChars(filesDir, utf);
            mc_plat::android_set_app_dirs(dir);
            if (!dir.empty()) chdir(dir.c_str());
        }
    }
    __android_log_print(ANDROID_LOG_INFO, "MC_NATIVE", "[ANDROID] nativeInit %dx%d", (int)width, (int)height);
    mc_android_init((int)width, (int)height);
}

JNIEXPORT void JNICALL
Java_com_mcnative_client_MainActivity_nativeResize(JNIEnv*, jobject, jint width, jint height) {
    mc_android_resize((int)width, (int)height);
}

JNIEXPORT void JNICALL
Java_com_mcnative_client_MainActivity_nativeFrame(JNIEnv*, jobject) {
    mc_android_frame();
}

JNIEXPORT void JNICALL
Java_com_mcnative_client_MainActivity_nativeTouch(JNIEnv*, jobject,
                                                  jint action, jint pointerId, jfloat x, jfloat y) {
    std::lock_guard<std::mutex> l(g_evt_mtx);
    AndroidEvent ev;
    ev.type = AndroidEvent::TOUCH;
    ev.action = (int)action;
    ev.pointer_id = (int)pointerId;
    ev.x = (float)x;
    ev.y = (float)y;
    g_evt_queue.push_back(std::move(ev));
}

JNIEXPORT void JNICALL
Java_com_mcnative_client_MainActivity_nativeKey(JNIEnv*, jobject, jint keyCode, jboolean down) {
    std::lock_guard<std::mutex> l(g_evt_mtx);
    AndroidEvent ev;
    ev.type = AndroidEvent::KEY;
    ev.keycode = (int)keyCode;
    ev.down = (down == JNI_TRUE);
    g_evt_queue.push_back(std::move(ev));
}

JNIEXPORT void JNICALL
Java_com_mcnative_client_MainActivity_nativeTextCommit(JNIEnv* env, jobject, jstring utf8Text) {
    if (!utf8Text) return;
    const char* utf = env->GetStringUTFChars(utf8Text, nullptr);
    if (!utf) return;
    std::string s(utf);
    env->ReleaseStringUTFChars(utf8Text, utf);
    if (s.empty()) return;
    std::lock_guard<std::mutex> l(g_evt_mtx);
    AndroidEvent ev;
    ev.type = AndroidEvent::TEXT;
    ev.text = std::move(s);
    g_evt_queue.push_back(std::move(ev));
}

JNIEXPORT void JNICALL
Java_com_mcnative_client_MainActivity_nativeSetImeInset(JNIEnv*, jobject, jint insetPx) {
    int v = std::max(0, (int)insetPx);
    g_android_ime_inset.store(v);
    if (v == 0) g_android_ime_scroll_y = 0.0f;
}

JNIEXPORT void JNICALL
Java_com_mcnative_client_MainActivity_nativePause(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> l(g_evt_mtx);
    g_evt_queue.clear();
    AndroidEvent ev;
    ev.type = AndroidEvent::PAUSE;
    g_evt_queue.push_back(std::move(ev));
}

JNIEXPORT void JNICALL
Java_com_mcnative_client_MainActivity_nativeDestroy(JNIEnv* env, jobject) {
    mc_android_shutdown();
    {
        std::lock_guard<std::mutex> l(g_pack_mtx);
        if (g_pack_asset) { AAsset_close(g_pack_asset); g_pack_asset = nullptr; }
    }
    if (g_activity_global) {
        env->DeleteGlobalRef(g_activity_global);
        g_activity_global = nullptr;
    }
}

} // extern "C"
#endif // __ANDROID__
