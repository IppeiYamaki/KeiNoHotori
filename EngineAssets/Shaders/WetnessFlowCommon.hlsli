// 濡れの仕組みの頂点の水と流れ（wt2）の計算シェーダーが共有する物。WetnessFlowPass（C++）が、物ごとに次の順で流す。
// - 初めの 1 回: WetnessFlowClearCS（表と水を空にする）→ WetnessFlowWeldCS（同じ位置の頂点を 1 つにまとめる鍵を表に入れる）→ WetnessFlowRepresentCS
//   （頂点ごとに、まとめた代表の頂点を決める）→ WetnessFlowValenceCS（代表ごとに、触れる三角形の数を数える）。
// - 毎フレーム: WetnessFlowPositionsCS（今の姿勢のワールドの位置と法線）→ WetnessFlowTransferCS（三角形ごとに、高い代表から低い代表へ水を渡す）→
//   WetnessFlowApplyCS（代表ごとに、渡された水と雨・浸かる・箱・しぶきを足し、乾かす）→ WetnessFlowResolveCS（頂点ごとに、代表の水を描く水に写す）。
// 位置の段は、筋と水滴の模様（wt3）の向きも書く: ワールドの下を、物の行列とスキンの回転の逆で休みの姿勢のモデルの空間へ戻し、休みの姿勢の面に写した向き。
// 「下」はワールドの重力（−y）: 三角形の辺の両端の今のワールドの高さを比べ、高い方から低い方へ流す（腕を上げれば、流れも向きを変える。計画の問 H3）。
// 資源は GetComputeIndex の番号で引く（標準の計算のルートシグネチャ。FW12-GPU-001）。並びは C++ の WetnessFlowPass.cpp の kSlot* と同じ。
// 表の物（代表・触れる数・水・渡す水・描く水・表）は、どの段でも UAV の枡の番号で渡し、RWByteAddressBuffer で読む。
#ifndef ENGINE_WETNESS_FLOW_COMMON_HLSLI
#define ENGINE_WETNESS_FLOW_COMMON_HLSLI

#include "ComputeCommon.hlsli"

// 行列は C++ の Matrix と同じ行優先で読む（Common.hlsli と同じ。g_wetWorld）
#pragma pack_matrix(row_major)

static const uint WETNESS_SLOT_SOURCE_VERTICES = 0;  // Mesh の頂点（生。32 バイト: 位置 12、法線 12、UV 8）
static const uint WETNESS_SLOT_INDICES = 1;          // Mesh のインデックス（生。32 ビット）
static const uint WETNESS_SLOT_SKIN_WEIGHTS = 2;     // スキンの重み（生。24 バイト: 骨の番号 16 ビット × 4、重み float × 4。スキンしない物は読まない）
static const uint WETNESS_SLOT_SKIN_ROWS = 3;        // スキンの行（アップロードのリング全体の生の SRV。g_wetSkinRowsOffset バイト目から float4 × 3 × 骨の数）
static const uint WETNESS_SLOT_POSITIONS = 4;        // 今のワールドの位置と法線（生。32 バイト: 位置 float4、法線 float4）
static const uint WETNESS_SLOT_REPRESENTATIVES = 5;  // 頂点ごとの代表の頂点の番号（生。uint）
static const uint WETNESS_SLOT_VALENCES = 6;         // 代表ごとの、触れる三角形の数（生。uint）
static const uint WETNESS_SLOT_WATER = 7;            // 代表ごとの水（生。float 0〜1。代表でない頂点の値は使わない）
static const uint WETNESS_SLOT_DELTA = 8;            // 代表ごとの、このフレームに渡された水（生。int。WETNESS_FIXED_SCALE 倍の固定小数点）
static const uint WETNESS_SLOT_RENDER_WATER = 9;     // 頂点ごとの描く水（生。float 0〜1。頂点のシェーダーが物の表の番号で読む）
static const uint WETNESS_SLOT_HASH = 10;            // 同じ位置をまとめる表（生。8 バイト × g_wetHashCapacity: 鍵、いちばん小さい頂点の番号）
static const uint WETNESS_SLOT_VELOCITIES = 12;       // 頂点ごとの今のワールドの速さ（xyz。位置の段が、前のフレームの位置との差から書く）と、代表ごとの滴の溜まり（w。足す段が書く）（生。float4。wt4）
static const uint WETNESS_SLOT_PARTICLES = 13;       // GPU の粒の土台の粒の列（GpuParticles.hlsli。g_wetCanDrip が 0 なら読まない）
static const uint WETNESS_SLOT_PARTICLE_FREE = 14;   // その空きの列
static const uint WETNESS_SLOT_PARTICLE_HITS = 15;   // その当たりの列（頭に空きの数と、生めなかった数を持つ）
static const uint WETNESS_SLOT_FLOW_DOWN = 11;       // 頂点ごとの流れの下の向き（生。float4: 休みの姿勢のモデルの空間の向き xyz と、面に沿う割合 w。頂点のシェーダーが物の表の番号で読む。wt3）

