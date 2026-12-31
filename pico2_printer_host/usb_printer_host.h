/*
 * usb_printer_host.h — TinyUSB 커스텀 Host 클래스: USB Printer Class (0x07) 호스트
 *
 * [미컴파일 스캐폴드] TinyUSB 0.18.x (pico-sdk 2.x) 기준.
 * TinyUSB 에는 Printer Host 클래스 드라이버가 내장되어 있지 않다(Printer 클래스는
 * device 전용). 그래서 usbh_app_driver_get_cb() 로 외부 호스트 드라이버를 등록한다.
 *
 * 구현 범위
 *  - 인터페이스 클래스 0x07 매칭 → 벌크 OUT / 벌크 IN 엔드포인트 열기
 *  - 마운트 시: GET_DEVICE_ID(제어 전송 0xA1/0x00) 로 프린터 IEEE-1284 ID 읽기
 *  - 벌크 IN 을 계속 무장해 프린터 상태/양방향 응답을 받아 앱 콜백으로 전달
 *  - printerh_write() 로 벌크 OUT 전송(≤64B 조각)
 */
#ifndef USB_PRINTER_HOST_H_
#define USB_PRINTER_HOST_H_

#include <stdint.h>
#include <stdbool.h>
#include "tusb.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 앱이 구현(정의)해야 하는 콜백 — main.c 에 있음 */
void printerh_on_mount(uint8_t daddr);
void printerh_on_umount(uint8_t daddr);
void printerh_on_status(const uint8_t* data, uint16_t len);     /* 벌크 IN 수신분 */
void printerh_on_device_id(const uint8_t* data, uint16_t len);  /* IEEE-1284 ID (길이 2B 접두 포함) */
void printerh_on_tx_complete(void);                             /* 벌크 OUT 1조각 전송 완료 */

/* 앱 → 드라이버 */
bool     printerh_mounted(void);
bool     printerh_tx_busy(void);
uint8_t  printerh_daddr(void);
/* 벌크 OUT 으로 최대 64바이트 전송 시도. 성공 시 true(완료는 on_tx_complete) */
bool     printerh_write(const uint8_t* data, uint16_t len);

#ifdef __cplusplus
}
#endif

#endif /* USB_PRINTER_HOST_H_ */
