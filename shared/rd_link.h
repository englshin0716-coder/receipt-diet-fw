/*
 * rd_link.h — 영수증 다이어트 2단계: Pico H #1 ↔ Pico H #2 4선 UART 링크 프로토콜
 * =============================================================================
 * 물리 계층: UART0, 3.3V TTL, 921600 bps, 8N1  (펌웨어 1.0 기본값, 양쪽 동일)
 *
 * 프레임 형식 (little-endian):
 *   +------+------+------+-----+--------+--------+-----------+------+------+
 *   | 0xA5 | 0x5A | type | seq | len_lo | len_hi | payload…  | crcL | crcH |
 *   +------+------+------+-----+--------+--------+-----------+------+------+
 *   CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF) 계산 범위: type..payload 끝
 *   len = payload 바이트 수 (0..RD_LINK_MAX_PAYLOAD)
 *
 * 흐름 제어:
 *   - RD_FRAME_DATA 는 "정지-대기(stop-and-wait)": 보낸 쪽은 한 조각(≤512B)을 보내고
 *     RD_FRAME_ACK(같은 seq) 를 받은 뒤 다음 조각을 보낸다. (Pico #2 의 USB 벌크 OUT
 *     NAK 로 프린터가 느려질 때 UART 수신 버퍼가 넘치는 것을 막기 위함)
 *   - 그 밖의 상태/ID/PING 프레임은 ACK 없이 보낸다(작고 드묾).
 *
 * 왜 4선(TX/RX/GND/VBUS)만으로 충분한가:
 *   프린터의 양방향(bulk IN) 상태 바이트와 IEEE-1284 Device ID 는 반대 방향 UART
 *   (Pico #2 GP0 TX → Pico #1 GP1 RX)로 그대로 실어 보내고, Pico #1 이 USB 벌크 IN /
 *   GET_PORT_STATUS 로 POS 에 전달한다. 하드웨어 RTS/CTS 없이 위 ACK 로 흐름을 제어한다.
 */
#ifndef RD_LINK_H
#define RD_LINK_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define RD_LINK_SOF1              0xA5u
#define RD_LINK_SOF2              0x5Au
#define RD_LINK_HEADER_LEN        6u     /* SOF1 SOF2 type seq lenL lenH */
#define RD_LINK_CRC_LEN           2u
#define RD_LINK_MAX_PAYLOAD       640u   /* DATA 조각 512 + 여유 */
#define RD_LINK_DATA_CHUNK        512u   /* DATA 프레임 1개 최대 payload */

/* 프레임 종류 */
enum {
  RD_FRAME_DATA   = 0x01, /* Pico1→Pico2: 인쇄 데이터(ESC/POS) 조각. ACK 필요 */
  RD_FRAME_ACK    = 0x02, /* 양방향: payload[0]=확인한 seq (1바이트) */
  RD_FRAME_NAK    = 0x06, /* Pico2→Pico1: payload[0]=seq, payload[1]=사유 코드 */
  RD_FRAME_STATUS = 0x03, /* Pico2→Pico1: 프린터 bulk IN 상태/응답 바이트 그대로 */
  RD_FRAME_ID     = 0x04, /* Pico2→Pico1: IEEE-1284 Device ID 전문(길이 2B 포함) */
  RD_FRAME_PING   = 0x05, /* Pico1→Pico2: 생존 확인 */
};

/* NAK 사유 코드 */
enum {
  RD_NAK_NO_PRINTER = 1, /* 프린터 미연결/미열거 */
  RD_NAK_TX_TIMEOUT = 2, /* 벌크 OUT 전송 타임아웃(프린터 무응답) */
  RD_NAK_BAD_FRAME  = 3, /* CRC/길이 오류 */
  RD_NAK_PRINTER_ERR= 4, /* 전송 중 STALL/에러 */
};

/* CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF, no reflect, xorout 0) */
static inline uint16_t rd_crc16_update(uint16_t crc, uint8_t b) {
  crc ^= (uint16_t)b << 8;
  for (int i = 0; i < 8; i++) {
    crc = (crc & 0x8000u) ? (uint16_t)((crc << 1) ^ 0x1021u) : (uint16_t)(crc << 1);
  }
  return crc;
}

static inline uint16_t rd_crc16(const uint8_t* data, size_t len) {
  uint16_t crc = 0xFFFFu;
  for (size_t i = 0; i < len; i++) crc = rd_crc16_update(crc, data[i]);
  return crc;
}

