cmake_minimum_required(VERSION 3.24)
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/metadata.json" MUX_META)
string(JSON MUX_VERSION GET "${MUX_META}" version)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/metadata.json")
project(MuxMediaCreationTool VERSION ${MUX_VERSION} LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTORCC ON)
find_package(Qt6 6.4 REQUIRED COMPONENTS Widgets Concurrent Network)
if(APPLE)
  message(FATAL_ERROR "Unsupported platform. MUX Media Creation Tool supports Windows and Linux only.")
elseif(WIN32)
  set(MUX_DIST_DIR "${CMAKE_SOURCE_DIR}/dist/windows")
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  set(MUX_DIST_DIR "${CMAKE_SOURCE_DIR}/dist/linux")
else()
  message(FATAL_ERROR "Unsupported platform. MUX Media Creation Tool supports Windows and Linux only.")
endif()
# Write engine: std-only (no Qt) so it is unit-testable and usable from the privileged helper.
add_library(MuxWriteEngine STATIC
  src/core/write/Sha256.cpp src/core/write/Sha256.h
  src/core/write/WriteTypes.h src/core/write/BlockDevice.h
  src/core/write/WriteEngine.cpp src/core/write/WriteEngine.h
  src/core/write/DeviceSafety.cpp src/core/write/DeviceSafety.h)
if(UNIX)
  target_sources(MuxWriteEngine PRIVATE src/core/write/PosixBlockDevice.cpp src/core/write/PosixBlockDevice.h
    src/core/write/LinuxDeviceProbe.cpp src/core/write/LinuxDeviceProbe.h)
endif()
if(WIN32)
  target_sources(MuxWriteEngine PRIVATE src/core/write/WinBlockDevice.cpp src/core/write/WinBlockDevice.h
    src/core/write/WinDeviceProbe.cpp src/core/write/WinDeviceProbe.h)
endif()
target_include_directories(MuxWriteEngine PUBLIC "${CMAKE_SOURCE_DIR}/src/core/write")
target_compile_features(MuxWriteEngine PUBLIC cxx_std_20)

add_library(MuxMediaCore STATIC src/core/MediaDevice.cpp src/core/MediaDevice.h src/core/MediaEngine.cpp src/core/MediaEngine.h
  src/core/ReleaseInfo.cpp src/core/ReleaseInfo.h src/core/ReleaseConfig.h)
target_link_libraries(MuxMediaCore PUBLIC Qt6::Core MuxWriteEngine)
target_include_directories(MuxMediaCore PUBLIC "${CMAKE_SOURCE_DIR}/src/core")
add_executable(MuxMediaCreationTool src/main.cpp src/MainWindow.cpp src/MainWindow.h src/WriteSession.cpp src/WriteSession.h
  src/ImageDownloader.cpp src/ImageDownloader.h src/ui/mux.qrc)
target_compile_definitions(MuxMediaCreationTool PRIVATE MUX_TOOL_VERSION="${MUX_VERSION}")
target_link_libraries(MuxMediaCreationTool PRIVATE Qt6::Widgets Qt6::Concurrent Qt6::Network MuxMediaCore)
target_include_directories(MuxMediaCreationTool PRIVATE "${CMAKE_SOURCE_DIR}/src")
set_target_properties(MuxMediaCreationTool PROPERTIES
  OUTPUT_NAME "MuxMediaCreationTool"
  RUNTIME_OUTPUT_DIRECTORY "${MUX_DIST_DIR}"
  RUNTIME_OUTPUT_DIRECTORY_DEBUG "${MUX_DIST_DIR}"
  RUNTIME_OUTPUT_DIRECTORY_RELEASE "${MUX_DIST_DIR}"
)
if(WIN32)
  set_target_properties(MuxMediaCreationTool PROPERTIES WIN32_EXECUTABLE TRUE)
