#include "http_server.hpp"
#include <iostream>
#include <windows.h>

HttpServer* g_server = nullptr;

BOOL WINAPI ConsoleHandler(DWORD signal) {
    if (signal == CTRL_C_EVENT || signal == CTRL_CLOSE_EVENT) {
        std::cout << "\nStopping server..." << std::endl;
        if (g_server) g_server->stop();
        return TRUE;
    }
    return FALSE;
}

int main(int argc, char* argv[]) {
    // Enable UTF-8 console output
    SetConsoleOutputCP(CP_UTF8);

    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        std::cerr << "WSAStartup failed." << std::endl;
        return 1;
    }

    SetConsoleCtrlHandler(ConsoleHandler, TRUE);

    int port = 8080;
    if (argc > 1) {
        port = std::atoi(argv[1]);
        if (port <= 0) port = 8080;
    }

    std::string static_dir = "mc_web/static";
    HttpServer server(port, static_dir);
    g_server = &server;

    server.start();

    WSACleanup();
    return 0;
}
