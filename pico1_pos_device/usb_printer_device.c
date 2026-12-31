/*
 * usb_printer_device.c — TinyUSB Device 커스텀 클래스: USB Printer Class (0x07)
 * =============================================================================
 * [미컴파일 스캐폴드] arm-none-eabi-gcc / pico-sdk / TinyUSB 가 없는 환경에서 작성.
 * 컴파일·실기 검증 전에는 사용하지 말 것. (호스트 PC 에서 먼저 빌드할 것)
 *
 * 하는 일
 *  - POS PC 에게는 USB 프린터(클래스 7, 양방향 프로토콜 2)로 보인다.
 *  - 벌크 OUT(EP 0x01)으로 들어오는 ESC/POS 원시 바이트를 링 버퍼에 쌓고
 *    main.c 가 읽어가도록 한다(작업 단위 버퍼링·다이어트 필터는 main.c 담당).
 *  - 클래스 제어 요청 3종을 구현한다 (USB Printer Class 1.1):
 *      0x00 GET_DEVICE_ID    (IN)  → IEEE-1284 Device ID (Pico2 가 실제 EPSON 에서
 *                                    읽어 전달한 문자열로 덮어쓴다; 없으면 범용 문자열)
 *      0x01 GET_PORT_STATUS  (IN)  → 1바이트 (프린터가 보고한 상태를 그대로 반영)
 *      0x02 SOFT_RESET       (OUT) → 진행 중 작업 폐기 훅 호출
 *  - 벌크 IN(EP 0x82)으로 프린터가 돌려준 상태/응답 바이트(Pico2 가 UART 로 전달)를
 *    POS 에 그대로 보낸다. (가짜 "정상"을 만들지 않는다)
 *
 * TinyUSB 0.18.x 기준. (usbd_class_driver_t 시그니처: init void, reset void,
 * open 은 (rhport, tusb_desc_interface_t const*, max_len) → uint16_t)
 */
#include "tusb.h"
#include "device/usbd_pvt.h"
#include "usb_printer_device.h"
#include "usb_descriptors.h"

/* ---------- 링 버퍼 (SPSC: 한쪽은 IRQ/콜백, 한쪽은 main) ---------- */
typedef struct {
  uint8_t* buf;
  uint16_t size;
  volatile uint16_t head;   /* write */
  volatile uint16_t tail;   /* read  */
  volatile uint16_t count;  /* 현재 바이트 수 */
} ring_t;

static uint8_t s_rx_mem[CFG_TUD_PRINTER_RX_BUFSIZE];
static uint8_t s_tx_mem[CFG_TUD_PRINTER_TX_BUFSIZE];
static ring_t s_rx = { s_rx_mem, (uint16_t)sizeof(s_rx_mem), 0, 0, 0 };
static ring_t s_tx = { s_tx_mem, (uint16_t)sizeof(s_tx_mem), 0, 0, 0 };

static bool ring_push(ring_t* r, uint8_t b) {
  if (r->count >= r->size) return false;
  r->buf[r->head] = b;
  r->head = (uint16_t)((r->head + 1u) % r->size);
  r->count++;
  return true;
}

static uint16_t ring_peek(ring_t* r, uint8_t* dst, uint16_t n) {
  uint16_t got = 0;
  while (got < n && r->count > 0) {
    dst[got++] = r->buf[r->tail];
    r->tail = (uint16_t)((r->tail + 1u) % r->size);
    r->count--;
  }
  return got;
}

static void ring_clear(ring_t* r) { r->head = r->tail = r->count = 0; }

/* ---------- 상태 ---------- */
static bool     s_mounted = false;
static uint8_t  s_ep_out = 0, s_ep_in = 0;
static bool     s_in_busy = false;
static uint8_t  s_epout_buf[RD_EP_SIZE];
static uint8_t  s_epin_buf[RD_EP_SIZE];
static uint8_t  s_port_status = PRN_STATUS_DEFAULT;
static void   (*s_soft_reset_cb)(void) = NULL;

/* IEEE-1284 Device ID: 첫 2바이트가 빅엔디언 전체 길이(2 포함) */
static uint8_t s_dev_id[2 + 256];
static uint16_t s_dev_id_len = 0;

static void dev_id_set_ascii(const char* body) {
  uint16_t n = 0;
  while (body[n] && (uint16_t)(n + 2) < (uint16_t)sizeof(s_dev_id)) n++;
  uint16_t total = (uint16_t)(n + 2);
  s_dev_id[0] = (uint8_t)(total >> 8);
  s_dev_id[1] = (uint8_t)(total & 0xFF);
  for (uint16_t i = 0; i < n; i++) s_dev_id[2 + i] = (uint8_t)body[i];
  s_dev_id_len = total;
}

