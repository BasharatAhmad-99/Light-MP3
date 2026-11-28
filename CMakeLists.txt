cmake_minimum_required(VERSION 3.20)
project(MiniMp3Player LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(MiniMp3Player WIN32 src/main.cpp)

target_include_directories(MiniMp3Player PRIVATE third_party)

target_link_libraries(MiniMp3Player PRIVATE
    comctl32
    comdlg32
    shell32
    ole32
)

if(MSVC)
    target_compile_options(MiniMp3Player PRIVATE /W4 /permissive-)
    target_compile_definitions(MiniMp3Player PRIVATE UNICODE _UNICODE NOMINMAX)
endif()