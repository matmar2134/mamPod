find_package(Qt6 REQUIRED COMPONENTS Test)

# Helpers that build fake iPods and test audio.
add_library(mampod_testsupport STATIC FakeIpod.cpp FakeIpod.h)
target_link_libraries(mampod_testsupport PUBLIC mampod_core Qt6::Test)
target_include_directories(mampod_testsupport PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

add_executable(tst_core tst_core.cpp)
set_target_properties(tst_core PROPERTIES AUTOMOC ON)
target_link_libraries(tst_core PRIVATE mampod_testsupport)

add_executable(tst_ui tst_ui.cpp)
set_target_properties(tst_ui PROPERTIES AUTOMOC ON)
target_link_libraries(tst_ui PRIVATE mampod_testsupport mampod_ui)

# "-o -,txt" makes QtTest print results even when its output is piped (CI).
add_test(NAME core COMMAND tst_core -o -,txt)
add_test(NAME ui COMMAND tst_ui -o -,txt)

# libgpod is a DLL in the build tree; tests must find it. Backups and settings
# stay inside the build directory, and real iPods are never used.
foreach(test core ui)
  set_tests_properties(${test} PROPERTIES
    TIMEOUT 300
    ENVIRONMENT_MODIFICATION
      "PATH=path_list_prepend:$<TARGET_FILE_DIR:gpod>;QT_QPA_PLATFORM=set:offscreen;MAMPOD_NO_DEVICE_WATCH=set:1;MAMPOD_DATA_DIR=set:${CMAKE_CURRENT_BINARY_DIR}/test-data"
  )
endforeach()
