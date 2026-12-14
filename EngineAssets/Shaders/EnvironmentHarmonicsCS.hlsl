// 空から作る環境の光の、拡散の球面調和の 9 係数を書く計算シェーダー（9e1c。EnvironmentLighting が、前の束でキューブマップのミップより先に 1 回流す）。
// 球の上のほぼ一様な 256 点で空を評価し（太陽の円は入れない）、基底に射影して（4π / 256 を掛けた和）、余弦の畳み込みを π で割った値を掛ける
// （Environment.hlsli。読む側の係数 × 基底の和が、環境光の色と同じ単位になる）。書く先は 9 × 1 のテクスチャ（R16G16B16A16_FLOAT）。
// 1 つの組の 144 スレッド（横 16 × 縦 9。縦が係数）が、256 点を 16 個に分けた 1 つ分（16 点）の空を自分で評価して、自分の係数の基底を掛けて足し、
// 共有の記憶に置く。係数ごとの最初のスレッドが、その 16 個を足して書く（同じ点の空を 9 つの係数のスレッドがそれぞれ評価するが、評価は 2,304 回で軽い）。
// 共有の記憶を、長い繰り返しの中で読まない: 256 スレッドが 1 点ずつ評価した空を共有の記憶に置き、9 スレッドが 256 回ずつ読んで足す形は、内蔵の
// Intel（Iris Xe）で 1 回 2.1 ms かかった（共有の記憶の読みは、1 スレッドの中では順に待つ。9e1c の c③ で測った。README の「空から作る環境の光（IBL）」）。
#include "EnvironmentBuild.hlsli"

static const uint ENVIRONMENT_HARMONICS_BLOCK_COUNT = 16; // 係数ごとのスレッドの数（256 点を分ける数）
static const uint ENVIRONMENT_HARMONICS_BLOCK_SIZE = 16;  // スレッド 1 つが評価する点の数
static const uint ENVIRONMENT_HARMONICS_SAMPLE_COUNT = ENVIRONMENT_HARMONICS_BLOCK_COUNT * ENVIRONMENT_HARMONICS_BLOCK_SIZE;

// 係数ごと・分けた 1 つ分ごとの和（係数 × 16 + 分けた番号）
groupshared float3 g_blockSum[ENVIRONMENT_HARMONICS_COUNT * ENVIRONMENT_HARMONICS_BLOCK_COUNT];

[numthreads(ENVIRONMENT_HARMONICS_BLOCK_COUNT, ENVIRONMENT_HARMONICS_COUNT, 1)]
void main(uint3 id : SV_GroupThreadID)
{
    const uint block = id.x;
    const uint coefficient = id.y;
    // 点は螺旋の順に 16 個おきに取る（分けた 1 つ分が、球の全体に散る）。基底は EvaluateHarmonicsBasis の switch の式のまま引く（9 つの基底を局所の
    // 配列に入れて動く添字で引く形は、内蔵の Intel で、この Dispatch がミップの Dispatch と重ならずに順に走り、全体が 0.29 ms から 0.43 ms に延びた）
    float3 sum = float3(0.0f, 0.0f, 0.0f);
    for (uint i = 0; i < ENVIRONMENT_HARMONICS_BLOCK_SIZE; ++i)
    {
        const float3 direction = GetSphereSampleDirection(i * ENVIRONMENT_HARMONICS_BLOCK_COUNT + block, ENVIRONMENT_HARMONICS_SAMPLE_COUNT);
        sum += EvaluateSkyRadiance(direction) * EvaluateHarmonicsBasis(direction, coefficient);
    }
    g_blockSum[coefficient * ENVIRONMENT_HARMONICS_BLOCK_COUNT + block] = sum;
    GroupMemoryBarrierWithGroupSync();
    if (block == 0)
    {
        float3 total = float3(0.0f, 0.0f, 0.0f);
        for (uint other = 0; other < ENVIRONMENT_HARMONICS_BLOCK_COUNT; ++other)
        {
            total += g_blockSum[coefficient * ENVIRONMENT_HARMONICS_BLOCK_COUNT + other];
        }
        const float solidAngle = 4.0f * ENVIRONMENT_PI / (float)ENVIRONMENT_HARMONICS_SAMPLE_COUNT;
        RWTexture2D<float4> output = ResourceDescriptorHeap[g_environmentOutputIndex];
        output[uint2(coefficient, 0)] = float4(total * (solidAngle * GetHarmonicsCosineWeight(coefficient)), 1.0f);
    }
}
