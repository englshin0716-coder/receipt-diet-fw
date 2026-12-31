/*
 * usb_descriptors.c — Pico H #1 USB Device 서술자
 *
 * 인터페이스: bInterfaceClass = 0x07 (Printer), SubClass = 0x01 (Printer),
 *             Protocol = 0x02 (Bidirectional)
 *   EP 0x01 OUT (Bulk 64B): POS → Pico1 인쇄 데이터(ESC/POS)
 *   EP 0x82 IN  (Bulk 64B): Pico1 → POS 상태/양방향 응답(프린터가 준 바이트 그대로)
 *
 * Windows 의 usbprint.sys(범용 USB Printing Support)가 클래스만 보고 바인딩할 수
 * 있도록 Device Class 는 0(인터페이스별) + Interface Class 7 로 둔다.
 *
 * [미컴파일] arm-none-eabi-gcc / cmake / pico-sdk 가 없는 환경에서 작성한 스캐폴드임.
 */
#include <string.h>
#include "tusb.h"
#include "usb_descriptors.h"

/* ---------------- Device descriptor (18B) ---------------- */
const uint8_t desc_device[18] = {
  18, TUSB_DESC_DEVICE,
  U16_TO_U8S_LE(0x0200),
  0x00, 0x00, 0x00,              /* bDeviceClass/SubClass/Protocol: interface-defined */
  CFG_TUD_ENDPOINT0_SIZE,
  U16_TO_U8S_LE(RD_USB_VID),
  U16_TO_U8S_LE(RD_USB_PID),
  U16_TO_U8S_LE(0x0100),         /* bcdDevice */
  STR_IDX_MANUFACTURER, STR_IDX_PRODUCT, STR_IDX_SERIAL,
  0x01                           /* bNumConfigurations */
};

/* ---------------- Configuration descriptor (9+9+7+7 = 32B) ---------------- */
const uint8_t desc_configuration[] = {
  /* Configuration descriptor */
  9, TUSB_DESC_CONFIGURATION,
  U16_TO_U8S_LE(9 + 9 + 7 + 7),
  0x01,                          /* bNumInterfaces */
  0x01,                          /* bConfigurationValue */
  0x00,                          /* iConfiguration */
  0x80,                          /* bmAttributes: bus powered, no remote wakeup */
  0x64,                          /* bMaxPower: 100 x 2mA = 200mA */

  /* Interface descriptor — Printer Class 7 / SubClass 1 / Protocol 2 */
  9, TUSB_DESC_INTERFACE,
  0x00,                          /* bInterfaceNumber */
  0x00,                          /* bAlternateSetting */
  0x02,                          /* bNumEndpoints */
  0x07,                          /* bInterfaceClass = Printer */
  0x01,                          /* bInterfaceSubClass = Printer */
  0x02,                          /* bInterfaceProtocol = Bidirectional */
  0x00,                          /* iInterface */

  /* Endpoint OUT — 인쇄 데이터 수신 */
  7, TUSB_DESC_ENDPOINT,
  RD_EP_OUT,
  TUSB_XFER_BULK,
  U16_TO_U8S_LE(RD_EP_SIZE),
  0x00,

  /* Endpoint IN — 상태/양방향 응답 */
  7, TUSB_DESC_ENDPOINT,
  RD_EP_IN,
  TUSB_XFER_BULK,
  U16_TO_U8S_LE(RD_EP_SIZE),
  0x00
};

/* ---------------- String descriptors (ASCII → UTF-16LE) ---------------- */
const uint8_t desc_lang_id[4] = { 0x04, TUSB_DESC_STRING, 0x09, 0x04 };

static const uint8_t string_manufacturer[] = { 0x18, 0x03, 0x52, 0x00, 0x65, 0x00, 0x63, 0x00, 0x65, 0x00, 0x69, 0x00, 0x70, 0x00, 0x74, 0x00, 0x44, 0x00, 0x69, 0x00, 0x65, 0x00, 0x74, 0x00 };
static const uint8_t string_product[]      = { 0x3A, 0x03, 0x52, 0x00, 0x65, 0x00, 0x63, 0x00, 0x65, 0x00, 0x69, 0x00, 0x70, 0x00, 0x74, 0x00, 0x20, 0x00, 0x44, 0x00, 0x69, 0x00, 0x65, 0x00, 0x74, 0x00, 0x20, 0x00, 0x50, 0x00, 0x69, 0x00, 0x63, 0x00, 0x6F, 0x00, 0x20, 0x00, 0x23, 0x00, 0x31, 0x00, 0x20, 0x00, 0x50, 0x00, 0x72, 0x00, 0x69, 0x00, 0x6E, 0x00, 0x74, 0x00, 0x65, 0x00, 0x72, 0x00 };
static const uint8_t string_serial[]       = { 0x18, 0x03, 0x52, 0x00, 0x44, 0x00, 0x32, 0x00, 0x30, 0x00, 0x32, 0x00, 0x36, 0x00, 0x2D, 0x00, 0x30, 0x00, 0x30, 0x00, 0x30, 0x00, 0x31, 0x00 };

const uint8_t* const desc_string_table[STR_IDX_COUNT] = {
  desc_lang_id,
  string_manufacturer,
  string_product,
  string_serial
};

const uint16_t desc_string_table_len[STR_IDX_COUNT] = {
  sizeof(desc_lang_id),
  sizeof(string_manufacturer),
  sizeof(string_product),
  sizeof(string_serial)
};

/* ---------------- TinyUSB Device 콜백 (usbd.h) ---------------- */
uint8_t const* tud_descriptor_device_cb(void) { return desc_device; }

uint8_t const* tud_descriptor_configuration_cb(uint8_t index) {
  (void)index;
  return desc_configuration;
}

uint16_t const* tud_descriptor_string_cb(uint8_t index, uint16_t langid) {
  (void)langid;
  static uint16_t desc_str[1 + 32];
  uint8_t chr_count = 0;
  if (index == 0) {
    memcpy(&desc_str[1], desc_lang_id + 2, 2);
    chr_count = 1;
  } else if (index < STR_IDX_COUNT) {
    const uint8_t* str = desc_string_table[index];
    uint16_t len = desc_string_table_len[index];
    chr_count = (uint8_t)((len - 2) / 2);
    if (chr_count > 32) chr_count = 32;
    memcpy(&desc_str[1], str + 2, (size_t)chr_count * 2);
  } else {
    return NULL;
  }
  desc_str[0] = (uint16_t)(((uint16_t)TUSB_DESC_STRING << 8) | (uint16_t)(2 * chr_count + 2));
  return desc_str;
}
