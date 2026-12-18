cmake_minimum_required(VERSION 3.22)
project(editorcore VERSION 0.1.0 LANGUAGES CXX)

# editorcore — a GUI-independent text editing core (document, selections, commands, undo, search, IME state).
# No dependencies. Use it with add_subdirectory / FetchContent (target editorcore::editorcore), or install it
# and find_package(editorcore).

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(editorcore STATIC
  src/utf8.cpp
  src/document.cpp
  src/boundaries.cpp
  src/editor.cpp)
add_library(editorcore::editorcore ALIAS editorcore)
target_include_directories(editorcore
  PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include> $<INSTALL_INTERFACE:include>
  PRIVATE src)
target_compile_features(editorcore PUBLIC cxx_std_17)
if(MSVC)
  target_compile_options(editorcore PRIVATE /W4 /utf-8 /permissive-)
else()
  target_compile_options(editorcore PRIVATE -Wall -Wextra)
endif()

# tests: on by default only when editorcore is the top-level project
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  set(_ec_top ON)
else()
  set(_ec_top OFF)
endif()
option(EDITORCORE_TESTS "Build the tests" ${_ec_top})
option(EDITORCORE_INSTALL "Generate the install target" ${_ec_top})

if(EDITORCORE_TESTS)
  enable_testing()
  add_executable(editorcore_tests
    tests/main.cpp
    tests/test_document.cpp
    tests/test_grapheme.cpp
    tests/test_editor.cpp
    tests/test_random.cpp
    tests/test_history.cpp
    tests/test_perf.cpp)
  target_link_libraries(editorcore_tests PRIVATE editorcore)
  target_include_directories(editorcore_tests PRIVATE tests)
  target_compile_definitions(editorcore_tests PRIVATE EC_UCD_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tools/ucd")
  if(MSVC)
    target_compile_options(editorcore_tests PRIVATE /W4 /utf-8 /permissive-)
  endif()
  add_test(NAME editorcore_tests COMMAND editorcore_tests)
endif()

if(EDITORCORE_INSTALL)
  include(GNUInstallDirs)
  include(CMakePackageConfigHelpers)
  install(TARGETS editorcore EXPORT editorcoreTargets ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
  install(DIRECTORY include/ec DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
  install(EXPORT editorcoreTargets NAMESPACE editorcore:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/editorcore)
  configure_package_config_file(cmake/editorcoreConfig.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/editorcoreConfig.cmake INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/editorcore)
  write_basic_package_version_file(${CMAKE_CURRENT_BINARY_DIR}/editorcoreConfigVersion.cmake COMPATIBILITY SameMinorVersion)
  install(FILES ${CMAKE_CURRENT_BINARY_DIR}/editorcoreConfig.cmake ${CMAKE_CURRENT_BINARY_DIR}/editorcoreConfigVersion.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/editorcore)
  install(FILES LICENSE NOTICE.md third_party/miu/LICENSE.txt tools/ucd/LICENSE-unicode.txt
    DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/editorcore)
endif()
