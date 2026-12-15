// 材質の値を色で見る表示（9e1b の ③。Debug の確かめの道具。値は Engine::MaterialDebugView（Source/Engine/Render/MaterialDebugView.h）と同じ。視点ごとの値）。
// FrameCB の g_materialDebugView が値を出す表示（IsMaterialDebugViewActive）なら、Lit・Pbr・Toon・MToon のピクセルシェーダー（と、ShadeLitPixelPS か ShadePbrPixelPS を
// 呼ぶ Game のシェーダー）が、光の代わりに材質の値を色で出す。光を残す表示（光だけ、段の色分け、色分け）は、光の式の中で色を変える（IsLightingOnlyViewActive、
// ApplyDebugColorKeyTintPS。段の色分けは C++ が g_shadowShowCascades を立てる）。表示の間は、合成が露出 1・出口の曲線なしで LinearToSrgb するだけなので、色でない値（法線、粗さ、金属、遮蔽）は
// SrgbToLinear してから場面の的に書く（画面の値が材質の値になる。法線は × 0.5 + 0.5）。基本色と発光は線形の色なので、そのまま書く（画面には見た目の色で出る）。
// PBR の欄を読まない材質（Lit と Toon）は、法線・基本色・影・位置を出し、粗さ・金属・遮蔽・発光は黒にする（MakeMaterialDebugValuesPS）。
// 光の数を色で見る表示（IsPunctualLightCountViewActive。9e5a）も、値を出す表示の 1 つ（合成は同じ）。値が光のループの後でしか分からないので、
// ピクセルシェーダーが、光の式を通した後に、数の色（ShadePunctualLightCountViewPS）に差し替える（光を当てない印の Material でも出す）。
// 画面の値が材質の値どおりになるのは、不透明な物の内側の画素だけ（混ぜて描く物は後ろと混ざり、MSAA の縁は線形で平均してから sRGB に直す）。
#ifndef ENGINE_MATERIAL_DEBUG_VIEW_HLSLI
#define ENGINE_MATERIAL_DEBUG_VIEW_HLSLI

#include "ColorSpace.hlsli"
#include "Common.hlsli"
#include "DebugPalette.hlsli"

static const uint MATERIAL_DEBUG_VIEW_NONE = 0u;          // 通常（光を当てる）
static const uint MATERIAL_DEBUG_VIEW_NORMAL = 1u;        // 法線（法線マップを当てた後）
static const uint MATERIAL_DEBUG_VIEW_VERTEX_NORMAL = 2u; // 頂点の法線（法線マップの前）
static const uint MATERIAL_DEBUG_VIEW_BASE_COLOR = 3u;    // 基本色
static const uint MATERIAL_DEBUG_VIEW_ROUGHNESS = 4u;     // 粗さ
static const uint MATERIAL_DEBUG_VIEW_METALLIC = 5u;      // 金属
static const uint MATERIAL_DEBUG_VIEW_OCCLUSION = 6u;     // 遮蔽
static const uint MATERIAL_DEBUG_VIEW_EMISSIVE = 7u;      // 発光
static const uint MATERIAL_DEBUG_VIEW_LIGHTING_ONLY = 8u;   // 光だけ（光を残す表示）
static const uint MATERIAL_DEBUG_VIEW_SHADOW = 9u;          // 影だけ
static const uint MATERIAL_DEBUG_VIEW_WORLD_POSITION = 10u; // 位置
static const uint MATERIAL_DEBUG_VIEW_SHADOW_CASCADES = 11u; // 影の段の色分け（光を残す表示。C++ が g_shadowShowCascades を立てるので、ここでは何もしない）
static const uint MATERIAL_DEBUG_VIEW_DEBUG_COLOR_KEY_0 = 12u; // 色分けの枠 0〜3（光を残す表示。12〜15）
static const uint MATERIAL_DEBUG_VIEW_DEBUG_COLOR_KEY_COUNT = 4u;
static const uint MATERIAL_DEBUG_VIEW_PUNCTUAL_LIGHT_COUNT = 16u; // 光の数（点光源とスポット。値を出す表示。色は下の ShadePunctualLightCountViewPS。9e5a）
static const uint MATERIAL_DEBUG_VIEW_WETNESS = 17u;              // 濡れ（物の表の濡れ。灰色。値を出す表示。濡れの仕組みの wt0）
static const uint MATERIAL_DEBUG_VIEW_MESHLET = 18u;              // 塊の色分け（光を残す表示。下の ApplyDebugColorKeyTintPS。DOD-2 の ⑫a）

// 表示に使う材質の値（光を当てる前の値）
// 表示の「濡れ」で出す値（標準の Pbr・Lit・Toon・MToon の画素のシェーダーが、物の濡れと頂点の水の大きい方を入れる。入れないシェーダーは 0。濡れの仕組みの wt2）
static float g_materialDebugWetness = 0.0f;

