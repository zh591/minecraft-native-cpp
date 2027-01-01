#ifndef _WIN32
// Linux X11 + GLX window, OpenGL 3.3 Core context, and input backend.
// X11/GLX headers are strictly isolated to this translation unit to prevent macro pollution.
#include "app_state.hpp"
#include "input_wndproc.hpp"

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <X11/keysym.h>
#include <GL/glx.h>

#include <cstring>
#include <iostream>

typedef GLXContext (*PFN_glXCreateContextAttribsARB)(Display*, GLXFBConfig, GLXContext, Bool, const int*);
typedef void (*PFN_glXSwapIntervalEXT)(Display*, GLXDrawable, int);
typedef int (*PFN_glXSwapIntervalMESA)(unsigned int);

static Display* s_dpy = nullptr;
static Window s_win = 0;
static GLXPbuffer s_pbuf = 0;
static GLXDrawable s_drawable = 0;
static GLXContext s_ctx = nullptr;
static Colormap s_cmap = 0;
static Atom s_wm_delete = 0;
static Cursor s_blank_cursor = 0;
static XIM s_xim = nullptr;
static XIC s_xic = nullptr;
static bool s_headless = false;
static bool s_pointer_grabbed = false;
static bool s_ignore_warp = false;
static int s_last_x = 0, s_last_y = 0;
static PFN_glXSwapIntervalEXT s_swap_ext = nullptr;
static PFN_glXSwapIntervalMESA s_swap_mesa = nullptr;

static int keysym_to_vk(KeySym ks) {
    if (ks >= XK_a && ks <= XK_z) return 'A' + (int)(ks - XK_a);
    if (ks >= XK_A && ks <= XK_Z) return 'A' + (int)(ks - XK_A);
    if (ks >= XK_0 && ks <= XK_9) return '0' + (int)(ks - XK_0);
    if (ks >= XK_F1 && ks <= XK_F12) return VK_F1 + (int)(ks - XK_F1);
    switch (ks) {
        case XK_BackSpace:    return VK_BACK;
        case XK_Tab:          return VK_TAB;
        case XK_ISO_Left_Tab: return VK_TAB;
        case XK_Return:       return VK_RETURN;
        case XK_KP_Enter:     return VK_RETURN;
        case XK_Escape:       return VK_ESCAPE;
        case XK_space:        return VK_SPACE;
        case XK_Left:         return VK_LEFT;
        case XK_Up:           return VK_UP;
        case XK_Right:        return VK_RIGHT;
        case XK_Down:         return VK_DOWN;
        case XK_Home:         return VK_HOME;
        case XK_End:          return VK_END;
        case XK_Page_Up:      return VK_PRIOR;
        case XK_Page_Down:    return VK_NEXT;
        case XK_Insert:       return VK_INSERT;
        case XK_Delete:       return VK_DELETE;
        case XK_Shift_L:      return VK_LSHIFT;
        case XK_Shift_R:      return VK_RSHIFT;
        case XK_Control_L:    return VK_LCONTROL;
        case XK_Control_R:    return VK_RCONTROL;
        case XK_Alt_L:        return VK_LMENU;
        case XK_Alt_R:        return VK_RMENU;
        case XK_Caps_Lock:    return VK_CAPITAL;
        case XK_semicolon:    return VK_OEM_1;
        case XK_equal:        return VK_OEM_PLUS;
        case XK_comma:        return VK_OEM_COMMA;
        case XK_minus:        return VK_OEM_MINUS;
        case XK_period:       return VK_OEM_PERIOD;
        case XK_slash:        return VK_OEM_2;
        case XK_grave:        return VK_OEM_3;
        case XK_bracketleft:  return VK_OEM_4;
        case XK_backslash:    return VK_OEM_5;
        case XK_bracketright: return VK_OEM_6;
        case XK_apostrophe:   return VK_OEM_7;
        default:              return 0;
    }
}

