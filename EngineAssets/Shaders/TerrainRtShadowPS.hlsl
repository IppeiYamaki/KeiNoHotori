// 標準の Terrain シェーダーのピクセルシェーダーの、レイの影の版（9 の段の 9e2n の a②。Pbr の PbrRtShadowPS.hlsl と同じく、DXR の段 1.1 以上の GPU で、LightComponent の影の方式が
// RayTraced のときに、PSO の鍵の m_isRayTracedShadow で選ぶ）。本体は TerrainPixel.hlsli で、影だけを Shadow.hlsli の RayQuery の版にする。
#define ENGINE_RAY_TRACED_SHADOW 1
#include "TerrainPixel.hlsli"
