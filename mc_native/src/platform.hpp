#pragma once
// Cross-platform OS, socket, timing, and virtual-key abstraction (Windows & Linux).
// Intentionally avoids including X11/GLX headers to prevent macro pollution (Status/None/Bool).

#ifdef _WIN32
  #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
  #endif
  #ifndef NOMINMAX
  #define NOMINMAX
  #endif
  #include <winsock2.h>
  #include <ws2tcpip.h>
  #include <windows.h>
  #include <mmsystem.h>
#else
  #include <sys/types.h>
  #include <sys/socket.h>
  #include <sys/select.h>
  #include <sys/time.h>
  #include <netdb.h>
  #include <netinet/in.h>
  #include <netinet/tcp.h>
  #include <arpa/inet.h>
  #include <fcntl.h>
  #include <unistd.h>
  #include <errno.h>
  #include <signal.h>
  #include <sched.h>
  #include <limits.h>
#endif

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <random>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
// Numeric equivalents of Win32 VK_* constants so keybind configs and input logic stay identical across OSes.
#ifndef VK_LBUTTON
#define VK_LBUTTON    0x01
#define VK_RBUTTON    0x02
#define VK_MBUTTON    0x04
#define VK_BACK       0x08
#define VK_TAB        0x09
#define VK_RETURN     0x0D
#define VK_SHIFT      0x10
#define VK_CONTROL    0x11
#define VK_MENU       0x12
#define VK_PAUSE      0x13
#define VK_CAPITAL    0x14
#define VK_ESCAPE     0x1B
#define VK_SPACE      0x20
#define VK_PRIOR      0x21
#define VK_NEXT       0x22
#define VK_END        0x23
#define VK_HOME       0x24
#define VK_LEFT       0x25
#define VK_UP         0x26
#define VK_RIGHT      0x27
#define VK_DOWN       0x28
#define VK_INSERT     0x2D
#define VK_DELETE     0x2E
#define VK_F1         0x70
#define VK_F2         0x71
#define VK_F3         0x72
#define VK_F4         0x73
#define VK_F5         0x74
#define VK_F6         0x75
#define VK_F7         0x76
#define VK_F8         0x77
#define VK_F9         0x78
#define VK_F10        0x79
#define VK_F11        0x7A
#define VK_F12        0x7B
#define VK_NUMLOCK    0x90
#define VK_SCROLL     0x91
#define VK_LSHIFT     0xA0
#define VK_RSHIFT     0xA1
#define VK_LCONTROL   0xA2
#define VK_RCONTROL   0xA3
#define VK_LMENU      0xA4
#define VK_RMENU      0xA5
#define VK_OEM_1      0xBA
#define VK_OEM_PLUS   0xBB
#define VK_OEM_COMMA  0xBC
#define VK_OEM_MINUS  0xBD
#define VK_OEM_PERIOD 0xBE
#define VK_OEM_2      0xBF
#define VK_OEM_3      0xC0
#define VK_OEM_4      0xDB
#define VK_OEM_5      0xDC
#define VK_OEM_6      0xDD
#define VK_OEM_7      0xDE
#endif
#ifndef MAX_PATH
#define MAX_PATH 4096
#endif
#ifndef ZeroMemory
#define ZeroMemory(ptr, len) std::memset((ptr), 0, (len))
#endif
#endif // !_WIN32

namespace mc_plat {

inline uint64_t ticks_ms() {
    static const auto t0 = std::chrono::steady_clock::now();
    return (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0).count();
}

inline void sleep_ms(uint32_t ms) {
#ifdef _WIN32
    Sleep(ms);
#else
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
#endif
}

inline void cpu_pause() {
#ifdef _WIN32
    YieldProcessor();
#elif defined(__x86_64__) || defined(__i386__)
    __builtin_ia32_pause();
#else
    sched_yield();
#endif
}

inline uint32_t pid() {
#ifdef _WIN32
    return (uint32_t)GetCurrentProcessId();
#else
    return (uint32_t)getpid();
#endif
}

#ifdef __ANDROID__
std::string android_files_dir();
#else
inline std::string android_files_dir() { return {}; }
#endif

inline std::filesystem::path exe_dir_path() {
#ifdef _WIN32
    wchar_t buf[MAX_PATH] = {0};
    DWORD n = GetModuleFileNameW(NULL, buf, MAX_PATH);
    std::filesystem::path exe_p(n ? std::wstring(buf, n) : std::wstring(L"."));
    return exe_p.parent_path();
#elif defined(__ANDROID__)
    std::string d = android_files_dir();
    return d.empty() ? std::filesystem::path(".") : std::filesystem::u8path(d);
#else
    char buf[PATH_MAX] = {0};
    ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n > 0) {
        buf[n] = '\0';
        return std::filesystem::u8path(std::string(buf, (size_t)n)).parent_path();
    }
    return std::filesystem::path(".");
#endif
}

