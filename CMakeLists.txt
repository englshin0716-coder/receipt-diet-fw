cmake_minimum_required(VERSION 3.13)

# ── 영수증 다이어트 2단계: 듀얼 Raspberry Pi Pico H 펌웨어 (스캐폴드, 미컴파일) ──────────
# 사용법 (README_KR.md 3장):
#   export PICO_SDK_PATH=$HOME/pico-sdk
#   mkdir build && cd build
#   cmake -DRECEIPT_DIET_ENABLE=OFF ..      # 첫 굽기는 바이패스(필터 끔)로 안전 확인!
#   make -j4
#
# RECEIPT_DIET_ENABLE=OFF → Pico#1 이 원문을 그대로 중계(펌웨어 브리지 자체만 검증)
# RECEIPT_DIET_ENABLE=ON  → diet_filter.c 안전 코어(꼬리표 제거·2배 확대 정규화·빈줄·컷 급지) 켬

if(NOT EXISTS "${CMAKE_CURRENT_LIST_DIR}/pico_sdk_import.cmake")
  message(FATAL_ERROR "pico_sdk_import.cmake 가 없습니다. pico-sdk/external 에서 복사하세요.")
endif()

include(${CMAKE_CURRENT_LIST_DIR}/pico_sdk_import.cmake)

project(receipt_diet_pico C CXX ASM)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)

option(RECEIPT_DIET_ENABLE "Pico#1 다이어트 필터 켜기 (OFF=완전 바이패스)" OFF)
if(RECEIPT_DIET_ENABLE)
  set(RD_DIET_FLAG 1)
else()
  set(RD_DIET_FLAG 0)
endif()
message(STATUS "Receipt Diet: RECEIPT_DIET_ENABLE=${RECEIPT_DIET_ENABLE} (diet_filter ENABLE=${RD_DIET_FLAG})")

pico_sdk_init()

add_subdirectory(pico1_pos_device)
add_subdirectory(pico2_printer_host)
