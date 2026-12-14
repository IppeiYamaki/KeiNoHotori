// 標準の Lit シェーダーのピクセルシェーダーの、レイの影の版（7c。DXR の段 1.1 以上の GPU で、LightComponent の影の方式が RayTraced のときに、
// PSO の鍵の m_isRayTracedShadow で選ぶ）。本体は LitPixel.hlsli で、影だけを Shadow.hlsli の RayQuery の版にする。
#define ENGINE_RAY_TRACED_SHADOW 1
#include "LitPixel.hlsli"
