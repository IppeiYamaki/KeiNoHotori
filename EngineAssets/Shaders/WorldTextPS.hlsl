// 標準の WorldText シェーダーのピクセルシェーダー。3D 空間の字の四角（WorldText が積む WorldTextItem。WorldTextPass が視点ごとに画面に平行な四角にする）を、
// 字のアトラス（番号 0。R8 の SDF）か色だけ（地の板）で描く。字の色の式は SpriteTextPS と同じ（SpriteTextShading.hlsli）。
// 物の陰: WorldTextPass はポストエフェクトの後の出力に描くので、出力の深度は使えない（場面の深度は場面の的の中）。場面の 1 サンプルの深度（番号 5）を
// 画素どおりに読み、字の深度（TEXTPARAMS の z。四角の中はどこも同じ）より手前に物がある画素を捨てる。混ぜ方（乗算済みでないアルファ）は WorldTextPass が置く。
#include "Common.hlsli"
#include "SpriteTextShading.hlsli"

struct PS_IN
{
    float4 Position : SV_POSITION;
    float2 TexCoord : TEXCOORD0;
    float4 Color : COLOR0;            // 字か板の色（乗算済みでないアルファ）
    float4 OutlineColor : COLOR1;     // 縁取りの色（A が 0 なら縁取りなし）
    float4 TextParams : TEXCOORD1;    // x: 縁取りの外の縁の SDF の値。y: 上に重ねる字の色の A。z: 字の深度（NDC の z）。w: 印（1 のビットが地の板、2 のビットが物の陰に隠れない）
};

// 場面の 1 サンプルの深度（WorldTextPass が、多重サンプルなら SceneTargetPass::ResolveDepth で解決した物を置く。隠れない字だけのフレームは置かない）
Texture2D<float> GetWorldTextSceneDepth() { return ResourceDescriptorHeap[g_postEffectSourceTextureIndex]; }

float4 main(PS_IN In) : SV_TARGET
{
    const uint flags = (uint)In.TextParams.w;
    // 字の色を先に出す（SDF の縁の幅は ddx / ddy で測るので、画素を捨てる前に計算する）。字のアトラスは基本色のテクスチャと同じ番号 0 に置く
    // （WorldTextPass が、ページが同じ続きごとに置く。地の板の続きは 1×1 の白）。R に SDF が入っている
    const float distance = GetBaseColorTexture().Sample(g_LinearClampSampler, In.TexCoord).r;
    const float4 color = (flags & 1u) != 0u ? In.Color : ShadeDistanceFieldText(distance, In.Color, In.OutlineColor, In.TextParams.x, In.TextParams.y);
    if ((flags & 2u) == 0u)
    {
        // 物の陰: 場面の深度が字の深度より小さい（手前に物がある）画素は描かない。深度は近いほど小さい（消す値は 1）
        const float sceneDepth = GetWorldTextSceneDepth().Load(int3(int2(In.Position.xy), 0));
        if (sceneDepth < In.TextParams.z)
        {
            discard;
        }
    }
    return color;
}
