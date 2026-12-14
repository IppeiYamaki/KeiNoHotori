// 多重サンプルの場面の滝の幕のピクセルシェーダー（WaterPass。9e2w の c⑤）。式は WaterfallPS.hlsl と同じで、場面の深度を Texture2DMS のサンプル 0 から直に読む。

#define WATERFALL_MULTISAMPLE 1
#include "WaterfallPS.hlsl"
