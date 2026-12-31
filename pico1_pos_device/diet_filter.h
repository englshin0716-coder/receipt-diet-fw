/*
 * diet_filter.h — 영수증 다이어트 2단계: Pico H #1 용 C 안전 코어 필터 (초안)
 *
 * 1단계 파이썬 엔진(receipt_diet.py)의 8개 토글 중 "안전 코어"만 옮긴 부분 포트:
 *   1) 재고 꼬리표 '(개남음)' / '(N개남음)' 제거 (단일 줄 + 줄바꿈으로 잘린 꼬리표 꼬리)
 *   2) 2배 확대(GS ! / ESC !) → 1x1 정규화 (굵게 ESC E 는 유지)
 *   3) 연속 빈 줄 제거
 *   4) 자르기(GS V) 직전 과도한 급지(빈 줄 / ESC d n) → 1줄로 축소
 *   (헤더 압축 · 중복 합계 통합 · 배달팁 3→1줄 · 구분선 중복 제거 · 줄바꿈된 긴 메뉴명
 *    이어붙이기는 아직 미구현 — 3단계에서 호스트 PC 단위테스트와 함께 포트 예정)
 *
 * 페일세이프 원칙
 *  - RECEIPT_DIET_ENABLE == 0 이면 아무것도 하지 않고 "바이패스 신호(0)"를 반환.
 *  - 처리 도중 버퍼 부족/줄 수 초과/해석 불가를 만나면 0 을 반환 → 호출자(main.c)가
 *    원본 입력을 그대로 UART 로 보낸다(출력이 절대 반쪽이 되지 않게).
 *  - 호출자 버퍼(out)는 입력과 다른 메모리여야 한다.
 *
 * [미컴파일] 이 환경에 C 컴파일러가 없어 컴파일/실행 검증을 하지 못했다.
 * 반드시 PC(gcc) 호스트 테스트 → Pico 빌드 → 실기 순으로 검증할 것.
 */
#ifndef DIET_FILTER_H_
#define DIET_FILTER_H_

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------- 컴파일 타임 스위치 ---------------- */
#ifndef RECEIPT_DIET_ENABLE
#define RECEIPT_DIET_ENABLE       1   /* 0 = 완전 바이패스(첫 굽기 안전값: -DRECEIPT_DIET_ENABLE=0) */
#endif
#ifndef RD_CFG_STRIP_TAGS
#define RD_CFG_STRIP_TAGS         1
#endif
#ifndef RD_CFG_DISABLE_DOUBLE_HEIGHT
#define RD_CFG_DISABLE_DOUBLE_HEIGHT 1
#endif
#ifndef RD_CFG_COLLAPSE_BLANK
#define RD_CFG_COLLAPSE_BLANK     1
#endif
#ifndef RD_CFG_TRIM_CUT_FEED
#define RD_CFG_TRIM_CUT_FEED      1
#endif

/* 80mm EPSON 영수증 용지(203dpi) Font A 표준: 42 반각 칸 = CP949 바이트 수 42 */
#define RD_COLS        42
#define RD_NAME_COLS   28
#define RD_QTY_COLS    4
#define RD_AMT_COLS    10

/* 작업 1건 최대 크기. 이보다 큰 작업(대형 래스터 로고 등)은 필터를 건너뛰고 원문 통과 */
#ifndef RD_JOB_MAX
#define RD_JOB_MAX     8192u
#endif
/* 한 작업에서 취급할 최대 줄 수. 넘으면 바이패스 */
#define RD_MAX_LINES   384u

/*
 * 입력 ESC/POS 원시 바이트(작업 1건 전체)를 필터링해 out 에 쓴다.
 * @return  필터링된 바이트 수(1 이상). 0 이면 "바이패스/실패" → in 을 그대로 보낼 것.
 */
size_t rd_filter_process(const uint8_t* in, size_t in_len, uint8_t* out, size_t out_cap);

#ifdef __cplusplus
}
#endif

#endif /* DIET_FILTER_H_ */