inline bool fill_random_bytes(uint8_t* dst, size_t len) {
    if (!dst || len == 0) return true;
#ifndef _WIN32
    int fd = ::open("/dev/urandom", O_RDONLY);
    if (fd >= 0) {
        size_t got = 0;
        while (got < len) {
            ssize_t n = ::read(fd, dst + got, len - got);
            if (n <= 0) break;
            got += (size_t)n;
        }
        ::close(fd);
        if (got == len) return true;
    }
#endif
    std::random_device rd;
    for (size_t i = 0; i < len; i++) dst[i] = (uint8_t)(rd() & 0xFF);
    return true;
}

inline std::string exe_dir() {
    return exe_dir_path().u8string();
}

inline bool set_clipboard_utf8(const std::string& utf8) {
#ifdef _WIN32
    if (!OpenClipboard(nullptr)) return false;
    EmptyClipboard();
    int wlen = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, nullptr, 0);
    if (wlen <= 0) { CloseClipboard(); return false; }
    HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, (size_t)wlen * sizeof(wchar_t));
    if (!hg) { CloseClipboard(); return false; }
    wchar_t* dst = (wchar_t*)GlobalLock(hg);
    if (dst) {
        MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, dst, wlen);
        GlobalUnlock(hg);
        SetClipboardData(CF_UNICODETEXT, hg);
    } else {
        GlobalFree(hg);
    }
    CloseClipboard();
    return true;
#else
    (void)utf8;
    return false;
#endif
}

#ifdef _WIN32
using Socket = SOCKET;
inline constexpr Socket INVALID_SOCK = INVALID_SOCKET;
#else
using Socket = int;
inline constexpr Socket INVALID_SOCK = -1;
#endif

inline void net_init() {
    static bool s_inited = false;
    if (s_inited) return;
    s_inited = true;
#ifdef _WIN32
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
#else
    signal(SIGPIPE, SIG_IGN);
#endif
}

inline void close_socket(Socket s) {
    if (s == INVALID_SOCK) return;
#ifdef _WIN32
    closesocket(s);
#else
    close(s);
#endif
}

inline void shutdown_socket(Socket s) {
    if (s == INVALID_SOCK) return;
#ifdef _WIN32
    shutdown(s, SD_BOTH);
#else
    shutdown(s, SHUT_RDWR);
#endif
}

inline void set_socket_timeout(Socket s, int optname, int ms) {
    if (s == INVALID_SOCK) return;
#ifdef _WIN32
    DWORD tv = (DWORD)(ms > 0 ? ms : 0);
    setsockopt(s, SOL_SOCKET, optname, (const char*)&tv, sizeof(tv));
#else
    struct timeval tv{};
    if (ms > 0) {
        tv.tv_sec = ms / 1000;
        tv.tv_usec = (ms % 1000) * 1000;
    }
    setsockopt(s, SOL_SOCKET, optname, &tv, sizeof(tv));
#endif
}

inline void set_nonblocking(Socket s, bool nb) {
    if (s == INVALID_SOCK) return;
#ifdef _WIN32
    u_long mode = nb ? 1 : 0;
    ioctlsocket(s, FIONBIO, &mode);
#else
    int flags = fcntl(s, F_GETFL, 0);
    if (flags < 0) return;
    if (nb) flags |= O_NONBLOCK;
    else flags &= ~O_NONBLOCK;
    fcntl(s, F_SETFL, flags);
#endif
}

inline bool last_net_would_block() {
#ifdef _WIN32
    int e = WSAGetLastError();
    return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS;
#else
    return errno == EINPROGRESS || errno == EWOULDBLOCK || errno == EAGAIN;
#endif
}

inline int select_write_ready(Socket s, int timeout_ms) {
    fd_set wfds;
    FD_ZERO(&wfds);
    FD_SET(s, &wfds);
    struct timeval tv{};
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
#ifdef _WIN32
    return select(0, nullptr, &wfds, nullptr, &tv);
#else
    return select((int)s + 1, nullptr, &wfds, nullptr, &tv);
#endif
}

// App-level callbacks implemented in app_state.hpp / input_wndproc.cpp / platform_linux.cpp / platform_android.cpp
void request_quit();
std::string get_clipboard_utf8();

#ifdef __ANDROID__
// Android JNI/EGL/AAssetManager backend (implemented strictly inside platform_android.cpp)
void android_set_app_dirs(const std::string& files_dir);
bool android_load_asset_pack(const void*& out_ptr, size_t& out_size);
void android_show_soft_keyboard(bool show);
bool android_http_get(const std::string& url, std::vector<uint8_t>& out_bytes);
void android_finish_activity();
#elif !defined(_WIN32)
// Linux X11/GLX backend (implemented strictly inside platform_linux.cpp)
bool linux_init_window(int w, int h, bool fullscreen, bool headless, const char* title);
void linux_show_window();
void linux_swap_buffers();
void linux_pump_events();
void linux_lock_mouse(bool lock);
void linux_toggle_fullscreen();
void linux_set_swap_interval(int interval);
void linux_shutdown_window();
#endif

} // namespace mc_plat
