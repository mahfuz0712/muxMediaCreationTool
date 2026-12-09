cmake_minimum_required(VERSION 3.24)
project(MuxMediaCreationTool VERSION 0.3.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTORCC ON)
find_package(Qt6 6.4 REQUIRED COMPONENTS Widgets Concurrent)
if(WIN32)
  set(MUX_DIST_DIR "${CMAKE_SOURCE_DIR}/dist/windows")
elseif(APPLE)
  set(MUX_DIST_DIR "${CMAKE_SOURCE_DIR}/dist/mac")
else()
  set(MUX_DIST_DIR "${CMAKE_SOURCE_DIR}/dist/linux")
endif()
add_library(MuxMediaCore STATIC src/core/MediaDevice.cpp src/core/MediaDevice.h src/core/MediaEngine.cpp src/core/MediaEngine.h)
target_link_libraries(MuxMediaCore PUBLIC Qt6::Core)
target_include_directories(MuxMediaCore PUBLIC "${CMAKE_SOURCE_DIR}/src/core")
add_executable(MuxMediaCreationTool src/main.cpp src/MainWindow.cpp src/MainWindow.h src/ui/mux.qrc)
target_link_libraries(MuxMediaCreationTool PRIVATE Qt6::Widgets Qt6::Concurrent MuxMediaCore)
target_include_directories(MuxMediaCreationTool PRIVATE "${CMAKE_SOURCE_DIR}/src")
set_target_properties(MuxMediaCreationTool PROPERTIES
  OUTPUT_NAME "MuxMediaCreationTool"
  RUNTIME_OUTPUT_DIRECTORY "${MUX_DIST_DIR}"
  RUNTIME_OUTPUT_DIRECTORY_DEBUG "${MUX_DIST_DIR}"
  RUNTIME_OUTPUT_DIRECTORY_RELEASE "${MUX_DIST_DIR}"
  MACOSX_BUNDLE TRUE
  MACOSX_BUNDLE_GUI_IDENTIFIER "org.muxos.mediacreationtool"
  MACOSX_BUNDLE_BUNDLE_NAME "MUX Media Creation Tool"
)
if(WIN32)
  set_target_properties(MuxMediaCreationTool PROPERTIES WIN32_EXECUTABLE TRUE)
endif()
include(CTest)
if(BUILD_TESTING)
  find_package(Qt6 6.4 REQUIRED COMPONENTS Test)
  add_executable(MuxMediaCoreTests tests/MediaEngineTests.cpp)
  target_link_libraries(MuxMediaCoreTests PRIVATE MuxMediaCore Qt6::Test)
  add_test(NAME MuxMediaCoreTests COMMAND MuxMediaCoreTests)
endif()
install(TARGETS MuxMediaCreationTool BUNDLE DESTINATION . RUNTIME DESTINATION .)