/* ---------- API ---------- */
void prn_dev_init(void) {
  ring_clear(&s_rx);
  ring_clear(&s_tx);
  s_mounted = false;
  s_in_busy = false;
  s_port_status = PRN_STATUS_DEFAULT;
  /* Pico2 가 실제 프린터 ID 를 보내오기 전까지 쓰는 범용 폴백 */
  dev_id_set_ascii("MFG:ReceiptDiet;MDL:Receipt Diet Bridge;CMD:ESC/POS;CLS:PRINTER;");
}

bool prn_dev_mounted(void) { return s_mounted; }
uint32_t prn_dev_rx_available(void) { return s_rx.count; }
uint32_t prn_dev_tx_available(void) { return (uint32_t)(s_tx.size - s_tx.count); }
uint8_t  prn_dev_get_port_status(void) { return s_port_status; }
void     prn_dev_set_port_status(uint8_t status) { s_port_status = status; }
void     prn_dev_soft_reset_hook(void (*cb)(void)) { s_soft_reset_cb = cb; }

uint32_t prn_dev_rx_read(uint8_t* dst, uint32_t max_len) {
  uint32_t got = 0;
  while (got < max_len && s_rx.count > 0) {
    dst[got++] = s_rx.buf[s_rx.tail];
    s_rx.tail = (uint16_t)((s_rx.tail + 1u) % s_rx.size);
    s_rx.count--;
  }
  return got;
}

void prn_dev_set_device_id(const uint8_t* ieee1284, uint16_t len) {
  if (!ieee1284 || len < 2) return;
  uint16_t declared = (uint16_t)(((uint16_t)ieee1284[0] << 8) | ieee1284[1]);
  if (declared < 2 || declared > len) declared = len;
  if (declared > sizeof(s_dev_id)) declared = (uint16_t)sizeof(s_dev_id);
  for (uint16_t i = 0; i < declared; i++) s_dev_id[i] = ieee1284[i];
  /* 길이 필드가 선언값보다 클 수 없으므로 다시 계산해 둔다 */
  s_dev_id[0] = (uint8_t)(declared >> 8);
  s_dev_id[1] = (uint8_t)(declared & 0xFF);
  s_dev_id_len = declared;
}

bool prn_dev_tx_write(const uint8_t* data, uint16_t len) {
  if (!data || len == 0) return true;
  for (uint16_t i = 0; i < len; i++) {
    if (!ring_push(&s_tx, data[i])) return false;   /* 가득 차면 나머지는 버림(상태 바이트는 재조회 가능) */
  }
  return true;
}

/* ---------- 내부: 벌크 OUT/IN 전송 관리 ---------- */
static void arm_out(uint8_t rhport) {
  if (!s_mounted || !s_ep_out) return;
  /* 이전 전송이 아직 살아 있으면(usbd_edpt_busy) 재무장하지 않는다 */
  if (!usbd_edpt_busy(rhport, s_ep_out)) {
    usbd_edpt_xfer(rhport, s_ep_out, s_epout_buf, RD_EP_SIZE);
  }
}

static void try_in(uint8_t rhport) {
  if (!s_mounted || !s_ep_in || s_in_busy) return;
  if (s_tx.count == 0) return;
  uint16_t n = ring_peek(&s_tx, s_epin_buf, RD_EP_SIZE);
  if (n == 0) return;
  s_in_busy = true;
  if (!usbd_edpt_xfer(rhport, s_ep_in, s_epin_buf, n)) {
    s_in_busy = false;
  }
}

/* ---------- USBD 드라이버 콜백 ---------- */
void prnd_init(void) {
  prn_dev_init();
}

bool prnd_deinit(void) {
  s_mounted = false;
  return true;
}

void prnd_reset(uint8_t rhport) {
  (void)rhport;
  s_mounted = false;
  s_in_busy = false;
  ring_clear(&s_rx);
  ring_clear(&s_tx);
  if (s_ep_out) usbd_edpt_close(rhport, s_ep_out);
  if (s_ep_in)  usbd_edpt_close(rhport, s_ep_in);
  s_ep_out = s_ep_in = 0;
}

