// 番号で色を引く色の表（Debug の確かめの道具）。Game と Scene の窓の「表示」の「色分け」（物ごと、LOD の段など。RenderItem::m_debugColorKeys）と、
// 後で足す色分け（メッシュレットの番号、光の数など）が同じ表を使い、同じ番号を同じ色で出す。0〜3 は影の段の色分け（Shadow.hlsli）と同じ並び（赤、緑、青、黄）。
// 色は、光を当てた線形の色に掛ける倍率（形と陰が見えるように、0 にしない）。
#ifndef ENGINE_DEBUG_PALETTE_HLSLI
#define ENGINE_DEBUG_PALETTE_HLSLI

static const uint DEBUG_PALETTE_COLOR_COUNT = 8u;

// 番号 index の色（DEBUG_PALETTE_COLOR_COUNT ごとに同じ色に戻る）
float3 DebugPaletteColor(uint index)
{
    const float3 colors[DEBUG_PALETTE_COLOR_COUNT] = {
        float3(1.0f, 0.3f, 0.3f), // 赤
        float3(0.3f, 1.0f, 0.3f), // 緑
        float3(0.3f, 0.3f, 1.0f), // 青
        float3(1.0f, 1.0f, 0.3f), // 黄
        float3(1.0f, 0.3f, 1.0f), // 赤紫
        float3(0.3f, 1.0f, 1.0f), // 水色
        float3(1.0f, 0.6f, 0.2f), // 橙
        float3(0.6f, 0.4f, 1.0f), // 紫
    };
    return colors[index % DEBUG_PALETTE_COLOR_COUNT];
}

// 番号の無い物（塗り分けない物）の色: 明るさだけを残した、暗めの灰色（塗り分けた物と見分けるため）
float3 DebugPaletteNoKeyColor(float3 color)
{
    const float luminance = dot(color, float3(0.2126f, 0.7152f, 0.0722f));
    return (luminance * 0.5f).xxx;
}

#endif // ENGINE_DEBUG_PALETTE_HLSLI
