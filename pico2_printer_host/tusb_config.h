/*
 * tusb_config.h — Pico H #2 (프린터 쪽, USB Host, 네이티브 micro-USB + OTG 젠더)
 *
 * TinyUSB 0.18.x (pico-sdk 2.x 동봉) 기준.
 * 네이티브 USB 컨트롤러(RP2040 USB 1.1 Host 지원)를 Full-Speed Host 로 사용한다.
 *  - Pico-PIO-USB 는 쓰지 않는다(핀 2개·PIO 0 소모, 클럭 120MHz 고정 제약).
 *  - 전원: VBUS(Pin 40) 에 5V 가 들어와야 호스트 모드가 동작한다(배선도 참고).
 *  - 빌트인 클래스(HID/MSC/CDC…)는 전부 끄고, 커스텀 프린터 호스트 드라이버만 쓴다.
 */
#ifndef TUSB_CONFIG_H_
#define TUSB_CONFIG_H_

#ifdef __cplusplus
extern "C" {
#endif

#define CFG_TUSB_MCU              OPT_MCU_RP2040
#define CFG_TUSB_OS               OPT_OS_PICO
#define CFG_TUSB_DEBUG            0

/* 0번 포트 = 네이티브 micro-USB, Host + Full Speed */
#ifndef CFG_TUSB_RHPORT0_MODE
#define CFG_TUSB_RHPORT0_MODE     (OPT_MODE_HOST | OPT_MODE_FULL_SPEED)
#endif
#ifndef CFG_TUSB_RHPORT1_MODE
#define CFG_TUSB_RHPORT1_MODE     (OPT_MODE_NONE)
#endif

/* ---- Host 설정 ---- */
#define CFG_TUH_ENABLED           1
#define CFG_TUH_MAX_SPEED         OPT_MODE_FULL_SPEED
#define CFG_TUH_ENUMERATION_BUFSIZE 256
#define CFG_TUH_DEVICE_MAX        1
#define CFG_TUH_ENDPOINT_MAX      4
#define CFG_TUH_API_EDPT_XFER     1   /* tuh_edpt_xfer() 사용에 필수 */

/* 빌트인 호스트 클래스는 모두 끔 (커스텀 프린터 드라이버 사용) */
#define CFG_TUH_HUB               0
#define CFG_TUH_HID               0
#define CFG_TUH_MSC               0
#define CFG_TUH_CDC               0
#define CFG_TUH_VENDOR            0
#define CFG_TUH_MIDI              0
#define CFG_TUH_AUDIO             0
#define CFG_TUH_VIDEO             0

#ifdef __cplusplus
}
#endif

#endif /* TUSB_CONFIG_H_ */
