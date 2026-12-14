// Lit・Toon と Outline の頂点シェーダーが共有する、「モデルの空間の位置と法線 → 出力」の関数（静的な版とスキンの版で同じ式にする）。
#ifndef ENGINE_MODEL_VERTEX_HLSLI
#define ENGINE_MODEL_VERTEX_HLSLI

#include "Common.hlsli"

static const float OUTLINE_WORLD_PER_SIZE = 0.0046f;   // 太さ 1 あたりのワールドの長さ（m。人の大きさのモデルを、全身が入る距離から見た 2 px ほど）
static const float OUTLINE_MIN_PIXELS_PER_SIZE = 2.0f; // 太さ 1 あたりの、画面での最小のピクセル数

// Lit と Toon の頂点シェーダーの出力（LitPS と ToonPS の PS_IN と対応する。PS_IN は、使わない後ろの要素を書かなくてよい）
struct VS_OUT
{
    float4 Position : SV_POSITION;
    float3 WorldNormal : NORMAL0;
    float2 TexCoord : TEXCOORD0;
    float3 WorldPosition : TEXCOORD1; // 影を受ける画素の位置（Shadow.hlsli）
    // 物の番号に足すインスタンスの番号（Common.hlsli の g_objectInstance。ピクセルのシェーダーが物の表を読む前に入れる。自動のインスタンス化。DOD-2a の ②）
    nointerpolation uint ObjectInstance : OBJECT_INSTANCE;
    // 「色分け: LOD の段」で物の表の番号の代わりに使う段の番号（草木は 1 本ごとに段が違うので、頂点のシェーダーが入れる。0xFF は物の表の番号を使う。9e2n）
    nointerpolation uint DebugLodKey : DEBUG_LOD_KEY;
    // 頂点の水（0〜1。LitVS と LitSkinnedVS が、物の表の頂点の水のバッファから読む。無い物と、ほかの頂点のシェーダーは 0。画素のシェーダーは物の濡れと大きい方を使う。
    // 濡れの仕組みの wt2。画素の入力に足さないシェーダーは、この後ろの欄を読まない）
    float VertexWater : WETNESS0;
    // 筋と水滴の模様（濡れの仕組みの wt3。LitVS と LitSkinnedVS が入れる。ほかの頂点のシェーダーは 0）: 休みの姿勢のモデルの空間の流れの下の向き（長さは面に沿う割合）と、
    // 休みの姿勢のモデルの空間の位置に物の大きさを掛けた物（m。体が動いても模様が肌から滑らない）
    float3 FlowDown : WETNESS1;
    float3 RestPosition : WETNESS2;
    float3 RestNormal : WETNESS3; // 休みの姿勢のモデルの空間の法線（模様の横の向きと、法線を曲げる向き）
};

// モデルの空間の頂点を、ワールドとクリップ空間へ変換する（Lit と Toon）。物の表は、入口が入れた g_objectInstance を足した番号で読む
VS_OUT MakeLitVertex(float3 position, float3 normal, float2 texCoord)
{
    VS_OUT Out;
    const float4x4 world = LoadObjectWorld(); // 物の表から 1 回だけ読む（DOD-1 の ③）
    const float4 worldPosition = mul(float4(position, 1.0f), world);
    Out.Position = mul(worldPosition, g_viewProjection);
    // 大きさが一様な拡大縮小だけを前提にして、ワールド行列の回転の部分で法線を回す
    Out.WorldNormal = mul(normal, (float3x3)world);
    Out.TexCoord = texCoord;
    Out.WorldPosition = worldPosition.xyz;
    Out.ObjectInstance = g_objectInstance; // 入口が入れたインスタンスの番号（入れない頂点のシェーダーは 0）
    Out.DebugLodKey = 0xFFu; // 物の表の番号を使う（草木の VegetationVS だけが、段の番号に置き替える）
    Out.VertexWater = 0.0f;  // 頂点の水なし（LitVS と LitSkinnedVS が LoadVertexWaterVS で置き替える）
    Out.FlowDown = 0.0f;     // 模様なし（LitVS と LitSkinnedVS が LoadVertexFlowVS で置き替える）
    Out.RestPosition = 0.0f;
    Out.RestNormal = 0.0f;
    return Out;
}

