cmake_minimum_required(VERSION 3.25)
project(Diskus VERSION 0.1.0 LANGUAGES C CXX OBJC OBJCXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OBJCXX_STANDARD 20)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_OSX_DEPLOYMENT_TARGET 13.0)
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)

set(WARN -Wall -Wextra -Wno-unused-parameter)

# ---- core: pure C++, no UI -------------------------------------------------
add_library(fsz_core STATIC
  src/core/tree.cpp
  src/core/categories.cpp
  src/core/scanner.cpp
  src/core/treemap.cpp
  src/core/cleanup.cpp
  src/core/duplicates.cpp
  src/core/snapshot.cpp
  src/core/insights.cpp
)
target_include_directories(fsz_core PUBLIC src/core third_party/xxhash)
target_compile_options(fsz_core PRIVATE ${WARN})
find_package(Threads REQUIRED)
target_link_libraries(fsz_core PUBLIC Threads::Threads)

# ---- CLI: benchmark and cross-check against du -----------------------------
add_executable(fsz-cli tools/fsz_cli.cpp)
target_link_libraries(fsz-cli PRIVATE fsz_core)
target_compile_options(fsz-cli PRIVATE ${WARN})

# ---- tests -----------------------------------------------------------------
enable_testing()
add_executable(fsz-tests tests/core_tests.cpp)
target_link_libraries(fsz-tests PRIVATE fsz_core)
add_test(NAME core COMMAND fsz-tests)

# ---- app -------------------------------------------------------------------
option(FSZ_BUILD_APP "Build the macOS app" ON)
if(FSZ_BUILD_APP)
set(IMGUI third_party/imgui)
add_library(imgui STATIC
  ${IMGUI}/imgui.cpp ${IMGUI}/imgui_draw.cpp ${IMGUI}/imgui_tables.cpp ${IMGUI}/imgui_widgets.cpp
  ${IMGUI}/backends/imgui_impl_metal.mm ${IMGUI}/backends/imgui_impl_osx.mm)
target_include_directories(imgui PUBLIC ${IMGUI} ${IMGUI}/backends)
target_compile_options(imgui PRIVATE -fobjc-arc)
target_compile_definitions(imgui PUBLIC IMGUI_DISABLE_OBSOLETE_FUNCTIONS)

add_executable(Diskus MACOSX_BUNDLE
  src/app/main.mm
  src/app/ui.cpp
  src/app/skin.cpp
  src/app/views.cpp
  src/platform/mac.mm
)
if(EXISTS ${CMAKE_SOURCE_DIR}/resources/AppIcon.icns)
  target_sources(Diskus PRIVATE resources/AppIcon.icns)
  set_source_files_properties(resources/AppIcon.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
endif()
target_include_directories(Diskus PRIVATE src)
target_compile_options(Diskus PRIVATE ${WARN})
set_source_files_properties(src/app/main.mm src/platform/mac.mm PROPERTIES COMPILE_OPTIONS -fobjc-arc)
target_link_libraries(Diskus PRIVATE fsz_core imgui
  "-framework Cocoa" "-framework Metal" "-framework MetalKit" "-framework QuartzCore"
  "-framework GameController" "-framework UniformTypeIdentifiers" "-framework Carbon" "-framework ImageIO")
set_target_properties(Diskus PROPERTIES
  MACOSX_BUNDLE_INFO_PLIST ${CMAKE_SOURCE_DIR}/resources/Info.plist.in
  MACOSX_BUNDLE_BUNDLE_NAME Diskus
  MACOSX_BUNDLE_GUI_IDENTIFIER com.orcnd.diskus
  MACOSX_BUNDLE_ICON_FILE AppIcon
  MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
  MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION})
endif()
