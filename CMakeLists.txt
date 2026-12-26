cmake_minimum_required(VERSION 3.21)
project(service_utils LANGUAGES C CXX)

# ========================
# Global settings
# ========================
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(FetchContent)

# Keep all fetched deps static; avoids DLL hell on Windows
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)


# ========================
# CPR (HTTP)
# ========================
# curl picks its own TLS backend: schannel on windows, openssl on linux
FetchContent_Declare(
    cpr
    GIT_REPOSITORY https://github.com/libcpr/cpr.git
    GIT_TAG        1.10.5
)

# ========================
# nlohmann/json
# ========================
set(JSON_BuildTests OFF CACHE BOOL "" FORCE)
set(JSON_Install    OFF CACHE BOOL "" FORCE)

# json to T only through get<T>(), so a bad read fails at compile time; a parent project may set it first
set(JSON_ImplicitConversions OFF CACHE BOOL "")

FetchContent_Declare(
    json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG        v3.12.0
)


# ========================
# GoogleTest
# ========================
if(PROJECT_IS_TOP_LEVEL)
    FetchContent_Declare(
        googletest
        GIT_REPOSITORY https://github.com/google/googletest.git
        GIT_TAG        v1.18.0
    )

    # msvc links a mismatched crt without this
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
endif()


# ========================
# Fetch all deps
# ========================
FetchContent_MakeAvailable(cpr json)

if(PROJECT_IS_TOP_LEVEL)
    FetchContent_MakeAvailable(googletest)
endif()

# ========================
# Library
# ========================
add_library(service_utils STATIC
    src/Aggregate.cpp
    src/Scheduler.cpp
    src/datetime.cpp
    src/env_readers.cpp
    src/http.cpp
    src/json.cpp
    src/log.cpp
    src/service.cpp
    src/stop.cpp
)
target_compile_features(service_utils PUBLIC cxx_std_20)

# the second directory lets src/ include the headers by bare name
target_include_directories(service_utils
    PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}/include
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include/service_utils
)

find_package(Threads REQUIRED)

target_link_libraries(service_utils PUBLIC
    cpr::cpr
    nlohmann_json::nlohmann_json
    Threads::Threads
)

# ========================
# Platform fixes
# ========================
if(MSVC)
    # 4996: std::getenv is the portable spelling, _dupenv_s is msvc only
    target_compile_options(service_utils PRIVATE /wd4267 /wd4996)

    # keep windows.h (via curl/winsock) from defining min/max macros that break std::min/std::max
    target_compile_definitions(service_utils PUBLIC NOMINMAX)
endif()

if(UNIX AND NOT APPLE)
    target_link_libraries(service_utils PUBLIC dl)
endif()

# ========================
# Tests
# ========================
if(PROJECT_IS_TOP_LEVEL)
    enable_testing()
    add_subdirectory(tests)
endif()
