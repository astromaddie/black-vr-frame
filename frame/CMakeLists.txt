cmake_minimum_required(VERSION 3.20)
project(black_frame LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)

set(XBOXRECOMP_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/frame-runtime"
    CACHE PATH "Pinned native Xbox runtime")
set(BLACK_GEN_DIR "${CMAKE_BINARY_DIR}/gen" CACHE PATH
    "Directory produced by frame/generate.py")
set(BLACK_GENERATED_OPT_LEVEL "1" CACHE STRING
    "Optimization level for generated BLACK retail C sources (1 or 2)")
set_property(CACHE BLACK_GENERATED_OPT_LEVEL PROPERTY STRINGS 1 2)
if(NOT BLACK_GENERATED_OPT_LEVEL MATCHES "^[12]$")
    message(FATAL_ERROR
        "BLACK_GENERATED_OPT_LEVEL must be 1 or 2, got '${BLACK_GENERATED_OPT_LEVEL}'.")
endif()
option(BLACK_FRAME_TESTS_ONLY
    "Build BLACK host unit tests without configuring the Vulkan runtime" OFF)
option(RECOMP_TRACE_UNRESOLVED_STUBS
    "Log unresolved guest call targets and state" OFF)

if(NOT EXISTS "${BLACK_GEN_DIR}/recomp_funcs.h"
   OR NOT EXISTS "${BLACK_GEN_DIR}/recomp_dispatch.c")
    message(FATAL_ERROR
        "Missing BLACK generated code in '${BLACK_GEN_DIR}'. Run "
        "python frame/generate.py --output '${BLACK_GEN_DIR}' first.")
endif()

file(GLOB BLACK_GENERATED_SOURCES CONFIGURE_DEPENDS
    "${BLACK_GEN_DIR}/*.c")
if(NOT BLACK_GENERATED_SOURCES)
    message(FATAL_ERROR "No generated BLACK C sources in '${BLACK_GEN_DIR}'.")
endif()

