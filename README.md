# Minecraft 26.2 Web 客户端 (C++ 后端 + 原版纹理 WebUI)

基于 **C++ 高性能原生后端** 与 **Three.js WebUI 3D 前端** 构建的 Minecraft 客户端系统。内置 Minecraft 26.2 原版协议 (Protocol Version 776) 状态机，使用从本目录 `26.2.jar` 中提取的全部原版方块纹理，支持直接连接 Minecraft 26.2 服务器或单机沙盒自由探索。

---

## 🌟 系统架构与特性

### 1. C++ 后端 (`mc_web/src/` -> `mc_web_server.exe`)
- **HTTP / 静态资源服务器**：
  - 高性能多线程 WinSock2 实现，支持高并发。
  - 为 WebUI 提供 `index.html`、`three.min.js` 以及原版 16×16 方块 PNG 纹理静态托管。
- **RESTful API**：
  - `GET /api/servers`：自动解析本地 `servers.dat` (包含 `3c3u.org`、`share.sugarmc.world` 等)，返回已保存的服务器列表。
  - `GET /api/ping?host=xxx&port=25565`：原生协议 776 Server List Ping，获取目标服务器在线人数、延迟、版本和 MOTD。
- **RFC 6455 WebSocket 服务器 (`/ws`)**：
  - 原生 SHA-1 与 Base64 握手算法，全双工二进制/文本帧实时通信。
  - 负责前端与 Minecraft 26.2 协议客户端之间的双向数据中继。
- **Minecraft 26.2 客户端协议引擎 (`mc_client.hpp`)**：
  - **协议版本**：`776` (Minecraft 26.2)。
  - **分包解包**：VarInt 动态编解码、Zlib 数据流透明解压缩 (阈值压缩)。
  - **状态机**：
    - `Handshake` (0x00, proto 776, next_state=2)
    - `Login` (0x00 Login Start, 0x03 Set Compression, 0x02 Login Success, 0x03 Login Acknowledged)
    - `Configuration` (0x01 Custom Payload Brand, 0x04 KeepAlive, 0x0E Select Known Packs, 0x03 Finish Configuration)
    - `Play` (0x49 Login, 0x72 Player Position & Look, 0x44 KeepAlive, 0x121 System Chat, 0x1B Move, 0x09 Chat)
- **本地程序化地形生成器 (`local_world.hpp`)**：
  - 内置多区块 3D 体素世界生成算法（基岩、矿石、石头、泥土、草地、橡树、沙滩与水体）。
  - 支持 RLE 行程长度压缩传输与方块放置/破坏持久化。

### 2. WebUI 前端 (`mc_web/static/index.html`)
- **原版纹理渲染**：
  - 直接加载从 `26.2.jar` 提取的原版高清纹理（草方块顶面/侧面、泥土、石头、圆石、原木、树叶、玻璃、沙子、工作台、熔炉、钻石块等）。
  - 采用最近邻插值 (`THREE.NearestFilter`)，呈现经典像素风格。
  - 隐藏面剔除优化 (`Hidden-Face Culling`)，保障 60+ FPS 流畅运行。
- **第一人称控制与物理**：
  - 鼠标视线锁定 (`Pointer Lock API`)。
  - WASD 移动、空格跳跃、重力地面碰撞检测。
  - `F` 键自由飞行模式。
- **方块交互**：
  - 3D 准星射线检测与目标方块黑色线框高亮。
  - 鼠标左键破坏方块、右键放置方块。
- **HUD 与界面**：
  - 底部 9 格经典 Hotbar 快捷栏，支持数字键 1~9 或滚轮快速切换。
  - 顶部实时坐标 (X, Y, Z)、当前面向、FPS 与当前模式指示器。
  - 聊天系统：按 `T` 或 `Enter` 唤起聊天输入框，支持向 26.2 服务器发送消息与查看服务端广播。
  - 服务器浏览器：展示 `servers.dat` 服务器卡片，支持一键 Ping 测试及一键加入。

---

## 🚀 启动与使用方式

### 方式一：双击启动脚本（推荐）
双击运行根目录下的：
```bat
start_webclient.bat
```
脚本将自动启动 C++ 后端并在浏览器中打开 `http://127.0.0.1:8080`。

### 方式二：命令行启动
```powershell
.\mc_web_server.exe 8080
```
然后在浏览器中访问：`http://127.0.0.1:8080`

---

## 🎮 操作指南

| 按键 / 操作 | 功能描述 |
| :--- | :--- |
| **鼠标点击画面** | 锁定光标，进入第一人称视角 |
| **W / A / S / D** | 角色前 / 左 / 后 / 右移动 |
| **空格键 (Space)** | 跳跃 / 飞行模式下上升 |
| **Shift 键** | 下蹲 / 飞行模式下下降 |
| **F 键** | 开关自由飞行模式 |
| **鼠标左键** | 破坏准星选中的方块 |
| **鼠标右键** | 在选中的方块表面放置当前手持方块 |
| **数字键 1 ~ 9 / 滚轮** | 切换 Hotbar 快捷栏手持方块 |
| **T 键 / 回车 (Enter)** | 打开聊天与命令输入框 |
| **ESC 键** | 释放光标锁定 |

---

## 📁 目录文件清单

```
我的世界/
├── 26.2.jar                     # 原版 Minecraft 26.2 jar 文件 (协议 776)
├── servers.dat                  # 本地保存的服务器数据
├── mc_web_server.exe            # 编译完成的 C++ 高性能服务器程序
├── start_webclient.bat          # 一键启动脚本
├── mc_web/
│   ├── src/                     # C++ 后端源码
│   │   ├── main.cpp             # 入口主函数与进程信号处理
│   │   ├── http_server.hpp      # HTTP 与 WebSocket 服务端驱动
│   │   ├── websocket.hpp        # RFC 6455 帧解析与传输
│   │   ├── crypto.hpp           # SHA-1 与 Base64 算法实现
│   │   ├── mc_protocol.hpp      # Minecraft 26.2 (776) 协议封包/解包与 Ping
│   │   ├── mc_client.hpp        # 26.2 客户端网络连接与状态机
│   │   ├── local_world.hpp      # 单机 3D 体素地形生成与区块管理
│   │   └── servers_parser.hpp   # servers.dat NBT 格式解析器
│   └── static/                  # WebUI 前端静态资源
│       ├── index.html           # WebUI 主页面与 3D 渲染控制引擎
│       ├── three.min.js         # 本地离线 Three.js 库
│       └── textures/blocks/     # 从 26.2.jar 提取的原版 1269 个方块纹理 PNG
└── README.md                    # 本说明文档
```