static const uint WETNESS_GROUP_SIZE = 64;                 // 1 群の数（C++ の kWetnessFlowGroupSize と同じ）
static const float WETNESS_FIXED_SCALE = 1048576.0f;       // 渡す水の固定小数点の倍率（2^20。1 頂点に渡る量は 1 フレームに 1 より小さい）
static const uint WETNESS_HASH_EMPTY_KEY = 0u;             // 表の空きの鍵
static const uint WETNESS_HASH_EMPTY_VERTEX = 0xFFFFFFFFu; // 表の空きの頂点の番号

cbuffer WetnessFlowBuffer : register(ENGINE_COMPUTE_CONSTANTS_REGISTER)
{
    float4x4 g_wetWorld;         // モデルの空間 → ワールド（行ベクトルの形）
    uint g_wetVertexCount;       // 頂点の数
    uint g_wetIndexCount;        // インデックスの数（三角形の数 × 3）
    uint g_wetHashCapacity;      // 表の枠の数（2 の累乗）
    uint g_wetSkinRowsOffset;    // スキンの行の、リングの頭からのバイトの位置
    uint g_wetHasSkin;           // 1 ならスキンする
    float g_wetDeltaTime;        // このフレームの秒
    float g_wetFlowRate;         // 傾き 1 の辺で、1 秒に渡す水の割合（× 時間は 0.5 で頭を打つ）
    float g_wetDryRate;          // 濡らす物の無い代表が、1 秒に乾く量
    float g_wetRainRate;         // 上を向いた代表が、雨で 1 秒に濡れる量（雨の強さ × 当たり方 / 濡れきる秒。雨よけの中は 0）
    float g_wetVolumeRate;       // 濡らす箱で、1 秒に濡れる量（物の原点が箱の中のとき）
    float g_wetImmersionRate;    // 水面より下の代表が、1 秒に濡れる量（1 / 浸かって濡れきる秒）
    float g_wetWaterHeight;      // 水面のワールドの高さ（水面が無ければ、とても低い値）
    float g_wetWeldCellSize;     // 同じ位置とみなす格子の大きさ（モデルの空間）
    uint g_wetSplashCount;       // しぶきの数（WETNESS_MAX_SPLASHES まで）
    uint g_wetHasPrevious;       // 1 なら位置のバッファに前のフレームの位置がある（0 のフレームは速さを 0 にする。wt4）
    uint g_wetCanDrip;           // 1 なら下の縁から滴を生む（GPU の粒の列ができている。wt4）
    float4 g_wetSplashes[4];     // しぶきの中心（ワールド。xyz）と半径（w）
    float4 g_wetSplashAmounts;   // しぶきの量（x〜w の順）
};

static const uint WETNESS_MAX_SPLASHES = 4;

// 滴（wt4。どの値も自分で決めた値）
static const float WETNESS_DRIP_NORMAL_Y = -0.5f;   // 法線の y がこれより下を向く代表だけが、溢れた水を滴にする（下の縁）
static const float WETNESS_DRIP_WATER = 1.5f;       // 滴 1 つ分の溜まり（頂点の水の単位）
static const float WETNESS_DRIP_LIFE = 4.0f;        // 滴の命（秒。面に当たらなければ消える）
static const float WETNESS_DRIP_OFFSET = 0.004f;    // 滴を生む所を、面から法線の向きに離す長さ（m）
static const float WETNESS_MAX_SPEED = 20.0f;       // 頂点の速さの上限（m/秒。瞬間移動した物の滴が飛びすぎないように）

// 頂点の休みの姿勢の位置（モデルの空間）
float3 LoadWetnessSourcePosition(uint vertex)
{
    ByteAddressBuffer vertices = ResourceDescriptorHeap[GetComputeIndex(WETNESS_SLOT_SOURCE_VERTICES)];
    return asfloat(vertices.Load3(vertex * 32u));
}

// 三角形 triangle の 3 つの頂点の番号
uint3 LoadWetnessTriangle(uint triangleIndex)
{
    ByteAddressBuffer indices = ResourceDescriptorHeap[GetComputeIndex(WETNESS_SLOT_INDICES)];
    return indices.Load3(triangleIndex * 12u);
}

// 休みの姿勢の位置を格子に丸めた 3 つの整数
int3 QuantizeWetnessPosition(float3 position)
{
    return int3(floor(position / g_wetWeldCellSize + 0.5f));
}

// 丸めた位置の鍵（0 にならない 32 ビット。表の枠と、同じ位置かの比べに使う）
uint MakeWetnessWeldKey(int3 cell)
{
    uint hash = (uint)cell.x * 73856093u ^ (uint)cell.y * 19349663u ^ (uint)cell.z * 83492791u;
    hash ^= hash >> 13;
    hash *= 0x5bd1e995u;
    hash ^= hash >> 15;
    return hash == WETNESS_HASH_EMPTY_KEY ? 1u : hash;
}

#endif // ENGINE_WETNESS_FLOW_COMMON_HLSLI
