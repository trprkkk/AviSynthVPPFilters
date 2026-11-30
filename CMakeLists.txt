cmake_minimum_required(VERSION 3.20)
project(AviSynthVPPFilters VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_CONFIGURATION_TYPES AND NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

option(ENABLE_OPENCL "Build the OpenCL plugin (AvsCLVpp)" ON)
# Off by default: the Visual Studio CUDA integration is often missing, and
# scripts/build-direct.bat builds the CUDA plugin with nvcc without it.
option(ENABLE_CUDA "Build the CUDA plugin (AvsNVVpp)" OFF)
option(BUILD_SELFTEST "Build tools/selftest" ON)
option(BUILD_AVSHOST "Build tools/avshost (AviSynth script runner)" ON)

set(VPP_ROOT ${CMAKE_CURRENT_SOURCE_DIR})
set(VPP_GEN ${CMAKE_CURRENT_BINARY_DIR}/generated)
file(MAKE_DIRECTORY ${VPP_GEN})

# ----------------------------------------------------------------- common
# Backend independent CPU side: types, parameter parsing, the chain runner and
# the CPU reference implementation of every filter.
add_library(vpp_common STATIC
    common/vpp_types.cpp
    common/vpp_params.cpp
    common/vpp_chain.cpp
    common/vpp_cpu_ref.cpp)
target_include_directories(vpp_common PUBLIC
    ${VPP_ROOT}/common
    ${VPP_ROOT}/include
    ${VPP_ROOT}/include/avisynth
    ${VPP_ROOT}/opencl
    ${VPP_ROOT}/cuda
    ${VPP_GEN})

# ------------------------------------------------------- OpenCL kernel source
# The kernels need the shared maths header inlined (OpenCL has no include
# mechanism), so a generated header carries the concatenation as a raw string.
if(ENABLE_OPENCL)
    # Re-run configure when the kernel sources change, because they are inlined
    # into the generated cl_source.h at configure time.
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        ${VPP_ROOT}/common/vpp_math.h
        ${VPP_ROOT}/opencl/kernels.cl)

    file(READ ${VPP_ROOT}/common/vpp_math.h VPP_MATH_SRC)
    file(READ ${VPP_ROOT}/opencl/kernels.cl VPP_CL_SRC)
    set(VPP_CL_ALL "${VPP_MATH_SRC}\n${VPP_CL_SRC}")

    # MSVC rejects string literals longer than 16380 characters (C2026), so emit
    # the source as a series of adjacent raw string literals.  Raw strings need
    # no escaping, which makes every chunk boundary safe.
    set(VPP_CL_CHUNK 1500)
    string(LENGTH "${VPP_CL_ALL}" VPP_CL_LEN)
    set(VPP_CL_SOURCE "static const char* const kVppClSource =\n")
    set(VPP_CL_POS 0)
    while(VPP_CL_POS LESS VPP_CL_LEN)
        string(SUBSTRING "${VPP_CL_ALL}" ${VPP_CL_POS} ${VPP_CL_CHUNK} VPP_CL_PIECE)
        string(APPEND VPP_CL_SOURCE "R\"VPPCLSRC(${VPP_CL_PIECE})VPPCLSRC\"\n")
        math(EXPR VPP_CL_POS "${VPP_CL_POS} + ${VPP_CL_CHUNK}")
    endwhile()
    string(APPEND VPP_CL_SOURCE ";\n")
    file(WRITE ${VPP_GEN}/cl_source.h "${VPP_CL_SOURCE}")

    add_library(vpp_cl STATIC
        opencl/cl_dyn.cpp
        opencl/cl_backend.cpp)
    target_link_libraries(vpp_cl PUBLIC vpp_common)
endif()

# ------------------------------------------------------------------- CUDA
if(ENABLE_CUDA)
    if(NOT DEFINED CMAKE_CUDA_ARCHITECTURES)
        # Turing and newer; keep PTX so newer GPUs still run the binary.
        set(CMAKE_CUDA_ARCHITECTURES 75)
    endif()
    enable_language(CUDA)
    find_package(CUDAToolkit REQUIRED)

    add_library(vpp_cu STATIC
        cuda/cu_kernels.cu
        cuda/cu_backend.cu)
    set_target_properties(vpp_cu PROPERTIES
        CUDA_STANDARD 17
        CUDA_STANDARD_REQUIRED ON
        POSITION_INDEPENDENT_CODE ON)
    target_include_directories(vpp_cu PUBLIC ${VPP_ROOT}/common ${VPP_ROOT}/cuda)
    target_link_libraries(vpp_cu PUBLIC vpp_common CUDA::cudart)
endif()

# ----------------------------------------------------------------- plugins
# One shared AviSynth layer, compiled twice with a different backend and a
# different function name prefix.
function(vpp_add_plugin target prefix define)
    add_library(${target} SHARED
        avs/avs_bridge.cpp
        avs/avs_plugin.cpp)
    target_compile_definitions(${target} PRIVATE ${define} VPP_FUNC_PREFIX=${prefix})
    set_target_properties(${target} PROPERTIES
        PREFIX ""
        OUTPUT_NAME ${target})
    if(WIN32 AND MSVC)
        target_compile_options(${target} PRIVATE /W3 /utf-8)
    endif()
endfunction()

if(ENABLE_OPENCL)
    vpp_add_plugin(AvsCLVpp CLVpp VPP_BACKEND_CL)
    target_link_libraries(AvsCLVpp PRIVATE vpp_cl)
endif()

if(ENABLE_CUDA)
    vpp_add_plugin(AvsNVVpp NVVpp VPP_BACKEND_CU)
    target_link_libraries(AvsNVVpp PRIVATE vpp_cu CUDA::cudart)
endif()

# ---------------------------------------------------------------- selftest
if(BUILD_SELFTEST)
    add_executable(vpp_selftest tools/selftest/main.cpp)
    target_link_libraries(vpp_selftest PRIVATE vpp_common)
    if(ENABLE_OPENCL)
        target_link_libraries(vpp_selftest PRIVATE vpp_cl)
        target_compile_definitions(vpp_selftest PRIVATE VPP_HAVE_OPENCL=1)
    endif()
    if(ENABLE_CUDA)
        target_link_libraries(vpp_selftest PRIVATE vpp_cu)
        target_compile_definitions(vpp_selftest PRIVATE VPP_HAVE_CUDA=1)
    endif()
endif()

# -------------------------------------------------------------- avshost
# Tiny host that loads avisynth.dll at run time and evaluates a script, so the
# plugins can be checked without a media player.
if(BUILD_AVSHOST)
    add_executable(avshost tools/avshost/main.cpp)
    target_include_directories(avshost PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include/avisynth)
    if(WIN32 AND MSVC)
        target_compile_options(avshost PRIVATE /W3 /utf-8)
    endif()
endif()
