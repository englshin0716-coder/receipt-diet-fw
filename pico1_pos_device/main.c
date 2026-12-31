/*
 * main.c — Pico H #1 (POS 쪽, USB Device) 펌웨어 스캐폴드
 * =============================================================================
 * [미컴파일 스캐폴드] 컴파일·실기 검증 전. 3장 빌드 안내는 README_KR.md 참고.
 *
 * 하는 일
 *  1) POS PC 가 USB 프린터(클래스 7)로 인식한 장치에서 벌크 OUT 으로 ESC/POS 데이터를 받는다.
 *  2) 데이터가 잠잠해질 때까지(기본 90ms) 작업(job) 단위로 모은 뒤
 *       rd_filter_process() 로 "안전 코어 다이어트"(꼬리표 제거·2배 확대 정규화·빈줄·컷 급지)
 *       를 적용한다. 필터가 0(바이패스/실패)을 반환하거나 작업이 한도(RD_JOB_MAX)를
 *       넘으면 원본을 그대로 보낸다.
 *  3) 결과를 UART0 TX(GP0, Pin 1) → Pico H #2 RX 로, RD_LINK 프레임(정지-대기 ACK)으로 보낸다.
 *  4) Pico #2 가 되돌려 준 프린터 상태 바이트(RD_FRAME_STATUS)는 벌크 IN 으로 POS 에 그대로
 *     전달하고, 마지막 GET_PORT_STATUS 값도 그 바이트에 맞춰 갱신한다(가짜 정상 금지).
 *  5) Pico #2 가 읽어 온 실제 프린터 IEEE-1284 Device ID(RD_FRAME_ID)를 저장해
 *     POS 의 GET_DEVICE_ID 요청에 그대로 응답한다.
 *
 * 4선 연결에서 이 보드가 쓰는 핀: GP0(Pin1)=UART0 TX, GP1(Pin2)=UART0 RX.
 * 하단 흰색 3핀 SWD 커넥터는 절대 쓰지 않는다.
 */
#include <string.h>
#include "pico/stdlib.h"
#include "pico/time.h"
#include "hardware/uart.h"
#include "hardware/gpio.h"
#include "hardware/irq.h"
#include "hardware/watchdog.h"
#include "tusb.h"
#include "usb_descriptors.h"
#include "usb_printer_device.h"
#include "diet_filter.h"
#include "rd_link.h"

/* ---------------- 링크 설정 ---------------- */
#define LINK_UART            uart0
#define LINK_UART_IRQ        UART0_IRQ
#define LINK_TX_PIN          0      /* Pin 1 = GP0 = UART0 TX */
#define LINK_RX_PIN          1      /* Pin 2 = GP1 = UART0 RX */
#define LINK_BAUD            921600u

#define RD_JOB_IDLE_MS       90u    /* 마지막 수신 후 이만큼 조용하면 작업 종료 */
#define RD_ACK_TIMEOUT_MS    250u
#define RD_ACK_RETRIES       3u
#define RD_PING_PERIOD_MS    1000u
#define RD_LINK_LOST_MS      3500u

/* ---------------- UART RX 링 ---------------- */
#define URX_SIZE 2048u
static uint8_t urx_buf[URX_SIZE];
static volatile uint16_t urx_head = 0, urx_tail = 0;

static void uart_rx_isr(void) {
  while (uart_is_readable(LINK_UART)) {
    uint8_t c = (uint8_t)uart_getc(LINK_UART);
    uint16_t next = (uint16_t)((urx_head + 1u) % URX_SIZE);
    if (next != urx_tail) { urx_buf[urx_head] = c; urx_head = next; }
    /* 링이 가득 차면 새 바이트를 버린다 → CRC 실패로 감지되어 상대가 재전송 */
  }
}
static int urx_pop(uint8_t* c) {
  if (urx_tail == urx_head) return 0;
  *c = urx_buf[urx_tail];
  urx_tail = (uint16_t)((urx_tail + 1u) % URX_SIZE);
  return 1;
}

/* ---------------- 상태 ---------------- */
static uint8_t  job_buf[RD_JOB_MAX];
static uint32_t job_len = 0;
static bool     job_overflow = false;   /* 한도 초과 → 이번 작업은 무조건 원문 통과 */
static uint32_t job_last_rx_ms = 0;

static uint8_t  filt_buf[RD_JOB_MAX];   /* 필터 출력 버퍼 (입력과 분리) */
static uint8_t  tx_frame[RD_LINK_HEADER_LEN + RD_LINK_MAX_PAYLOAD + RD_LINK_CRC_LEN + 8];

static rd_link_parser_t link_rx;
static uint8_t  tx_seq = 0;
static bool     ack_got = false;
static uint8_t  ack_seq = 0;
static bool     nak_got = false;
static uint8_t  nak_code = 0;
static uint32_t last_rx_link_ms = 0;
static uint32_t last_ping_ms = 0;
static bool     link_alive = false;

static inline uint32_t now_ms(void) { return to_ms_since_boot(get_absolute_time()); }

/* ---------------- UART 송신 ---------------- */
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

