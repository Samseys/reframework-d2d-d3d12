# Native build of the platform-independent parts, for tests on any OS:
#   cmake -S tests -B build-tests && cmake --build build-tests && ctest --test-dir build-tests --output-on-failure
cmake_minimum_required(VERSION 3.25)
project(reframework-d2d-tests CXX)

enable_testing()

add_executable(tessellator_test tessellator_test.cpp ../src/draw/Mesh.cpp ../src/draw/Tessellator.cpp)
target_include_directories(tessellator_test PRIVATE ../src)
target_compile_features(tessellator_test PRIVATE cxx_std_20)
add_test(NAME tessellator COMMAND tessellator_test)
