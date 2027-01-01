#ifndef HTTP_SERVER_HPP
#define HTTP_SERVER_HPP

#include "websocket.hpp"
#include "servers_parser.hpp"
#include "mc_protocol.hpp"
#include "mc_client.hpp"
#include "local_world.hpp"

#include <string>
#include <vector>
#include <thread>
#include <atomic>
#include <mutex>
#include <fstream>
#include <sstream>
#include <iostream>
#include <winsock2.h>
#include <ws2tcpip.h>

class HttpServer {
private:
    int port;
    std::string static_dir;
    std::atomic<bool> running{false};
    SOCKET server_sock = INVALID_SOCKET;
    world::World local_world;

    std::string get_mime_type(const std::string& path) {
        if (path.rfind(".html") != std::string::npos) return "text/html; charset=utf-8";
        if (path.rfind(".js") != std::string::npos) return "application/javascript; charset=utf-8";
        if (path.rfind(".css") != std::string::npos) return "text/css; charset=utf-8";
        if (path.rfind(".png") != std::string::npos) return "image/png";
        if (path.rfind(".jpg") != std::string::npos || path.rfind(".jpeg") != std::string::npos) return "image/jpeg";
        if (path.rfind(".json") != std::string::npos) return "application/json; charset=utf-8";
        return "application/octet-stream";
    }

    std::string url_decode(const std::string& str) {
        std::string res;
        for (size_t i = 0; i < str.size(); i++) {
            if (str[i] == '%' && i + 2 < str.size()) {
                int val = 0;
                std::istringstream is(str.substr(i + 1, 2));
                if (is >> std::hex >> val) {
                    res += static_cast<char>(val);
                    i += 2;
                    continue;
                }
            } else if (str[i] == '+') {
                res += ' ';
            } else {
                res += str[i];
            }
        }
        return res;
    }

    void handle_client(SOCKET client_sock) {
        std::vector<char> req_buf(8192);
        int r = recv(client_sock, req_buf.data(), static_cast<int>(req_buf.size() - 1), 0);
        if (r <= 0) {
            closesocket(client_sock);
            return;
        }
        req_buf[r] = '\0';
        std::string req(req_buf.data(), r);

        size_t first_line_end = req.find("\r\n");
        if (first_line_end == std::string::npos) {
            closesocket(client_sock);
            return;
        }
        std::string first_line = req.substr(0, first_line_end);
        std::istringstream iss(first_line);
        std::string method, full_path, proto;
        iss >> method >> full_path >> proto;

        std::string path = full_path;
        std::string query;
        size_t qmark = full_path.find('?');
        if (qmark != std::string::npos) {
            path = full_path.substr(0, qmark);
            query = full_path.substr(qmark + 1);
        }
        path = url_decode(path);

        // Check WebSocket Upgrade
        if (req.find("Upgrade: websocket") != std::string::npos || req.find("upgrade: websocket") != std::string::npos) {
            size_t key_pos = req.find("Sec-WebSocket-Key: ");
            if (key_pos == std::string::npos) key_pos = req.find("sec-websocket-key: ");
            if (key_pos != std::string::npos) {
                size_t key_start = key_pos + 19;
                size_t key_end = req.find("\r\n", key_start);
                std::string client_key = req.substr(key_start, key_end - key_start);
                std::string accept_key = crypto::websocket_accept_key(client_key);

                std::string resp = 
                    "HTTP/1.1 101 Switching Protocols\r\n"
                    "Upgrade: websocket\r\n"
                    "Connection: Upgrade\r\n"
                    "Sec-WebSocket-Accept: " + accept_key + "\r\n\r\n";
                send(client_sock, resp.c_str(), static_cast<int>(resp.size()), 0);

                // Run WebSocket session
                handle_websocket_session(client_sock);
                return;
            }
        }

        // REST API: GET /api/servers
        if (path == "/api/servers") {
            auto servers = parse_servers_dat("servers.dat");
            std::ostringstream ss;
            ss << "[";
            for (size_t i = 0; i < servers.size(); i++) {
                if (i > 0) ss << ",";
                ss << "{\"name\":\"" << servers[i].name << "\",\"ip\":\"" << servers[i].ip << "\"}";
            }
            ss << "]";
            std::string body = ss.str();
            std::string header = 
                "HTTP/1.1 200 OK\r\n"
                "Content-Type: application/json; charset=utf-8\r\n"
                "Access-Control-Allow-Origin: *\r\n"
                "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n";
            send(client_sock, header.c_str(), static_cast<int>(header.size()), 0);
            send(client_sock, body.c_str(), static_cast<int>(body.size()), 0);
            closesocket(client_sock);
            return;
        }

        // REST API: GET /api/ping?host=...&port=...
        if (path == "/api/ping") {
            std::string host = "3c3u.org";
            int ping_port = 25565;

            size_t hp = query.find("host=");
            if (hp != std::string::npos) {
                size_t he = query.find('&', hp);
                host = query.substr(hp + 5, he == std::string::npos ? std::string::npos : he - (hp + 5));
            }
            size_t pp = query.find("port=");
            if (pp != std::string::npos) {
                size_t pe = query.find('&', pp);
                std::string pstr = query.substr(pp + 5, pe == std::string::npos ? std::string::npos : pe - (pp + 5));
                ping_port = std::atoi(pstr.c_str());
                if (ping_port <= 0) ping_port = 25565;
            }

            auto res = mc::ping_server(host, static_cast<uint16_t>(ping_port), 4000);
            std::ostringstream ss;
            ss << "{\"online\":" << (res.success ? "true" : "false")
               << ",\"latencyMs\":" << res.latency_ms
               << ",\"version\":\"" << res.version_name << "\""
               << ",\"protocol\":" << res.protocol_version
               << ",\"playersOnline\":" << res.online_players
               << ",\"playersMax\":" << res.max_players
               << ",\"motd\":\"" << res.motd << "\""
               << ",\"error\":\"" << res.error << "\"}";

            std::string body = ss.str();
            std::string header = 
                "HTTP/1.1 200 OK\r\n"
                "Content-Type: application/json; charset=utf-8\r\n"
                "Access-Control-Allow-Origin: *\r\n"
                "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n";
            send(client_sock, header.c_str(), static_cast<int>(header.size()), 0);
            send(client_sock, body.c_str(), static_cast<int>(body.size()), 0);
            closesocket(client_sock);
            return;
        }

        // Static files
        if (path == "/" || path.empty()) path = "/index.html";

        std::string filepath = static_dir + path;
        std::ifstream file(filepath, std::ios::binary);
        if (!file.is_open()) {
            std::string not_found = "HTTP/1.1 404 Not Found\r\nContent-Length: 9\r\n\r\nNot Found";
            send(client_sock, not_found.c_str(), static_cast<int>(not_found.size()), 0);
            closesocket(client_sock);
            return;
        }

        file.seekg(0, std::ios::end);
        size_t file_size = file.tellg();
        file.seekg(0, std::ios::beg);

        std::string mime = get_mime_type(filepath);
        std::string header = 
            "HTTP/1.1 200 OK\r\n"
            "Content-Type: " + mime + "\r\n"
            "Content-Length: " + std::to_string(file_size) + "\r\n"
            "Cache-Control: public, max-age=86400\r\n"
            "Access-Control-Allow-Origin: *\r\n\r\n";
        send(client_sock, header.c_str(), static_cast<int>(header.size()), 0);

        char buf[16384];
        while (file.read(buf, sizeof(buf)) || file.gcount() > 0) {
            send(client_sock, buf, static_cast<int>(file.gcount()), 0);
        }
        closesocket(client_sock);
    }

