cmake_minimum_required(VERSION 3.21)
project(hdr-mirror LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# 실행 파일 하나로 게임컴에 복사해 쓰기 위한 정적 런타임
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_compile_options(/utf-8 /W4 /permissive- /EHsc)
add_compile_definitions(UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)

add_executable(spike spike/spike.cpp spike/spike.manifest)
target_link_libraries(spike PRIVATE d3d11 dxgi d3dcompiler windowsapp user32)