namespace mc_plat {

std::string get_clipboard_utf8() {
    // Minimal stub: X11 asynchronous selection roundtrip can be added if needed.
    return {};
}

bool linux_init_window(int w, int h, bool fullscreen, bool headless, const char* title) {
    s_headless = headless;
    s_dpy = XOpenDisplay(nullptr);
    if (!s_dpy) {
        std::cerr << "[LINUX] XOpenDisplay failed (is DISPLAY set?)\n";
        return false;
    }
    int screen = DefaultScreen(s_dpy);

    static const int fb_attribs[] = {
        GLX_X_RENDERABLE,  True,
        GLX_DRAWABLE_TYPE, GLX_WINDOW_BIT | GLX_PBUFFER_BIT,
        GLX_RENDER_TYPE,   GLX_RGBA_BIT,
        GLX_X_VISUAL_TYPE, GLX_TRUE_COLOR,
        GLX_RED_SIZE,      8,
        GLX_GREEN_SIZE,    8,
        GLX_BLUE_SIZE,     8,
        GLX_ALPHA_SIZE,    8,
        GLX_DEPTH_SIZE,    24,
        GLX_DOUBLEBUFFER,  True,
        None
    };

    int nfb = 0;
    GLXFBConfig* fbc = glXChooseFBConfig(s_dpy, screen, fb_attribs, &nfb);
    if (!fbc || nfb <= 0) {
        if (fbc) XFree(fbc);
        std::cerr << "[LINUX] glXChooseFBConfig failed\n";
        return false;
    }
    GLXFBConfig chosen = fbc[0];
    XVisualInfo* vi = glXGetVisualFromFBConfig(s_dpy, chosen);
    XFree(fbc);
    if (!vi) {
        std::cerr << "[LINUX] glXGetVisualFromFBConfig failed\n";
        return false;
    }

    auto create_ctx_arb = (PFN_glXCreateContextAttribsARB)glXGetProcAddressARB((const unsigned char*)"glXCreateContextAttribsARB");
    if (create_ctx_arb) {
        static const int ctx_attribs[] = {
            GLX_CONTEXT_MAJOR_VERSION_ARB, 3,
            GLX_CONTEXT_MINOR_VERSION_ARB, 3,
            GLX_CONTEXT_PROFILE_MASK_ARB,  GLX_CONTEXT_CORE_PROFILE_BIT_ARB,
            None
        };
        s_ctx = create_ctx_arb(s_dpy, chosen, nullptr, True, ctx_attribs);
    }
    if (!s_ctx) {
        s_ctx = glXCreateNewContext(s_dpy, chosen, GLX_RGBA_TYPE, nullptr, True);
    }
    if (!s_ctx) {
        XFree(vi);
        std::cerr << "[LINUX] Failed to create GLX context\n";
        return false;
    }

    if (headless) {
        static const int pb_attribs[] = {
            GLX_PBUFFER_WIDTH, w,
            GLX_PBUFFER_HEIGHT, h,
            None
        };
        s_pbuf = glXCreatePbuffer(s_dpy, chosen, pb_attribs);
        s_drawable = s_pbuf;
        XFree(vi);
        if (!s_pbuf) {
            std::cerr << "[LINUX] glXCreatePbuffer failed\n";
            return false;
        }
    } else {
        Window root = RootWindow(s_dpy, screen);
        s_cmap = XCreateColormap(s_dpy, root, vi->visual, AllocNone);
        XSetWindowAttributes swa{};
        swa.colormap = s_cmap;
        swa.event_mask = ExposureMask | KeyPressMask | KeyReleaseMask |
                         ButtonPressMask | ButtonReleaseMask | PointerMotionMask |
                         StructureNotifyMask | FocusChangeMask;
        s_win = XCreateWindow(s_dpy, root, 0, 0, (unsigned)w, (unsigned)h, 0,
                              vi->depth, InputOutput, vi->visual,
                              CWColormap | CWEventMask, &swa);
        XFree(vi);
        if (!s_win) {
            std::cerr << "[LINUX] XCreateWindow failed\n";
            return false;
        }
        XStoreName(s_dpy, s_win, title ? title : "Minecraft 26.2");
        s_wm_delete = XInternAtom(s_dpy, "WM_DELETE_WINDOW", False);
        XSetWMProtocols(s_dpy, s_win, &s_wm_delete, 1);

        // Hidden blank cursor for mouse-lock mode
        char zero = 0;
        Pixmap pm = XCreateBitmapFromData(s_dpy, s_win, &zero, 1, 1);
        XColor black{};
        s_blank_cursor = XCreatePixmapCursor(s_dpy, pm, pm, &black, &black, 0, 0);
        XFreePixmap(s_dpy, pm);

        s_xim = XOpenIM(s_dpy, nullptr, nullptr, nullptr);
        if (s_xim) {
            s_xic = XCreateIC(s_xim, XNInputStyle, XIMPreeditNothing | XIMStatusNothing,
                              XNClientWindow, s_win, XNFocusWindow, s_win, nullptr);
        }
        s_drawable = s_win;
        if (fullscreen) {
            linux_toggle_fullscreen();
        }
    }

    if (!glXMakeCurrent(s_dpy, s_drawable, s_ctx)) {
        std::cerr << "[LINUX] glXMakeCurrent failed\n";
        return false;
    }

    s_swap_ext = (PFN_glXSwapIntervalEXT)glXGetProcAddressARB((const unsigned char*)"glXSwapIntervalEXT");
    s_swap_mesa = (PFN_glXSwapIntervalMESA)glXGetProcAddressARB((const unsigned char*)"glXSwapIntervalMESA");
    return true;
}

void linux_show_window() {
    if (!s_dpy || !s_win || s_headless) return;
    XMapWindow(s_dpy, s_win);
    XFlush(s_dpy);
}

void linux_swap_buffers() {
    if (!s_dpy || !s_drawable) return;
    glXSwapBuffers(s_dpy, s_drawable);
}

void linux_set_swap_interval(int interval) {
    if (!s_dpy || !s_drawable) return;
    if (s_swap_ext) s_swap_ext(s_dpy, s_drawable, interval);
    else if (s_swap_mesa) s_swap_mesa((unsigned int)(interval > 0 ? interval : 0));
}

void linux_lock_mouse(bool lock) {
    if (!s_dpy || !s_win || s_headless) return;
    if (lock) {
        if (!s_pointer_grabbed) {
            XGrabPointer(s_dpy, s_win, True,
                         ButtonPressMask | ButtonReleaseMask | PointerMotionMask,
                         GrabModeAsync, GrabModeAsync, s_win, s_blank_cursor, CurrentTime);
            s_pointer_grabbed = true;
        }
        XDefineCursor(s_dpy, s_win, s_blank_cursor);
        s_ignore_warp = true;
        XWarpPointer(s_dpy, None, s_win, 0, 0, 0, 0, g_win_w / 2, g_win_h / 2);
        s_last_x = g_win_w / 2;
        s_last_y = g_win_h / 2;
    } else {
        if (s_pointer_grabbed) {
            XUngrabPointer(s_dpy, CurrentTime);
            s_pointer_grabbed = false;
        }
        XUndefineCursor(s_dpy, s_win);
    }
    XFlush(s_dpy);
}

void linux_toggle_fullscreen() {
    if (!s_dpy || !s_win || s_headless) return;
    Atom wm_state = XInternAtom(s_dpy, "_NET_WM_STATE", False);
    Atom wm_fs = XInternAtom(s_dpy, "_NET_WM_STATE_FULLSCREEN", False);
    XEvent ev{};
    ev.type = ClientMessage;
    ev.xclient.window = s_win;
    ev.xclient.message_type = wm_state;
    ev.xclient.format = 32;
    ev.xclient.data.l[0] = 2; // _NET_WM_STATE_TOGGLE
    ev.xclient.data.l[1] = (long)wm_fs;
    ev.xclient.data.l[2] = 0;
    XSendEvent(s_dpy, DefaultRootWindow(s_dpy), False,
               SubstructureRedirectMask | SubstructureNotifyMask, &ev);
    g_fullscreen = !g_fullscreen;
    XFlush(s_dpy);
}

void linux_pump_events() {
    if (!s_dpy || s_headless) return;
    while (XPending(s_dpy) > 0) {
        XEvent ev;
        XNextEvent(s_dpy, &ev);
        if (ev.type == ClientMessage && (Atom)ev.xclient.data.l[0] == s_wm_delete) {
            request_quit();
            continue;
        }
        switch (ev.type) {
            case ConfigureNotify:
                if (ev.xconfigure.width != g_win_w || ev.xconfigure.height != g_win_h) {
                    on_window_resize(ev.xconfigure.width, ev.xconfigure.height);
                }
                break;
            case FocusIn:
                on_window_focus_gained();
                break;
            case FocusOut:
                on_window_focus_lost();
                break;
            case KeyPress: {
                KeySym ks = XLookupKeysym(&ev.xkey, 0);
                int vk = keysym_to_vk(ks);
                bool is_rshift = (vk == VK_RSHIFT);
                if (vk == VK_LSHIFT || vk == VK_RSHIFT) g_keys[VK_SHIFT] = true;
                if (vk == VK_LCONTROL || vk == VK_RCONTROL) g_keys[VK_CONTROL] = true;
                if (vk == VK_LMENU || vk == VK_RMENU) g_keys[VK_MENU] = true;
                if (vk > 0) on_key_down(vk, false, is_rshift);

                if (is_text_input_active()) {
                    char buf[64] = {0};
                    KeySym dummy = 0;
                    int n = 0;
                    if (s_xic) {
                        Status st = 0;
                        n = Xutf8LookupString(s_xic, &ev.xkey, buf, (int)sizeof(buf) - 1, &dummy, &st);
                    } else {
                        n = XLookupString(&ev.xkey, buf, (int)sizeof(buf) - 1, &dummy, nullptr);
                    }
                    if (n > 0) {
                        std::string u8(buf, (size_t)n);
                        for (size_t i = 0; i < u8.size(); ) {
                            uint32_t cp = UIRenderer::next_cp(u8, i);
                            on_char_input(cp);
                        }
                    }
                }
                break;
            }
            case KeyRelease: {
                // Skip X11 auto-repeat KeyRelease immediately followed by identical KeyPress
                if (XEventsQueued(s_dpy, QueuedAfterReading) > 0) {
                    XEvent nev;
                    XPeekEvent(s_dpy, &nev);
                    if (nev.type == KeyPress && nev.xkey.time == ev.xkey.time &&
                        nev.xkey.keycode == ev.xkey.keycode) {
                        break;
                    }
                }
                KeySym ks = XLookupKeysym(&ev.xkey, 0);
                int vk = keysym_to_vk(ks);
                if (vk == VK_LSHIFT || vk == VK_RSHIFT) g_keys[VK_SHIFT] = false;
                if (vk == VK_LCONTROL || vk == VK_RCONTROL) g_keys[VK_CONTROL] = false;
                if (vk == VK_LMENU || vk == VK_RMENU) g_keys[VK_MENU] = false;
                if (vk > 0) on_key_up(vk);
                break;
            }
            case MotionNotify: {
                int mx = ev.xmotion.x;
                int my = ev.xmotion.y;
                bool lmb = (ev.xmotion.state & Button1Mask) != 0;
                if (g_mouse_locked) {
                    int cx = g_win_w / 2, cy = g_win_h / 2;
                    if (s_ignore_warp && mx == cx && my == cy) {
                        s_ignore_warp = false;
                        break;
                    }
                    int dx = mx - s_last_x;
                    int dy = my - s_last_y;
                    s_last_x = mx;
                    s_last_y = my;
                    if (dx != 0 || dy != 0) on_raw_mouse_delta(dx, dy);
                    if (std::abs(mx - cx) > 64 || std::abs(my - cy) > 64) {
                        s_ignore_warp = true;
                        XWarpPointer(s_dpy, None, s_win, 0, 0, 0, 0, cx, cy);
                        s_last_x = cx;
                        s_last_y = cy;
                    }
                } else {
                    on_mouse_move(mx, my, lmb);
                }
                break;
            }
            case ButtonPress:
                if (ev.xbutton.button == Button1) on_mouse_lbutton_down(ev.xbutton.x, ev.xbutton.y);
                else if (ev.xbutton.button == Button2) on_mouse_mbutton_down();
                else if (ev.xbutton.button == Button3) on_mouse_rbutton_down(ev.xbutton.x, ev.xbutton.y);
                else if (ev.xbutton.button == Button4) on_mouse_wheel(120);
                else if (ev.xbutton.button == Button5) on_mouse_wheel(-120);
                break;
            case ButtonRelease:
                if (ev.xbutton.button == Button1) on_mouse_lbutton_up();
                else if (ev.xbutton.button == Button3) on_mouse_rbutton_up();
                break;
            default:
                break;
        }
    }
}

void linux_shutdown_window() {
    if (!s_dpy) return;
    if (s_pointer_grabbed) { XUngrabPointer(s_dpy, CurrentTime); s_pointer_grabbed = false; }
    glXMakeCurrent(s_dpy, None, nullptr);
    if (s_ctx) { glXDestroyContext(s_dpy, s_ctx); s_ctx = nullptr; }
    if (s_pbuf) { glXDestroyPbuffer(s_dpy, s_pbuf); s_pbuf = 0; }
    if (s_xic) { XDestroyIC(s_xic); s_xic = nullptr; }
    if (s_xim) { XCloseIM(s_xim); s_xim = nullptr; }
    if (s_blank_cursor) { XFreeCursor(s_dpy, s_blank_cursor); s_blank_cursor = 0; }
    if (s_win) { XDestroyWindow(s_dpy, s_win); s_win = 0; }
    if (s_cmap) { XFreeColormap(s_dpy, s_cmap); s_cmap = 0; }
    s_drawable = 0;
    XCloseDisplay(s_dpy);
    s_dpy = nullptr;
}

} // namespace mc_plat
#endif // !_WIN32
