cmake_minimum_required(VERSION 3.20)
project(OneMotionPackageConsumer LANGUAGES CXX)

find_package(OneMotion CONFIG REQUIRED)

add_executable(one_motion_package_consumer main.cpp)
target_link_libraries(one_motion_package_consumer PRIVATE OneMotion::StateMachine)
target_compile_features(one_motion_package_consumer PRIVATE cxx_std_20)
