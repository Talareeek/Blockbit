cmake_minimum_required(VERSION 3.24)
project(Blockbit C CXX)

# Keep a compile database available for clangd and other language servers.
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)

set(BLOCKBIT_EMSCRIPTEN OFF)
if(CMAKE_SYSTEM_NAME MATCHES "Emscripten")
    set(BLOCKBIT_EMSCRIPTEN ON)
endif()

if(BLOCKBIT_EMSCRIPTEN)
    set(FETCHCONTENT_UPDATES_DISCONNECTED ON)
    # The local singleplayer server runs on a worker so simulation does not block
    # rendering/input. All project sources in this build must use the pthread ABI.
    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -pthread")
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -pthread")
elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    # Debug information: -g3 for full debug info
    # Optimization: -O0 for accurate debugging
    set(CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG} -g3 -O0")
    set(CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE} -O3 -g")
endif()

# Warning flags applied only to project-owned targets (bb_core_client,
# bb_core_server, Blockbit, BlockbitServer) — never to fetched dependencies
# such as imgui, SDL2, or nlohmann_json.
set(BLOCKBIT_WARNING_FLAGS "")
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    set(BLOCKBIT_WARNING_FLAGS -Wall)
endif()

# Opt-out release flavour for the headless/dedicated server: pure -O3,
# no debug info. Driven by build-headless.sh (sets BLOCKBIT_HEADLESS_STRIP=ON).
if(NOT BLOCKBIT_EMSCRIPTEN)
    option(BLOCKBIT_HEADLESS_STRIP "Build BlockbitServer with release flags stripped of debug info" OFF)
endif()

# -----------------------------------------------------------------------------
# Android is not part of this desktop SDL2/OpenGL migration yet.
# -----------------------------------------------------------------------------
if(ANDROID)
    message(FATAL_ERROR "Android is not configured in this migration step.")
endif()

# Third-party CMake dependencies are fetched from their upstream repositories.
# Threads and OpenGL come from the native toolchain; Emscripten provides SDL2,
# WebGL2, and pthreads through compiler/linker flags.
include(FetchContent)

# Shared options for libdatachannel (native) and datachannel-wasm (Emscripten).
set(NO_TESTS ON CACHE BOOL "" FORCE)
set(NO_EXAMPLES ON CACHE BOOL "" FORCE)
set(NO_MEDIA ON CACHE BOOL "" FORCE)
set(NO_WEBSOCKET OFF CACHE BOOL "" FORCE)

# -----------------------------------------------------------------------------
# Shared dependencies (native + Emscripten)
# -----------------------------------------------------------------------------
FetchContent_Declare(nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.12.0
    GIT_SHALLOW TRUE
    EXCLUDE_FROM_ALL
)
FetchContent_MakeAvailable(nlohmann_json)

FetchContent_Declare(glm
    GIT_REPOSITORY https://github.com/g-truc/glm.git
    GIT_TAG 1.0.1
    GIT_SHALLOW ON
    EXCLUDE_FROM_ALL
)
FetchContent_MakeAvailable(glm)

FetchContent_Declare(stb
    GIT_REPOSITORY https://github.com/nothings/stb.git
    GIT_TAG master
    GIT_SHALLOW ON
    EXCLUDE_FROM_ALL
)
FetchContent_MakeAvailable(stb)

FetchContent_Declare(miniaudio
    GIT_REPOSITORY https://github.com/mackron/miniaudio.git
    GIT_TAG 0.11.22
    GIT_SHALLOW ON
    EXCLUDE_FROM_ALL
)
FetchContent_MakeAvailable(miniaudio)

