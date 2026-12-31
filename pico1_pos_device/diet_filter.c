/*
 * diet_filter.c — 영수증 다이어트 2단계: Pico H #1 용 C 안전 코어 필터 (초안)
 * =============================================================================
 * [미컴파일 스캐폴드] 이 파일은 컴파일러가 없는 환경에서 작성되었다.
 *  - PC 에서 gcc 로 먼저 컴파일·단위테스트(README_KR.md 4장) → pico-sdk 빌드 → 실기 순서.
 *  - 파이썬 1단계 엔진(receipt_diet.py)과 규칙을 맞춘 부분 포트이며,
 *    지원 범위는 diet_filter.h 주석 참고(안전 코어 4종만).
 *
 * 안전 불변식
 *  - 입력을 "줄(LF 단위)"로만 다루고, 해석이 애매한 줄(래스터/이미지/QR/기타 ESC·GS·FS
 *    명령이 섞인 줄)은 바이트를 손대지 않고 그대로 복사한다.
 *  - CP949(UHC)의 트레일 바이트는 0x41~0x5A, 0x61~0x7A, 0x81~0xFE 이므로
 *    ASCII 제어문자(0x1B/0x1D/0x1C)와 '('(0x28), ')'(0x29), '0'~'9'(0x30~0x39)는
 *    한글 코드 바이트 안에 절대 나타나지 않는다 → 바이트 단위 스캔이 안전하다.
 *  - 어떤 이유로든 출력 버퍼가 모자라거나 줄 수/크기가 한도를 넘으면 0 을 반환하여
 *    호출자가 "원본 그대로" 전송하게 한다(부분 출력 금지).
 */
#include "diet_filter.h"
#include <string.h>

#if RECEIPT_DIET_ENABLE

/* CP949: 개=B0B3 남=B3B2 음=C0BD */
static const uint8_t TAG_SEQ[6] = { 0xB0, 0xB3, 0xB3, 0xB2, 0xC0, 0xBD };
#define CH_LPAREN 0x28u
#define CH_RPAREN 0x29u

typedef struct {
  uint16_t off;
  uint16_t len;
  uint8_t  has_lf;
} rline_t;

typedef struct {
  uint8_t* p;
  size_t   cap;
  size_t   n;
  int      err;
} out_t;

static void out_bytes(out_t* o, const uint8_t* d, size_t l) {
  if (o->err) return;
  if (l > o->cap - o->n) { o->err = 1; return; }
  memcpy(o->p + o->n, d, l);
  o->n += l;
}
static void out_byte(out_t* o, uint8_t b) { out_bytes(o, &b, 1); }

static int is_digit(uint8_t c) { return c >= '0' && c <= '9'; }
static int is_space_char(uint8_t c) { return c == ' ' || c == '\t' || c == '\r'; }
static int is_digit_or_comma(uint8_t c) { return is_digit(c) || c == ','; }

/* 줄 내용이 공백뿐인가 */
static int is_blank(const uint8_t* p, int len) {
  for (int i = 0; i < len; i++) if (!is_space_char(p[i])) return 0;
  return 1;
}

/* ESC/GS/FS 제어 명령이 전혀 없는 순수 텍스트 줄인가 */
static int is_plain_text(const uint8_t* p, int len) {
  for (int i = 0; i < len; i++) {
    if (p[i] == 0x1B || p[i] == 0x1D || p[i] == 0x1C) return 0;
  }
  return 1;
}

/*
 * 이 줄에서 스타일 명령(GS ! / ESC !)만 안전하게 재작성해도 되는가?
 * 허용: ESC !, GS !, ESC @, ESC a, ESC E, ESC G, ESC -, ESC d, ESC J
 * 그 밖의 ESC/GS/FS 명령이 하나라도 있으면 0 (줄 전체를 원문 복사).
 */
