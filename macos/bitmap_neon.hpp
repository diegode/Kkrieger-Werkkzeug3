#pragma once

#include <arm_neon.h>

namespace bitmap_neon
{
using Pixel = int16x4_t;

inline Pixel Load(const sU64 *p)
{
  return vreinterpret_s16_u16(vld1_u16(reinterpret_cast<const sU16 *>(p)));
}

inline void Store(sU64 *p,Pixel color)
{
  vst1_u16(reinterpret_cast<sU16 *>(p),vreinterpret_u16_s16(color));
}

inline Pixel MultiplyHigh(Pixel a,Pixel b)
{
  return vshrn_n_s32(vmull_s16(a,b),16);
}

inline Pixel MultiplyColor(Pixel a,Pixel b)
{
  return vshl_n_s16(MultiplyHigh(a,b),1);
}

inline Pixel SubtractUnsigned(Pixel a,Pixel b)
{
  return vreinterpret_s16_u16(vqsub_u16(vreinterpret_u16_s16(a),vreinterpret_u16_s16(b)));
}

inline Pixel ShiftRight(Pixel a)
{
  return vreinterpret_s16_u16(vshr_n_u16(vreinterpret_u16_s16(a),1));
}

inline Pixel Interpolate(Pixel a,Pixel b,short weight)
{
  return vadd_s16(a,MultiplyColor(vsub_s16(b,a),vdup_n_s16(weight)));
}

inline short Gray(Pixel color)
{
  const unsigned blue = vget_lane_u16(vreinterpret_u16_s16(color),0);
  const unsigned green = vget_lane_u16(vreinterpret_u16_s16(color),1);
  const unsigned red = vget_lane_u16(vreinterpret_u16_s16(color),2);
  return (((blue+green)>>1)+((red+green)>>1))>>1;
}
}

// Use the original blur pipeline's 64-bit lanes with equivalent NEON operations.
using __m64 = int16x4_t;

inline __m64 _mm_set_pi16(short d,short c,short b,short a) { return {a,b,c,d}; }
inline __m64 _mm_set_pi32(int b,int a) { return vreinterpret_s16_s32(int32x2_t{a,b}); }
inline __m64 _mm_srli_pi16(__m64 x,int n) { return vreinterpret_s16_u16(vshl_u16(vreinterpret_u16_s16(x),vdup_n_s16(-n))); }
inline __m64 _mm_srli_pi32(__m64 x,int n) { return vreinterpret_s16_u32(vshl_u32(vreinterpret_u32_s16(x),vdup_n_s32(-n))); }
inline __m64 _mm_srai_pi32(__m64 x,int n) { return vreinterpret_s16_s32(vshl_s32(vreinterpret_s32_s16(x),vdup_n_s32(-n))); }
inline __m64 _mm_slli_pi32(__m64 x,int n) { return vreinterpret_s16_s32(vshl_s32(vreinterpret_s32_s16(x),vdup_n_s32(n))); }
inline __m64 _mm_unpacklo_pi16(__m64 a,__m64 b) { return vzip1_s16(a,b); }
inline __m64 _mm_unpackhi_pi16(__m64 a,__m64 b) { return vzip2_s16(a,b); }
inline __m64 _mm_madd_pi16(__m64 a,__m64 b)
{
  const int32x4_t product = vmull_s16(a,b);
  return vreinterpret_s16_s32(vpadd_s32(vget_low_s32(product),vget_high_s32(product)));
}
inline __m64 _mm_add_pi32(__m64 a,__m64 b) { return vreinterpret_s16_s32(vadd_s32(vreinterpret_s32_s16(a),vreinterpret_s32_s16(b))); }
inline __m64 _mm_sub_pi32(__m64 a,__m64 b) { return vreinterpret_s16_s32(vsub_s32(vreinterpret_s32_s16(a),vreinterpret_s32_s16(b))); }
inline __m64 _mm_cmpgt_pi32(__m64 a,__m64 b) { return vreinterpret_s16_u32(vcgt_s32(vreinterpret_s32_s16(a),vreinterpret_s32_s16(b))); }
inline __m64 _mm_packs_pi32(__m64 a,__m64 b) { return vqmovn_s32(vcombine_s32(vreinterpret_s32_s16(a),vreinterpret_s32_s16(b))); }
inline __m64 _mm_adds_pu16(__m64 a,__m64 b) { return vreinterpret_s16_u16(vqadd_u16(vreinterpret_u16_s16(a),vreinterpret_u16_s16(b))); }
inline __m64 _mm_mullo_pi16(__m64 a,__m64 b) { return vmul_s16(a,b); }
inline __m64 _mm_mulhi_pu16(__m64 a,__m64 b) { return vreinterpret_s16_u16(vshrn_n_u32(vmull_u16(vreinterpret_u16_s16(a),vreinterpret_u16_s16(b)),16)); }
inline __m64 _mm_add_pi16(__m64 a,__m64 b) { return vadd_s16(a,b); }
inline __m64 _mm_subs_pi16(__m64 a,__m64 b) { return vqsub_s16(a,b); }
