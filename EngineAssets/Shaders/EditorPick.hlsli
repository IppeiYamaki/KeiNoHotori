// Debug の Scene の窓のクリックで物を選ぶ「物の番号の的」（EditorPickPass。レーン E）と、選んだ物の縁の印の的（EditorSelectionOutlinePass）の頂点シェーダー
// （静的な版とスキンの版）が共有する、出力の形と式。
#ifndef ENGINE_EDITOR_PICK_HLSLI
#define ENGINE_EDITOR_PICK_HLSLI

#include "Common.hlsli"

// 番号の的の頂点シェーダーの出力（EditorPickPS の PS_IN と対応する）
struct VS_EDITOR_PICK_OUT
{
    float4 Position : SV_POSITION;
    float2 TexCoord : TEXCOORD0;
};

// モデルの空間の位置を、今の視点（編集用の視点）のクリップ空間へ変換する。UV は切り抜きの物の穴を捨てるのに使う。
// ワールド行列は、このフレームの物の表から読む（b1 の番号。DOD-1 の ③。互換の名前 g_world ではなく LoadObjectWorld を呼ぶ）
VS_EDITOR_PICK_OUT MakeEditorPickVertex(float3 position, float2 texCoord)
{
    VS_EDITOR_PICK_OUT Out;
    const float4 worldPosition = mul(float4(position, 1.0f), LoadObjectWorld());
    Out.Position = mul(worldPosition, g_viewProjection);
    Out.TexCoord = texCoord;
    return Out;
}

#endif // ENGINE_EDITOR_PICK_HLSLI
