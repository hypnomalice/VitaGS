# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.16)

option(VITAGS_HOST_ONLY "Build host-only VitaGS library and tests without VitaSDK" OFF)
option(VITAGS_BUILD_TESTS "Build VitaGS host unit tests" ON)

if(NOT VITAGS_HOST_ONLY AND DEFINED ENV{VITASDK} AND NOT DEFINED CMAKE_TOOLCHAIN_FILE)
    set(CMAKE_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake" CACHE PATH "VitaSDK toolchain file")
endif()

project(VitaGS VERSION 1.0.1 LANGUAGES C)

if(NOT VITAGS_HOST_ONLY AND NOT VITA)
    message(FATAL_ERROR "VitaGS requires the PS Vita (VitaSDK) toolchain (or pass -DVITAGS_HOST_ONLY=ON for host unit tests)")
endif()

string(COMPARE EQUAL "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}" VITAGS_IS_TOP_LEVEL)

option(VITAGS_BUILD_EXAMPLES "Build VitaGS PS Vita example/self-test VPKs" OFF)
set(VITAGS_VITAGXM_DIR "" CACHE PATH "Optional path to local VitaGXM source checkout if not installed in VitaSDK")

if(NOT VITAGS_HOST_ONLY AND NOT TARGET VitaGXM::VitaGXM)
    if(VITAGS_VITAGXM_DIR)
        add_subdirectory("${VITAGS_VITAGXM_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/_vitagxm" EXCLUDE_FROM_ALL)
    else()
        find_package(VitaGXM REQUIRED)
    endif()
endif()

add_library(VitaGS STATIC
    src/vgs_vram.c
    src/vgs_state.c
    src/vgs_gif.c
    src/vgs_vu.c
    src/vgs_render.c
    src/vgs_cmdlist.c
)
add_library(VitaGS::VitaGS ALIAS VitaGS)

set_target_properties(VitaGS PROPERTIES
    C_STANDARD 11
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF
)

target_include_directories(VitaGS
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)

if(VITAGS_HOST_ONLY)
    target_compile_definitions(VitaGS PUBLIC VITAGS_HOST_ONLY=1)
    target_compile_options(VitaGS PRIVATE -Wall -Wextra -Werror -Wno-unused-parameter)
    target_link_libraries(VitaGS PUBLIC m)
else()
    target_compile_options(VitaGS PRIVATE
        -Wall -Wextra -Werror -Wno-unused-parameter
        -ffunction-sections -fdata-sections
        -mcpu=cortex-a9 -mtune=cortex-a9 -mfpu=neon
        -fomit-frame-pointer -fno-math-errno -fno-trapping-math
    )

    target_link_libraries(VitaGS PUBLIC
        VitaGXM::VitaGXM
        m
    )
endif()

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

install(TARGETS VitaGS
    EXPORT VitaGSTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
)
install(DIRECTORY include/vitags DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(EXPORT VitaGSTargets
    FILE VitaGSTargets.cmake
    NAMESPACE VitaGS::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/VitaGS
)
configure_package_config_file(
    cmake/VitaGSConfig.cmake.in
    "${CMAKE_CURRENT_BINARY_DIR}/VitaGSConfig.cmake"
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/VitaGS
)
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/VitaGSConfigVersion.cmake"
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion
)
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/VitaGSConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/VitaGSConfigVersion.cmake"
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/VitaGS
)
configure_file(
    cmake/vitags.pc.in
    "${CMAKE_CURRENT_BINARY_DIR}/vitags.pc"
    @ONLY
)
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/vitags.pc"
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig
)

if(VITAGS_HOST_ONLY AND VITAGS_BUILD_TESTS)
    enable_testing()
    foreach(t test_vgs_vram test_vgs_state test_vgs_gif test_vgs_vu test_vgs_cmdlist)
        add_executable(${t} tests/${t}.c)
        target_link_libraries(${t} PRIVATE VitaGS)
        target_include_directories(${t} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
        target_compile_options(${t} PRIVATE -UNDEBUG -Wall -Wextra -Werror -Wno-unused-parameter)
        add_test(NAME ${t} COMMAND ${t})
    endforeach()
endif()

if(NOT VITAGS_HOST_ONLY AND VITAGS_BUILD_EXAMPLES AND VITAGS_IS_TOP_LEVEL)
    add_subdirectory(examples/01_gs_selftest)
endif()
