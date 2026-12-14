// 影の絵を描く頂点シェーダー（ShadowPass）。頂点をワールドへ移し、今描いている段の光のクリップ空間へ変換する（b5 の行列）。
// 切り抜きの物のために UV も出す（ShadowCutoutPS が読む。ほかの物はピクセルシェーダーを置かない）。

#include "ShadowVertex.hlsli"

struct VS_IN
{
    float3 Position : POSITION0;
    float3 Normal : NORMAL0;
    float2 TexCoord : TEXCOORD0;
};

// instanceId: まとめた描画（自動のインスタンス化。DOD-2a の ②）の中の番号。物の表は b1 の番号にこれを足して読む
VS_SHADOW_OUT main(VS_IN In, uint instanceId : SV_InstanceID)
{
    g_objectInstance = instanceId;
    return MakeShadowVertex(In.Position, In.TexCoord);
}