// 頂点 vertexId の頂点の水（0〜1。物の表の頂点の水のバッファの番号が 0 なら 0。濡れの仕組みの wt2）
float LoadVertexWaterVS(uint vertexId)
{
    const uint index = LoadObjectVertexWaterIndex();
    if (index == 0u)
    {
        return 0.0f;
    }
    ByteAddressBuffer water = ResourceDescriptorHeap[index];
    return saturate(asfloat(water.Load(vertexId * 4u)));
}

// 頂点 vertexId の筋と水滴の模様の入力（Out.FlowDown・Out.RestPosition・Out.RestNormal）を入れる。restPosition と restNormal は休みの姿勢のモデルの空間の位置と法線
// （スキンと頂点モーフの前）。
// 物の表の流れの下の向きのバッファの番号が 0 なら、どれも 0 のまま（濡れの仕組みの wt3）
void LoadVertexFlowVS(uint vertexId, float3 restPosition, float3 restNormal, inout VS_OUT Out)
{
    const uint index = LoadObjectFlowDownIndex();
    if (index == 0u)
    {
        return;
    }
    ByteAddressBuffer flowDown = ResourceDescriptorHeap[index];
    const float4 down = asfloat(flowDown.Load4(vertexId * 16u));
    Out.FlowDown = down.xyz * down.w;
    Out.RestNormal = restNormal;
    // 物の大きさ（ワールド行列の 1 行目の長さ。大きさは一様の前提）を掛けて、模様の細かさをワールドの長さにそろえる
    Out.RestPosition = restPosition * length(LoadObjectWorld()[0].xyz);
}

// モデルの空間の頂点を、法線の向きに 3 次元で押し出した殻のクリップ空間の位置にする（Outline）。
// 押し出す量は、近くではワールドの長さで決め、遠くでも画面で最小のピクセル数を保つ（どちらも Material の太さと、頂点ごとの倍率に比例する）。
// 画面の太さの形（g_outlineScreenPixels が 0 より大きい。9m8c）は、その深さの 1 ピクセルのワールドの大きさ × ピクセル数（距離によらず画面の上の太さが同じ）
float4 MakeOutlinePosition(float3 position, float3 normal, float outlineScale)
{
    const float4x4 world = LoadObjectWorld(); // 物の表から 1 回だけ読む（DOD-1 の ③）
    const float3 worldPosition = mul(float4(position, 1.0f), world).xyz;
    // 物を拡大しても輪郭線のワールドの太さが変わらないように、ワールドの法線の長さを 1 に直す
    const float3 worldNormal = normalize(mul(normal, (float3x3)world));
    // 押し出す前の位置の深さ（透視投影ではカメラからの深さ、平行投影では 1）での、1 ピクセルのワールドの大きさ
    const float pixelSize = mul(float4(worldPosition, 1.0f), g_viewProjection).w * g_pixelSizePerDepth;
    const float width = g_outlineScreenPixels > 0.0f ? g_outlineScreenPixels * outlineScale * pixelSize
                                                     : g_outlineSize * outlineScale * max(OUTLINE_WORLD_PER_SIZE, OUTLINE_MIN_PIXELS_PER_SIZE * pixelSize);
    return mul(float4(worldPosition + worldNormal * width, 1.0f), g_viewProjection);
}

// 輪郭線の押し出す向きと太さの倍率を選ぶ（印が off なら頂点の法線と元の倍率。on なら平均した向きと、元の倍率に面からの距離を保つ倍率を掛けた物）。
// outlineNormal はスロット 4 の輪郭線用の法線（xyz が平均した向き、w が太さの倍率。Mesh::Create が作る）
void SelectOutlineNormal(float3 normal, float4 outlineNormal, float outlineScale, out float3 outNormal, out float outScale)
{
    outNormal = g_outlineAveragedNormals != 0 ? outlineNormal.xyz : normal;
    outScale = g_outlineAveragedNormals != 0 ? outlineScale * outlineNormal.w : outlineScale;
}

#endif // ENGINE_MODEL_VERTEX_HLSLI