    void handle_websocket_session(SOCKET ws_sock) {
        std::mutex send_mtx;
        auto send_safe = [&](const std::string& msg) {
            std::lock_guard<std::mutex> lock(send_mtx);
            ws::send_text(ws_sock, msg);
        };

        mc::MinecraftClient client([&](const std::string& msg) {
            send_safe(msg);
        });

        send_safe("{\"type\":\"ready\",\"message\":\"C++ 后端与 WebSocket 已就绪，连接 26.2 协议 (776)\"}");

        while (running.load()) {
            std::string text;
            uint8_t opcode = 0;
            if (!ws::read_frame(ws_sock, text, opcode)) {
                break;
            }

            if (opcode == 0x01 && !text.empty()) {
                // Parse simple json message
                if (text.find("\"get_chunk\"") != std::string::npos) {
                    int cx = 0, cz = 0;
                    size_t p = text.find("\"cx\":");
                    if (p != std::string::npos) cx = std::atoi(text.c_str() + p + 5);
                    p = text.find("\"cz\":");
                    if (p != std::string::npos) cz = std::atoi(text.c_str() + p + 5);

                    std::string chunk_json = local_world.get_chunk_json(cx, cz);
                    send_safe(chunk_json);
                } else if (text.find("\"block_action\"") != std::string::npos) {
                    int bx = 0, by = 0, bz = 0, b_id = 0;
                    size_t p = text.find("\"x\":");
                    if (p != std::string::npos) bx = std::atoi(text.c_str() + p + 4);
                    p = text.find("\"y\":");
                    if (p != std::string::npos) by = std::atoi(text.c_str() + p + 4);
                    p = text.find("\"z\":");
                    if (p != std::string::npos) bz = std::atoi(text.c_str() + p + 4);
                    p = text.find("\"block\":");
                    if (p != std::string::npos) b_id = std::atoi(text.c_str() + p + 8);

                    local_world.set_block(bx, by, bz, static_cast<uint8_t>(b_id));

                    // Broadcast block update
                    std::ostringstream ss;
                    ss << "{\"type\":\"block_update\",\"x\":" << bx << ",\"y\":" << by << ",\"z\":" << bz << ",\"block\":" << b_id << "}";
                    send_safe(ss.str());
                } else if (text.find("\"join_server\"") != std::string::npos) {
                    std::string target_host = "3c3u.org";
                    int target_port = 25565;
                    std::string target_user = "WebGuest";

                    auto extract_field = [&](const std::string& key) -> std::string {
                        size_t p = text.find("\"" + key + "\"");
                        if (p == std::string::npos) return "";
                        size_t col = text.find(':', p);
                        if (col == std::string::npos) return "";
                        size_t q1 = text.find('\"', col);
                        if (q1 == std::string::npos) return "";
                        size_t q2 = text.find('\"', q1 + 1);
                        if (q2 == std::string::npos) return "";
                        return text.substr(q1 + 1, q2 - q1 - 1);
                    };

                    std::string h = extract_field("host");
                    if (!h.empty()) target_host = h;
                    std::string u = extract_field("username");
                    if (!u.empty()) target_user = u;
                    size_t pp = text.find("\"port\"");
                    if (pp != std::string::npos) {
                        size_t col = text.find(':', pp);
                        if (col != std::string::npos) {
                            target_port = std::atoi(text.c_str() + col + 1);
                            if (target_port <= 0) target_port = 25565;
                        }
                    }

                    client.connect_to(target_host, static_cast<uint16_t>(target_port), target_user);
                } else if (text.find("\"disconnect\"") != std::string::npos) {
                    client.disconnect();
                    send_safe("{\"type\":\"server_status\",\"state\":\"disconnected\",\"message\":\"已断开服务器连接\"}");
                } else if (text.find("\"chat\"") != std::string::npos) {
                    size_t p = text.find("\"text\":\"");
                    if (p != std::string::npos) {
                        size_t s = p + 8;
                        size_t e = text.find('\"', s);
                        if (e != std::string::npos) {
                            std::string chat_msg = text.substr(s, e - s);
                            if (client.is_connected()) {
                                client.send_chat(chat_msg);
                            }
                            // Echo to local chat
                            std::ostringstream ss;
                            ss << "{\"type\":\"chat\",\"sender\":\"[Player]\",\"text\":\"" << chat_msg << "\"}";
                            send_safe(ss.str());
                        }
                    }
                } else if (text.find("\"move\"") != std::string::npos) {
                    double mx = 0, my = 0, mz = 0;
                    float myaw = 0, mpitch = 0;
                    bool mog = true;
                    auto extract_num = [&](const std::string& key) -> double {
                        size_t p = text.find("\"" + key + "\":");
                        if (p == std::string::npos) return 0;
                        return std::atof(text.c_str() + p + key.size() + 2);
                    };
                    mx = extract_num("x");
                    my = extract_num("y");
                    mz = extract_num("z");
                    myaw = static_cast<float>(extract_num("yaw"));
                    mpitch = static_cast<float>(extract_num("pitch"));
                    client.send_position(mx, my, mz, myaw, mpitch, mog);
                }
            }
        }

        client.disconnect();
        closesocket(ws_sock);
    }

public:
    HttpServer(int p, const std::string& dir) : port(p), static_dir(dir) {}