include(CTest)
if(BUILD_TESTING)
    add_executable(black_sim_clock_test tests/test_sim_clock.c)
    target_include_directories(black_sim_clock_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    add_test(NAME black_sim_clock COMMAND black_sim_clock_test)
    add_executable(black_sim_timing_test native_hooks.c tests/test_sim_timing.c)
    target_include_directories(black_sim_timing_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}" "${BLACK_GEN_DIR}" "${XBOXRECOMP_DIR}/include")
    target_link_libraries(black_sim_timing_test PRIVATE m)
    foreach(mode 30 60 75 off pal)
        add_test(NAME black_sim_timing_${mode} COMMAND black_sim_timing_test ${mode})
    endforeach()
    add_executable(black_ac97_test ac97.c tests/test_ac97.c)
    add_test(NAME black_ac97 COMMAND black_ac97_test)

    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_test(NAME black_sim_patch
        COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_sim_patch.py"
                "${BLACK_GEN_DIR}" "${XBOXRECOMP_DIR}")
    add_test(NAME black_sim_timing_patch
        COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_sim_timing_patch.py" "${BLACK_GEN_DIR}")
    add_test(NAME black_blur
        COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_blur.py"
                "${BLACK_GEN_DIR}" "${XBOXRECOMP_DIR}")
    add_test(NAME black_aim_probe
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_aim_probe.py"
                "${BLACK_GEN_DIR}" "${XBOXRECOMP_DIR}")
    add_executable(black_aim_math_test tests/test_aim_math.c)
    target_include_directories(black_aim_math_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}"
        "${XBOXRECOMP_DIR}/src/nv2a_vk")
    target_link_libraries(black_aim_math_test PRIVATE m)
    add_test(NAME black_aim_math COMMAND black_aim_math_test)
    add_executable(black_aim_epoch_test tests/test_aim_epoch.c)
    target_include_directories(black_aim_epoch_test PRIVATE "${XBOXRECOMP_DIR}/src/nv2a_vk")
    add_test(NAME black_aim_epoch COMMAND black_aim_epoch_test)
    add_test(NAME black_hand_aim
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_hand_aim.py"
            "${BLACK_GEN_DIR}" "${XBOXRECOMP_DIR}")
    add_test(NAME black_launcher
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_launcher.py")
    add_test(NAME black_hand_runtime
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_hand_runtime.py" "${XBOXRECOMP_DIR}")
    add_test(NAME black_stereo_instances
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_stereo_instances.py" "${XBOXRECOMP_DIR}")
    add_test(NAME black_stereo_effects
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_stereo_effects.py" "${XBOXRECOMP_DIR}")
    add_test(NAME black_pad_script
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_pad_script.py" "${XBOXRECOMP_DIR}")
    set(BLACK_XMV_ORACLE "${CMAKE_CURRENT_BINARY_DIR}/xmv_generated_oracle.c")
    add_custom_command(
        OUTPUT "${BLACK_XMV_ORACLE}"
        COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/extract_xmv_oracle.py"
                "${BLACK_GEN_DIR}" "${BLACK_XMV_ORACLE}"
        DEPENDS
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/extract_xmv_oracle.py"
                ${BLACK_GENERATED_SOURCES}
        VERBATIM
    )
    add_executable(black_xmv_convert_test
        native_hooks.c
        movie_skip.c
        tests/movie_skip_input_stub.c
        xmv_convert.c
        tests/test_xmv_convert.c
        "${BLACK_XMV_ORACLE}"
    )
    target_compile_definitions(black_xmv_convert_test PRIVATE
        BLACK_XMV_CONVERT_TESTING=1)
    target_include_directories(black_xmv_convert_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${BLACK_GEN_DIR}"
        "${XBOXRECOMP_DIR}/include"
        "${XBOXRECOMP_DIR}/src"
    )
    target_link_libraries(black_xmv_convert_test PRIVATE m)
    if(CMAKE_C_COMPILER_ID MATCHES "Clang|GNU")
        target_compile_options(black_xmv_convert_test PRIVATE
            -fsigned-char -ffp-contract=off -fwrapv)
        set_source_files_properties(xmv_convert.c PROPERTIES
            COMPILE_OPTIONS "-O3;-fno-strict-aliasing;-fwrapv;-ffp-contract=off")
    endif()
    set_source_files_properties("${BLACK_XMV_ORACLE}" PROPERTIES
        COMPILE_OPTIONS "-O1;-w;-fno-strict-aliasing;-fwrapv;-fsigned-char;-ffp-contract=off")
    add_test(NAME black_xmv_convert COMMAND black_xmv_convert_test)
    add_test(NAME black_xmv_manual_wrapper_scan
        COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_xmv_manual_scan.py"
                "${XBOXRECOMP_DIR}")

    add_executable(black_movie_skip_test
        native_hooks.c
        movie_skip.c
        tests/movie_skip_input_stub.c
        tests/test_movie_skip.c
    )
    target_compile_definitions(black_movie_skip_test PRIVATE
        BLACK_MOVIE_SKIP_TESTING=1)
    target_include_directories(black_movie_skip_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${BLACK_GEN_DIR}"
        "${XBOXRECOMP_DIR}/include"
        "${XBOXRECOMP_DIR}/src"
    )
    add_test(NAME black_movie_skip COMMAND black_movie_skip_test)
    target_link_libraries(black_movie_skip_test PRIVATE m)
    add_test(NAME black_movie_skip_manual_wrapper_scan
        COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_movie_skip_manual_scan.py"
                "${XBOXRECOMP_DIR}")
    add_test(NAME black_unresolved_stub_trace
        COMMAND "${CMAKE_COMMAND}" -E env
                "BLACK_FRAME_RUNTIME_DIR=${XBOXRECOMP_DIR}"
                "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_unresolved_stub_trace.py")
endif()

if(BLACK_FRAME_TESTS_ONLY)
    return()
endif()

# The same host supports flat Vulkan and the runtime's recorded-draw stereo
# replay. XR is activated at launch with RECOMP_XR=1.
set(XBOXRECOMP_VULKAN ON CACHE BOOL "Use the native Vulkan renderer" FORCE)
option(NV2A_VK_XR "Build the Frame OpenXR stereo renderer" ON)
add_subdirectory("${XBOXRECOMP_DIR}" "${CMAKE_BINARY_DIR}/frame-runtime")

find_package(OpenSSL REQUIRED COMPONENTS Crypto)

add_executable(black_frame
    ac97.c
    main.c
    aim_probe.c
    hand_aim.c
    native_hooks.c
    movie_skip.c
    xmv_convert.c
    ${BLACK_GENERATED_SOURCES}
)
target_link_libraries(black_frame PRIVATE xboxrecomp OpenSSL::Crypto m)
target_include_directories(black_frame PRIVATE
    "${BLACK_GEN_DIR}"
    "${XBOXRECOMP_DIR}/include"
    "${XBOXRECOMP_DIR}/src"
    "${XBOXRECOMP_DIR}/src/nv2a_vk"
)
if(RECOMP_TRACE_UNRESOLVED_STUBS)
    target_compile_definitions(black_frame PRIVATE RECOMP_TRACE_UNRESOLVED_STUBS)
endif()

if(CMAKE_C_COMPILER_ID MATCHES "Clang|GNU")
    # The lifted code models x86 signed char, wrapping integer arithmetic and
    # non-contracted floating-point operations. Keep the chunks at the
    # runtime's selected, bounded optimization level.
    set_source_files_properties(${BLACK_GENERATED_SOURCES} PROPERTIES
        COMPILE_OPTIONS "-O${BLACK_GENERATED_OPT_LEVEL};-w;-fno-strict-aliasing;-fwrapv;-fsigned-char;-ffp-contract=off")
    target_compile_options(black_frame PRIVATE -fsigned-char -ffp-contract=off)
    set_source_files_properties(xmv_convert.c PROPERTIES
        COMPILE_OPTIONS "-O3;-fno-strict-aliasing;-fwrapv;-ffp-contract=off")
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|ARM64)$")
        target_compile_options(black_frame PRIVATE -march=armv8.2-a+crypto)
    endif()
endif()