/* 프레임 인코더: out 버퍼(헤더+payload+CRC 수용)에 써넣고 전체 길이를 반환. 실패 시 0 */
static inline size_t rd_link_encode(uint8_t type, uint8_t seq, const uint8_t* payload,
                                    uint16_t len, uint8_t* out, size_t out_cap) {
  if (len > RD_LINK_MAX_PAYLOAD) return 0;
  size_t total = RD_LINK_HEADER_LEN + (size_t)len + RD_LINK_CRC_LEN;
  if (out_cap < total) return 0;
  out[0] = RD_LINK_SOF1;
  out[1] = RD_LINK_SOF2;
  out[2] = type;
  out[3] = seq;
  out[4] = (uint8_t)(len & 0xFFu);
  out[5] = (uint8_t)(len >> 8);
  if (len && payload) {
    for (uint16_t i = 0; i < len; i++) out[RD_LINK_HEADER_LEN + i] = payload[i];
  }
  uint16_t crc = rd_crc16(&out[2], (size_t)len + 4u);
  out[RD_LINK_HEADER_LEN + len]     = (uint8_t)(crc & 0xFFu);
  out[RD_LINK_HEADER_LEN + len + 1] = (uint8_t)(crc >> 8);
  return total;
}

/* 스트림 수신 파서 상태 (수신측에서 하나 두고 바이트를 넣어가며 사용) */
typedef struct {
  uint8_t  buf[RD_LINK_HEADER_LEN + RD_LINK_MAX_PAYLOAD + RD_LINK_CRC_LEN];
  uint16_t pos;
  uint16_t need;       /* 헤더를 읽은 뒤 채워야 할 총 프레임 길이 (0이면 헤더 수집 중) */
  uint8_t  type;
  uint8_t  seq;
  uint16_t len;
  uint32_t crc_errors;
  uint32_t frames_ok;
} rd_link_parser_t;

static inline void rd_link_parser_reset(rd_link_parser_t* p) {
  p->pos = 0;
  p->need = 0;
  p->type = 0;
  p->seq = 0;
  p->len = 0;
}

static inline void rd_link_parser_init(rd_link_parser_t* p) {
  rd_link_parser_reset(p);
  p->crc_errors = 0;
  p->frames_ok = 0;
}

/*
 * 바이트 1개를 넣는다. 완성된 프레임이 있으면 true 를 반환하고
 * *out_type / *out_seq / payload 포인터(p->buf + HEADER_LEN) / *out_len 을 채운다.
 * payload 포인터는 다음 rd_link_parser_feed 호출 전까지 유효하다.
 */
static inline bool rd_link_parser_feed(rd_link_parser_t* p, uint8_t b,
                                       uint8_t* out_type, uint8_t* out_seq,
                                       const uint8_t** out_payload, uint16_t* out_len) {
  if (p->pos == 0) {
    if (b == RD_LINK_SOF1) p->buf[p->pos++] = b;
    return false;
  }
  if (p->pos == 1) {
    if (b == RD_LINK_SOF2) {
      p->buf[p->pos++] = b;
    } else if (b == RD_LINK_SOF1) {
      p->pos = 1; /* 연속 SOF1 유지 */
    } else {
      p->pos = 0;
    }
    return false;
  }
  if (p->pos >= (uint16_t)sizeof(p->buf)) rd_link_parser_reset(p);

  p->buf[p->pos++] = b;

  if (p->pos == RD_LINK_HEADER_LEN) {
    p->type = p->buf[2];
    p->seq  = p->buf[3];
    p->len  = (uint16_t)p->buf[4] | ((uint16_t)p->buf[5] << 8);
    if (p->len > RD_LINK_MAX_PAYLOAD) {
      p->crc_errors++;
      rd_link_parser_reset(p);
      return false;
    }
    p->need = (uint16_t)(RD_LINK_HEADER_LEN + p->len + RD_LINK_CRC_LEN);
  }

  if (p->need && p->pos == p->need) {
    uint16_t got = (uint16_t)p->buf[p->need - 2] | ((uint16_t)p->buf[p->need - 1] << 8);
    uint16_t calc = rd_crc16(&p->buf[2], (size_t)p->len + 4u);
    if (got == calc) {
      p->frames_ok++;
      *out_type = p->type;
      *out_seq = p->seq;
      *out_len = p->len;
      *out_payload = &p->buf[RD_LINK_HEADER_LEN];
      rd_link_parser_reset(p);
      return true;
    }
    p->crc_errors++;
    /*
     * CRC 불일치: 이 프레임을 버리고 다음 바이트부터 새 SOF 를 찾는다.
     * (프레임 중간에 우연히 0xA5 0x5A 가 있어도 길이 기반 파싱이라 오탐 위험이 낮고,
     *  실패 시 ACK 가 오지 않아 상대가 재전송한다.)
     */
    rd_link_parser_reset(p);
  }
  return false;
}

#endif /* RD_LINK_H */