    ~HttpServer() {
        stop();
    }

    void stop() {
        running.store(false);
        if (server_sock != INVALID_SOCKET) {
            closesocket(server_sock);
            server_sock = INVALID_SOCKET;
        }
    }

    bool start() {
        server_sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (server_sock == INVALID_SOCKET) {
            std::cerr << "Failed to create server socket: " << WSAGetLastError() << std::endl;
            return false;
        }

        int opt = 1;
        setsockopt(server_sock, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = INADDR_ANY;
        addr.sin_port = htons(static_cast<u_short>(port));

        if (bind(server_sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
            std::cerr << "Failed to bind to port " << port << ": " << WSAGetLastError() << std::endl;
            closesocket(server_sock);
            server_sock = INVALID_SOCKET;
            return false;
        }

        if (listen(server_sock, 32) != 0) {
            std::cerr << "Failed to listen: " << WSAGetLastError() << std::endl;
            closesocket(server_sock);
            server_sock = INVALID_SOCKET;
            return false;
        }

        running.store(true);
        std::cout << "==================================================" << std::endl;
        std::cout << " [Minecraft 26.2 Web Client C++ Server]" << std::endl;
        std::cout << " WebUI URL: http://127.0.0.1:" << port << std::endl;
        std::cout << " Static dir: " << static_dir << std::endl;
        std::cout << " Protocol: Minecraft 26.2 (Protocol Version 776)" << std::endl;
        std::cout << "==================================================" << std::endl;

        while (running.load()) {
            sockaddr_in client_addr{};
            int addr_len = sizeof(client_addr);
            SOCKET client_sock = accept(server_sock, reinterpret_cast<sockaddr*>(&client_addr), &addr_len);
            if (client_sock == INVALID_SOCKET) {
                if (!running.load()) break;
                continue;
            }

            std::thread([this, client_sock]() {
                handle_client(client_sock);
            }).detach();
        }

        return true;
    }
};

#endif