static int line_style_patchable(const uint8_t* p, int len) {
  int i = 0;
  while (i < len) {
    uint8_t b = p[i];
    if (b == 0x1B) {
      if (i + 1 >= len) return 0;
      uint8_t c = p[i + 1];
      if (c == 0x21) { if (i + 3 > len) return 0; i += 3; continue; }
      if (c == 0x40) { i += 2; continue; }
      if (c == 0x61 || c == 0x45 || c == 0x47 || c == 0x2D || c == 0x64 || c == 0x4A) {
        if (i + 3 > len) return 0;
        i += 3;
        continue;
      }
      return 0;
    }
    if (b == 0x1D) {
      if (i + 1 < len && p[i + 1] == 0x21) { if (i + 3 > len) return 0; i += 3; continue; }
      return 0;
    }
    if (b == 0x1C) return 0;
    i++;
  }
  return 1;
}

/* GS ! n → 1x1(0x00), ESC ! n → 2배 비트(0x30) 제거. 나머지 바이트는 그대로 복사 */
static void emit_style_normalized(out_t* o, const uint8_t* p, int len) {
  int i = 0;
  while (i < len) {
    if (p[i] == 0x1B && i + 2 < len && p[i + 1] == 0x21) {
      uint8_t v = (uint8_t)(p[i + 2] & (uint8_t)~0x30u);   /* 세로 2배(0x10)·가로 2배(0x20) 해제, 굵게(0x08) 유지 */
      out_byte(o, 0x1B); out_byte(o, 0x21); out_byte(o, v);
      i += 3;
      continue;
    }
    if (p[i] == 0x1D && i + 2 < len && p[i + 1] == 0x21) {
      out_byte(o, 0x1D); out_byte(o, 0x21); out_byte(o, 0x00); /* 1x1, 굵게는 ESC E 라 별개 → 유지 */
      i += 3;
      continue;
    }
    out_byte(o, p[i]);
    i++;
  }
}

/* ---------------- 급지/자르기 도우미 ---------------- */
/* 줄 전체가 급지 명령(ESC d n / ESC J n)만으로 된 경우 */
static int is_feed_only(const uint8_t* p, int len, int* valid) {
  int i = 0;
  *valid = 0;
  while (i < len) {
    if (p[i] == 0x1B && i + 2 < len && (p[i + 1] == 0x64 || p[i + 1] == 0x4A)) { i += 3; continue; }
    if (is_space_char(p[i])) { i++; continue; }
    return 0;
  }
  *valid = 1;
  return 1;
}

/* pos 위치에 GS V 자르기 명령이 정확히 끝까지 있는지. 있으면 바이트 수 반환, 아니면 0 */
static int cut_cmd_len_at(const uint8_t* p, int len, int pos) {
  if (pos + 3 > len) return 0;
  if (p[pos] != 0x1D || p[pos + 1] != 0x56) return 0;
  uint8_t m = p[pos + 2];
  int need = (m == 65 || m == 66 || m == 97 || m == 98) ? 4 : 3;
  if (pos + need != len) return 0;   /* 뒤에 다른 바이트가 있으면 건드리지 않음 */
  return need;
}

/* [급지 명령들…][GS V …] 로만 이루어진 줄인가. cut_pos 반환 */
static int line_feeds_then_cut(const uint8_t* p, int len, int* cut_pos) {
  int i = 0;
  while (i < len) {
    if (p[i] == 0x1B && i + 2 < len && (p[i + 1] == 0x64 || p[i + 1] == 0x4A)) { i += 3; continue; }
    break;
  }
  int cl = cut_cmd_len_at(p, len, i);
  if (cl > 0) { *cut_pos = i; return cl; }
  return 0;
}

/* ---------------- 꼬리표 탐지 (CP949) ---------------- */
/*
 * p[0..len) 에서 '(숫자?개남음)' 꼬리표를 찾는다.
 *  반환: 꼬리표 시작 인덱스(없으면 -1)
 *  *out_len: 잘라낼 바이트 수 (완전한 꼬리표면 ')' 포함, 줄 끝에서 잘렸으면 남은 부분만)
 *  *partial: 1 이면 줄 끝에서 잘린 "부분 꼬리표" (다음 줄에 꼬리가 이어짐)
 */
