cmake_minimum_required(VERSION 3.28...3.30)

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/common/bootstrap.cmake" NO_POLICY_SCOPE)

project(${_name} VERSION ${_version} LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(ENABLE_FRONTEND_API "Use obs-frontend-api for UI functionality" OFF)
option(ENABLE_QT "Use Qt functionality" ON)
option(ENABLE_TESTING "Build policy, rendering and OBS module tests" ON)

include(compilerconfig)
include(defaults)
include(helpers)

add_library(${CMAKE_PROJECT_NAME} MODULE)
target_compile_features(${CMAKE_PROJECT_NAME} PRIVATE cxx_std_20)

find_package(libobs REQUIRED)
target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE OBS::libobs)

if(ENABLE_FRONTEND_API)
  find_package(obs-frontend-api REQUIRED)
  target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE OBS::obs-frontend-api)
endif()

if(ENABLE_QT)
  find_package(Qt6 REQUIRED COMPONENTS Gui Core)
  target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE Qt6::Core Qt6::Gui)
  target_compile_options(
    ${CMAKE_PROJECT_NAME}
    PRIVATE $<$<C_COMPILER_ID:Clang,AppleClang>:-Wno-quoted-include-in-framework-header -Wno-comma>
  )
  set_target_properties(
    ${CMAKE_PROJECT_NAME}
    PROPERTIES AUTOMOC ON AUTOUIC ON AUTORCC ON
  )
endif()

target_sources(${CMAKE_PROJECT_NAME} PRIVATE src/plugin-main.cpp src/radiosub-source.cpp src/caption.cpp)

set_target_properties_plugin(${CMAKE_PROJECT_NAME} PROPERTIES OUTPUT_NAME ${_name})

if(ENABLE_TESTING)
  enable_testing()
  add_executable(radiosub-tests tests/native.cpp src/caption.cpp)
  target_compile_features(radiosub-tests PRIVATE cxx_std_20)
  target_include_directories(radiosub-tests PRIVATE src)
  target_link_libraries(radiosub-tests PRIVATE Qt6::Core Qt6::Gui OBS::libobs)
  add_test(NAME radiosub-policy-rendering COMMAND radiosub-tests)
  if(WIN32)
    set_tests_properties(radiosub-policy-rendering PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=minimal:enable_fonts;RADIOSUB_PREVIEW_DIR=${CMAKE_CURRENT_SOURCE_DIR}/dist/previews")
  else()
    set_tests_properties(radiosub-policy-rendering PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;RADIOSUB_PREVIEW_DIR=${CMAKE_CURRENT_SOURCE_DIR}/dist/previews")
  endif()
endif()
