/*
 * usb_printer_host.c — TinyUSB Host 커스텀 클래스 드라이버 (USB Printer Class 0x07)
 * =============================================================================
 * [미컴파일 스캐폴드] TinyUSB 0.18.x API 기준.
 *  - usbh_class_driver_t (host/usbh_pvt.h): init/deinit/open/set_config/xfer_cb/close
 *  - tuh_edpt_open / tuh_edpt_xfer / tuh_control_xfer (host/usbh.h)
 * TinyUSB 버전이 다르면 콜백 시그니처가 조금씩 다를 수 있다(README_KR.md 참고).
 */
#include <string.h>
#include "tusb.h"
#include "host/usbh.h"
#include "host/usbh_pvt.h"
#include "usb_printer_host.h"

#define PRN_CLASS_CODE 0x07u
#define EP_BUF_LEN     64u
#define ID_BUF_LEN     258u

static bool     s_mounted = false;
static uint8_t  s_daddr = 0;
static uint8_t  s_itf_num = 0;
static uint8_t  s_ep_out = 0;
static uint8_t  s_ep_in = 0;
static bool     s_tx_busy = false;
static bool     s_rx_armed = false;
static uint8_t  s_tx_buf[EP_BUF_LEN];
static uint8_t  s_rx_buf[EP_BUF_LEN];
static uint8_t  s_id_buf[ID_BUF_LEN];
static tusb_control_request_t s_id_req;

static bool arm_status_in(void) {
  if (!s_mounted || !s_ep_in || s_rx_armed) return false;
  tuh_xfer_t x;
  memset(&x, 0, sizeof(x));
  x.daddr = s_daddr;
  x.ep_addr = s_ep_in;
  x.buffer = s_rx_buf;
  x.buflen = sizeof(s_rx_buf);
  x.complete_cb = NULL;
  x.user_data = 0;
  s_rx_armed = true;
  if (!tuh_edpt_xfer(&x)) { s_rx_armed = false; return false; }
  return true;
}

static void id_complete_cb(tuh_xfer_t* xfer) {
  if (!xfer) return;
  if (xfer->result == XFER_RESULT_SUCCESS && xfer->actual_len >= 2) {
    uint16_t n = (uint16_t)xfer->actual_len;
    if (n > ID_BUF_LEN) n = ID_BUF_LEN;
    printerh_on_device_id(s_id_buf, n);
  }
}

static void request_device_id(void) {
  memset(&s_id_req, 0, sizeof(s_id_req));
  s_id_req.bmRequestType = 0xA1;      /* D2H | Class | Interface */
  s_id_req.bRequest      = 0x00;      /* GET_DEVICE_ID */
  s_id_req.wValue        = 0;
  s_id_req.wIndex        = s_itf_num;
  s_id_req.wLength       = ID_BUF_LEN;
  tuh_xfer_t x;
  memset(&x, 0, sizeof(x));
  x.daddr = s_daddr;
  x.ep_addr = 0;
  x.setup = &s_id_req;
  x.buffer = s_id_buf;
  x.complete_cb = id_complete_cb;
  x.user_data = 0;
  (void)tuh_control_xfer(&x);
}

/* ---------------- 앱 API ---------------- */
bool    printerh_mounted(void)   { return s_mounted; }
bool    printerh_tx_busy(void)   { return s_tx_busy; }
uint8_t printerh_daddr(void)     { return s_daddr; }

bool printerh_write(const uint8_t* data, uint16_t len) {
  if (!s_mounted || s_tx_busy || !s_ep_out) return false;
  if (!data || len == 0 || len > EP_BUF_LEN) return false;
  memcpy(s_tx_buf, data, len);
  tuh_xfer_t x;
  memset(&x, 0, sizeof(x));
  x.daddr = s_daddr;
  x.ep_addr = s_ep_out;
  x.buffer = s_tx_buf;
  x.buflen = len;
  x.complete_cb = NULL;
  x.user_data = 0;
  s_tx_busy = true;
  if (!tuh_edpt_xfer(&x)) { s_tx_busy = false; return false; }
  return true;
}

/* ---------------- Host 클래스 드라이버 콜백 (TinyUSB 0.18) ---------------- */
static bool prnh_init(void) {
  s_mounted = false;
  s_ep_out = s_ep_in = 0;
  s_tx_busy = false;
  s_rx_armed = false;
  return true;
}

static bool prnh_deinit(void) {
  s_mounted = false;
  return true;
}

static bool prnh_open(uint8_t rhport, uint8_t daddr, tusb_desc_interface_t const* desc_itf, uint16_t max_len) {
  (void)rhport;
  if (desc_itf->bInterfaceClass != PRN_CLASS_CODE) return false;

  const uint8_t* p_desc = (const uint8_t*)desc_itf;
  const uint8_t* desc_end = p_desc + max_len;
  uint8_t found = 0;
  p_desc = tu_desc_next(p_desc);

  while (found < desc_itf->bNumEndpoints && p_desc < desc_end) {
    while (p_desc < desc_end && tu_desc_type(p_desc) != TUSB_DESC_ENDPOINT) {
      p_desc = tu_desc_next(p_desc);
    }
    if (p_desc >= desc_end) break;
    const tusb_desc_endpoint_t* ep = (const tusb_desc_endpoint_t*)p_desc;
    if (!tuh_edpt_open(daddr, ep)) return false;
    if (tu_edpt_dir(ep->bEndpointAddress) == TUSB_DIR_OUT) {
      s_ep_out = ep->bEndpointAddress;
    } else {
      s_ep_in = ep->bEndpointAddress;
    }
    found++;
    p_desc = tu_desc_next(p_desc);
  }
  return (s_ep_out != 0);   /* 벌크 OUT 이 있어야 인쇄 데이터를 보낼 수 있다 */
}

static bool prnh_set_config(uint8_t daddr, uint8_t itf_num) {
  s_daddr = daddr;
  s_itf_num = itf_num;
  s_mounted = true;
  s_tx_busy = false;
  s_rx_armed = false;
  request_device_id();      /* 실제 프린터 IEEE-1284 ID 요청 → on_device_id */
  arm_status_in();          /* 상태/양방향 응답 수신 무장 */
  printerh_on_mount(daddr);
  return true;
}

static bool prnh_xfer_cb(uint8_t daddr, uint8_t ep_addr, xfer_result_t result, uint32_t xferred_bytes) {
  (void)daddr;
  if (ep_addr == s_ep_out) {
    s_tx_busy = false;
    printerh_on_tx_complete();
    return true;
  }
  if (ep_addr == s_ep_in) {
    s_rx_armed = false;
    if (result == XFER_RESULT_SUCCESS && xferred_bytes > 0) {
      printerh_on_status(s_rx_buf, (uint16_t)xferred_bytes);
    }
    if (s_mounted) arm_status_in();   /* 다음 상태 수신 재무장 */
    return true;
  }
  return false;
}

static void prnh_close(uint8_t daddr) {
  (void)daddr;
  s_mounted = false;
  s_tx_busy = false;
  s_rx_armed = false;
  s_ep_out = s_ep_in = 0;
  printerh_on_umount(daddr);
}

static const usbh_class_driver_t s_printer_host_drv = {
  .name       = "RD_PRINTER_HOST",
  .init       = prnh_init,
  .deinit     = prnh_deinit,
  .open       = prnh_open,
  .set_config = prnh_set_config,
  .xfer_cb    = prnh_xfer_cb,
  .close      = prnh_close,
};

usbh_class_driver_t const* usbh_app_driver_get_cb(uint8_t* driver_count) {
  *driver_count = 1;
  return &s_printer_host_drv;
}
