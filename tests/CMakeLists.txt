find_package(Qt6 REQUIRED COMPONENTS Test)

# Helpers that build fake iPods and test audio.
add_library(mampod_testsupport STATIC FakeIpod.cpp FakeIpod.h)
target_link_libraries(mampod_testsupport PUBLIC mampod_core Qt6::Test)
target_include_directories(mampod_testsupport PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

add_executable(tst_core tst_core.cpp)
set_target_properties(tst_core PROPERTIES AUTOMOC ON)
target_link_libraries(tst_core PRIVATE mampod_testsupport)

add_executable(tst_library tst_library.cpp)
set_target_properties(tst_library PROPERTIES AUTOMOC ON)
target_link_libraries(tst_library PRIVATE mampod_testsupport)

add_executable(tst_artworklookup tst_artworklookup.cpp)
set_target_properties(tst_artworklookup PROPERTIES AUTOMOC ON)
target_link_libraries(tst_artworklookup PRIVATE mampod_testsupport mampod_ui)

add_executable(tst_albuminfo tst_albuminfo.cpp)
set_target_properties(tst_albuminfo PROPERTIES AUTOMOC ON)
target_link_libraries(tst_albuminfo PRIVATE mampod_testsupport)

add_executable(tst_acoustid tst_acoustid.cpp)
set_target_properties(tst_acoustid PROPERTIES AUTOMOC ON)
target_link_libraries(tst_acoustid PRIVATE mampod_testsupport)

add_executable(tst_ui tst_ui.cpp)
set_target_properties(tst_ui PROPERTIES AUTOMOC ON)
target_link_libraries(tst_ui PRIVATE mampod_testsupport mampod_ui)

add_executable(tst_albumgrid tst_albumgrid.cpp)
set_target_properties(tst_albumgrid PROPERTIES AUTOMOC ON)
target_link_libraries(tst_albumgrid PRIVATE mampod_testsupport mampod_ui)

add_executable(tst_covercache tst_covercache.cpp)
set_target_properties(tst_covercache PROPERTIES AUTOMOC ON)
target_link_libraries(tst_covercache PRIVATE mampod_testsupport mampod_ui)

add_executable(tst_updatechecker tst_updatechecker.cpp)
set_target_properties(tst_updatechecker PROPERTIES AUTOMOC ON)
target_link_libraries(tst_updatechecker PRIVATE Qt6::Test mampod_ui)

# Results are also written to files: on Windows, QtTest's console output does
# not always reach a CI log, so CI prints these files afterwards.
add_test(NAME core COMMAND tst_core -o ${CMAKE_CURRENT_BINARY_DIR}/results-core.txt,txt -o -,txt)
add_test(NAME library COMMAND tst_library -o ${CMAKE_CURRENT_BINARY_DIR}/results-library.txt,txt -o -,txt)
add_test(NAME artworklookup COMMAND tst_artworklookup -o ${CMAKE_CURRENT_BINARY_DIR}/results-artworklookup.txt,txt -o -,txt)
add_test(NAME albuminfo COMMAND tst_albuminfo -o ${CMAKE_CURRENT_BINARY_DIR}/results-albuminfo.txt,txt -o -,txt)
add_test(NAME acoustid COMMAND tst_acoustid -o ${CMAKE_CURRENT_BINARY_DIR}/results-acoustid.txt,txt -o -,txt)
add_test(NAME ui COMMAND tst_ui -o ${CMAKE_CURRENT_BINARY_DIR}/results-ui.txt,txt -o -,txt)
add_test(NAME albumgrid COMMAND tst_albumgrid -o ${CMAKE_CURRENT_BINARY_DIR}/results-albumgrid.txt,txt -o -,txt)
add_test(NAME covercache COMMAND tst_covercache -o ${CMAKE_CURRENT_BINARY_DIR}/results-covercache.txt,txt -o -,txt)
add_test(NAME updatechecker COMMAND tst_updatechecker -o ${CMAKE_CURRENT_BINARY_DIR}/results-updatechecker.txt,txt -o -,txt)

# libgpod is a DLL in the build tree; tests must find it. Backups and settings
# stay inside the build directory, and real iPods are never used. Each test
# has its own data folder so they can run in parallel (ctest -j).
foreach(test core library artworklookup albuminfo acoustid ui albumgrid covercache updatechecker)
  set_tests_properties(${test} PROPERTIES
    TIMEOUT 300
    ENVIRONMENT_MODIFICATION
      "PATH=path_list_prepend:$<TARGET_FILE_DIR:gpod>;QT_QPA_PLATFORM=set:offscreen;MAMPOD_NO_DEVICE_WATCH=set:1;MAMPOD_DATA_DIR=set:${CMAKE_CURRENT_BINARY_DIR}/test-data-${test}"
  )
endforeach()

set_property(TEST covercache APPEND PROPERTY ENVIRONMENT_MODIFICATION "QT_SCALE_FACTOR=set:1.5")
