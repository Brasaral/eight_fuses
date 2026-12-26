cmake_minimum_required(VERSION 3.24)
project(eightfuses VERSION 0.2.2 LANGUAGES CXX)  # releases are tagged v<VERSION>

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "" FORCE)
endif()

option(EIGHTFUSES_BUILD_TESTS "Build tests" ON)
# GitHub "owner/repo" whose releases the game updates itself from; empty (the
# default) for development builds, which never replace themselves. The release
# workflow sets it.
set(EIGHTFUSES_UPDATE_REPO "" CACHE STRING "GitHub owner/repo to update from (release builds)")
# One self-contained executable: SDL3, ENet and the C/C++ runtime linked in
# (on Linux glibc stays dynamic, so build on the oldest system to support).
option(EIGHTFUSES_STATIC "Link everything into a single executable" OFF)
if(EIGHTFUSES_STATIC AND MSVC)
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

include(FetchContent)
# doctest and older packages declare ancient cmake_minimum_required versions.
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)

# ---- dependencies: system first, fetched otherwise ----
# A static build compiles its own SDL3: a distribution's static SDL3 links
# X11, Wayland, PulseAudio... directly, while ours loads them at run time.
if(NOT EIGHTFUSES_STATIC)
  find_package(SDL3 CONFIG QUIET)
endif()
if(NOT SDL3_FOUND)
  message(STATUS "SDL3 not found on system, fetching")
  FetchContent_Declare(SDL3
    URL https://github.com/libsdl-org/SDL/releases/download/release-3.2.20/SDL3-3.2.20.tar.gz)
  if(EIGHTFUSES_STATIC)
    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC ON CACHE BOOL "" FORCE)
  else()
    set(SDL_SHARED ON CACHE BOOL "" FORCE)
  endif()
  set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
  FetchContent_MakeAvailable(SDL3)
endif()
if(EIGHTFUSES_STATIC)
  set(EIGHTFUSES_SDL SDL3::SDL3-static)
else()
  set(EIGHTFUSES_SDL SDL3::SDL3)
endif()

find_package(nlohmann_json 3.11 CONFIG QUIET)
if(NOT nlohmann_json_FOUND)
  FetchContent_Declare(nlohmann_json
    URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz)
  FetchContent_MakeAvailable(nlohmann_json)
endif()

# ENet: reliable/unreliable UDP for network play
if(NOT EIGHTFUSES_STATIC)  # a static build compiles its own
  find_path(ENET_INCLUDE_DIR enet/enet.h)
  find_library(ENET_LIBRARY enet)
endif()
if(ENET_INCLUDE_DIR AND ENET_LIBRARY)
  add_library(enet UNKNOWN IMPORTED)
  set_target_properties(enet PROPERTIES IMPORTED_LOCATION ${ENET_LIBRARY}
                                        INTERFACE_INCLUDE_DIRECTORIES ${ENET_INCLUDE_DIR})
