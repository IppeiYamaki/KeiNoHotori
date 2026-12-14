// 多重サンプルの場面の水面のピクセルシェーダー（WaterPass。9e2w の c③）。式は WaterPS.hlsl と同じで、場面の深度を Texture2DMS のサンプル 0 から直に読む。

#define WATER_MULTISAMPLE 1
#include "WaterPS.hlsl"
