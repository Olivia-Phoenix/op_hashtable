cmake_minimum_required(VERSION 3.16)
project(op_hashtable VERSION 0.1.0 LANGUAGES C)

include(GNUInstallDirs)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

option(OH_WARNINGS "Enable compiler warnings" ON)
option(OH_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  set(_oh_build_tests_default ON)
else()
  set(_oh_build_tests_default OFF)
endif()
option(OH_BUILD_TESTS "Build op_hashtable tests" ${_oh_build_tests_default})
option(OH_BUILD_BENCHMARKS "Build op_hashtable benchmark harness" OFF)

function(oh_enable_warnings target)
  if(NOT OH_WARNINGS)
    return()
  endif()
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4)
    if(OH_WARNINGS_AS_ERRORS)
      target_compile_options(${target} PRIVATE /WX)
    endif()
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    if(OH_WARNINGS_AS_ERRORS)
      target_compile_options(${target} PRIVATE -Werror)
    endif()
  endif()
endfunction()

add_library(op_hashtable STATIC src/op_hashtable.c)
target_include_directories(op_hashtable
  PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
  PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)
if(WIN32)
  target_link_libraries(op_hashtable PRIVATE bcrypt)
endif()
oh_enable_warnings(op_hashtable)

install(TARGETS op_hashtable ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(FILES include/op_hashtable.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})

if(OH_BUILD_TESTS)
  enable_testing()

  add_executable(test_hashtable tests/test_hashtable.c)
  target_link_libraries(test_hashtable PRIVATE op_hashtable)
  target_include_directories(test_hashtable PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
  oh_enable_warnings(test_hashtable)
  add_test(NAME oh_hashtable COMMAND test_hashtable)

  add_library(oh_inject_obj OBJECT src/op_hashtable.c)
  target_include_directories(oh_inject_obj PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src
  )
  target_compile_definitions(oh_inject_obj PRIVATE
    malloc=op_test_malloc
    calloc=op_test_calloc
  )
  if(MSVC)
    # The UCRT headers declare malloc/calloc with dllimport; the renamed
    # test hooks are defined in the test executable, so declare them plainly.
    target_compile_definitions(oh_inject_obj PRIVATE _ACRTIMP=)
  endif()
  oh_enable_warnings(oh_inject_obj)

  add_executable(test_hashtable_inject
    tests/test_hashtable.c
    $<TARGET_OBJECTS:oh_inject_obj>
  )
  target_include_directories(test_hashtable_inject PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src
  )
  if(WIN32)
    target_link_libraries(test_hashtable_inject PRIVATE bcrypt)
  endif()
  oh_enable_warnings(test_hashtable_inject)
  add_test(NAME oh_hashtable_inject COMMAND test_hashtable_inject)
endif()

if(OH_BUILD_BENCHMARKS)
  add_executable(bench_hashtable bench/bench_hashtable.c)
  target_link_libraries(bench_hashtable PRIVATE op_hashtable)
  oh_enable_warnings(bench_hashtable)
endif()
