/*
 * tusb_config.h — Pico H #1 (POS 쪽, USB Device = USB 프린터 클래스 0x07)
 *
 * TinyUSB 0.18.x (pico-sdk 2.x 동봉) 기준 설정.
 * 빌트인 클래스(CDC/MSC/HID…)는 전부 끄고, 우리가 만든 프린터 클래스 드라이버
 * (usb_printer_device.c, usbd_app_driver_get_cb 로 등록)만 사용한다.
 */
#ifndef TUSB_CONFIG_H_
#define TUSB_CONFIG_H_

#ifdef __cplusplus
extern "C" {
#endif

/* ---- 공통 ---- */
#define CFG_TUSB_MCU              OPT_MCU_RP2040
#define CFG_TUSB_OS               OPT_OS_PICO
#define CFG_TUSB_DEBUG            0

/* 0번 포트(네이티브 micro-USB)는 Device 모드 (POS PC 에 꽂힘) */
#define CFG_TUSB_RHPORT0_MODE     (OPT_MODE_DEVICE)
#ifndef CFG_TUSB_RHPORT1_MODE
#define CFG_TUSB_RHPORT1_MODE     (OPT_MODE_NONE)
#endif

/* ---- Device 설정 ---- */
#define CFG_TUD_ENABLED           1
#define CFG_TUD_ENDPOINT0_SIZE    64
#define CFG_TUD_ENDPOINT0_SIZE_MAX 64

/* 빌트인 클래스는 사용 안 함 (커스텀 프린터 드라이버 사용) */
#define CFG_TUD_CDC               0
#define CFG_TUD_MSC               0
#define CFG_TUD_HID               0
#define CFG_TUD_MIDI              0
#define CFG_TUD_VENDOR            0
#define CFG_TUD_USBTMC            0
#define CFG_TUD_DFU_RUNTIME       0
#define CFG_TUD_AUDIO             0
#define CFG_TUD_VIDEO             0

/* 우리 프린터 클래스 드라이버 버퍼 크기 (usb_printer_device.c 에서 사용) */
#define CFG_TUD_PRINTER_RX_BUFSIZE 4096u   /* POS → Pico1 벌크 OUT 링 버퍼 */
#define CFG_TUD_PRINTER_TX_BUFSIZE 512u    /* Pico1 → POS 벌크 IN 상태 버퍼 */
#define CFG_TUD_PRINTER_EPSIZE     64u

#ifdef __cplusplus
}
#endif

#endif /* TUSB_CONFIG_H_ */