endif()
# Privileged helper (Linux). Production build contains no test-device code path.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  add_executable(mux-write-helper src/helper/mux-write-helper.cpp)
  target_link_libraries(mux-write-helper PRIVATE MuxMediaCore MuxWriteEngine)
  set_target_properties(mux-write-helper PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${MUX_DIST_DIR}")
endif()

# Privileged helper (Windows): started elevated through ShellExecuteEx("runas").
if(WIN32)
  add_executable(mux-write-helper src/helper/mux-write-helper-win.cpp)
  target_link_libraries(mux-write-helper PRIVATE MuxMediaCore MuxWriteEngine shell32)
  target_include_directories(mux-write-helper PRIVATE "${CMAKE_SOURCE_DIR}/src/core")
  set_target_properties(mux-write-helper PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${MUX_DIST_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${MUX_DIST_DIR}" RUNTIME_OUTPUT_DIRECTORY_RELEASE "${MUX_DIST_DIR}")
  # Test-mode helper (CI only): --allow-virtual lets a VHD stand in for a USB stick. Never installed or shipped.
  add_executable(mux-write-helper-testmode src/helper/mux-write-helper-win.cpp)
  target_compile_definitions(mux-write-helper-testmode PRIVATE MUX_HELPER_TEST_MODE=1)
  target_link_libraries(mux-write-helper-testmode PRIVATE MuxMediaCore MuxWriteEngine shell32)
  set_target_properties(mux-write-helper-testmode PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/testbin"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}/testbin" RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/testbin")
endif()

include(CTest)
if(BUILD_TESTING)
  find_package(Qt6 6.4 REQUIRED COMPONENTS Test)
  add_executable(MuxMediaCoreTests tests/MediaEngineTests.cpp)
  target_link_libraries(MuxMediaCoreTests PRIVATE MuxMediaCore Qt6::Test)
  add_test(NAME MuxMediaCoreTests COMMAND MuxMediaCoreTests)
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # Test-mode helper: accepts --test-device. Never installed, never shipped, refuses to run under pkexec.
    add_executable(mux-write-helper-testmode src/helper/mux-write-helper.cpp)
    target_compile_definitions(mux-write-helper-testmode PRIVATE MUX_HELPER_TEST_MODE=1)
    target_link_libraries(mux-write-helper-testmode PRIVATE MuxMediaCore MuxWriteEngine)
    set_target_properties(mux-write-helper-testmode PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/testbin")
    add_executable(MuxLinuxBackendTests tests/LinuxBackendTests.cpp)
    target_link_libraries(MuxLinuxBackendTests PRIVATE MuxMediaCore MuxWriteEngine Qt6::Test)
    target_include_directories(MuxLinuxBackendTests PRIVATE tests)
    target_compile_definitions(MuxLinuxBackendTests PRIVATE MUX_TEST_HELPER="$<TARGET_FILE:mux-write-helper-testmode>"
      MUX_PROD_HELPER="$<TARGET_FILE:mux-write-helper>")
    add_dependencies(MuxLinuxBackendTests mux-write-helper-testmode mux-write-helper)
    add_test(NAME MuxLinuxBackendTests COMMAND MuxLinuxBackendTests)
  endif()
  if(WIN32)
    # Drives the real GUI-side WriteSession (ShellExecuteEx runas + named pipe + JSON protocol) against the test-mode helper on a VHD.
    add_executable(MuxWinSessionTest tests/windows/WinSessionTest.cpp src/WriteSession.cpp src/WriteSession.h)
    target_compile_definitions(MuxWinSessionTest PRIVATE MUX_WRITE_SESSION_TEST=1)
    target_link_libraries(MuxWinSessionTest PRIVATE Qt6::Core Qt6::Network MuxMediaCore MuxWriteEngine shell32)
    target_include_directories(MuxWinSessionTest PRIVATE "${CMAKE_SOURCE_DIR}/src")
    set_target_properties(MuxWinSessionTest PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/testbin"
      RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}/testbin" RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/testbin")
    add_dependencies(MuxWinSessionTest mux-write-helper-testmode)
  endif()
  add_executable(MuxReleaseInfoTests tests/ReleaseInfoTests.cpp)
  target_link_libraries(MuxReleaseInfoTests PRIVATE MuxMediaCore Qt6::Test)
  add_test(NAME MuxReleaseInfoTests COMMAND MuxReleaseInfoTests)
  foreach(t WriteEngineTests DeviceSafetyTests)
    add_executable(Mux${t} tests/${t}.cpp)
    target_link_libraries(Mux${t} PRIVATE MuxWriteEngine Qt6::Test)
    target_include_directories(Mux${t} PRIVATE tests)
    add_test(NAME Mux${t} COMMAND Mux${t})
  endforeach()
endif()
if(WIN32)
  install(TARGETS MuxMediaCreationTool RUNTIME DESTINATION .)
  install(TARGETS mux-write-helper RUNTIME DESTINATION .)
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  include(GNUInstallDirs)
  install(TARGETS MuxMediaCreationTool RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
  install(FILES packaging/linux/mux-media-creation-tool.desktop DESTINATION "${CMAKE_INSTALL_DATADIR}/applications")
  install(TARGETS mux-write-helper RUNTIME DESTINATION "${CMAKE_INSTALL_LIBEXECDIR}/mux-media-creation-tool")
  install(FILES data/linux/org.muxos.mediatool.write.policy DESTINATION "${CMAKE_INSTALL_DATADIR}/polkit-1/actions")
endif()