uint16_t prnd_open(uint8_t rhport, const tusb_desc_interface_t* desc_itf, uint16_t max_len) {
  if (desc_itf->bInterfaceClass != 0x07 /* Printer */) return 0;
  if (desc_itf->bNumEndpoints != 2) return 0;

  const uint8_t* p_desc = tu_desc_next(desc_itf);
  const uint8_t* desc_end = (const uint8_t*)desc_itf + max_len;
  uint8_t found = 0;

  while (found < desc_itf->bNumEndpoints && p_desc < desc_end) {
    while (p_desc < desc_end && tu_desc_type(p_desc) != TUSB_DESC_ENDPOINT) {
      p_desc = tu_desc_next(p_desc);
    }
    if (p_desc >= desc_end) break;

    const tusb_desc_endpoint_t* ep = (const tusb_desc_endpoint_t*)p_desc;
    if (!usbd_edpt_open(rhport, ep)) return 0;

    if (tu_edpt_dir(ep->bEndpointAddress) == TUSB_DIR_OUT) {
      s_ep_out = ep->bEndpointAddress;
    } else {
      s_ep_in = ep->bEndpointAddress;
    }
    found++;
    p_desc = tu_desc_next(p_desc);
  }

  if (!s_ep_out || !s_ep_in) return 0;

  s_mounted = true;
  s_in_busy = false;
  arm_out(rhport);   /* 첫 벌크 OUT 수신 무장 */
  return (uint16_t)((uintptr_t)p_desc - (uintptr_t)desc_itf);
}

bool prnd_control_xfer_cb(uint8_t rhport, uint8_t stage, const tusb_control_request_t* request) {
  if (stage != CONTROL_STAGE_SETUP) return true;   /* DATA/ACK 단계는 코어가 처리 */

  if (request->bmRequestType_bit.type == TUSB_REQ_TYPE_CLASS &&
      request->bmRequestType_bit.recipient == TUSB_REQ_RCPT_INTERFACE) {
    switch (request->bRequest) {
      case 0x00: /* GET_DEVICE_ID */
        if (request->bmRequestType_bit.direction == TUSB_DIR_IN) {
          uint16_t id_len = s_dev_id_len;
          if (id_len < 2) id_len = 2;
          if (id_len > (uint16_t)sizeof(s_dev_id)) id_len = (uint16_t)sizeof(s_dev_id);
          uint16_t n = (id_len < request->wLength) ? id_len : request->wLength;
          return tud_control_xfer(rhport, request, s_dev_id, n);
        }
        break;

      case 0x01: /* GET_PORT_STATUS */
        if (request->bmRequestType_bit.direction == TUSB_DIR_IN) {
          return tud_control_xfer(rhport, request, &s_port_status, 1);
        }
        break;

      case 0x02: /* SOFT_RESET */
        if (request->bmRequestType_bit.direction == TUSB_DIR_OUT) {
          ring_clear(&s_rx);
          ring_clear(&s_tx);
          s_in_busy = false;
          if (s_soft_reset_cb) s_soft_reset_cb();
          return tud_control_xfer(rhport, request, NULL, 0);
        }
        break;

      default:
        break;
    }
  }
  return false;
}

bool prnd_xfer_cb(uint8_t rhport, uint8_t ep_addr, xfer_result_t result, uint32_t xferred_bytes) {
  if (ep_addr == s_ep_out) {
    if (result == XFER_RESULT_SUCCESS) {
      for (uint32_t i = 0; i < xferred_bytes; i++) {
        (void)ring_push(&s_rx, s_epout_buf[i]);   /* 넘치면 버림 — main 이 PID/작업 타임아웃으로 감지 */
      }
    }
    arm_out(rhport);   /* 다음 OUT 무장 */
    return true;
  }
  if (ep_addr == s_ep_in) {
    s_in_busy = false;
    try_in(rhport);
    return true;
  }
  return false;
}

/* ---------- 앱 드라이버 등록 ---------- */
static const usbd_class_driver_t s_printer_drv = {
  .name            = "RD_PRINTER",
  .init            = prnd_init,
  .deinit          = prnd_deinit,
  .reset           = prnd_reset,
  .open            = prnd_open,
  .control_xfer_cb = prnd_control_xfer_cb,
  .xfer_cb         = prnd_xfer_cb,
  .sof             = NULL,
};

usbd_class_driver_t const* usbd_app_driver_get_cb(uint8_t* driver_count) {
  *driver_count = 1;
  return &s_printer_drv;
}

/* main.c 가 주기적으로 호출: TX 링에 상태 바이트가 생기면 벌크 IN 전송 개시 */
void prn_dev_poll(uint8_t rhport) {
  try_in(rhport);
}