/* ---------------- 수신 프레임 처리 ---------------- */
static void handle_frame(uint8_t type, uint8_t seq, const uint8_t* payload, uint16_t len) {
  link_alive = true;
  last_rx_link_ms = now_ms();
  switch (type) {
    case RD_FRAME_ACK:
      if (len >= 1) { ack_seq = payload[0]; ack_got = true; }
      break;
    case RD_FRAME_NAK:
      if (len >= 1) { ack_seq = payload[0]; nak_got = true; nak_code = (len >= 2) ? payload[1] : 0; }
      break;
    case RD_FRAME_STATUS:
      if (len >= 1) {
        /* 프린터가 벌크 IN 으로 준 상태/응답 바이트를 POS 로 그대로 전달 */
        prn_dev_tx_write(payload, len);
        /* USB Printer Class 1.1 포트 상태 비트(0x08 not_error / 0x10 selected / 0x20 paper_empty) */
        prn_dev_set_port_status((uint8_t)(payload[0] & 0x38u));
      }
      break;
    case RD_FRAME_ID:
      prn_dev_set_device_id(payload, len);
      break;
    case RD_FRAME_PING:   /* Pico2 가 되돌려 보낸 생존 응답 */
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

/* ---------------- 작업 전송 (정지-대기 ACK) ---------------- */
/* 호출 중에도 tud_task() 를 돌려 USB(다음 작업 수신)가 멈추지 않게 한다. */
static bool send_job_over_link(const uint8_t* data, uint32_t len) {
  uint32_t off = 0;
  while (off < len) {
    uint16_t chunk = (uint16_t)((len - off > RD_LINK_DATA_CHUNK) ? RD_LINK_DATA_CHUNK : (len - off));
    uint8_t seq = tx_seq++;
    bool ok = false;
    for (uint8_t attempt = 0; attempt < RD_ACK_RETRIES && !ok; attempt++) {
      ack_got = false;
      nak_got = false;
      link_send_raw(RD_FRAME_DATA, seq, data + off, chunk);
      uint32_t t0 = now_ms();
      while ((now_ms() - t0) < RD_ACK_TIMEOUT_MS) {
        tud_task();
        link_poll();
        watchdog_update();
        if (ack_got && ack_seq == seq) { ok = true; break; }
        if (nak_got && ack_seq == seq) { break; }   /* 이번 시도 중단(재시도 또는 포기) */
      }
    }
    if (!ok) return false;
    off += chunk;
  }
  return true;
}

/* ---------------- 작업 마무리 ---------------- */
static void job_reset(void) {
  job_len = 0;
  job_overflow = false;
}

static void job_finalize(void) {
  if (job_len == 0) return;
  if (job_overflow) {
    /* 한도 초과: 여지까지 모인 원문 조각을 그대로 보낸다(이번 작업은 무필터) */
    (void)send_job_over_link(job_buf, job_len);
    job_reset();
    return;
  }
  size_t out_len = rd_filter_process(job_buf, job_len, filt_buf, sizeof(filt_buf));
  if (out_len > 0 && out_len <= sizeof(filt_buf)) {
    if (!send_job_over_link(filt_buf, (uint32_t)out_len)) {
      /* 필터 출력 전송 실패 → 같은 데이터를 원문으로라도 재시도 */
      (void)send_job_over_link(job_buf, job_len);
    }
  } else {
    /* 바이패스(필터 비활성/실패) → 원문 그대로 */
    (void)send_job_over_link(job_buf, job_len);
  }
  job_reset();
}

static void on_soft_reset(void) { job_reset(); }

/* ---------------- main ---------------- */
int main(void) {
  stdio_init_all();

  /* UART0: 3.3V TTL, 921600 8N1, RX 인터럽트 링 */
  uart_init(LINK_UART, LINK_BAUD);
  gpio_set_function(LINK_TX_PIN, GPIO_FUNC_UART);
  gpio_set_function(LINK_RX_PIN, GPIO_FUNC_UART);
  uart_set_format(LINK_UART, 8, 1, UART_PARITY_NONE);
  uart_set_fifo_enabled(LINK_UART, true);
  uart_set_hw_flow(LINK_UART, false, false);
  irq_set_exclusive_handler(LINK_UART_IRQ, uart_rx_isr);
  irq_set_enabled(LINK_UART_IRQ, true);

  prn_dev_init();
  prn_dev_soft_reset_hook(on_soft_reset);
  rd_link_parser_init(&link_rx);

  tusb_init();          /* 내부에서 usbd_app_driver_get_cb → usb_printer_device 등록 */
  watchdog_enable(3000, true);

  last_rx_link_ms = now_ms();
  job_last_rx_ms = now_ms();
  last_ping_ms = now_ms();

  for (;;) {
    tud_task();
    link_poll();
    watchdog_update();

    uint32_t now = now_ms();

    /* 1) POS → Pico1 수신분을 작업 버퍼로 */
    uint32_t avail = prn_dev_rx_available();
    while (avail-- > 0) {
      uint8_t b;
      if (prn_dev_rx_read(&b, 1) == 0) break;
      if (job_len < sizeof(job_buf)) {
        job_buf[job_len++] = b;
      } else {
        job_overflow = true;   /* 더 받지 않고, 마지막에 가능한 만큼만 원문 전송 */
      }
      job_last_rx_ms = now;
    }

    /* 2) POS 로 보낼 상태 바이트가 생겼으면 벌크 IN 무장 */
    prn_dev_poll(0);

    /* 3) 작업 종료 판정: 유휴 시간 초과 */
    if (job_len > 0 && (now - job_last_rx_ms) >= RD_JOB_IDLE_MS) {
      job_finalize();
    }

    /* 4) 생존 확인(PING) + 링크 상실 감지 */
    if (now - last_ping_ms >= RD_PING_PERIOD_MS) {
      last_ping_ms = now;
      link_send_raw(RD_FRAME_PING, 0, NULL, 0);
    }
    if (link_alive && (now - last_rx_link_ms) > RD_LINK_LOST_MS) {
      link_alive = false;
      /* 프린터에 닿지 않음 → 정직하게 오류 상태 표시(가짜 정상 금지) */
      prn_dev_set_port_status(0x00);
    }
  }
  return 0;
}