else()
  message(STATUS "ENet not found on system, fetching")
  FetchContent_Declare(enet
    URL https://github.com/lsalzman/enet/archive/refs/tags/v1.3.18.tar.gz)
  FetchContent_MakeAvailable(enet)
  target_include_directories(enet PUBLIC ${enet_SOURCE_DIR}/include)
  set_target_properties(enet PROPERTIES POSITION_INDEPENDENT_CODE ON)
  if(WIN32 AND NOT MINGW)  # ENet links these itself for MinGW (plain signature)
    target_link_libraries(enet winmm ws2_32)
  endif()
endif()

# ymfm: Yamaha FM chip emulation (BSD-3-Clause), for the AdLib (OPL2) music.
# No releases are tagged upstream, so a commit is pinned.
FetchContent_Declare(ymfm
  URL https://github.com/aaronsgiles/ymfm/archive/81aec25ccbb98f4873a255f7551ac4dadac59b4a.tar.gz)
FetchContent_MakeAvailable(ymfm)
add_library(ymfm STATIC
  ${ymfm_SOURCE_DIR}/src/ymfm_opl.cpp
  ${ymfm_SOURCE_DIR}/src/ymfm_adpcm.cpp
  ${ymfm_SOURCE_DIR}/src/ymfm_misc.cpp
  ${ymfm_SOURCE_DIR}/src/ymfm_pcm.cpp)
target_include_directories(ymfm SYSTEM PUBLIC ${ymfm_SOURCE_DIR}/src)
target_compile_features(ymfm PUBLIC cxx_std_14)
if(NOT MSVC)
  target_compile_options(ymfm PRIVATE -w)  # third-party; GCC false positives
endif()

if(MSVC)
  set(EIGHTFUSES_WARNINGS /W4 /permissive-)
else()
  set(EIGHTFUSES_WARNINGS -Wall -Wextra -Wpedantic -Wconversion -Wno-sign-conversion)
endif()

# ---- core: deterministic simulation, no SDL ----
add_library(eightfuses_core STATIC
  src/core/rng.cpp
  src/core/arena.cpp
  src/core/game.cpp
  src/core/match.cpp
  src/core/monsters.cpp)
target_include_directories(eightfuses_core PUBLIC src)
target_compile_options(eightfuses_core PRIVATE ${EIGHTFUSES_WARNINGS})

# ---- assets: decoding the player's original files, no SDL ----
# data/*.json, built in; a data/ folder on disk takes precedence at run time
file(GLOB EIGHTFUSES_DATA_FILES CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/data/*.json)
set(EIGHTFUSES_EMBEDDED ${CMAKE_BINARY_DIR}/generated/embedded_data.cpp)
string(REPLACE ";" "|" EIGHTFUSES_DATA_ARG "${EIGHTFUSES_DATA_FILES}")
add_custom_command(
  OUTPUT ${EIGHTFUSES_EMBEDDED}
  COMMAND ${CMAKE_COMMAND} -DOUT=${EIGHTFUSES_EMBEDDED} -DFILES=${EIGHTFUSES_DATA_ARG}
          -P ${CMAKE_SOURCE_DIR}/cmake/embed_data.cmake
  DEPENDS ${EIGHTFUSES_DATA_FILES} ${CMAKE_SOURCE_DIR}/cmake/embed_data.cmake
  COMMENT "Embedding data/"
  VERBATIM)

add_library(eightfuses_assets STATIC
  src/assets/data_files.cpp
  ${EIGHTFUSES_EMBEDDED}
  src/assets/iff.cpp
  src/assets/sprite_map.cpp
  src/assets/player_palette.cpp
  src/assets/rules_loader.cpp
  src/assets/sound_files.cpp)
target_include_directories(eightfuses_assets PUBLIC src)
target_link_libraries(eightfuses_assets PUBLIC nlohmann_json::nlohmann_json)
target_compile_options(eightfuses_assets PRIVATE ${EIGHTFUSES_WARNINGS})

# ---- net: rollback and ENet sessions, no SDL ----
# the version and a fingerprint of the simulation code, checked on joining
file(GLOB EIGHTFUSES_CORE_FILES CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/src/core/*.cpp ${CMAKE_SOURCE_DIR}/src/core/*.hpp)
set(EIGHTFUSES_VERSION_CPP ${CMAKE_BINARY_DIR}/generated/version.cpp)
string(REPLACE ";" "|" EIGHTFUSES_CORE_ARG "${EIGHTFUSES_CORE_FILES}")
add_custom_command(
  OUTPUT ${EIGHTFUSES_VERSION_CPP}
  COMMAND ${CMAKE_COMMAND} -DOUT=${EIGHTFUSES_VERSION_CPP} -DVERSION=${PROJECT_VERSION}
          -DSOURCES=${EIGHTFUSES_CORE_ARG} -P ${CMAKE_SOURCE_DIR}/cmake/version.cmake
  DEPENDS ${EIGHTFUSES_CORE_FILES} ${CMAKE_SOURCE_DIR}/cmake/version.cmake
  COMMENT "Fingerprinting src/core"
  VERBATIM)

add_library(eightfuses_net STATIC
  ${EIGHTFUSES_VERSION_CPP}
  src/net/rollback.cpp
  src/net/protocol.cpp
  src/net/session.cpp
  src/net/discovery.cpp)
target_include_directories(eightfuses_net PUBLIC src)
target_link_libraries(eightfuses_net PUBLIC eightfuses_core PRIVATE enet)
target_compile_options(eightfuses_net PRIVATE ${EIGHTFUSES_WARNINGS})

# ---- update: versions, release description, SHA-256; no SDL ----
add_library(eightfuses_update STATIC src/update/update.cpp)
target_include_directories(eightfuses_update PUBLIC src)
target_link_libraries(eightfuses_update PUBLIC nlohmann_json::nlohmann_json)
target_compile_options(eightfuses_update PRIVATE ${EIGHTFUSES_WARNINGS})

# ---- audio: music players and mixing, no SDL ----
add_library(eightfuses_audio STATIC
  src/audio/cmf_player.cpp
  src/audio/mod_player.cpp
  src/audio/mixer.cpp)
target_include_directories(eightfuses_audio PUBLIC src)
target_link_libraries(eightfuses_audio PUBLIC eightfuses_assets PRIVATE ymfm)
target_compile_options(eightfuses_audio PRIVATE ${EIGHTFUSES_WARNINGS})

# ---- game executable ----
add_executable(eightfuses
  src/app/main.cpp
  src/app/app.cpp
  src/app/menu.cpp
  src/app/net_screens.cpp
  src/app/sound.cpp
  src/app/sound_test.cpp
  src/app/updater.cpp
  src/app/win_console.cpp
  src/render/fuse_art.cpp
  src/render/text.cpp
  src/render/textures.cpp
  src/render/game_renderer.cpp
  src/input/local_input.cpp)
target_link_libraries(eightfuses PRIVATE eightfuses_core eightfuses_assets eightfuses_net eightfuses_audio eightfuses_update
                      ${EIGHTFUSES_SDL})
if(WIN32)
  target_link_libraries(eightfuses PRIVATE winhttp)
  enable_language(RC)
  target_sources(eightfuses PRIVATE res/eightfuses.rc)  # the program's icon
endif()
if(EIGHTFUSES_UPDATE_REPO)
  target_compile_definitions(eightfuses PRIVATE EIGHTFUSES_UPDATE_REPO="${EIGHTFUSES_UPDATE_REPO}")
endif()
target_compile_options(eightfuses PRIVATE ${EIGHTFUSES_WARNINGS})
# Windows: no console window next to the game (messages go to the terminal it
# was started from, if any; startup errors also show a message box)
set_target_properties(eightfuses PROPERTIES WIN32_EXECUTABLE ON)
if(EIGHTFUSES_STATIC AND NOT MSVC)
  if(WIN32)
    target_link_options(eightfuses PRIVATE -static)  # MinGW: no runtime DLLs
  else()
    target_link_options(eightfuses PRIVATE -static-libstdc++ -static-libgcc)
  endif()
endif()

# data/ is built in; the source tree's data/ is found at run time for editing
if(NOT EIGHTFUSES_STATIC AND WIN32 AND TARGET SDL3::SDL3-shared)
  add_custom_command(TARGET eightfuses POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:SDL3::SDL3-shared> $<TARGET_FILE_DIR:eightfuses>)
endif()

# writes res/eightfuses.ico; only needed after changing the icon's drawing
add_executable(make_icon EXCLUDE_FROM_ALL tools/make_icon.cpp src/render/fuse_art.cpp)
target_include_directories(make_icon PRIVATE src)

# ---- tests ----
if(EIGHTFUSES_BUILD_TESTS)
  find_package(doctest CONFIG QUIET)
  if(NOT doctest_FOUND)
    FetchContent_Declare(doctest
      URL https://github.com/doctest/doctest/archive/refs/tags/v2.4.11.tar.gz)
    set(DOCTEST_NO_INSTALL ON CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(doctest)
  endif()
  enable_testing()
  add_executable(eightfuses_tests
    tests/main.cpp
    tests/test_rng.cpp
    tests/test_arena.cpp
    tests/test_assets.cpp
    tests/test_game.cpp
    tests/test_match.cpp
    tests/test_coop.cpp
    tests/test_rollback.cpp
    tests/test_protocol.cpp
    tests/test_session.cpp
    tests/test_discovery.cpp
    tests/test_audio.cpp
    tests/test_input.cpp
    tests/test_update.cpp
    src/input/local_input.cpp)
  target_link_libraries(eightfuses_tests PRIVATE eightfuses_core eightfuses_assets eightfuses_net eightfuses_audio eightfuses_update doctest::doctest
                        ${EIGHTFUSES_SDL})
  target_compile_definitions(eightfuses_tests PRIVATE
    EIGHTFUSES_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
  add_test(NAME eightfuses_tests COMMAND eightfuses_tests)
endif()
