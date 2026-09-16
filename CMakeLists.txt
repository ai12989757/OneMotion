cmake_minimum_required(VERSION 3.20)

project(OneMotion VERSION 0.1.0 LANGUAGES CXX)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

option(ONEMOTION_BUILD_TESTS "Build OneMotion tests" ON)
option(ONEMOTION_BUILD_ANIMDATA_ADAPTER "Build the optional OneAnimData adapter" OFF)
set(ONEMOTION_ONEANIMDATA_DIR "" CACHE PATH "Directory containing one_anim_data.h")

function(onemotion_target_defaults target)
    target_compile_features(${target} PUBLIC cxx_std_20)
    target_include_directories(${target}
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endfunction()

add_library(OneMotionCore STATIC src/core.cpp)
add_library(OneMotion::Core ALIAS OneMotionCore)
set_target_properties(OneMotionCore PROPERTIES EXPORT_NAME Core)
onemotion_target_defaults(OneMotionCore)

add_library(OneMotionStateMachine STATIC src/state_machine.cpp)
add_library(OneMotion::StateMachine ALIAS OneMotionStateMachine)
set_target_properties(OneMotionStateMachine PROPERTIES EXPORT_NAME StateMachine)
target_link_libraries(OneMotionStateMachine PUBLIC OneMotion::Core)
onemotion_target_defaults(OneMotionStateMachine)

add_library(OneMotionAnimation STATIC src/animation.cpp)
add_library(OneMotion::Animation ALIAS OneMotionAnimation)
set_target_properties(OneMotionAnimation PROPERTIES EXPORT_NAME Animation)
target_link_libraries(OneMotionAnimation PUBLIC OneMotion::Core)
onemotion_target_defaults(OneMotionAnimation)

add_library(OneMotionMixer STATIC src/mixer.cpp)
add_library(OneMotion::Mixer ALIAS OneMotionMixer)
set_target_properties(OneMotionMixer PROPERTIES EXPORT_NAME Mixer)
target_link_libraries(OneMotionMixer PUBLIC OneMotion::Core OneMotion::Animation)
onemotion_target_defaults(OneMotionMixer)

add_library(OneMotionController STATIC src/controller.cpp)
add_library(OneMotion::Controller ALIAS OneMotionController)
set_target_properties(OneMotionController PROPERTIES EXPORT_NAME Controller)
target_link_libraries(OneMotionController
    PUBLIC OneMotion::Core OneMotion::StateMachine OneMotion::Animation OneMotion::Mixer)
onemotion_target_defaults(OneMotionController)

set(ONEMOTION_INSTALL_TARGETS
    OneMotionCore OneMotionStateMachine OneMotionAnimation OneMotionMixer OneMotionController)

if(ONEMOTION_BUILD_ANIMDATA_ADAPTER)
    find_path(ONEMOTION_ONEANIMDATA_INCLUDE_DIR one_anim_data.h
        HINTS ${ONEMOTION_ONEANIMDATA_DIR})
    if(NOT ONEMOTION_ONEANIMDATA_INCLUDE_DIR)
        message(FATAL_ERROR
            "one_anim_data.h was not found. Set ONEMOTION_ONEANIMDATA_DIR or disable ONEMOTION_BUILD_ANIMDATA_ADAPTER.")
    endif()
    add_library(OneMotionAnimDataAdapter STATIC src/anim_data_adapter.cpp)
    add_library(OneMotion::AnimDataAdapter ALIAS OneMotionAnimDataAdapter)
    set_target_properties(OneMotionAnimDataAdapter PROPERTIES EXPORT_NAME AnimDataAdapter)
    target_link_libraries(OneMotionAnimDataAdapter PUBLIC OneMotion::Animation)
    target_include_directories(OneMotionAnimDataAdapter
        PUBLIC $<BUILD_INTERFACE:${ONEMOTION_ONEANIMDATA_INCLUDE_DIR}>)
    onemotion_target_defaults(OneMotionAnimDataAdapter)
    list(APPEND ONEMOTION_INSTALL_TARGETS OneMotionAnimDataAdapter)
endif()

if(ONEMOTION_BUILD_TESTS)
    enable_testing()
    add_executable(one_motion_tests tests/test_main.cpp)
    target_link_libraries(one_motion_tests PRIVATE OneMotion::Controller)
    onemotion_target_defaults(one_motion_tests)
    add_test(NAME one_motion_tests COMMAND one_motion_tests)

    if(ONEMOTION_BUILD_ANIMDATA_ADAPTER)
        add_executable(one_motion_animdata_tests tests/test_anim_data_adapter.cpp)
        target_link_libraries(one_motion_animdata_tests PRIVATE OneMotion::AnimDataAdapter)
        onemotion_target_defaults(one_motion_animdata_tests)
        add_test(NAME one_motion_animdata_tests COMMAND one_motion_animdata_tests)
    endif()
endif()

install(TARGETS ${ONEMOTION_INSTALL_TARGETS}
    EXPORT OneMotionTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(EXPORT OneMotionTargets
    FILE OneMotionTargets.cmake
    NAMESPACE OneMotion::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/OneMotion)

configure_package_config_file(
    cmake/OneMotionConfig.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/OneMotionConfig.cmake
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/OneMotion)
write_basic_package_version_file(
    ${CMAKE_CURRENT_BINARY_DIR}/OneMotionConfigVersion.cmake
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion)
install(FILES
    ${CMAKE_CURRENT_BINARY_DIR}/OneMotionConfig.cmake
    ${CMAKE_CURRENT_BINARY_DIR}/OneMotionConfigVersion.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/OneMotion)
