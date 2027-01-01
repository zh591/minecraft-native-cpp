cmake_minimum_required(VERSION 3.16)
project(mc_native LANGUAGES CXX ASM)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(MC_EMBED_ASSETS "Embed assets_pack.bin directly into the binary" OFF)
option(MC_EMBED_SERVER "Embed Pumpkin 26.2 Rust staticlib (libpumpkin_embed.a)" ON)

set(MC_SOURCES
    src/main.cpp
    src/pathfinder.cpp
    src/altoclef.cpp
    src/altoclef_tasks.cpp
    src/items_and_combat.cpp
    src/ime_and_mining.cpp
    src/automation_bridge.cpp
    src/menu_ui.cpp
    src/input_wndproc.cpp
    src/game_tick.cpp
    src/world_render.cpp
    src/hud_and_inventory.cpp
)

if(NOT WIN32)
    list(APPEND MC_SOURCES src/platform_linux.cpp)
endif()

if(MC_EMBED_ASSETS)
    if(WIN32)
        enable_language(RC)
        list(APPEND MC_SOURCES assets_pack.rc)
    else()
        list(APPEND MC_SOURCES src/assets_pack_linux.S)
    endif()
endif()

add_executable(mc_native ${MC_SOURCES})
target_include_directories(mc_native PRIVATE src)

if(MC_EMBED_ASSETS)
    target_compile_definitions(mc_native PRIVATE MC_EMBED_ASSETS)
endif()

find_package(OpenSSL REQUIRED)
find_package(ZLIB REQUIRED)
find_package(Threads REQUIRED)

target_link_libraries(mc_native PRIVATE OpenSSL::SSL OpenSSL::Crypto ZLIB::ZLIB Threads::Threads)

if(WIN32)
    set_target_properties(mc_native PROPERTIES WIN32_EXECUTABLE TRUE)
    target_link_libraries(mc_native PRIVATE opengl32 gdi32 ws2_32 winmm crypt32 bcrypt)
else()
    find_package(X11 REQUIRED)
    find_package(OpenGL REQUIRED)
    target_include_directories(mc_native PRIVATE ${X11_INCLUDE_DIR})
    target_link_libraries(mc_native PRIVATE ${X11_LIBRARIES} OpenGL::GL OpenGL::GLX ${CMAKE_DL_LIBS})
endif()

if(MC_EMBED_SERVER AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/build/libpumpkin_embed.a")
    target_compile_definitions(mc_native PRIVATE MC_EMBED_SERVER)
    target_link_libraries(mc_native PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/build/libpumpkin_embed.a")
    if(WIN32)
        target_link_libraries(mc_native PRIVATE
            iphlpapi cfgmgr32 credui msimg32 secur32 shell32 winspool
            user32 advapi32 ntdll userenv dbghelp synchronization ole32)
    endif()
endif()
