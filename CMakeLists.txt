cmake_minimum_required(VERSION 3.24)
project(Blockbit C CXX)

# Keep a compile database available for clangd and other language servers.
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)

if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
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
option(BLOCKBIT_HEADLESS_STRIP "Build BlockbitServer with release flags stripped of debug info" OFF)

# Desktop builds always include ValveSoftware/GameNetworkingSockets.

# Third-party CMake dependencies are fetched from their upstream repositories.
# Threads is provided by CMake; OpenSSL and Protobuf are system dependencies
# required by GameNetworkingSockets.
include(FetchContent)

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

# tinyxml2
set(tinyxml2_BUILD_TESTING OFF CACHE BOOL "" FORCE)
FetchContent_Declare(tinyxml2
    GIT_REPOSITORY https://github.com/leethomason/tinyxml2.git
    GIT_TAG 10.0.0
    GIT_SHALLOW ON
    EXCLUDE_FROM_ALL
)

# imgui
FetchContent_Declare(imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui
    GIT_TAG v1.91.9b
    GIT_SHALLOW ON
)

# nlohmann_json
FetchContent_Declare(nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.12.0
    GIT_SHALLOW TRUE
)

# -----------------------------------------------------------------------------
# Android is not part of this desktop SDL2/OpenGL migration yet.
# -----------------------------------------------------------------------------
if(ANDROID)
    message(FATAL_ERROR "Android is not configured in this migration step.")
endif()

# -----------------------------------------------------------------------------
# Desktop
# -----------------------------------------------------------------------------
find_package(SDL2 CONFIG QUIET)
if(NOT TARGET SDL2::SDL2)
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
endif()
find_package(glm CONFIG QUIET)
if(NOT TARGET glm::glm)
    FetchContent_Declare(glm
        GIT_REPOSITORY https://github.com/g-truc/glm.git
        GIT_TAG 1.0.1
        GIT_SHALLOW ON
        EXCLUDE_FROM_ALL
    )
    FetchContent_MakeAvailable(glm)
endif()
FetchContent_Declare(glad
    GIT_REPOSITORY https://github.com/Dav1dde/glad.git
    GIT_TAG v2.0.8
    GIT_SHALLOW ON
    EXCLUDE_FROM_ALL
)
FetchContent_MakeAvailable(glad)
add_subdirectory(${glad_SOURCE_DIR}/cmake glad_cmake)
glad_add_library(glad_gl_core_33 STATIC API gl:core=3.3)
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
find_package(OpenGL REQUIRED)
find_package(Threads REQUIRED)
find_package(PNG REQUIRED)

