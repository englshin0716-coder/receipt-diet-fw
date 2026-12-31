/*
 * usb_printer_device.h — TinyUSB 커스텀 Device 클래스: USB Printer Class (0x07)
 *
 * [미컴파일 스캐폴드] TinyUSB 0.18.x (pico-sdk 2.x) API 기준.
 * usbd_class_driver_t / usbd_edpt_* 는 비공개 헤더 "device/usbd_pvt.h" 에 선언되어
 * 있으므로 TinyUSB 버전에 따라 시그니처가 다를 수 있다(README_KR.md 참고).
 */
#ifndef USB_PRINTER_DEVICE_H_
#define USB_PRINTER_DEVICE_H_

#include <stdint.h>
#include <stdbool.h>
#include "tusb.h"

#ifdef __cplusplus
extern "C" {
#endif

/* USB Printer Class 1.1 §4.2 GET_PORT_STATUS 응답 비트 (TinyUSB printer.h 와 동일) */
#define PRN_STATUS_NOT_ERROR   0x08u   /* 1 = 오류 없음 */
#define PRN_STATUS_SELECTED    0x10u   /* 1 = 온라인(선택됨) */
#define PRN_STATUS_PAPER_EMPTY 0x20u   /* 1 = 용지 없음 */
#define PRN_STATUS_DEFAULT     (PRN_STATUS_NOT_ERROR | PRN_STATUS_SELECTED)

/* 앱 → 드라이버 */
void     prn_dev_init(void);
bool     prn_dev_mounted(void);
uint32_t prn_dev_rx_available(void);
uint32_t prn_dev_rx_read(uint8_t* dst, uint32_t max_len);
uint8_t  prn_dev_get_port_status(void);
void     prn_dev_set_port_status(uint8_t status);            /* Pico2 가 보고한 프린터 상태 반영 */
void     prn_dev_set_device_id(const uint8_t* ieee1284, uint16_t len); /* 길이 2B 접두 포함 전문 */
bool     prn_dev_tx_write(const uint8_t* data, uint16_t len); /* POS 로 보낼 양방향/상태 바이트 */
uint32_t prn_dev_tx_available(void);
void     prn_dev_soft_reset_hook(void (*cb)(void));          /* POS 가 SOFT_RESET 보내면 호출 */
void     prn_dev_poll(uint8_t rhport);                       /* main 루프에서 주기 호출: TX 링→벌크 IN */

/* 드라이버 콜백 (TinyUSB 내부에서 호출; 직접 부르지 말 것) */
void     prnd_init(void);
bool     prnd_deinit(void);
void     prnd_reset(uint8_t rhport);
uint16_t prnd_open(uint8_t rhport, const tusb_desc_interface_t* desc_itf, uint16_t max_len);
bool     prnd_control_xfer_cb(uint8_t rhport, uint8_t stage, const tusb_control_request_t* request);
bool     prnd_xfer_cb(uint8_t rhport, uint8_t ep_addr, xfer_result_t result, uint32_t xferred_bytes);

#ifdef __cplusplus
}
#endif

#endif /* USB_PRINTER_DEVICE_H_ */
