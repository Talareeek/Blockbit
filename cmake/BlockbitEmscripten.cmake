include(FetchContent)

set(FETCHCONTENT_UPDATES_DISCONNECTED ON)
# The local singleplayer server runs on a worker so simulation does not block
# rendering/input. All project sources in this build must use the pthread ABI.
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -pthread")
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -pthread")
set(NO_TESTS ON CACHE BOOL "" FORCE)
set(NO_EXAMPLES ON CACHE BOOL "" FORCE)
set(NO_MEDIA ON CACHE BOOL "" FORCE)
set(NO_WEBSOCKET ON CACHE BOOL "" FORCE)
FetchContent_Declare(nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.12.0 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(nlohmann_json)
FetchContent_Declare(glm
    GIT_REPOSITORY https://github.com/g-truc/glm.git
    GIT_TAG 1.0.1 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(glm)
FetchContent_Declare(stb
    GIT_REPOSITORY https://github.com/nothings/stb.git
    GIT_TAG master GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(stb)
FetchContent_Declare(miniaudio
    GIT_REPOSITORY https://github.com/mackron/miniaudio.git
    GIT_TAG 0.11.22 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(miniaudio)
FetchContent_Declare(zlib
    GIT_REPOSITORY https://github.com/madler/zlib.git
    GIT_TAG v1.3.1 GIT_SHALLOW TRUE)
set(ZLIB_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(ZLIB_BUILD_TESTING OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(zlib)
if(TARGET zlibstatic)
    target_include_directories(zlibstatic PUBLIC "${zlib_SOURCE_DIR}" "${zlib_BINARY_DIR}")
    add_library(ZLIB::ZLIB ALIAS zlibstatic)
    set(ZLIB_FOUND TRUE)
    set(ZLIB_INCLUDE_DIRS "${zlib_SOURCE_DIR}" "${zlib_BINARY_DIR}")
    set(ZLIB_LIBRARIES zlibstatic)
    set(ZLIB_INCLUDE_DIR "${zlib_BINARY_DIR};${zlib_SOURCE_DIR}" CACHE STRING "" FORCE)
    set(ZLIB_LIBRARY zlibstatic CACHE STRING "" FORCE)
elseif(TARGET zlib)
    target_include_directories(zlib PUBLIC "${zlib_SOURCE_DIR}" "${zlib_BINARY_DIR}")
    add_library(ZLIB::ZLIB ALIAS zlib)
    set(ZLIB_FOUND TRUE)
    set(ZLIB_INCLUDE_DIRS "${zlib_SOURCE_DIR}" "${zlib_BINARY_DIR}")
    set(ZLIB_LIBRARIES zlib)
    set(ZLIB_INCLUDE_DIR "${zlib_BINARY_DIR};${zlib_SOURCE_DIR}" CACHE STRING "" FORCE)
    set(ZLIB_LIBRARY zlib CACHE STRING "" FORCE)
endif()
FetchContent_Declare(libpng
    GIT_REPOSITORY https://github.com/pnggroup/libpng.git
    GIT_TAG v1.6.50 GIT_SHALLOW TRUE)
set(PNG_SHARED OFF CACHE BOOL "" FORCE)
set(PNG_STATIC ON CACHE BOOL "" FORCE)
set(PNG_TESTS OFF CACHE BOOL "" FORCE)
set(SKIP_INSTALL_LIBRARIES ON)
set(SKIP_INSTALL_EXPORT ON)
set(SKIP_INSTALL_CONFIG_FILE ON)
FetchContent_MakeAvailable(libpng)
if(NOT TARGET PNG::PNG)
    if(TARGET png_static)
        add_library(PNG::PNG ALIAS png_static)
    elseif(TARGET png_shared)
        add_library(PNG::PNG ALIAS png_shared)
    endif()
endif()
unset(SKIP_INSTALL_LIBRARIES)
unset(SKIP_INSTALL_EXPORT)
unset(SKIP_INSTALL_CONFIG_FILE)
FetchContent_Declare(zstd
    GIT_REPOSITORY https://github.com/Cyan4973/zstd.git
    GIT_TAG v1.5.7 GIT_SHALLOW TRUE SOURCE_SUBDIR build/cmake)
set(ZSTD_BUILD_STATIC ON CACHE BOOL "" FORCE)
set(ZSTD_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(ZSTD_BUILD_PROGRAMS OFF CACHE BOOL "" FORCE)
set(ZSTD_BUILD_TESTS OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(zstd)
if(TARGET libzstd_static)
    set(BLOCKBIT_WASM_ZSTD libzstd_static)
elseif(TARGET zstd::libzstd_static)
    set(BLOCKBIT_WASM_ZSTD zstd::libzstd_static)
else()
    message(FATAL_ERROR "zstd did not define its static library target")
endif()
FetchContent_Declare(tinyxml2
    GIT_REPOSITORY https://github.com/leethomason/tinyxml2.git
    GIT_TAG 10.0.0 GIT_SHALLOW TRUE)
set(tinyxml2_BUILD_TESTING OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(tinyxml2)
FetchContent_Declare(imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG v1.91.9b GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(imgui)
FetchContent_Declare(datachannel_wasm
    GIT_REPOSITORY https://github.com/paullouisageneau/datachannel-wasm.git
    GIT_TAG master GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(datachannel_wasm)

file(GLOB_RECURSE BLOCKBIT_WASM_SOURCES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/src/*.cpp")
list(FILTER BLOCKBIT_WASM_SOURCES EXCLUDE REGEX "/(HeadlessMain|android_main|DataChannelTransport|ServerConsoleUI|ServerConsoleModel)\\.cpp$")
list(APPEND BLOCKBIT_WASM_SOURCES "${CMAKE_SOURCE_DIR}/cmake/DataChannelTransportWasm.cpp")
list(REMOVE_ITEM BLOCKBIT_WASM_SOURCES "${CMAKE_SOURCE_DIR}/src/TransportFactory.cpp")
list(APPEND BLOCKBIT_WASM_SOURCES "${CMAKE_SOURCE_DIR}/src/TransportFactory.cpp")

add_executable(Blockbit ${BLOCKBIT_WASM_SOURCES}
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl2.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp)
target_include_directories(Blockbit PRIVATE
    "${CMAKE_SOURCE_DIR}/include" "${imgui_SOURCE_DIR}"
    "${imgui_SOURCE_DIR}/backends" "${stb_SOURCE_DIR}"
    "${miniaudio_SOURCE_DIR}")
target_compile_definitions(Blockbit PRIVATE
    BLOCKBIT_RESOURCE_DIR="/resources"
    BLOCKBIT_WASM_NETWORK_DISABLED=1)
target_link_libraries(Blockbit PRIVATE
    glm::glm PNG::PNG tinyxml2::tinyxml2
    nlohmann_json::nlohmann_json ${BLOCKBIT_WASM_ZSTD} datachannel-wasm)
target_compile_options(Blockbit PRIVATE -Wall -pthread "SHELL:-s USE_SDL=2")
target_link_options(Blockbit PRIVATE
    "SHELL:-pthread"
    "SHELL:-s PTHREAD_POOL_SIZE=4"
    "SHELL:-s USE_SDL=2"
    "SHELL:-s USE_WEBGL2=1"
    "SHELL:-s FULL_ES3=1"
    "SHELL:-s ALLOW_MEMORY_GROWTH=1"
    # datachannel-wasm's JS glue reads Module.HEAPU8 when binary messages
    # arrive over signaling or data channels.
    "SHELL:-s EXPORTED_RUNTIME_METHODS=HEAPU8"
    "SHELL:-s FORCE_FILESYSTEM=1"
    "SHELL:-lidbfs.js"
    # World rendering, GUI state and serialization have substantially deeper
    # C++ call stacks than Emscripten's 64 KiB default.
    "SHELL:-s STACK_SIZE=2097152"
    "SHELL:--pre-js ${CMAKE_CURRENT_SOURCE_DIR}/cmake/wasm_persistence.js"
    "SHELL:--preload-file ${CMAKE_SOURCE_DIR}/resources@/resources")
set_target_properties(Blockbit PROPERTIES SUFFIX ".html")
