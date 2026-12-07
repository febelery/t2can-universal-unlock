#pragma once
#include <stdint.h>
#include <math.h>

// Summon range unlock, host-testable core.
// Spec source: P4can-No-Reboot README "无限距离召唤 (0x309 -> 0x3DB)".
// 0x309 UI_locationStatus (car GPS) and 0x3DB UI_phoneLocationStatus share the
// same coordinate layout: lat 0|28, lon 28|29, signed 1e-6 degrees, Intel bit
// order. Bits 57..63 (byte7 precision etc.) must be preserved from stock.
static constexpr uint32_t SRU_STOCK_FRESH_MS = 5000u;
static constexpr uint32_t SRU_LOC_FRESH_MS = 5000u;
static constexpr uint32_t SRU_PERIOD_MS = 100u;
static constexpr uint32_t SRU_ID_LOCATION = 0x309u;
static constexpr uint32_t SRU_ID_PHONE = 0x3DBu;

static inline uint32_t sruReadBitsPure(const uint8_t d[8], uint8_t start, uint8_t len) {
  uint32_t v = 0;
  for (uint8_t i = 0; i < len; i++) {
    const uint16_t bit = (uint16_t)(start + i);
    v |= (uint32_t)((d[bit >> 3] >> (bit & 7)) & 1u) << i;
  }
  return v;
}

static inline void sruWriteBitsPure(uint8_t d[8], uint8_t start, uint8_t len, uint32_t v) {
  for (uint8_t i = 0; i < len; i++) {
    const uint16_t bit = (uint16_t)(start + i);
    const uint8_t mask = (uint8_t)(1u << (bit & 7));
    if ((v >> i) & 1u) d[bit >> 3] |= mask;
    else d[bit >> 3] &= (uint8_t)~mask;
  }
}

static inline int32_t sruSignExtendPure(uint32_t v, uint8_t bits) {
  const uint32_t sign = 1u << (bits - 1);
  if (v & sign) v |= ~(sign - 1u);
  return (int32_t)v;
}

static inline int32_t sruDecodeLatPure(const uint8_t d[8]) {
  return sruSignExtendPure(sruReadBitsPure(d, 0, 28), 28);
}

static inline int32_t sruDecodeLonPure(const uint8_t d[8]) {
  return sruSignExtendPure(sruReadBitsPure(d, 28, 29), 29);
}

// Overlay only the two coordinate fields; every other bit stays stock.
static inline void sruCopyCoordsPure(const uint8_t src[8], uint8_t dst[8]) {
  sruWriteBitsPure(dst, 0, 28, sruReadBitsPure(src, 0, 28));
  sruWriteBitsPure(dst, 28, 29, sruReadBitsPure(src, 28, 29));
}

static inline bool sruGatePure(bool enabled, bool supported, uint32_t now,
                               uint32_t stockMs, uint32_t locMs) {
  return enabled && supported && stockMs != 0u && locMs != 0u &&
         (uint32_t)(now - stockMs) <= SRU_STOCK_FRESH_MS &&
         (uint32_t)(now - locMs) <= SRU_LOC_FRESH_MS;
}

// Equirectangular approximation; inputs are signed microdegrees.
static inline float sruDistanceMetersPure(int32_t lat1, int32_t lon1, int32_t lat2, int32_t lon2) {
  const double dLat = (double)(lat2 - lat1) * 1e-6;
  const double dLon = (double)(lon2 - lon1) * 1e-6;
  const double meanLat = (double)((int64_t)lat1 + lat2) * 0.5 * 1e-6 * 3.14159265358979323846 / 180.0;
  const double x = dLon * cos(meanLat), y = dLat;
  return (float)(sqrt(x * x + y * y) * 111320.0);
}

// Park/Summon TX-block exemption shape: CAN B, standard 11-bit 0x3DB, DLC 8.
static inline bool parkTxSummonRangeFramePure(bool sruSource, uint8_t bus, uint32_t id,
                                              uint8_t dlc, bool ext, bool rtr) {
  return sruSource && bus == 2u && id == SRU_ID_PHONE && dlc == 8u && !ext && !rtr;
}