cmake_minimum_required(VERSION 3.25)
project(BetterEndfieldNextAsyncLoadingTests LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
find_package(Threads REQUIRED)
enable_testing()
add_subdirectory(../../modules/custom_model custom_model)
add_executable(async_loading_tests scheduler_tests.cpp)
target_link_libraries(async_loading_tests PRIVATE BetterEndfieldNext.CustomModelCore Threads::Threads)
if(MSVC)
    target_compile_options(async_loading_tests PRIVATE /W4 /utf-8 /permissive-)
else()
    target_compile_options(async_loading_tests PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME async_loading COMMAND async_loading_tests)
add_test(NAME bem_v11_capacity COMMAND BetterEndfieldNext.BemV11CapacityTests)
add_test(NAME bem_v13_morph COMMAND BetterEndfieldNext.BemV13MorphTests)
add_test(NAME animation_driver COMMAND BetterEndfieldNext.AnimationDriverTests)

# Only the cross-language BEM 1.4 check needs Python. The other reader and
# scheduler tests build from C++ fixtures even on a machine without it.
find_package(Python3 QUIET COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    set(bem_tools "${CMAKE_CURRENT_SOURCE_DIR}/../../../tools/CustomModel")
    set(bem_generator "${bem_tools}/examples/multi-resource/create_project.py")
    set(bem_fixtures "${CMAKE_CURRENT_BINARY_DIR}/fixtures/bem-v14")
    set(bem_inputs
        "${bem_fixtures}/multi-resource-valid.bem"
        "${bem_fixtures}/cross-resource-donor-invalid.bem"
        "${bem_fixtures}/downgraded-header-invalid.bem"
        "${bem_fixtures}/resource-lod-mismatch-invalid.bem")
    add_custom_command(OUTPUT ${bem_inputs}
        COMMAND Python3::Interpreter -B "${bem_generator}" "${bem_fixtures}" --native-fixtures
        DEPENDS "${bem_generator}" "${bem_tools}/bem_v1.py" "${bem_tools}/bem_v13.py"
        VERBATIM)
    add_custom_target(BemV14Fixtures DEPENDS ${bem_inputs})
    add_dependencies(BetterEndfieldNext.BemV14ResourceTests BemV14Fixtures)
    add_test(NAME bem_v14_resource COMMAND BetterEndfieldNext.BemV14ResourceTests
        "${bem_fixtures}" "${bem_fixtures}/rewritten.bem")
endif()
