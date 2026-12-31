/*
 * main.c — Pico H #2 (프린터 쪽, USB Host) 펌웨어 스캐폴드
 * =============================================================================
 * [미컴파일 스캐폴드]
 *
 * 하는 일
 *  - 네이티브 micro-USB 포트 + OTG 젠더로 EPSON 프린터를 USB Host 로 열거한다.
 *    (TinyUSB Host 모드, 커스텀 Printer Class 호스트 드라이버: usb_printer_host.c)
 *  - UART0 RX(GP1, Pin 2) 로 Pico #1 이 보낸 RD_LINK 프레임을 받아
 *      RD_FRAME_DATA → 프린터 벌크 OUT(64B 조각)으로 전송, 다 보내면 ACK
 *      RD_FRAME_PING → 그대로 되돌려 생존 응답
 *  - 프린터 벌크 IN 상태 바이트 → RD_FRAME_STATUS 로 Pico #1 에 전달
 *  - 프린터 IEEE-1284 Device ID → RD_FRAME_ID 로 Pico #1 에 전달
 *
 * 전원 주의: 이 보드는 micro-USB 가 호스트라서 자체 5V 가 없다.
 *            VBUS(Pin 40) 로 Pico #1 이 준 5V 를 받아야 호스트 모드가 동작한다.
 *            VBUS 선을 이어 둔 채 두 Pico 를 PC 2곳에 동시에 꽂지 말 것!
 */
#include <string.h>
#include "pico/stdlib.h"
#include "pico/time.h"
#include "hardware/uart.h"
#include "hardware/gpio.h"
#include "hardware/irq.h"
#include "hardware/watchdog.h"
#include "tusb.h"
#include "usb_printer_host.h"
#include "rd_link.h"

#define LINK_UART            uart0
#define LINK_UART_IRQ        UART0_IRQ
#define LINK_TX_PIN          0      /* Pin 1 = GP0 = UART0 TX → Pico1 Pin 2 (GP1 RX) */
#define LINK_RX_PIN          1      /* Pin 2 = GP1 = UART0 RX ← Pico1 Pin 1 (GP0 TX) */
#define LINK_BAUD            921600u

#define TX_FRAME_TIMEOUT_MS  3000u

/* ---------------- UART RX 링 ---------------- */
#define URX_SIZE 2048u
static uint8_t urx_buf[URX_SIZE];
static volatile uint16_t urx_head = 0, urx_tail = 0;

static void uart_rx_isr(void) {
  while (uart_is_readable(LINK_UART)) {
    uint8_t c = (uint8_t)uart_getc(LINK_UART);
    uint16_t next = (uint16_t)((urx_head + 1u) % URX_SIZE);
    if (next != urx_tail) { urx_buf[urx_head] = c; urx_head = next; }
  }
}
static int urx_pop(uint8_t* c) {
  if (urx_tail == urx_head) return 0;
  *c = urx_buf[urx_tail];
  urx_tail = (uint16_t)((urx_tail + 1u) % URX_SIZE);
  return 1;
}

/* ---------------- 상태 ---------------- */
static rd_link_parser_t link_rx;
static uint8_t  tx_frame[RD_LINK_HEADER_LEN + RD_LINK_MAX_PAYLOAD + RD_LINK_CRC_LEN + 8];

static uint8_t  pend_data[RD_LINK_DATA_CHUNK];   /* 지금 프린터로 보내는 중인 DATA 조각 */
static uint16_t pend_len = 0;
static uint16_t pend_off = 0;
static uint8_t  pend_seq = 0;
static bool     pend_active = false;
static uint32_t pend_start_ms = 0;

static inline uint32_t now_ms(void) { return to_ms_since_boot(get_absolute_time()); }

static void link_send_raw(uint8_t type, uint8_t seq, const uint8_t* payload, uint16_t len) {
  size_t total = rd_link_encode(type, seq, payload, len, tx_frame, sizeof(tx_frame));
  if (total == 0) return;
  uart_write_blocking(LINK_UART, tx_frame, total);
}
static void link_send_ack(uint8_t seq) { link_send_raw(RD_FRAME_ACK, seq, NULL, 0); }
static void link_send_nak(uint8_t seq, uint8_t code) {
  uint8_t p[2] = { seq, code };
  link_send_raw(RD_FRAME_NAK, 0, p, 2);
}

/* ---------------- 프린터 벌크 OUT 전송 관리 ---------------- */
static void pump_tx(void) {
  while (pend_active && !printerh_tx_busy() && pend_off < pend_len) {
    uint16_t n = (uint16_t)((pend_len - pend_off > 64u) ? 64u : (pend_len - pend_off));
    if (!printerh_write(pend_data + pend_off, n)) break;
    pend_off = (uint16_t)(pend_off + n);
  }
}

