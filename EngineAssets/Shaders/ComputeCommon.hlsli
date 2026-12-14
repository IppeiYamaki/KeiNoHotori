// 標準の計算のルートシグネチャ（9e4。C++ の Render/RootSignature.cpp の ComputeRootSignature と、Render/ShaderConstants.h の kCompute*）に従う計算シェーダーが
// include する定義。Engine のパス（草木のカリングなど）と Game の計算シェーダー（Assets/Shaders/*CS.hlsl。GpuCompute）が使う。
// - b0: FrameCB（Common.hlsli の cbuffer FrameBuffer。要る CS だけ Common.hlsli を include する。その束の視点の物が置いてある）
// - b11: CS ごとの定数。CS が「cbuffer <名前> : register(ENGINE_COMPUTE_CONSTANTS_REGISTER)」で 1 つだけ書く（中身は CS ごと。C++ からは
//        RenderContext::SetComputeConstants か GpuComputeDispatch の定数のバイト列で、kMaxComputeConstantsBytes（8192）バイトまで。C++ は cbuffer と
//        同じ大きさを渡す。渡した分の後ろは 256 の境界まで 0）。register を書かない cbuffer と、b0・b12 に重ねた cbuffer は、PSO は作れても別の値を読む
// - b12: 資源の番号（ここ。GetComputeIndex(番号) で読む。GpuBuffer やテクスチャの枡の番号を C++ が置く）
// - s0・s1: 描画と同じ静的なサンプラー（Common.hlsli の g_LinearWrapSampler と g_LinearClampSampler）
// 資源は ResourceDescriptorHeap[番号] で引く（Bindless。FW12-GPU-001）。例: RWStructuredBuffer<float> cells = ResourceDescriptorHeap[GetComputeIndex(0)];
// どれかを変えたら、同じコミットで C++ の ShaderConstants.h と RootSignature.cpp も直す（FW12-GPU-001）。
#ifndef ENGINE_COMPUTE_COMMON_HLSLI
#define ENGINE_COMPUTE_COMMON_HLSLI

// CS ごとの定数の register（C++ の kComputeConstantsSlot）。CS が自分の cbuffer をこの番号に書くので、番号をこの 1 か所に置くために名前にした（FW12-GPU-001）。
// register() の中は b11 のような字句で、static const の値は書けない（DXC が「register number should be an integral numeric string」で止まる）ので、
// 定数を static const にする決まり（DX11-HLSL-007）の例外として #define にする
#define ENGINE_COMPUTE_CONSTANTS_REGISTER b11

// 資源の番号の数（C++ の kComputeIndexCount。b12 のルート定数の数）
static const uint COMPUTE_INDEX_COUNT = 16;

cbuffer ComputeIndexBuffer : register(b12)
{
    uint4 g_computeIndices[4]; // 16 個（COMPUTE_INDEX_COUNT）の番号を 4 つずつ詰めた物（ルート定数は 16 の 32 ビットの値）
};

// 番号 slot（0〜COMPUTE_INDEX_COUNT-1）に C++ が置いた資源の番号
uint GetComputeIndex(uint slot)
{
    return g_computeIndices[slot / 4][slot % 4];
}

#endif // ENGINE_COMPUTE_COMMON_HLSLI
