cmake_minimum_required(VERSION 3.19)
project(webvex_runtime CXX C)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_BUILD_WITH_INSTALL_RPATH ON)
set(CMAKE_INSTALL_RPATH "$ORIGIN")

set(CEF_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/cef")
set(CMAKE_MODULE_PATH ${CMAKE_MODULE_PATH} "${CEF_ROOT}/cmake")

find_package(CEF REQUIRED)
add_subdirectory(${CEF_LIBCEF_DLL_WRAPPER_PATH} libcef_dll_wrapper)

# Compile libcef_dll_wrapper with -fPIC for linking into libwebvex_runtime.so.
set_target_properties(libcef_dll_wrapper PROPERTIES POSITION_INDEPENDENT_CODE ON)

find_package(X11 REQUIRED)
find_package(PNG REQUIRED)
find_package(ZLIB REQUIRED)
find_package(Threads REQUIRED)

add_library(webvex_runtime SHARED
    src/runtime_api.cpp
    src/wv_app.cpp
    src/wv_client.cpp
    src/wv_scheme.cpp
    src/wv_cdp.cpp
)

target_include_directories(webvex_runtime PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CEF_ROOT}"
    "${X11_INCLUDE_DIR}"
    "${PNG_INCLUDE_DIRS}"
)

target_compile_definitions(webvex_runtime PRIVATE
    WEBVEX_BUILDING_RUNTIME
    OS_LINUX=1
    NDEBUG
)

target_link_libraries(webvex_runtime PRIVATE
    libcef_dll_wrapper
    "${CEF_ROOT}/Release/libcef.so"
    "${X11_LIBRARIES}"
    "${PNG_LIBRARIES}"
    "${ZLIB_LIBRARIES}"
    Threads::Threads
    dl
)

set_target_properties(webvex_runtime PROPERTIES
    BUILD_RPATH "$ORIGIN"
    INSTALL_RPATH "$ORIGIN"
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
)

target_link_options(webvex_runtime PRIVATE
    "-Wl,--disable-new-dtags"
)

add_executable(webvex-subprocess
    src/subprocess_main.cpp
)

target_include_directories(webvex-subprocess PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CEF_ROOT}"
)

target_compile_definitions(webvex-subprocess PRIVATE
    OS_LINUX=1
    NDEBUG
)

target_link_libraries(webvex-subprocess PRIVATE
    libcef_dll_wrapper
    "${CEF_ROOT}/Release/libcef.so"
    Threads::Threads
    dl
)

set_target_properties(webvex-subprocess PROPERTIES
    BUILD_RPATH "$ORIGIN"
    INSTALL_RPATH "$ORIGIN"
)

target_link_options(webvex-subprocess PRIVATE
    "-Wl,--disable-new-dtags"
)