set(ZLIB_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(ZLIB_BUILD_TESTING OFF CACHE BOOL "" FORCE)
FetchContent_Declare(zlib
    GIT_REPOSITORY https://github.com/madler/zlib.git
    GIT_TAG v1.3.1
    GIT_SHALLOW ON
    EXCLUDE_FROM_ALL
)
FetchContent_MakeAvailable(zlib)
if(BLOCKBIT_EMSCRIPTEN)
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
else()
    if(TARGET zlibstatic)
        set_target_properties(zlibstatic PROPERTIES OUTPUT_NAME z)
    endif()
    if(NOT TARGET ZLIB::ZLIB)
        if(TARGET zlibstatic)
            add_library(ZLIB::ZLIB ALIAS zlibstatic)
        elseif(TARGET zlib)
            add_library(ZLIB::ZLIB ALIAS zlib)
        endif()
    endif()
    set(ZLIB_INCLUDE_DIR "${zlib_SOURCE_DIR}" CACHE PATH "Fetched zlib include directory" FORCE)
    set(ZLIB_LIBRARY_RELEASE "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/${CMAKE_STATIC_LIBRARY_PREFIX}z${CMAKE_STATIC_LIBRARY_SUFFIX}"
        CACHE FILEPATH "Fetched zlib library" FORCE)
    set(ZLIB_LIBRARY_DEBUG "${ZLIB_LIBRARY_RELEASE}" CACHE FILEPATH "Fetched zlib debug library" FORCE)
    set(ZLIB_VERSION_STRING "1.3.1" CACHE STRING "Fetched zlib version" FORCE)
endif()

set(PNG_SHARED OFF CACHE BOOL "" FORCE)
set(PNG_STATIC ON CACHE BOOL "" FORCE)
set(PNG_TESTS OFF CACHE BOOL "" FORCE)
set(SKIP_INSTALL_LIBRARIES ON)
set(SKIP_INSTALL_EXPORT ON)
set(SKIP_INSTALL_CONFIG_FILE ON)
FetchContent_Declare(libpng
    GIT_REPOSITORY https://github.com/pnggroup/libpng.git
    GIT_TAG v1.6.50
    GIT_SHALLOW ON
    EXCLUDE_FROM_ALL
)
FetchContent_MakeAvailable(libpng)
if(NOT TARGET PNG::PNG)
    if(TARGET png_static)
        add_library(PNG::PNG ALIAS png_static)
    elseif(TARGET png_shared)
        add_library(PNG::PNG ALIAS png_shared)
    else()
        message(FATAL_ERROR "Fetched libpng did not define an expected library target.")
    endif()
endif()
unset(SKIP_INSTALL_LIBRARIES)
unset(SKIP_INSTALL_EXPORT)
unset(SKIP_INSTALL_CONFIG_FILE)

# zstd — static lib only. Its CMakeLists lives under build/cmake.
set(ZSTD_BUILD_STATIC   ON  CACHE BOOL "" FORCE)
set(ZSTD_BUILD_SHARED   OFF CACHE BOOL "" FORCE)
set(ZSTD_BUILD_PROGRAMS OFF CACHE BOOL "" FORCE)
set(ZSTD_BUILD_TESTS    OFF CACHE BOOL "" FORCE)
# Note: github.com/facebook/zstd 404s as of late 2026; upstream now lives
# under the original author's account.
FetchContent_Declare(zstd
    GIT_REPOSITORY https://github.com/Cyan4973/zstd.git
    GIT_TAG v1.5.7
    GIT_SHALLOW ON
    EXCLUDE_FROM_ALL
    SOURCE_SUBDIR build/cmake
)
FetchContent_MakeAvailable(zstd)
if(TARGET libzstd_static)
    set(ZSTD_TARGET libzstd_static)
elseif(TARGET zstd::libzstd_static)
    set(ZSTD_TARGET zstd::libzstd_static)
else()
    message(FATAL_ERROR "FetchContent pulled zstd but no expected static target was defined.")
endif()

# tinyxml2
set(tinyxml2_BUILD_TESTING OFF CACHE BOOL "" FORCE)
FetchContent_Declare(tinyxml2
    GIT_REPOSITORY https://github.com/leethomason/tinyxml2.git
    GIT_TAG 10.0.0
    GIT_SHALLOW ON
    EXCLUDE_FROM_ALL
)
FetchContent_MakeAvailable(tinyxml2)

# imgui
FetchContent_Declare(imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui
    GIT_TAG v1.91.9b
    GIT_SHALLOW ON
)
FetchContent_MakeAvailable(imgui)

set(IMGUI_DIR ${imgui_SOURCE_DIR} CACHE PATH "" FORCE)
set(IMGUI_INCLUDE_DIR ${imgui_SOURCE_DIR} CACHE PATH "" FORCE)

# -----------------------------------------------------------------------------
# Platform-specific dependencies
# -----------------------------------------------------------------------------
if(BLOCKBIT_EMSCRIPTEN)
    FetchContent_Declare(datachannel_wasm
        GIT_REPOSITORY https://github.com/paullouisageneau/datachannel-wasm.git
        GIT_TAG master
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(datachannel_wasm)
else()
    # Fetch the crypto backend too, so builds do not depend on host OpenSSL packages.
    set(MBEDTLS_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(MBEDTLS_BUILD_PROGRAMS OFF CACHE BOOL "" FORCE)
    set(ENABLE_TESTING OFF CACHE BOOL "" FORCE)
    set(ENABLE_PROGRAMS OFF CACHE BOOL "" FORCE)
    set(BLOCKBIT_MBEDTLS_USER_CONFIG "${CMAKE_BINARY_DIR}/mbedtls-user-config.h")
    if(NOT EXISTS "${BLOCKBIT_MBEDTLS_USER_CONFIG}")
        file(WRITE "${BLOCKBIT_MBEDTLS_USER_CONFIG}"
            "#define MBEDTLS_SSL_DTLS_SRTP\n")
    endif()
    set(MBEDTLS_USER_CONFIG_FILE "${CMAKE_BINARY_DIR}/mbedtls-user-config.h"
        CACHE FILEPATH "Mbed TLS user configuration" FORCE)
    FetchContent_Declare(mbedtls
        GIT_REPOSITORY https://github.com/Mbed-TLS/mbedtls.git
        GIT_TAG v3.6.4
        GIT_SHALLOW ON
        GIT_SUBMODULES_RECURSE TRUE
        EXCLUDE_FROM_ALL
    )
    FetchContent_MakeAvailable(mbedtls)
    if(NOT TARGET MbedTLS::MbedTLS)
        if(NOT TARGET mbedtls OR NOT TARGET mbedx509 OR NOT TARGET mbedcrypto)
            message(FATAL_ERROR "Fetched Mbed TLS did not define its expected library targets.")
        endif()
        add_library(MbedTLS::MbedTLS INTERFACE IMPORTED GLOBAL)
        set_property(TARGET MbedTLS::MbedTLS PROPERTY INTERFACE_LINK_LIBRARIES
            mbedtls mbedx509 mbedcrypto)
    endif()

    # Native WebRTC data transport.
    set(USE_MBEDTLS ON CACHE BOOL "" FORCE)
    set(USE_GNUTLS OFF CACHE BOOL "" FORCE)
    set(USE_SYSTEM_JSON OFF CACHE BOOL "" FORCE)
    set(ENABLE_LOCALHOST_ADDRESS ON CACHE BOOL "" FORCE)
    FetchContent_Declare(libdatachannel
        GIT_REPOSITORY https://github.com/paullouisageneau/libdatachannel.git
        GIT_TAG v0.23.2
        GIT_SHALLOW ON
        GIT_SUBMODULES_RECURSE TRUE
        EXCLUDE_FROM_ALL
    )
    FetchContent_MakeAvailable(libdatachannel)
    if(NOT TARGET LibDataChannel::LibDataChannel)
        if(TARGET datachannel)
            add_library(LibDataChannel::LibDataChannel ALIAS datachannel)
        elseif(TARGET datachannel-static)
            add_library(LibDataChannel::LibDataChannel ALIAS datachannel-static)
        else()
            message(FATAL_ERROR "Fetched libdatachannel did not define an expected library target.")
        endif()
    endif()

    FetchContent_Declare(SDL2
        GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
        GIT_TAG release-2.32.8
        GIT_SHALLOW ON
        EXCLUDE_FROM_ALL
    )
    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC ON CACHE BOOL "" FORCE)
    set(SDL_TEST OFF CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(SDL2)

    FetchContent_Declare(glad
        GIT_REPOSITORY https://github.com/Dav1dde/glad.git
        GIT_TAG v2.0.8
        GIT_SHALLOW ON
        EXCLUDE_FROM_ALL
    )
    FetchContent_MakeAvailable(glad)
    add_subdirectory(${glad_SOURCE_DIR}/cmake glad_cmake)
    glad_add_library(glad_gl_core_33 STATIC API gl:core=3.3)

    find_package(Threads REQUIRED)

    # FTXUI — terminal UI for the dedicated server. BUILD_SHARED_LIBS is OFF for
    # desktop builds, so these targets are static and also work in MinGW cross builds.
    set(FTXUI_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(FTXUI_BUILD_DOCS OFF CACHE BOOL "" FORCE)
    set(FTXUI_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(ftxui
        GIT_REPOSITORY https://github.com/ArthurSonzogni/FTXUI.git
        GIT_TAG v5.0.0
        GIT_SHALLOW ON
        EXCLUDE_FROM_ALL
        SYSTEM
    )
    FetchContent_MakeAvailable(ftxui)
endif()


# -----------------------------------------------------------------------------
# Source partitioning
# -----------------------------------------------------------------------------
# Everything under src/*.cpp is bucketed:
#
#   BLOCKBIT_CLIENT_ONLY_SOURCES
#       Pure UI/menu/window/local-client code. Only linked into Blockbit.
#
#   BLOCKBIT_ENTRY_CLIENT        -> main.cpp (Blockbit entry)
#   BLOCKBIT_ENTRY_HEADLESS      -> HeadlessMain.cpp (BlockbitServer entry)
#
#   BLOCKBIT_CORE_SOURCES
#       Everything else. Compiled into TWO object libraries with different
#       defines:
#           bb_core_client — plain build; ClientX view classes compile normally
#           bb_core_server — HEADLESS_BUILD defined; ClientX bodies and
#                            graphics-only command handlers are excluded
#
#   Why double-compile:
#       The View .cpp files (ChestView/FurnaceView/InventoryView/CraftingView)
#       contain BOTH the server-side ServerXxxView (needed by GameServer) and
#       the ImGui-tied ClientXxxView in the same translation unit. Keeping the
#       GameServer linkable without touching UIElement/Slot/renderItemInfo
#       means those TUs have to be compiled a second time with HEADLESS_BUILD
#       set so the client bodies drop out.
#
#   AssetManager.cpp and Input.cpp are in the shared bucket because:
#       - Block.hpp has an inline lambda that calls AssetManager::getGameTexture
#         (default_render_rect), so Block.cpp needs AssetManager symbols at
#         link time whether or not we're on headless.
#       - processWorldInputs() lives in Input.cpp and is called by GameServer.
file(GLOB_RECURSE _ALL_SOURCES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/src/*.cpp")

set(_CLIENT_ONLY_BASENAMES
    Account.cpp
    AccountWidget.cpp
    AnnouncementState.cpp
    AuthorGameState.cpp
    BlockAtlas.cpp
    Button.cpp
    ChatUI.cpp
    Checkbox.cpp
    ClientGameState.cpp
    Console.cpp
    CreateWorldState.cpp
    Game.cpp
    GameState.cpp
    GenerationPreview.cpp
    HealthBar.cpp
    Hotbar.cpp
    InputField.cpp
    InputManager.cpp
    IntroGameState.cpp
    Jukebox.cpp
    Label.cpp
    LobbyPlayerElement.cpp
    MenuGameState.cpp
    NetworkAdminSession.cpp
    PauseScreenState.cpp
    RCon.cpp
    Render.cpp
    RenderSystem.cpp
    ServerAdminPanel.cpp
    ServerPreview.cpp
    SettingsWindow.cpp
    Slider.cpp
    Slot.cpp
    StructureEditorGameState.cpp
    TextButton.cpp
    UIElement.cpp
    UILayout.cpp
    WorldEntry.cpp
    WorldList.cpp
)

set(_HEADLESS_ONLY_BASENAMES
    HeadlessMain.cpp
    ServerConsoleUI.cpp
    ServerConsoleModel.cpp
)

set(_CLIENT_ENTRY_BASENAMES
    main.cpp
)

set(BLOCKBIT_CORE_SOURCES "")
set(BLOCKBIT_CLIENT_ONLY_SOURCES "")
set(BLOCKBIT_ENTRY_HEADLESS "")
set(BLOCKBIT_ENTRY_CLIENT "")

foreach(_src ${_ALL_SOURCES})
    get_filename_component(_name "${_src}" NAME)
    if(BLOCKBIT_EMSCRIPTEN AND (_name STREQUAL "DataChannelTransport.cpp" OR _name STREQUAL "android_main.cpp"))
        continue()
    elseif(NOT BLOCKBIT_EMSCRIPTEN AND _name STREQUAL "DataChannelTransportWasm.cpp")
        continue()
    elseif(_name IN_LIST _CLIENT_ENTRY_BASENAMES)
        list(APPEND BLOCKBIT_ENTRY_CLIENT "${_src}")
    elseif(_name IN_LIST _HEADLESS_ONLY_BASENAMES)
        list(APPEND BLOCKBIT_ENTRY_HEADLESS "${_src}")
    elseif(_name IN_LIST _CLIENT_ONLY_BASENAMES)
        list(APPEND BLOCKBIT_CLIENT_ONLY_SOURCES "${_src}")
    else()
        list(APPEND BLOCKBIT_CORE_SOURCES "${_src}")
    endif()
endforeach()

# Interface target that factors out the common include dirs, defines, and
# transitive link deps shared across build targets.
add_library(bb_core_deps INTERFACE)
# imgui_SOURCE_DIR is listed so GameCommon.hpp picks up the same imgui.h that
# the client backends link against. Without this,
# a system-installed imgui.h with a different ImGuiStyle layout gets found
# first, and ImGui::GetStyle().Colors[...] writes land at wrong offsets at
# runtime — heap-corrupting the adjacent fields.
target_include_directories(bb_core_deps INTERFACE
    ${CMAKE_SOURCE_DIR}/include
    ${imgui_SOURCE_DIR}
    ${imgui_SOURCE_DIR}/backends
    ${stb_SOURCE_DIR}
    ${miniaudio_SOURCE_DIR}
)
target_link_libraries(bb_core_deps INTERFACE
    PNG::PNG
    glm::glm
    tinyxml2::tinyxml2
    nlohmann_json::nlohmann_json
    ${ZSTD_TARGET}
)

if(BLOCKBIT_EMSCRIPTEN)
    target_compile_definitions(bb_core_deps INTERFACE
        BLOCKBIT_RESOURCE_DIR="/resources"
    )
    target_compile_options(bb_core_deps INTERFACE
        "SHELL:-s USE_SDL=2"
    )
    target_link_libraries(bb_core_deps INTERFACE datachannel-wasm)
else()
    target_compile_definitions(bb_core_deps INTERFACE
        BLOCKBIT_RESOURCE_DIR="${CMAKE_SOURCE_DIR}/resources"
    )
    target_link_libraries(bb_core_deps INTERFACE
        SDL2::SDL2
        glad_gl_core_33
        Threads::Threads
        LibDataChannel::LibDataChannel
    )
endif()

# -----------------------------------------------------------------------------
# bb_core_client: shared core compiled WITHOUT HEADLESS_BUILD.
# -----------------------------------------------------------------------------
add_library(bb_core_client OBJECT ${BLOCKBIT_CORE_SOURCES})
target_link_libraries(bb_core_client PUBLIC bb_core_deps)
target_compile_options(bb_core_client PRIVATE ${BLOCKBIT_WARNING_FLAGS})

# -----------------------------------------------------------------------------
# bb_core_server: same sources compiled WITH HEADLESS_BUILD (native only).
# -----------------------------------------------------------------------------
if(NOT BLOCKBIT_EMSCRIPTEN)
    add_library(bb_core_server OBJECT ${BLOCKBIT_CORE_SOURCES})
    target_link_libraries(bb_core_server PUBLIC bb_core_deps)
    target_compile_definitions(bb_core_server PRIVATE HEADLESS_BUILD)
    target_compile_options(bb_core_server PRIVATE ${BLOCKBIT_WARNING_FLAGS})
endif()

# -----------------------------------------------------------------------------
# Blockbit: client executable (native binary or Emscripten HTML/WASM bundle).
# -----------------------------------------------------------------------------
add_executable(Blockbit
    ${BLOCKBIT_ENTRY_CLIENT}
    ${BLOCKBIT_CLIENT_ONLY_SOURCES}
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl2.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp
    $<TARGET_OBJECTS:bb_core_client>
)

target_link_libraries(Blockbit PRIVATE
    bb_core_deps
)
target_compile_options(Blockbit PRIVATE ${BLOCKBIT_WARNING_FLAGS})

if(BLOCKBIT_EMSCRIPTEN)
    target_link_options(Blockbit PRIVATE
        "SHELL:-pthread"
        "SHELL:-s PTHREAD_POOL_SIZE=4"
        "SHELL:-s USE_SDL=2"
        "SHELL:-s USE_WEBGL2=1"
        "SHELL:-s FULL_ES3=1"
        "SHELL:-s ALLOW_MEMORY_GROWTH=1"

        "SHELL:-s EXPORTED_RUNTIME_METHODS=HEAPU8,HEAPU32"
        "SHELL:-s FORCE_FILESYSTEM=1"
        "SHELL:-lidbfs.js"

        "SHELL:-s STACK_SIZE=2097152"

        "SHELL:--pre-js ${CMAKE_CURRENT_SOURCE_DIR}/emscripten/wasm_persistence.js"
        "SHELL:--preload-file ${CMAKE_SOURCE_DIR}/resources@/resources"

        "SHELL:--shell-file ${CMAKE_SOURCE_DIR}/emscripten/shell.html"
    )
    set_target_properties(Blockbit PROPERTIES SUFFIX ".html")
else()
    if(NOT CMAKE_BUILD_TYPE STREQUAL "Debug")
        if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
            target_compile_options(Blockbit PRIVATE -g)
        endif()
    endif()

    # -------------------------------------------------------------------------
    # BlockbitServer: headless/dedicated server.
    # -------------------------------------------------------------------------
    add_executable(BlockbitServer
        ${BLOCKBIT_ENTRY_HEADLESS}
        $<TARGET_OBJECTS:bb_core_server>
    )

    target_link_libraries(BlockbitServer PRIVATE
        bb_core_deps
        ftxui::component
        ftxui::dom
        ftxui::screen
    )
    target_compile_definitions(BlockbitServer PRIVATE HEADLESS_BUILD)
    target_compile_options(BlockbitServer PRIVATE ${BLOCKBIT_WARNING_FLAGS})

    if(BLOCKBIT_HEADLESS_STRIP AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(BlockbitServer PRIVATE -O3)
        target_link_options(BlockbitServer PRIVATE -s)
    endif()

    # -------------------------------------------------------------------------
    # structure_gen: one-off utility that rewrites the mineshaft structure files
    # and emits sibling corridor pieces + a jigsaw pool JSON. Not wired to the
    # default `all` target; invoke explicitly:
    #   ninja -C build structure_gen && build/bin/structure_gen
    # Reuses the headless core so it can read/write .bbt files without pulling
    # in client rendering libraries.
    # -------------------------------------------------------------------------
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tools/structure_gen/main.cpp")
        add_executable(structure_gen EXCLUDE_FROM_ALL
            tools/structure_gen/main.cpp
            $<TARGET_OBJECTS:bb_core_server>
        )
        target_link_libraries(structure_gen PRIVATE bb_core_deps)
        target_compile_definitions(structure_gen PRIVATE HEADLESS_BUILD)
    endif()

    # Snapshot/realtime reliability regression tests. Invoke explicitly:
    #   ninja -C build blockbit_network_tests && ./build/bin/blockbit_network_tests
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tools/network_tests/main.cpp")
        add_executable(blockbit_network_tests EXCLUDE_FROM_ALL
            tools/network_tests/main.cpp
            $<TARGET_OBJECTS:bb_core_server>
        )
        target_link_libraries(blockbit_network_tests PRIVATE bb_core_deps)
        target_compile_definitions(blockbit_network_tests PRIVATE HEADLESS_BUILD)
        target_compile_options(blockbit_network_tests PRIVATE ${BLOCKBIT_WARNING_FLAGS})
    endif()
endif()
