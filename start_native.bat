@echo off
chcp 65001 >nul
cd /d "%~dp0"
title Minecraft 26.2 原生客户端 (Native C++ OpenGL)

if not "%~1"=="" (
    start "" "%~dp0mc_native.exe" %*
    exit /b
)

echo ==========================================================
echo   Minecraft 26.2 原生 Windows 客户端 (C++ / OpenGL)
echo   支持真理解析 26.2 服务器方块、原版材质与流畅移动
echo ==========================================================
echo.
echo  [1] 默认连接本地 26.2 服务器 (127.0.0.1:25525, 玩家名: Steve)
echo  [2] 连接标准端口服务器 (127.0.0.1:25565)
echo  [3] 自定义输入服务器 IP:端口 与玩家名
echo.
echo  提示: 游戏中按 [Esc] 也可随时呼出菜单修改服务器并重新连接！
echo.
set /p choice="请选择模式 [直接按回车默认选 1]: "
if "%choice%"=="" set choice=1

if "%choice%"=="1" (
    start "" "%~dp0mc_native.exe" 127.0.0.1 25525 Steve
    exit /b
)
if "%choice%"=="2" (
    start "" "%~dp0mc_native.exe" 127.0.0.1 25565 Steve
    exit /b
)
if "%choice%"=="3" (
    echo.
    set /p srv="请输入服务器地址 (例如 127.0.0.1:25525 或 mc.example.com:25565): "
    set /p uname="请输入玩家名称 (例如 Steve): "
    if "%srv%"=="" set srv=127.0.0.1:25525
    if "%uname%"=="" set uname=Steve
    start "" "%~dp0mc_native.exe" %srv% %uname%
    exit /b
)

start "" "%~dp0mc_native.exe" 127.0.0.1 25525 Steve
