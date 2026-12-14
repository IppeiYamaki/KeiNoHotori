// 標準の Outline シェーダーの頂点シェーダー。頂点を法線の向きに 3 次元で押し出し、殻にする（OutlinePass が表を消して描く。式は ModelVertex.hlsli）。
// 頂点ごとの輪郭線の倍率（PMX の頂点のエッジ倍率）も掛ける（倍率を持たない Mesh は、OutlinePass が全部の頂点に 1.0 を読ませる）。
// Material の印が on なら、頂点の法線の代わりにスロット 4 の輪郭線用の法線（同じ位置の頂点の法線を平均した向き）で押し出す。

#include "ModelVertex.hlsli"

struct VS_IN
{
    float3 Position : POSITION0;
    float3 Normal : NORMAL0;               // 入力レイアウトの TEXCOORD0 は使わない
    float OutlineScale : OUTLINESCALE0;    // スロット 1 の、頂点ごとの輪郭線の倍率（0 の頂点は押し出さない）
    float4 OutlineNormal : OUTLINENORMAL0; // スロット 4 の、輪郭線用の法線（xyz が平均した向き、w が太さの倍率。印が on のときだけ使う）
};

float4 main(VS_IN In) : SV_POSITION
{
    float3 normal;
    float outlineScale;
    SelectOutlineNormal(In.Normal, In.OutlineNormal, In.OutlineScale, normal, outlineScale);
    return MakeOutlinePosition(In.Position, normal, outlineScale);
}
