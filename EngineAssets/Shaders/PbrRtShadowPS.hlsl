// 標準の Pbr シェーダーのピクセルシェーダーの、レイの影の版（9e1b。Lit の LitRtShadowPS.hlsl と同じく、DXR の段 1.1 以上の GPU で、LightComponent の影の方式が
// RayTraced のときに、PSO の鍵の m_isRayTracedShadow で選ぶ）。本体は PbrPixel.hlsli で、影だけを Shadow.hlsli の RayQuery の版にする。
#define ENGINE_RAY_TRACED_SHADOW 1
#include "PbrPixel.hlsli"
