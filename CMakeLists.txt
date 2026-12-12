cmake_minimum_required(VERSION 3.31)

project(mesh VERSION 0.1.0 LANGUAGES C CXX)

# Mesh targets Windows x64 only; the DSP core stays portable, but the build,
# test and analysis rig are pinned to MSVC (VS 2022 Build Tools).
if(NOT MSVC)
    message(FATAL_ERROR "Mesh requires MSVC (Visual Studio 2022 Build Tools).")
endif()

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "Mesh is x64-only; a 64-bit target is required.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(MESH_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" ON)

# Release link-time optimization lets the gain-cell, timing and curve inlining
# pay off across translation units. The ticket-05 CPU budget is close enough
# that the cross-TU call overhead was measurable.
include(CheckIPOSupported)
check_ipo_supported(RESULT MESH_IPO_SUPPORTED OUTPUT MESH_IPO_ERROR)
if(MESH_IPO_SUPPORTED)
    set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)
else()
    message(STATUS "IPO/LTO unavailable: ${MESH_IPO_ERROR}")
endif()

# Shared warning and code-generation policy. /fp:precise is explicit because
# the DSP measurements depend on deterministic, non-fast-math floating point.
add_library(mesh_build_flags INTERFACE)
target_compile_options(mesh_build_flags INTERFACE
    /W4
    /permissive-
    /Zc:__cplusplus
    /Zc:preprocessor
    /utf-8
    /EHsc
    /fp:precise
)
if(MESH_WARNINGS_AS_ERRORS)
    target_compile_options(mesh_build_flags INTERFACE /WX)
endif()
target_compile_definitions(mesh_build_flags INTERFACE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
    _CRT_SECURE_NO_WARNINGS
)

# The spec's SIMD target is SSE2/AVX2 on Windows x64. The hot stereo lanes are
# processed with explicit SSE2 in the oversampler; the portable baseline stays
# in effect so the DSP core does not require AVX2.


enable_testing()

add_subdirectory(dsp)
add_subdirectory(plugin)
add_subdirectory(tests)
