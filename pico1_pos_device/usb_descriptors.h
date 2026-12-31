/*
 * usb_descriptors.h — Pico H #1 (USB 프린터 클래스 0x07 / SubClass 1 / Protocol 2)
 */
#ifndef USB_DESCRIPTORS_H_
#define USB_DESCRIPTORS_H_

#include <stdint.h>

/* 프로토타입용 VID/PID.
 * 0x2E8A = Raspberry Pi (개발 보드용), PID 0x0107 은 이 프로젝트 임의값.
 * ※ 양산 시 VID/PID 및 Windows 드라이버(INF) 전략은 README_KR.md "배포 시 주의" 참고. */
#define RD_USB_VID          0x2E8A
#define RD_USB_PID          0x0107

#define RD_ITF_NUM          0
#define RD_EP_OUT           0x01u   /* POS → Pico1 (인쇄 데이터)  */
#define RD_EP_IN            0x82u   /* Pico1 → POS (상태/양방향)  */
#define RD_EP_SIZE          64u

/* 문자열 인덱스 */
enum {
  STR_IDX_LANGID = 0,
  STR_IDX_MANUFACTURER,
  STR_IDX_PRODUCT,
  STR_IDX_SERIAL,
  STR_IDX_COUNT
};

extern const uint8_t desc_device[];
extern const uint8_t desc_configuration[];
extern const uint8_t* const desc_string_table[STR_IDX_COUNT];
extern const uint16_t desc_string_table_len[STR_IDX_COUNT];
extern const uint8_t desc_lang_id[4];

#endif /* USB_DESCRIPTORS_H_ */