static void start_data_send(uint8_t seq, const uint8_t* payload, uint16_t len) {
  if (pend_active) return;                     /* 정지-대기 위반: 무시(상대가 타임아웃 후 재시도) */
  if (!printerh_mounted()) { link_send_nak(seq, RD_NAK_NO_PRINTER); return; }
  if (len == 0) { link_send_ack(seq); return; }
  if (len > sizeof(pend_data)) { link_send_nak(seq, RD_NAK_BAD_FRAME); return; }
  memcpy(pend_data, payload, len);
  pend_len = len;
  pend_off = 0;
  pend_seq = seq;
  pend_active = true;
  pend_start_ms = now_ms();
  pump_tx();
}

static void tx_housekeeping(void) {
  if (!pend_active) return;
  if (!printerh_tx_busy()) {
    if (pend_off >= pend_len) {
      link_send_ack(pend_seq);
      pend_active = false;
      return;
    }
    pump_tx();                                 /* 다음 64B 조각 */
    return;
  }
  if ((now_ms() - pend_start_ms) > TX_FRAME_TIMEOUT_MS) {
    link_send_nak(pend_seq, RD_NAK_TX_TIMEOUT);
    pend_active = false;
  }
}

/* ---------------- 앱 콜백 (usb_printer_host.c 가 호출) ---------------- */
void printerh_on_mount(uint8_t daddr) {
  (void)daddr;
  /* 마운트 직후에는 드라이버가 GET_DEVICE_ID / 벌크 IN 무장을 스스로 시작한다 */
}

void printerh_on_umount(uint8_t daddr) {
  (void)daddr;
  pend_active = false;
  /* 프린터가 사라졌음을 Pico1 에 정직하게 알림(포트 상태 0 = 오류) */
  uint8_t st = 0x00;
  link_send_raw(RD_FRAME_STATUS, 0, &st, 1);
}

void printerh_on_status(const uint8_t* data, uint16_t len) {
  if (len > RD_LINK_MAX_PAYLOAD) len = RD_LINK_MAX_PAYLOAD;
  link_send_raw(RD_FRAME_STATUS, 0, data, len);
}

void printerh_on_device_id(const uint8_t* data, uint16_t len) {
  if (len > RD_LINK_MAX_PAYLOAD) len = RD_LINK_MAX_PAYLOAD;
  link_send_raw(RD_FRAME_ID, 0, data, len);
}

void printerh_on_tx_complete(void) {
  /* main 루프의 tx_housekeeping() 이 다음 조각/ACK 를 처리 */
}

/* ---------------- 수신 프레임 처리 ---------------- */
static void handle_frame(uint8_t type, uint8_t seq, const uint8_t* payload, uint16_t len) {
  switch (type) {
    case RD_FRAME_DATA:
      start_data_send(seq, payload, len);
      break;
    case RD_FRAME_PING:
      link_send_raw(RD_FRAME_PING, 0, NULL, 0);   /* 생존 응답 */
      break;
    default:
      break;
  }
}

static void link_poll(void) {
  uint8_t b;
  while (urx_pop(&b)) {
    uint8_t type, seq;
    const uint8_t* payload;
    uint16_t len;
    if (rd_link_parser_feed(&link_rx, b, &type, &seq, &payload, &len)) {
      handle_frame(type, seq, payload, len);
    }
  }
}

/* ---------------- main ---------------- */
int main(void) {
  stdio_init_all();

  uart_init(LINK_UART, LINK_BAUD);
  gpio_set_function(LINK_TX_PIN, GPIO_FUNC_UART);
  gpio_set_function(LINK_RX_PIN, GPIO_FUNC_UART);
  uart_set_format(LINK_UART, 8, 1, UART_PARITY_NONE);
  uart_set_fifo_enabled(LINK_UART, true);
  uart_set_hw_flow(LINK_UART, false, false);
  irq_set_exclusive_handler(LINK_UART_IRQ, uart_rx_isr);
  irq_set_enabled(LINK_UART_IRQ, true);

  rd_link_parser_init(&link_rx);

  /* 네이티브 USB(0번 포트)를 Host 로 초기화. usbh_app_driver_get_cb → 프린터 드라이버 등록 */
  tuh_init(0);
  watchdog_enable(3000, true);

  for (;;) {
    tuh_task();          /* 호스트 스택 폴링 (USB 이벤트/전송 완료 처리) */
    link_poll();
    tx_housekeeping();
    watchdog_update();
  }
  return 0;
}
