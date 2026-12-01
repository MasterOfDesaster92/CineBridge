cmake_minimum_required(VERSION 3.24)
project(cinebridge_addon VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")  # /MT: keine VC-Runtime-Abhängigkeit im Player

option(CINEBRIDGE_BUILD_TESTS "Unit-Tests bauen" ON)
set(RESHADE_INCLUDE_DIR "" CACHE PATH "ReShade-Header (Ordner mit reshade.hpp); leer = FetchContent (Tag v6.3.3)")

# ---------------------------------------------------------------------------------------------
# Plattformunabhängiger Kern: JSON, Protokoll, Modell, Queue
# ---------------------------------------------------------------------------------------------
add_library(cinebridge_core STATIC
    src/protocol.cpp
    src/model.cpp
    src/madvr_plan.cpp)
target_include_directories(cinebridge_core PUBLIC src)
if(MSVC)
    target_compile_options(cinebridge_core PRIVATE /W4 /utf-8)
else()
    target_compile_options(cinebridge_core PRIVATE -Wall -Wextra)
endif()

if(CINEBRIDGE_BUILD_TESTS)
    enable_testing()
    add_executable(cinebridge_tests
        tests/test_main.cpp
        tests/test_json.cpp
        tests/test_queue.cpp
        tests/test_protocol.cpp
        tests/test_model.cpp
        tests/test_madvr_plan.cpp)
    target_link_libraries(cinebridge_tests PRIVATE cinebridge_core)
    target_include_directories(cinebridge_tests PRIVATE tests)
    if(MSVC)
        target_compile_options(cinebridge_tests PRIVATE /W4 /utf-8)
    else()
        find_package(Threads REQUIRED)
        target_link_libraries(cinebridge_tests PRIVATE Threads::Threads)
        target_compile_options(cinebridge_tests PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME unit COMMAND cinebridge_tests)
endif()

# ---------------------------------------------------------------------------------------------
# Das Add-on selbst (nur Windows, x64)
# ---------------------------------------------------------------------------------------------
if(WIN32)
    if(RESHADE_INCLUDE_DIR)
        set(_reshade_inc "${RESHADE_INCLUDE_DIR}")
    else()
        include(FetchContent)
        FetchContent_Declare(reshade
            GIT_REPOSITORY https://github.com/crosire/reshade.git
            GIT_TAG v6.3.3
            GIT_SHALLOW TRUE
            SOURCE_SUBDIR __no_cmake__)  # nur herunterladen, nicht einbinden; verwendet wird nur include/
        FetchContent_MakeAvailable(reshade)
        set(_reshade_inc "${reshade_SOURCE_DIR}/include")
    endif()
    if(NOT EXISTS "${_reshade_inc}/reshade.hpp")
        message(FATAL_ERROR "reshade.hpp nicht gefunden in ${_reshade_inc}")
    endif()

    add_library(cinebridge_addon MODULE
        src/main.cpp
        src/log.cpp
        src/hub.cpp
        src/pipe_client.cpp
        src/reshade_host.cpp
        src/madvr_host.cpp)
    set_target_properties(cinebridge_addon PROPERTIES
        OUTPUT_NAME cinebridge
        PREFIX ""
        SUFFIX ".addon64")
    target_include_directories(cinebridge_addon PRIVATE src "${_reshade_inc}")
    target_compile_definitions(cinebridge_addon PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX
        CINEBRIDGE_VERSION="${PROJECT_VERSION}")
    target_link_libraries(cinebridge_addon PRIVATE cinebridge_core strmiids ole32 uuid oleaut32 user32 psapi version shell32)
    target_compile_options(cinebridge_addon PRIVATE /W4 /utf-8 /EHsc)
endif()
