// Debug の Scene の窓の「物の番号の的」の頂点シェーダー（EditorPickPass。レーン E）。頂点をワールドへ移し、編集用の視点のクリップ空間へ変換する。
// 切り抜きの物のために UV も出す（EditorPickPS が読む）。

#include "EditorPick.hlsli"

struct VS_IN
{
    float3 Position : POSITION0;
    float3 Normal : NORMAL0;
    float2 TexCoord : TEXCOORD0;
};

VS_EDITOR_PICK_OUT main(VS_IN In)
{
    return MakeEditorPickVertex(In.Position, In.TexCoord);
}
