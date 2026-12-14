// 手続きの空（SkyPass）の頂点シェーダー。入力は SV_VertexID（0〜2）だけで、入力レイアウトを持たない（SkyPass が三角形の列で 3 頂点を描く）。
// 画面を覆う大きな三角形 1 つを、FullScreenVS と同じ形（画面の上で時計回り。既定のラスタライザーの、裏を消す設定で消えない）で、遠い面
// （クリップの z = w）に出す。SkyPass は深度を LESS_EQUAL で比べて書かないので、不透明の物の無い画素（深度が消したときの 1 のまま）だけに空が塗られる。
// 視線の向きは、頂点ごとに、ビューの回転と投影の逆行列で遠い面の点をワールドの向きに戻して出す（3 頂点とも出力の w = 1 なので、画面の上で
// 線形に補間され、画素ごとに正しい向きになる。正規化は SkyPS が行う）。

#include "Common.hlsli"

struct VS_IN
{
    uint VertexId : SV_VertexID;
};

struct VS_OUT
{
    float4 Position : SV_POSITION;
    float3 ViewRay : TEXCOORD0; // カメラから画素へのワールドの向き（正規化していない）
};

VS_OUT main(VS_IN In)
{
    // 番号 0、1、2 のクリップの xy は (-1, 1)、(3, 1)、(-1, -3)（FullScreenVS と同じ大きな三角形）
    const float2 texCoord = float2((In.VertexId << 1) & 2, In.VertexId & 2);
    const float2 clipXy = texCoord * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f);
    VS_OUT Out;
    // z = w（遠い面）。深度の値はちょうど 1 になり、消したときの 1 と LESS_EQUAL で比べて、何も描かれていない画素だけを通す
    Out.Position = float4(clipXy, 1.0f, 1.0f);
    // 逆行列で戻した w は、どの頂点でも同じ正の値（1 / 遠い面の距離）なので、割らずに xyz を向きとして使う（大きさだけが変わる。
    // 遠い面と近い面の比がとても大きいと float で w が 0 になり、割ると inf になる）
    Out.ViewRay = mul(float4(clipXy, 1.0f, 1.0f), g_skyInverseViewProjection).xyz;
    return Out;
}
