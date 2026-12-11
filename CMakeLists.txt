cmake_minimum_required(VERSION 3.16)
project(IDSEngine VERSION 0.1.0 LANGUAGES CXX C)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

option(IDS_BUILD_VIEWER "Build the 3D driver/instructor viewer (fetches raylib)" ON)
option(IDS_WITH_SDL "Use SDL2 for wheel/pedal/shifter input and force feedback in the viewer" ON)
option(IDS_BUILD_TESTS "Build unit/acceptance tests" ON)

# Windows: link the C/C++ runtime statically so rig PCs need no Visual C++ redistributable.
if(MSVC)
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS NOMINMAX WIN32_LEAN_AND_MEAN _USE_MATH_DEFINES)
elseif(MINGW)
  add_link_options(-static -static-libgcc -static-libstdc++)
  add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN _USE_MATH_DEFINES)
endif()

# Deterministic floating point: no fast-math, no FMA contraction differences between runs.
if(MSVC)
  add_compile_options(/W3 /fp:precise /permissive- /utf-8 /bigobj)
else()
  add_compile_options(-Wall -Wextra -ffp-contract=off)
endif()

file(GLOB IDS_CORE_SRC CONFIGURE_DEPENDS core/src/*.cpp)
add_library(idscore STATIC ${IDS_CORE_SRC})
target_include_directories(idscore PUBLIC core/include)
if(WIN32)
  target_link_libraries(idscore PUBLIC ws2_32)
endif()

add_executable(ids_headless apps/headless/main.cpp)
target_link_libraries(ids_headless PRIVATE idscore)

add_executable(ids_roadimport apps/roadimport/main.cpp)
target_link_libraries(ids_roadimport PRIVATE idscore)

if(IDS_BUILD_TESTS)
  enable_testing()
  add_executable(ids_tests tests/test_main.cpp)
  target_link_libraries(ids_tests PRIVATE idscore)
  target_compile_definitions(ids_tests PRIVATE IDS_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")
  add_test(NAME ids_tests COMMAND ids_tests)
  # instructor station protocol, step replay and trainee records
  add_executable(ids_tests_instructor tests/test_instructor.cpp)
  target_link_libraries(ids_tests_instructor PRIVATE idscore)
  target_compile_definitions(ids_tests_instructor PRIVATE IDS_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")
  add_test(NAME ids_tests_instructor COMMAND ids_tests_instructor)
  # instructor accounts, sign-off roles, syllabus rules and the shared records server
  find_package(Threads REQUIRED)
  add_executable(ids_tests_accounts tests/test_accounts.cpp)
  target_link_libraries(ids_tests_accounts PRIVATE idscore Threads::Threads)
  target_compile_definitions(ids_tests_accounts PRIVATE IDS_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")
  add_test(NAME ids_tests_accounts COMMAND ids_tests_accounts)
  # trainee dashboards and course reports
  add_executable(ids_tests_reports tests/test_reports.cpp)
  target_link_libraries(ids_tests_reports PRIVATE idscore)
  target_compile_definitions(ids_tests_reports PRIVATE IDS_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")
  add_test(NAME ids_tests_reports COMMAND ids_tests_reports)
  add_executable(ids_roadnet_tests tests/test_roadnet.cpp)
  target_link_libraries(ids_roadnet_tests PRIVATE idscore)
  target_compile_definitions(ids_roadnet_tests PRIVATE IDS_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data" IDS_TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests")
  add_test(NAME ids_roadnet_tests COMMAND ids_roadnet_tests)
  add_executable(ids_traffic_tests tests/test_traffic.cpp)
  find_package(Threads REQUIRED)
  target_link_libraries(ids_traffic_tests PRIVATE idscore Threads::Threads)
  target_compile_definitions(ids_traffic_tests PRIVATE IDS_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")
  add_test(NAME ids_traffic_tests COMMAND ids_traffic_tests)
  add_executable(ids_weather_tests tests/test_weather.cpp)
  target_link_libraries(ids_weather_tests PRIVATE idscore)
  target_compile_definitions(ids_weather_tests PRIVATE IDS_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")
  add_test(NAME ids_weather_tests COMMAND ids_weather_tests)
  # blackout driving and night-vision devices
  add_executable(ids_blackout_tests tests/test_blackout.cpp)
  target_link_libraries(ids_blackout_tests PRIVATE idscore)
  target_compile_definitions(ids_blackout_tests PRIVATE IDS_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")
  add_test(NAME ids_blackout_tests COMMAND ids_blackout_tests)
  # protected (armoured wheeled) and tracked vehicles, off-road lessons and rules
  add_executable(ids_armour_tests tests/test_armour.cpp)
  target_link_libraries(ids_armour_tests PRIVATE idscore)
  target_compile_definitions(ids_armour_tests PRIVATE IDS_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")
  add_test(NAME ids_armour_tests COMMAND ids_armour_tests)
  add_executable(ids_controls_tests tests/test_controls.cpp)
  target_link_libraries(ids_controls_tests PRIVATE idscore)
  target_compile_definitions(ids_controls_tests PRIVATE IDS_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data" IDS_TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests")
  add_test(NAME ids_controls_tests COMMAND ids_controls_tests)
  # optional BeamNG.tech bridge, against a mock BeamNG.tech server (no BeamNG needed)
  add_executable(ids_beamng_tests tests/test_beamng.cpp)
  target_link_libraries(ids_beamng_tests PRIVATE idscore Threads::Threads)
  target_compile_definitions(ids_beamng_tests PRIVATE IDS_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")
  add_test(NAME ids_beamng_tests COMMAND ids_beamng_tests)
  add_executable(ids_articulated_tests tests/test_articulated.cpp)
  target_link_libraries(ids_articulated_tests PRIVATE idscore Threads::Threads)
  target_compile_definitions(ids_articulated_tests PRIVATE IDS_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")
  add_test(NAME ids_articulated_tests COMMAND ids_articulated_tests)
endif()

# trainee records command-line tool (import, list, export, verify)
add_executable(ids_records apps/records/main.cpp)
target_link_libraries(ids_records PRIVATE idscore)
# shared records server for several instructor stations (TCP 9300)
add_executable(ids_records_server apps/records_server/main.cpp)
target_link_libraries(ids_records_server PRIVATE idscore)

if(IDS_BUILD_VIEWER)
  include(FetchContent)
  set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(BUILD_GAMES OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(raylib
    GIT_REPOSITORY https://github.com/raysan5/raylib.git
    GIT_TAG 5.5
    GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(raylib)
  add_executable(ids_viewer apps/viewer/main.cpp apps/viewer/devices.cpp apps/viewer/roads_render.cpp
                            apps/viewer/render_fx.cpp apps/viewer/vehicle_model.cpp apps/viewer/weather_fx.cpp
                            apps/viewer/nightvision_fx.cpp)
  target_link_libraries(ids_viewer PRIVATE idscore raylib)
  if(IDS_WITH_SDL)
    find_package(SDL2 QUIET)
    # Windows has no system SDL2: build it from source (static) so wheels/pedals/shifters and
    # force feedback work out of the box. Linux keeps using the distro package.
    if(WIN32)
      set(_ids_fetch_sdl_default ON)
    else()
      set(_ids_fetch_sdl_default OFF)
    endif()
    option(IDS_FETCH_SDL2 "Fetch and build SDL2 statically when no system SDL2 is found" ${_ids_fetch_sdl_default})
    if(NOT SDL2_FOUND AND IDS_FETCH_SDL2)
      set(SDL_SHARED OFF CACHE BOOL "" FORCE)
      set(SDL_STATIC ON CACHE BOOL "" FORCE)
      set(SDL_TEST OFF CACHE BOOL "" FORCE)
      # Only the joystick/haptic parts are used. SDL's Direct3D renderer defines MatrixIdentity/
      # MatrixMultiply, which collide with raylib's at link time, so leave it out.
      set(SDL_RENDER_D3D OFF CACHE BOOL "" FORCE)
      set(SDL2_DISABLE_INSTALL ON CACHE BOOL "" FORCE)
      set(SDL2_DISABLE_UNINSTALL ON CACHE BOOL "" FORCE)
      FetchContent_Declare(SDL2
        GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
        GIT_TAG release-2.30.10
        GIT_SHALLOW TRUE)
      FetchContent_MakeAvailable(SDL2)
      target_compile_definitions(ids_viewer PRIVATE IDS_HAVE_SDL=1)
      target_link_libraries(ids_viewer PRIVATE SDL2::SDL2-static)
    elseif(SDL2_FOUND)
      target_compile_definitions(ids_viewer PRIVATE IDS_HAVE_SDL=1)
      if(TARGET SDL2::SDL2)
        target_link_libraries(ids_viewer PRIVATE SDL2::SDL2)
      else()
        target_include_directories(ids_viewer PRIVATE ${SDL2_INCLUDE_DIRS})
        target_link_libraries(ids_viewer PRIVATE ${SDL2_LIBRARIES})
      endif()
    else()
      message(WARNING "SDL2 not found: viewer falls back to keyboard/raylib gamepad input without force feedback")
    endif()
  endif()

  # Graphical instructor station (raygui immediate-mode widgets, header only, zlib licence)
  option(IDS_BUILD_INSTRUCTOR "Build the graphical instructor station (fetches raygui)" ON)
  if(IDS_BUILD_INSTRUCTOR)
    FetchContent_Declare(raygui
      GIT_REPOSITORY https://github.com/raysan5/raygui.git
      GIT_TAG 4.0
      GIT_SHALLOW TRUE)
    FetchContent_GetProperties(raygui)
    if(NOT raygui_POPULATED)
      FetchContent_Populate(raygui)
    endif()
    add_executable(ids_instructor apps/instructor/main.cpp apps/instructor/station_link.cpp)
    target_include_directories(ids_instructor SYSTEM PRIVATE ${raygui_SOURCE_DIR}/src)
    target_link_libraries(ids_instructor PRIVATE idscore raylib)
  endif()

  # Road Studio: import/draw roads, build maps, create route lessons (uses raygui too)
  option(IDS_BUILD_ROADSTUDIO "Build the Road Studio (fetches raygui)" ON)
  if(IDS_BUILD_ROADSTUDIO)
    FetchContent_Declare(raygui
      GIT_REPOSITORY https://github.com/raysan5/raygui.git
      GIT_TAG 4.0
      GIT_SHALLOW TRUE)
    FetchContent_GetProperties(raygui)
    if(NOT raygui_POPULATED)
      FetchContent_Populate(raygui)
    endif()
    add_executable(ids_roadstudio apps/roadstudio/main.cpp)
    target_include_directories(ids_roadstudio SYSTEM PRIVATE ${raygui_SOURCE_DIR}/src)
    target_link_libraries(ids_roadstudio PRIVATE idscore raylib)
  endif()
endif()

# ---------------------------------------------------------------------------------------------
# Install layout (also the Windows installer staging layout, see packaging/windows/ids.nsi).
# Programs sit next to data/ because every app resolves data/, records/ and sessions/ relative to
# its working directory. Components: core (data + docs), station, instructor, roadtools.
set(IDS_INSTALL_BINDIR "." CACHE STRING "Install folder for the programs, relative to the prefix")
install(DIRECTORY data/ DESTINATION data COMPONENT core)
install(DIRECTORY docs/ DESTINATION docs COMPONENT core)
install(FILES README.md DESTINATION . COMPONENT core)
install(TARGETS ids_headless RUNTIME DESTINATION ${IDS_INSTALL_BINDIR} COMPONENT station)
if(WIN32)
  install(FILES packaging/windows/ids_shared.cmd packaging/windows/shared_drive.txt
          DESTINATION ${IDS_INSTALL_BINDIR} COMPONENT station)
endif()
install(TARGETS ids_records ids_records_server RUNTIME DESTINATION ${IDS_INSTALL_BINDIR} COMPONENT instructor)
install(TARGETS ids_roadimport RUNTIME DESTINATION ${IDS_INSTALL_BINDIR} COMPONENT roadtools)
if(TARGET ids_viewer)
  install(TARGETS ids_viewer RUNTIME DESTINATION ${IDS_INSTALL_BINDIR} COMPONENT station)
endif()
if(TARGET ids_instructor)
  install(TARGETS ids_instructor RUNTIME DESTINATION ${IDS_INSTALL_BINDIR} COMPONENT instructor)
  if(WIN32)
    install(FILES packaging/windows/ids_instructor_start.cmd packaging/windows/stations.txt
            DESTINATION ${IDS_INSTALL_BINDIR} COMPONENT instructor)
  endif()
endif()
if(TARGET ids_roadstudio)
  install(TARGETS ids_roadstudio RUNTIME DESTINATION ${IDS_INSTALL_BINDIR} COMPONENT roadtools)
endif()
install(DIRECTORY tools/ DESTINATION tools COMPONENT roadtools)
