add_executable(receipt_diet_pico1
  main.c
  usb_descriptors.c
  usb_printer_device.c
  diet_filter.c
)

target_include_directories(receipt_diet_pico1 PRIVATE
  ${CMAKE_CURRENT_LIST_DIR}
  ${CMAKE_CURRENT_LIST_DIR}/../shared
)

target_compile_definitions(receipt_diet_pico1 PRIVATE
  RECEIPT_DIET_ENABLE=${RD_DIET_FLAG}
)

target_compile_options(receipt_diet_pico1 PRIVATE -Wall -Wextra -Wno-unused-parameter)

# tinyusb_device: TinyUSB Device 스택 (pico-sdk 2.x 동봉)
target_link_libraries(receipt_diet_pico1 PRIVATE
  pico_stdlib
  hardware_uart
  hardware_irq
  hardware_gpio
  hardware_watchdog
  tinyusb_device
  tinyusb_board
)

# UART0 은 Pico#2 와의 링크 전용 → stdio(UART/USB) 모두 끔
pico_enable_stdio_usb(receipt_diet_pico1 0)
pico_enable_stdio_uart(receipt_diet_pico1 0)
pico_add_extra_outputs(receipt_diet_pico1)
