add_executable(receipt_diet_pico2
  main.c
  usb_printer_host.c
)

target_include_directories(receipt_diet_pico2 PRIVATE
  ${CMAKE_CURRENT_LIST_DIR}
  ${CMAKE_CURRENT_LIST_DIR}/../shared
)

target_compile_options(receipt_diet_pico2 PRIVATE -Wall -Wextra -Wno-unused-parameter)

# tinyusb_host: TinyUSB Host 스택 (pico-sdk 2.x 동봉)
target_link_libraries(receipt_diet_pico2 PRIVATE
  pico_stdlib
  hardware_uart
  hardware_irq
  hardware_gpio
  hardware_watchdog
  tinyusb_host
  tinyusb_board
)

pico_enable_stdio_usb(receipt_diet_pico2 0)
pico_enable_stdio_uart(receipt_diet_pico2 0)
pico_add_extra_outputs(receipt_diet_pico2)
