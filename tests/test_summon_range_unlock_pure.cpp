#include <cassert>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cmath>
#include <initializer_list>
#include "summon_range_unlock_pure.h"

// Independent reference packer: 64-bit Intel assembly of lat 0|28, lon 28|29,
// tail bits 57..63.
static void pack(uint8_t d[8], int32_t lat, int32_t lon, uint8_t tail) {
  const uint64_t v = ((uint64_t)((uint32_t)lat & 0x0FFFFFFFu)) |
                     ((uint64_t)((uint32_t)lon & 0x1FFFFFFFu) << 28) |
                     ((uint64_t)(tail & 0x7Fu) << 57);
  for (int i = 0; i < 8; i++) d[i] = (uint8_t)(v >> (8 * i));
}

int main() {
  // Signed decode round-trip across field extremes.
  const int32_t lats[] = {0, 1, -1, 12345678, -12345678, 134217727, -134217728};
  const int32_t lons[] = {0, 1, -1, 180000000, -180000000, 268435455, -268435456};
  for (int32_t lat : lats) for (int32_t lon : lons) for (uint8_t tail : {0u, 0x55u, 0x7Fu}) {
    uint8_t d[8];
    pack(d, lat, lon, tail);
    assert(sruDecodeLatPure(d) == lat);
    assert(sruDecodeLonPure(d) == lon);
    assert((d[7] >> 1) == tail);
  }
  // Coordinate overlay transfers both fields and preserves every other bit.
  uint32_t seed = 12345;
  auto rnd = [&]() { seed = seed * 1103515245u + 12345u; return (seed >> 16) & 0xFF; };
  for (int i = 0; i < 2000; i++) {
    uint8_t src[8], dst[8], orig[8];
    for (int b = 0; b < 8; b++) { src[b] = (uint8_t)rnd(); dst[b] = (uint8_t)rnd(); }
    memcpy(orig, dst, 8);
    sruCopyCoordsPure(src, dst);
    assert(sruReadBitsPure(dst, 0, 28) == sruReadBitsPure(src, 0, 28));
    assert(sruReadBitsPure(dst, 28, 29) == sruReadBitsPure(src, 28, 29));
    assert((dst[7] & 0xFEu) == (orig[7] & 0xFEu));
    assert(sruDecodeLatPure(dst) == sruDecodeLatPure(src));
    assert(sruDecodeLonPure(dst) == sruDecodeLonPure(src));
  }
  // Gate: both freshness windows inclusive at 5 s, zero stamps never pass.
  assert(sruGatePure(true, true, 10000, 5000, 5000));
  assert(!sruGatePure(true, true, 10000, 4999, 5000));
  assert(!sruGatePure(true, true, 10000, 5000, 4999));
  assert(!sruGatePure(true, true, 10000, 0, 5000));
  assert(!sruGatePure(true, true, 10000, 5000, 0));
  assert(!sruGatePure(false, true, 10000, 5000, 5000));
  assert(!sruGatePure(true, false, 10000, 5000, 5000));
  assert(sruGatePure(true, true, 100, UINT32_MAX - 4899u, UINT32_MAX - 4899u));
  // Distance sanity: 1 deg latitude ~111.32 km; longitude shrinks with latitude.
  assert(fabs(sruDistanceMetersPure(0, 0, 0, 0)) < 0.01f);
  assert(fabs(sruDistanceMetersPure(0, 0, 1000000, 0) - 111320.0f) < 2.0f);
  assert(fabs(sruDistanceMetersPure(0, 0, 0, 1000000) - 111320.0f) < 2.0f);
  assert(fabs(sruDistanceMetersPure(60000000, 0, 60000000, 1000000) - 55660.0f) < 100.0f);
  // Park/Summon exemption shape: CAN B, 0x3DB, DLC8, standard data frame only.
  assert(parkTxSummonRangeFramePure(true, 2, 0x3DB, 8, false, false));
  assert(!parkTxSummonRangeFramePure(false, 2, 0x3DB, 8, false, false));
  assert(!parkTxSummonRangeFramePure(true, 1, 0x3DB, 8, false, false));
  assert(!parkTxSummonRangeFramePure(true, 2, 0x3DC, 8, false, false));
  assert(!parkTxSummonRangeFramePure(true, 2, 0x3DB, 6, false, false));
  assert(!parkTxSummonRangeFramePure(true, 2, 0x3DB, 8, true, false));
  assert(!parkTxSummonRangeFramePure(true, 2, 0x3DB, 8, false, true));
  puts("PASS summon range unlock pure: coordinate layout, sign extremes, bit preservation, gate freshness, distance, park exemption shape");
}