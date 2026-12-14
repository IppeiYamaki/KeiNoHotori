// 多重サンプルの場面の霞のピクセルシェーダー（AtmospherePass。9e2w の a⑤ と追加の問 15）。式は AtmosphereHazePS.hlsl と同じで、深度だけを、
// 深度の解決の写しを使わず、多重サンプルの深度（Texture2DMS）のサンプル 0 から直に読む（解決の写しと同じ値なので、絵は同じ）。

#define ATMOSPHERE_HAZE_MULTISAMPLE 1
#include "AtmosphereHazePS.hlsl"
