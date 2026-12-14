cmake_minimum_required(VERSION 3.21)

project(mamPod
  VERSION 0.1.15
  DESCRIPTION "Free and open-source iPod manager"
  LANGUAGES C CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# --- libgpod (Strawberry fork, git submodule) --------------------------------
# Windows portability fixes live in patches/ (to be offered upstream) and are
# applied to the submodule's working tree once, at configure time.
set(LIBGPOD_DIR ${CMAKE_SOURCE_DIR}/third_party/libgpod)
if(NOT EXISTS ${LIBGPOD_DIR}/CMakeLists.txt)
  message(FATAL_ERROR "libgpod submodule missing. Run: git submodule update --init")
endif()
find_package(Git REQUIRED)
file(GLOB LIBGPOD_PATCHES ${CMAKE_SOURCE_DIR}/patches/libgpod/*.patch)
list(SORT LIBGPOD_PATCHES)
foreach(patch IN LISTS LIBGPOD_PATCHES)
  execute_process(
    COMMAND ${GIT_EXECUTABLE} apply --reverse --check --ignore-whitespace ${patch}
    WORKING_DIRECTORY ${LIBGPOD_DIR} RESULT_VARIABLE already_applied OUTPUT_QUIET ERROR_QUIET)
  if(NOT already_applied EQUAL 0)
    execute_process(
      COMMAND ${GIT_EXECUTABLE} apply --ignore-whitespace ${patch}
      WORKING_DIRECTORY ${LIBGPOD_DIR} RESULT_VARIABLE apply_failed)
    if(apply_failed)
      message(FATAL_ERROR "Failed to apply ${patch} to libgpod")
    endif()
    message(STATUS "Applied ${patch}")
  endif()
endforeach()

# The fork declares cmake_minimum_required(VERSION 3.0), which CMake 4 rejects
# unless a policy floor is supplied.
set(CMAKE_POLICY_VERSION_MINIMUM 3.10)
add_subdirectory(${LIBGPOD_DIR} EXCLUDE_FROM_ALL)
unset(CMAKE_POLICY_VERSION_MINIMUM)

find_package(PkgConfig REQUIRED)
pkg_check_modules(GLIB REQUIRED IMPORTED_TARGET glib-2.0 gobject-2.0)

# The fork's build never enables libxml2, which silently turns libgpod's
# SysInfoExtended (device information) parser into a stub. Without it libgpod
# cannot identify many iPods or pick the right artwork formats.
pkg_check_modules(LIBXML2 REQUIRED IMPORTED_TARGET libxml-2.0)
target_compile_definitions(gpod PRIVATE HAVE_LIBXML)
target_link_libraries(gpod PRIVATE PkgConfig::LIBXML2)

add_library(mampod_gpod INTERFACE)
# itdb.h includes the generated config.h, so its build directory is needed too.
target_include_directories(mampod_gpod INTERFACE
  ${CMAKE_SOURCE_DIR}/third_party/libgpod/src
  ${CMAKE_BINARY_DIR}/third_party/libgpod
)
target_link_libraries(mampod_gpod INTERFACE gpod PkgConfig::GLIB)

pkg_check_modules(GDK_PIXBUF REQUIRED IMPORTED_TARGET gdk-pixbuf-2.0)
pkg_check_modules(TAGLIB REQUIRED IMPORTED_TARGET taglib>=2.2)
pkg_check_modules(CHROMAPRINT REQUIRED IMPORTED_TARGET libchromaprint)
set(MAMPOD_ACOUSTID_KEY "" CACHE STRING "AcoustID application key for Identify by Sound")

# --- Qt ----------------------------------------------------------------------
find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Widgets Concurrent Multimedia Sql Network)

set(MAMPOD_PLATFORM_SOURCES
  $<IF:$<PLATFORM_ID:Windows>,src/device/SysInfoReader_win.cpp,src/device/SysInfoReader_stub.cpp>
  $<IF:$<PLATFORM_ID:Windows>,src/device/Ejector_win.cpp,src/device/Ejector_stub.cpp>
  $<IF:$<PLATFORM_ID:Windows>,src/device/MacIpodDetector_win.cpp,src/device/MacIpodDetector_stub.cpp>
  $<IF:$<PLATFORM_ID:Windows>,src/device/SpeechSynthesizer_win.cpp,src/device/SpeechSynthesizer_stub.cpp>
)

# --- Core: device access, library data, media (no UI) -------------------------
add_library(mampod_core STATIC
  src/device/BackupManager.cpp
  src/device/BackupManager.h
  src/device/ChangeSet.h
  src/device/DeviceInfoCache.cpp
  src/device/DeviceInfoCache.h
  src/device/DeviceSession.cpp
  src/device/DeviceSession.h
  src/device/DeviceWatcher.cpp
  src/device/DeviceWatcher.h
  src/device/Ejector.h
  src/device/IpodDatabase.cpp
  src/device/IpodDatabase.h
  src/device/MacIpodDetector.h
  src/device/ShuffleDatabase.cpp
  src/device/ShuffleDatabase.h
  src/device/SpeechSynthesizer.h
  src/device/SysInfoReader.cpp
  src/device/SysInfoReader.h
  src/library/Exporter.cpp
  src/library/Exporter.h
  src/library/LibraryDatabase.cpp
  src/library/LibraryOrganizer.cpp
  src/library/LibraryDatabase.h
  src/library/SyncPlan.cpp
  src/library/SyncPlan.h
  src/library/ArtworkLookup.cpp
  src/library/AcoustIdLookup.cpp
  src/library/AlbumInfoLookup.cpp
  src/library/UpdateChecker.cpp
  src/library/UpdateChecker.h
  src/library/MusicBrainz.cpp
  src/library/LibrarySession.cpp
  src/library/LibrarySession.h
  src/library/LibraryImport.cpp
  src/library/LibraryImport.h
  src/library/SmartRules.cpp
  src/library/SmartEval.cpp
  src/device/SmartGpod.cpp
  src/library/AlbumGroups.cpp
  src/library/AlbumGroups.h
  src/library/Track.cpp
  src/library/Track.h
  src/media/ConversionCache.cpp
  src/media/ConversionCache.h
  src/media/AudioFingerprint.cpp
  src/media/CpuInfo.cpp
  src/media/CpuInfo.h
  src/media/TagReader.cpp
  src/media/TagReader.h
  src/media/TagWriter.cpp
  src/media/TagWriter.h
  src/media/Transcoder.cpp
  src/media/Transcoder.h
  ${MAMPOD_PLATFORM_SOURCES}
)
set_target_properties(mampod_core PROPERTIES AUTOMOC ON)
target_include_directories(mampod_core PUBLIC src)
target_compile_definitions(mampod_core PUBLIC
  MAMPOD_VERSION="${PROJECT_VERSION}"
  QT_NO_KEYWORDS  # GLib headers use "signals" as an identifier
)
target_link_libraries(mampod_core PUBLIC Qt6::Core Qt6::Gui Qt6::Sql Qt6::Concurrent Qt6::Network mampod_gpod PkgConfig::GDK_PIXBUF PkgConfig::TAGLIB)
target_link_libraries(mampod_core PRIVATE PkgConfig::CHROMAPRINT)
# Keep the application key out of other targets' compiler command lines.
set_source_files_properties(src/library/AcoustIdLookup.cpp PROPERTIES
  COMPILE_DEFINITIONS "MAMPOD_ACOUSTID_KEY=\"${MAMPOD_ACOUSTID_KEY}\"")
if(WIN32)
  target_link_libraries(mampod_core PUBLIC setupapi cfgmgr32 sapi ole32)
endif()

# --- UI (a library so the tests can drive it too) ------------------------------
add_library(mampod_ui STATIC
  src/app/BackupsDialog.cpp
  src/app/BackupsDialog.h
  src/app/BrowseSettings.cpp
  src/app/BrowseSettings.h
  src/app/DeviceSummaryPage.cpp
  src/app/DeviceSummaryPage.h
  src/app/MainWindow.cpp
  src/app/MainWindow.h
  src/app/AlbumInfoDialog.cpp
  src/app/AlbumInfoDialog.h
  src/app/IdentifySongsDialog.cpp
  src/app/IdentifySongsDialog.h
  src/app/ArtworkDialog.cpp
  src/app/ArtworkDialog.h
  src/app/AlbumDetailWidget.cpp
  src/app/AlbumDetailWidget.h
  src/app/AlbumCategoryPage.cpp
  src/app/AlbumCategoryPage.h
  src/app/AlbumGridView.cpp
  src/app/AlbumGridView.h
  src/app/CoverCache.cpp
  src/app/CoverCache.h
  src/app/SmartPlaylistDialog.cpp
  src/app/SmartPlaylistDialog.h
  src/app/SyncDialogs.cpp
  src/app/SyncDialogs.h
  src/app/LineIcons.cpp
  src/app/Theme.cpp
  src/app/ThemeRefresh.cpp
  src/app/NowPlayingBar.cpp
  src/app/NowPlayingBar.h
  src/app/PlaylistSidebar.cpp
  src/app/PlaylistSidebar.h
  src/app/Preferences.cpp
  src/app/Preferences.h
  src/app/TrackEditDialog.cpp
  src/app/TrackEditDialog.h
  src/app/TrackTableView.cpp
  src/app/TrackTableView.h
  src/library/TrackFilterProxy.cpp
  src/library/TrackFilterProxy.h
  src/library/TrackTableModel.cpp
  src/library/TrackTableModel.h
)
set_target_properties(mampod_ui PROPERTIES AUTOMOC ON)
target_link_libraries(mampod_ui PUBLIC mampod_core Qt6::Widgets Qt6::Concurrent Qt6::Multimedia)

# --- mamPod application ---------------------------------------------------------
qt_add_executable(mampod WIN32 src/main.cpp)
set_target_properties(mampod PROPERTIES OUTPUT_NAME "mamPod")
target_link_libraries(mampod PRIVATE mampod_ui)

# App icon: in the window (Qt resource) and, on Windows, in the .exe itself.
qt_add_resources(mampod "app_icon" PREFIX "/icons" BASE resources/icons FILES
  resources/icons/mamPod-16.png
  resources/icons/mamPod-32.png
  resources/icons/mamPod-48.png
  resources/icons/mamPod-64.png
  resources/icons/mamPod-128.png
  resources/icons/mamPod-256.png)
if(WIN32)
  enable_language(RC)
  set(MAMPOD_ICON_FILE "${CMAKE_CURRENT_SOURCE_DIR}/resources/icons/mamPod.ico")
  configure_file(resources/mamPod.rc.in "${CMAKE_CURRENT_BINARY_DIR}/mamPod.rc" @ONLY)
  target_sources(mampod PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/mamPod.rc")
endif()

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  foreach(target mampod mampod_core mampod_ui)
    target_compile_options(${target} PRIVATE -Wall -Wextra)
  endforeach()
endif()

# --- Tests ------------------------------------------------------------------------
option(MAMPOD_BUILD_TESTS "Build the automated tests" ON)
if(MAMPOD_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()

# Developer tool: creates a fake iPod folder for testing without hardware.
add_executable(make_test_ipod EXCLUDE_FROM_ALL tools/make_test_ipod.cpp)
target_link_libraries(make_test_ipod PRIVATE mampod_gpod)

# Developer tool: prints the device information read from a connected iPod.
add_executable(sysinfo_dump EXCLUDE_FROM_ALL tools/sysinfo_dump.cpp)
target_link_libraries(sysinfo_dump PRIVATE mampod_core)

# Developer tool: checks that libgpod reproduces the hash58 checksum of an
# existing iTunesDB for a connected iPod (read-only).
add_executable(verify_hash EXCLUDE_FROM_ALL tools/verify_hash.cpp)
target_link_libraries(verify_hash PRIVATE mampod_core)

# Developer tool: checks that playback works through Qt Multimedia.
add_executable(play_test EXCLUDE_FROM_ALL tools/play_test.cpp)
target_link_libraries(play_test PRIVATE Qt6::Widgets Qt6::Multimedia)

# Developer tool: runs DeviceSession operations from the command line, for
# testing writes against fake iPods and copies of real databases.
add_executable(mampod_cli EXCLUDE_FROM_ALL tools/mampod_cli.cpp)
target_link_libraries(mampod_cli PRIVATE mampod_core)

install(TARGETS mampod gpod RUNTIME DESTINATION .)
