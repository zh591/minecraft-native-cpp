@echo off
chcp 65001 >nul
title Minecraft 26.2 Web 客户端服务器
echo ========================================================
echo   Minecraft 26.2 WebClient (C++ 后端 + 原版纹理 WebUI)
echo ========================================================
echo.
echo [1/2] 正在启动 C++ 后端服务器 (端口 8080)...
start "" http://127.0.0.1:8080
mc_web_server.exe 8080
pause