static int find_tag(const uint8_t* p, int len, int* out_len, int* partial) {
  *partial = 0;
  for (int i = 0; i < len; i++) {
    if (p[i] != CH_LPAREN) continue;
    int j = i + 1;
    int digits = 0;
    while (j < len && is_digit(p[j]) && digits < 3) { j++; digits++; }
    int m = 0;
    while (m < 6 && j < len && p[j] == TAG_SEQ[m]) { j++; m++; }
    if (m == 6) {
      if (j < len && p[j] == CH_RPAREN) {
        *out_len = j + 1 - i;
        *partial = 0;
        return i;
      }
      if (j == len) {                    /* ')' 가 다음 줄로 넘어간 경우 */
        *out_len = j - i;
        *partial = 1;
        return i;
      }
      continue;                          /* ')' 가 아닌 다른 글자 → 꼬리표 아님 */
    }
    if (j == len && (m > 0 || digits > 0)) {   /* 줄 끝에서 잘린 부분 꼬리표 */
      *out_len = j - i;
      *partial = 1;
      return i;
    }
    /* 그 밖: '(저당)' 같은 일반 괄호 → 계속 탐색 */
  }
  return -1;
}

/* 다음 줄이 잘린 꼬리표의 꼬리(")", "음)", "남음)", "개남음)") 뿐인가 */
static int is_tag_tail(const uint8_t* p, int len) {
  while (len > 0 && p[len - 1] == ' ') len--;
  int s = 0;
  while (s < len && p[s] == ' ') s++;
  p += s; len -= s;
  /* full = "개남음)" = TAG_SEQ + ')' */
  static const uint8_t full[7] = { 0xB0, 0xB3, 0xB3, 0xB2, 0xC0, 0xBD, CH_RPAREN };
  static const int lens[4] = { 1, 3, 5, 7 };
  for (int k = 0; k < 4; k++) {
    int L = lens[k];
    if (len == L && memcmp(p, full + (7 - L), (size_t)L) == 0) return 1;
  }
  return 0;
}

/* ---------------- 42칸 품목 줄 ---------------- */
/* 42바이트 고정열 품목 줄인가: [메뉴명 28][수량 4][금액 10] (수량=숫자, 금액=숫자/쉼표) */
static int parse_item_row(const uint8_t* p, int len, int* q_start, int* q_len, int* a_start, int* a_len) {
  if (len != RD_COLS) return 0;
  int qs = RD_NAME_COLS, qe = RD_NAME_COLS + RD_QTY_COLS;
  while (qs < qe && p[qs] == ' ') qs++;
  while (qe > qs && p[qe - 1] == ' ') qe--;
  if (qe <= qs || qe - qs > 3) return 0;
  for (int i = qs; i < qe; i++) if (!is_digit(p[i])) return 0;

  int as = RD_NAME_COLS + RD_QTY_COLS, ae = RD_COLS;
  while (as < ae && p[as] == ' ') as++;
  while (ae > as && p[ae - 1] == ' ') ae--;
  if (ae <= as || ae - as > RD_AMT_COLS) return 0;
  int has_digit = 0;
  for (int i = as; i < ae; i++) {
    if (!is_digit_or_comma(p[i])) return 0;
    if (is_digit(p[i])) has_digit = 1;
  }
  if (!has_digit) return 0;

  /* 메뉴명란에 공백 아닌 글자가 있어야 함 */
  int name_nonspace = 0;
  for (int i = 0; i < RD_NAME_COLS; i++) if (!is_space_char(p[i])) { name_nonspace = 1; break; }
  if (!name_nonspace) return 0;

  *q_start = qs; *q_len = qe - qs;
  *a_start = as; *a_len = ae - as;
  return 1;
}

/* 메뉴명(정리된 바이트열) + 수량/금액을 원래 열에 맞춰 42바이트로 재조립 */
static void build_item_row(uint8_t* dst, const uint8_t* name, int name_len,
                           const uint8_t* qty, int qty_len,
                           const uint8_t* amt, int amt_len) {
  memset(dst, ' ', RD_COLS);
  if (name_len > RD_NAME_COLS) name_len = RD_NAME_COLS;
  if (name_len > 0) memcpy(dst, name, (size_t)name_len);
  memcpy(dst + (RD_NAME_COLS + RD_QTY_COLS - qty_len), qty, (size_t)qty_len);
  memcpy(dst + (RD_COLS - amt_len), amt, (size_t)amt_len);
}