if(NOT ANDROID)
    # Standalone GameNetworkingSockets — same ISteamNetworkingSockets API that
    # the Steam SDK's SDR transport plugs into later, so callsites don't move.
    # Built from source via FetchContent and linked statically.
    find_package(OpenSSL)
    if(NOT OpenSSL_FOUND)
        message(FATAL_ERROR
            "Blockbit requires OpenSSL on the system to build GameNetworkingSockets "
            "(it cannot be\n"
            "fetched from source the way the other dependencies here are — see\n"
            "the comment near the top of this file).\n"
            "  Arch:   sudo pacman -S openssl\n"
            "  Debian: sudo apt install libssl-dev\n"
            "Install OpenSSL development files and re-run cmake.")
    endif()

    # Build Protobuf and its Abseil dependency statically. Using the system
    # package here would make the dedicated server depend on distro-specific
    # protobuf/Abseil shared-library versions at startup.
    set(BUILD_SHARED_LIBS OFF)
    set(protobuf_BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    set(protobuf_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(protobuf_BUILD_CONFORMANCE OFF CACHE BOOL "" FORCE)
    set(protobuf_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(protobuf_BUILD_LIBUPB OFF CACHE BOOL "" FORCE)
    set(protobuf_BUILD_PROTOC_BINARIES ON CACHE BOOL "" FORCE)
    set(protobuf_FORCE_FETCH_DEPENDENCIES ON CACHE BOOL "" FORCE)
    set(protobuf_INSTALL ON CACHE BOOL "" FORCE)
    set(utf8_range_ENABLE_INSTALL ON CACHE BOOL "" FORCE)
    set(protobuf_WITH_ZLIB OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(protobuf
        GIT_REPOSITORY https://github.com/protocolbuffers/protobuf.git
        GIT_TAG        v30.2
        GIT_SHALLOW    ON
        EXCLUDE_FROM_ALL
    )
    FetchContent_MakeAvailable(protobuf)

    # GNS looks up Protobuf with find_package(CONFIG), which normally selects
    # a system package. Point it at this small bridge so it uses the static
    # targets already created by FetchContent instead.
    set(BLOCKBIT_PROTOBUF_SOURCE_DIR "${protobuf_SOURCE_DIR}")
    set(BLOCKBIT_PROTOBUF_VERSION "${protobuf_VERSION}")
    set(BLOCKBIT_PROTOBUF_PROTOC_EXECUTABLE "${protobuf_BINARY_DIR}/protoc")
    file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/protobuf-static-config")
    configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/ProtobufStaticConfig.cmake.in"
        "${CMAKE_BINARY_DIR}/protobuf-static-config/ProtobufConfig.cmake"
        @ONLY
    )
    set(Protobuf_DIR "${CMAKE_BINARY_DIR}/protobuf-static-config")

    # GNS's own CMake honours these via option() — set them before
    # MakeAvailable so they take effect for the sub-build.
    set(BUILD_SHARED_LIB  OFF    CACHE BOOL   "" FORCE)
    set(BUILD_EXAMPLES    OFF    CACHE BOOL   "" FORCE)
    set(BUILD_TESTS       OFF    CACHE BOOL   "" FORCE)
    set(BUILD_TOOLS       OFF    CACHE BOOL   "" FORCE)
    set(USE_CRYPTO        OpenSSL CACHE STRING "" FORCE)
    FetchContent_Declare(GameNetworkingSockets
        GIT_REPOSITORY https://github.com/ValveSoftware/GameNetworkingSockets.git
        GIT_TAG        v1.6.1
        GIT_SHALLOW    ON
        EXCLUDE_FROM_ALL
        SYSTEM
    )
    FetchContent_MakeAvailable(GameNetworkingSockets)

    # GNS produces either GameNetworkingSockets_s (static, the mode we want)
    # or GameNetworkingSockets (shared). Pick whichever the sub-build actually
    # defined — the default moved between release tags.
    if(TARGET GameNetworkingSockets_s)
        set(GNS_TARGET GameNetworkingSockets_s)
    elseif(TARGET GameNetworkingSockets)
        set(GNS_TARGET GameNetworkingSockets)
    else()
        message(FATAL_ERROR "FetchContent pulled GameNetworkingSockets but no expected target was defined.")
    endif()

    # GNS spells this Windows system library with mixed case. MinGW's linker
    # runs on case-sensitive filesystems, where the import library is lowercase.
    if(WIN32 AND MINGW)
        get_target_property(_gns_links ${GNS_TARGET} INTERFACE_LINK_LIBRARIES)
        if(_gns_links)
            list(TRANSFORM _gns_links REPLACE "^Iphlpapi$" "iphlpapi")
            set_target_properties(${GNS_TARGET} PROPERTIES
                INTERFACE_LINK_LIBRARIES "${_gns_links}")
        endif()
    endif()
endif()

# zstd
FetchContent_MakeAvailable(zstd)
if(TARGET libzstd_static)
    set(ZSTD_TARGET libzstd_static)
elseif(TARGET zstd::libzstd_static)
    set(ZSTD_TARGET zstd::libzstd_static)
else()
    message(FATAL_ERROR "FetchContent pulled zstd but no expected static target was defined.")
endif()

# tinyxml2
FetchContent_MakeAvailable(tinyxml2)

# imgui
FetchContent_MakeAvailable(imgui)

set(IMGUI_DIR ${imgui_SOURCE_DIR} CACHE PATH "" FORCE)
set(IMGUI_INCLUDE_DIR ${imgui_SOURCE_DIR} CACHE PATH "" FORCE)
FetchContent_MakeAvailable(nlohmann_json)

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
    GnsClientTransport.cpp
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
    if(_name IN_LIST _CLIENT_ENTRY_BASENAMES)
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
# transitive link deps the two bb_core variants share. Avoids repeating the
# find_package targets on both OBJECT libraries.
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
target_compile_definitions(bb_core_deps INTERFACE
    BLOCKBIT_RESOURCE_DIR="${CMAKE_SOURCE_DIR}/resources"
)
target_link_libraries(bb_core_deps INTERFACE
    PNG::PNG
    SDL2::SDL2
    OpenGL::GL
    glm::glm
    glad_gl_core_33
    Threads::Threads
    tinyxml2::tinyxml2
    nlohmann_json::nlohmann_json
    ${ZSTD_TARGET}
)

target_link_libraries(bb_core_deps INTERFACE ${GNS_TARGET})

# -----------------------------------------------------------------------------
# bb_core_client: shared core compiled WITHOUT HEADLESS_BUILD.
# -----------------------------------------------------------------------------
add_library(bb_core_client OBJECT ${BLOCKBIT_CORE_SOURCES})
target_link_libraries(bb_core_client PUBLIC bb_core_deps)
target_compile_options(bb_core_client PRIVATE ${BLOCKBIT_WARNING_FLAGS})

# -----------------------------------------------------------------------------
# bb_core_server: same sources compiled WITH HEADLESS_BUILD.
# -----------------------------------------------------------------------------
add_library(bb_core_server OBJECT ${BLOCKBIT_CORE_SOURCES})
target_link_libraries(bb_core_server PUBLIC bb_core_deps)
target_compile_definitions(bb_core_server PRIVATE HEADLESS_BUILD)
target_compile_options(bb_core_server PRIVATE ${BLOCKBIT_WARNING_FLAGS})

# -----------------------------------------------------------------------------
# Blockbit: client executable (behavior unchanged).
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

if(NOT CMAKE_BUILD_TYPE STREQUAL "Debug")
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(Blockbit PRIVATE -g)
    endif()
endif()


# -----------------------------------------------------------------------------
# BlockbitServer: headless/dedicated server.
# -----------------------------------------------------------------------------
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

# -----------------------------------------------------------------------------
# structure_gen: one-off utility that rewrites the mineshaft structure files
# and emits sibling corridor pieces + a jigsaw pool JSON. Not wired to the
# default `all` target; invoke explicitly:
#   ninja -C build structure_gen && build/bin/structure_gen
# Reuses the headless core so it can read/write .bbt files without pulling
# in client rendering libraries.
# -----------------------------------------------------------------------------
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tools/structure_gen/main.cpp")
    add_executable(structure_gen EXCLUDE_FROM_ALL
        tools/structure_gen/main.cpp
        $<TARGET_OBJECTS:bb_core_server>
    )
    target_link_libraries(structure_gen PRIVATE bb_core_deps)
    target_compile_definitions(structure_gen PRIVATE HEADLESS_BUILD)
endif()