struct MaterialDebugValues
{
    float3 normal;       // 法線マップを当てた後のワールドの法線（長さ 1）
    float3 vertexNormal; // 頂点の法線（法線マップの前。長さ 1）
    float3 baseColor;    // 基本色（テクスチャ × 基本色。線形の色）
    float roughness;     // 粗さ（テクスチャ × Material の値。シェーダーの下限で収める前）
    float metallic;      // 金属
    float occlusion;     // 遮蔽（1 + 強さ ×（テクスチャの R − 1））
    float3 emissive;     // 発光（発光の色 × テクスチャ × 発光の強さ。線形の色）
    float shadow;        // 平行光源の影の値（ComputeShadowPS。1 が日向）
    float3 worldPosition; // ワールドの位置
};

// 値を出す表示の間か（光の代わりに値を出す。描く物ごとに同じ値なので、この値の分かれ道の中でテクスチャを読んでよい）
bool IsMaterialDebugViewActive()
{
    return (g_materialDebugView >= MATERIAL_DEBUG_VIEW_NORMAL && g_materialDebugView <= MATERIAL_DEBUG_VIEW_EMISSIVE) || g_materialDebugView == MATERIAL_DEBUG_VIEW_SHADOW ||
        g_materialDebugView == MATERIAL_DEBUG_VIEW_WORLD_POSITION || g_materialDebugView == MATERIAL_DEBUG_VIEW_WETNESS;
}

// 光の数を色で見る表示の間か（9e5a）。Lit・Toon・Pbr が、光の式を通した後に、その画素が回した点光源とスポットの数（GetPunctualLightListPS の count）の色に
// 差し替える（描く物ごとに同じ値の分かれ道。値は光のループの後でしか分からないので、ShadeMaterialDebugViewPS の中ではなく、ピクセルシェーダーの最後で出す）
bool IsPunctualLightCountViewActive()
{
    return g_materialDebugView == MATERIAL_DEBUG_VIEW_PUNCTUAL_LIGHT_COUNT;
}

// 光の数の色（Game と Scene の窓の「表示」の「光の数」。IsPunctualLightCountViewActive の間に、Lit・Toon・Pbr が出す。count は、その画素が回した点光源と
// スポットの数（PunctualLights.hlsli の GetPunctualLightListPS の count。箱を使わない視点は、見えている光の数なので、画面の全体が 1 色になる）。場面の的に書く
// 線形の値。表示の間は、合成が露出 1・出口の曲線なしで sRGB に直すだけなので、画面の色が、下の見た目の色になる）。
// 0 個は黒、1 個は青、4 個は緑、8 個は黄、16 個は橙、32 個以上は赤（数の 2 の対数で、間をなめらかに混ぜる）
float3 ShadePunctualLightCountViewPS(uint count)
{
    float3 color = 0.0f;
    if (count > 0u)
    {
        const float3 blue = float3(0.0f, 0.25f, 1.0f);
        const float3 green = float3(0.0f, 0.85f, 0.2f);
        const float3 yellow = float3(1.0f, 0.9f, 0.0f);
        const float3 orange = float3(1.0f, 0.5f, 0.0f);
        const float3 red = float3(1.0f, 0.0f, 0.0f);
        const float level = log2((float)count); // 1 個 0、2 個 1、4 個 2、8 個 3、16 個 4、32 個 5
        if (level < 2.0f)
        {
            color = lerp(blue, green, level * 0.5f);
        }
        else if (level < 3.0f)
        {
            color = lerp(green, yellow, level - 2.0f);
        }
        else if (level < 4.0f)
        {
            color = lerp(yellow, orange, level - 3.0f);
        }
        else
        {
            color = lerp(orange, red, saturate(level - 4.0f));
        }
    }
    return SrgbToLinear(color);
}

// 光だけの表示の間か（基本色を灰色 0.5、発光を 0 にして、いつもの光を当てる）
bool IsLightingOnlyViewActive()
{
    return g_materialDebugView == MATERIAL_DEBUG_VIEW_LIGHTING_ONLY;
}

// 光だけの表示の基本色（線形の値。Toon は見た目の色で計算するので、同じ値を見た目の色として使う）
static const float LIGHTING_ONLY_BASE_COLOR = 0.5f;

// 色分けの表示（枠 0〜3 と塊）の間なら、光を当てた色（線形）に、その枠の番号の色を掛ける（番号の無い物は暗めの灰色）。ほかの表示では、そのまま返す
// 「LOD の段」の色分けの枠（C++ の kLodDebugColorKeySlot と同じ）と、物の表の番号の代わりに使う段の番号（0xFF は物の表の番号。草木の 1 本ごとの段を、Pbr の入口が入れる。9e2n）
static const uint MATERIAL_DEBUG_LOD_KEY_SLOT = 1u;
static uint g_debugLodKey = 0xFFu;

