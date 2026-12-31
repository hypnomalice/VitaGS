# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.16)
include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)

add_executable(VitaGS_SelfTest main.c)
target_compile_options(VitaGS_SelfTest PRIVATE -ffunction-sections -fdata-sections)
target_link_options(VitaGS_SelfTest PRIVATE -Wl,--gc-sections)
target_link_libraries(VitaGS_SelfTest PRIVATE
    VitaGS::VitaGS
    SceCtrl_stub
    SceDisplay_stub
    SceIofilemgr_stub
    m
)

vita_create_self(VitaGS_SelfTest.self VitaGS_SelfTest UNSAFE)
vita_create_vpk(VitaGS_SelfTest.vpk "VGSST0001" VitaGS_SelfTest.self
    VERSION "01.00"
    NAME "VitaGS SelfTest"
)
