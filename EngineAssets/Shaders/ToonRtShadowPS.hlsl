// 標準の Toon シェーダーのピクセルシェーダーの、レイの影の版（7c。DXR の段 1.1 以上の GPU で、LightComponent の影の方式が RayTraced のときに、
// PSO の鍵の m_isRayTracedShadow で選ぶ）。本体は ToonPixel.hlsli で、影だけを Shadow.hlsli の RayQuery の版にする。
#define ENGINE_RAY_TRACED_SHADOW 1
#include "ToonPixel.hlsli"