// 「塊」の色分けで分ける番号（DOD-2 の ⑫a）。ModelMS が、表示が「塊」の視点だけ、頂点の欄 DebugLodKey の上の 24 ビットに「塊の番号 + 1」を入れ（塊の頂点は塊ごとに別なので、
// nointerpolation の欄で塊が分かれる。出す量は増えない）、画素の入口がここへ入れる。0 は番号の無い物（頂点シェーダーの道の物と、入れないシェーダー）で、灰色
static const uint MATERIAL_DEBUG_MESHLET_KEY_SHIFT = 8u;
static uint g_debugMeshletKey = 0u;

float3 ApplyDebugColorKeyTintPS(float3 color)
{
    float3 result = color;
    if (g_materialDebugView >= MATERIAL_DEBUG_VIEW_DEBUG_COLOR_KEY_0 && g_materialDebugView < MATERIAL_DEBUG_VIEW_DEBUG_COLOR_KEY_0 + MATERIAL_DEBUG_VIEW_DEBUG_COLOR_KEY_COUNT)
    {
        const uint slot = g_materialDebugView - MATERIAL_DEBUG_VIEW_DEBUG_COLOR_KEY_0;
        const uint key = slot == MATERIAL_DEBUG_LOD_KEY_SLOT && g_debugLodKey != 0xFFu ? g_debugLodKey : (LoadObjectDebugColorKeys() >> (slot * 8u)) & 0xFFu;
        result = key == 0xFFu ? DebugPaletteNoKeyColor(color) : color * DebugPaletteColor(key);
    }
    else if (g_materialDebugView == MATERIAL_DEBUG_VIEW_MESHLET)
    {
        result = g_debugMeshletKey == 0u ? DebugPaletteNoKeyColor(color) : color * DebugPaletteColor(g_debugMeshletKey - 1u);
    }
    return result;
}

// PBR の欄を読まない材質（Lit と Toon）の値（法線マップが無いので、法線と頂点の法線は同じ。粗さ・金属・遮蔽・発光は 0 で、表示は黒）
MaterialDebugValues MakeMaterialDebugValuesPS(float3 normal, float3 baseColor, float3 worldPosition, float shadow)
{
    MaterialDebugValues values;
    values.normal = normal;
    values.vertexNormal = normal;
    values.baseColor = baseColor;
    values.roughness = 0.0f;
    values.metallic = 0.0f;
    values.occlusion = 0.0f;
    values.emissive = 0.0f;
    values.shadow = shadow;
    values.worldPosition = worldPosition;
    return values;
}

// 表示の色（場面の的に書く線形の値）。表示が通常か、知らない値なら黒
float3 ShadeMaterialDebugViewPS(MaterialDebugValues values)
{
    float3 result = 0.0f;
    if (g_materialDebugView == MATERIAL_DEBUG_VIEW_NORMAL)
    {
        result = SrgbToLinear(values.normal * 0.5f + 0.5f);
    }
    else if (g_materialDebugView == MATERIAL_DEBUG_VIEW_VERTEX_NORMAL)
    {
        result = SrgbToLinear(values.vertexNormal * 0.5f + 0.5f);
    }
    else if (g_materialDebugView == MATERIAL_DEBUG_VIEW_BASE_COLOR)
    {
        result = values.baseColor;
    }
    else if (g_materialDebugView == MATERIAL_DEBUG_VIEW_ROUGHNESS)
    {
        result = SrgbToLinear(values.roughness.xxx);
    }
    else if (g_materialDebugView == MATERIAL_DEBUG_VIEW_METALLIC)
    {
        result = SrgbToLinear(values.metallic.xxx);
    }
    else if (g_materialDebugView == MATERIAL_DEBUG_VIEW_OCCLUSION)
    {
        result = SrgbToLinear(values.occlusion.xxx);
    }
    else if (g_materialDebugView == MATERIAL_DEBUG_VIEW_EMISSIVE)
    {
        result = values.emissive;
    }
    else if (g_materialDebugView == MATERIAL_DEBUG_VIEW_SHADOW)
    {
        result = SrgbToLinear(values.shadow.xxx);
    }
    else if (g_materialDebugView == MATERIAL_DEBUG_VIEW_WORLD_POSITION)
    {
        // 1 m ごとの端数（負の位置も 0〜1 に。frac は x − floor(x)）
        result = SrgbToLinear(frac(values.worldPosition));
    }
    else if (g_materialDebugView == MATERIAL_DEBUG_VIEW_WETNESS)
    {
        // 画素の濡れ（物の濡れと頂点の水の大きい方。画素のシェーダーが g_materialDebugWetness に入れる。0 が黒、1 が白）
        result = SrgbToLinear(saturate(g_materialDebugWetness).xxx);
    }
    return result;
}

#endif // ENGINE_MATERIAL_DEBUG_VIEW_HLSLI
