cmake_minimum_required(VERSION 3.22.1)
project(NihonAndroid LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(dobby STATIC IMPORTED)
set_target_properties(dobby PROPERTIES
    IMPORTED_LOCATION "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/dobby/libdobby.a"
)

add_library(nihon SHARED
    main.cpp
    CrashReporter/CrashReporter.cpp
    Engine/BackendLoader.cpp
    Engine/Options.cpp
    Engine/Patchfinder.cpp
    Engine/Redirection.cpp
    Engine/Unreal.cpp
    FortniteGame/Hooks.cpp
    FortniteGame/Partyhub.cpp
)

target_include_directories(nihon PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/dobby"
)

target_compile_options(nihon PRIVATE -O2 -fvisibility=hidden -fPIC -Wall -Wextra -Wno-unused-parameter)
target_link_libraries(nihon PRIVATE dobby log dl)