/* 이름 필드에서 꼬리표를 모두 제거하고 오른쪽 공백을 정리. 반환: 새 길이 */
static int strip_tags_from_name(const uint8_t* src, int len, uint8_t* dst) {
  int out_n = 0;
  int i = 0;
  int guard = 0;
  while (i < len && guard++ < 8) {
    int tlen = 0, partial = 0;
    int pos = find_tag(src + i, len - i, &tlen, &partial);
    if (pos < 0) {
      memcpy(dst + out_n, src + i, (size_t)(len - i));
      out_n += len - i;
      i = len;
      break;
    }
    memcpy(dst + out_n, src + i, (size_t)pos);
    out_n += pos;
    i += pos + tlen;
  }
  if (i < len && guard >= 8) { memcpy(dst + out_n, src + i, (size_t)(len - i)); out_n += len - i; }
  while (out_n > 0 && (dst[out_n - 1] == ' ' || dst[out_n - 1] == '\t')) out_n--;
  return out_n;
}

/* ---------------- 메인 ---------------- */
size_t rd_filter_process(const uint8_t* in, size_t in_len, uint8_t* out, size_t out_cap) {
  if (!in || !out || in_len == 0 || in_len > RD_JOB_MAX) return 0;

  /* 1) 줄 분할 */
  static rline_t lines[RD_MAX_LINES];
  uint16_t nl = 0;
  {
    size_t off = 0;
    for (size_t i = 0; i < in_len; i++) {
      if (in[i] == 0x0Au) {
        if (nl >= RD_MAX_LINES) return 0;
        lines[nl].off = (uint16_t)off;
        lines[nl].len = (uint16_t)(i - off);
        lines[nl].has_lf = 1;
        nl++;
        off = i + 1;
      }
    }
    if (off < in_len) {
      if (nl >= RD_MAX_LINES) return 0;
      lines[nl].off = (uint16_t)off;
      lines[nl].len = (uint16_t)(in_len - off);
      lines[nl].has_lf = 0;
      nl++;
    }
  }

  out_t o = { out, out_cap, 0, 0 };

  for (uint16_t i = 0; i < nl; i++) {
    const uint8_t* p = in + lines[i].off;
    int len = lines[i].len;
    if (len > 0 && p[len - 1] == '\r') len--;   /* CRLF → LF 취급 */

    /* ---- 빈 줄: 모두 제거 (max_blank=0) ---- */
#if RD_CFG_COLLAPSE_BLANK
    if (is_blank(p, len)) continue;
#else
    if (is_blank(p, len)) {
      if (lines[i].has_lf) out_byte(&o, 0x0A);
      continue;
    }
#endif

    int valid_feed = 0;
    int feed_only = is_feed_only(p, len, &valid_feed);
    int cut_pos = -1;
    int cut_len = line_feeds_then_cut(p, len, &cut_pos);

    /* ---- 자르기 직전 급지 정리 ---- */
#if RD_CFG_TRIM_CUT_FEED
    if (feed_only && valid_feed) {
      /* 이 줄은 급지뿐 → 뒤따르는 빈줄/급지줄 너머가 자르기 줄이면 1줄로 축소 */
      uint16_t j = (uint16_t)(i + 1);
      int found_cut = 0, jcut_pos = -1, jcut_len = 0;
      while (j < nl) {
        const uint8_t* q = in + lines[j].off;
        int qlen = lines[j].len;
        if (qlen > 0 && q[qlen - 1] == '\r') qlen--;
        if (is_blank(q, qlen)) { j++; continue; }
        int vf = 0;
        if (is_feed_only(q, qlen, &vf) && vf) { j++; continue; }
        int cl = line_feeds_then_cut(q, qlen, &jcut_pos);
        if (cl > 0) { found_cut = 1; jcut_len = cl; }
        break;
      }
      if (found_cut) {
        static const uint8_t feed1[3] = { 0x1B, 0x64, 0x01 };
        out_bytes(&o, feed1, 3);
        const uint8_t* q = in + lines[j].off;
        out_bytes(&o, q + jcut_pos, (size_t)jcut_len);
        if (lines[j].has_lf) out_byte(&o, 0x0A);
        i = j;
        if (o.err) return 0;
        continue;
      }
      /* 자르기가 아니면 원문 그대로 복사(아래 공통 경로로) */
    }
    if (cut_len > 0) {
      /* [급지 n][GS V] 한 줄 → 급지 1줄만 남기고 자르기 */
      static const uint8_t feed1[3] = { 0x1B, 0x64, 0x01 };
      out_bytes(&o, feed1, 3);
      out_bytes(&o, p + cut_pos, (size_t)cut_len);
      if (lines[i].has_lf) out_byte(&o, 0x0A);
      if (o.err) return 0;
      continue;
    }
#endif

    /* ---- 품목 줄 꼬리표 제거 ---- */
    if (is_plain_text(p, len)) {
      int qs, ql, as, al;
      if (parse_item_row(p, len, &qs, &ql, &as, &al)) {
        int tlen = 0, partial = 0;
        int pos = find_tag(p, RD_NAME_COLS, &tlen, &partial);
        if (pos >= 0 && !partial) {
          uint8_t nbuf[RD_NAME_COLS];
          int nlen = strip_tags_from_name(p, RD_NAME_COLS, nbuf);
          uint8_t row[RD_COLS];
          build_item_row(row, nbuf, nlen, p + qs, ql, p + as, al);
          out_bytes(&o, row, RD_COLS);
          if (lines[i].has_lf) out_byte(&o, 0x0A);
          if (o.err) return 0;
          continue;
        }
        if (pos >= 0 && partial) {
          /* 다음 줄이 꼬리표의 꼬리뿐이면: 현재 줄의 부분 꼬리표를 떼고 다음 줄을 버린다 */
          if (i + 1 < nl) {
            const uint8_t* q = in + lines[i + 1].off;
            int qlen = lines[i + 1].len;
            if (qlen > 0 && q[qlen - 1] == '\r') qlen--;
            if (is_plain_text(q, qlen) && is_tag_tail(q, qlen)) {
              uint8_t nbuf[RD_NAME_COLS];
              int nlen = pos;
              while (nlen > 0 && p[nlen - 1] == ' ') nlen--;
              if (nlen > RD_NAME_COLS) nlen = RD_NAME_COLS;
              memcpy(nbuf, p, (size_t)nlen);
              uint8_t row[RD_COLS];
              build_item_row(row, nbuf, nlen, p + qs, ql, p + as, al);
              out_bytes(&o, row, RD_COLS);
              if (lines[i].has_lf) out_byte(&o, 0x0A);
              i++;   /* 꼬리 줄 소비 */
              if (o.err) return 0;
              continue;
            }
          }
        }
        /* 꼬리표가 없거나 처리 불가 → 원문 그대로 */
        out_bytes(&o, p, (size_t)len);
        if (lines[i].has_lf) out_byte(&o, 0x0A);
        if (o.err) return 0;
        continue;
      }
    }

    /* ---- 2배 확대 정규화 ---- */
#if RD_CFG_DISABLE_DOUBLE_HEIGHT
    if (line_style_patchable(p, len)) {
      emit_style_normalized(&o, p, len);
    } else {
      out_bytes(&o, p, (size_t)len);
    }
#else
    out_bytes(&o, p, (size_t)len);
#endif
    if (lines[i].has_lf) out_byte(&o, 0x0A);
    if (o.err) return 0;
  }

  if (o.err || o.n == 0) return 0;
  return o.n;
}

#else  /* !RECEIPT_DIET_ENABLE */

size_t rd_filter_process(const uint8_t* in, size_t in_len, uint8_t* out, size_t out_cap) {
  (void)in; (void)in_len; (void)out; (void)out_cap;
  return 0;   /* 바이패스 */
}

#endif /* RECEIPT_DIET_ENABLE */
