// SDF の字の色の式（SpriteTextPS と WorldTextPS が共有する）。SDF の値は、字の縁が 0.5、中が大きく、外が小さい（Font のアトラス。縁から広がりの分で 0 と 1）。
// 0.5 の所で字の中と外を分け、縁取りの外の縁（outlineEdgeValue。0.5 未満）で縁取りの輪を作り、字を輪の上に重ねる。
// 縁を滑らかにする幅は、画面の 1 画素で SDF の値が変わる量の半分。
#ifndef SPRITE_TEXT_SHADING_HLSLI
#define SPRITE_TEXT_SHADING_HLSLI

// 乗算済みでないアルファの色を返す（字も輪も無い画素は (0, 0, 0, 0)）。
// distance: アトラスの SDF の値。fillColor: 字の色。outlineColor: 縁取りの色（A が 0 なら縁取りなし）。
// outlineEdgeValue: 縁取りの外の縁の SDF の値（0.5 なら縁取りなし）。overlayFillAlpha: 上に重ねる字の色の A（縁取りだけを先に描く回。ほかは 0）
float4 ShadeDistanceFieldText(float distance, float4 fillColor, float4 outlineColor, float outlineEdgeValue, float overlayFillAlpha)
{
    // 画面の 1 画素で SDF の値が変わる量の半分。smoothstep が 0 から 1 まで変わる幅が、どの向きの縁でも画面の 1 画素になる
    const float halfWidth = 0.5f * length(float2(ddx(distance), ddy(distance)));
    const float fillCoverage = smoothstep(0.5f - halfWidth, 0.5f + halfWidth, distance);
    // 縁取りの外の縁を、滑らかにする幅より上に保つ（SDF が 0 の所、つまり字の四角の端では、縁取りの割合が必ず 0 になる）
    const float outlineEdge = max(outlineEdgeValue, halfWidth);
    const float outlineCoverage = smoothstep(outlineEdge - halfWidth, outlineEdge + halfWidth, distance);
    // 縁取りは字の外の輪だけにする（半透明の字の中に、縁取りの色が透けない）。縁取りだけを先に描く回（UiText と WorldText が、縁取りのある字を縁取り → 字の中の
    // 2 回に分けて積む）では、後で上に重ねる字の A（overlayFillAlpha × 字の中の割合）で輪の A を割り、重ねた結果を 1 回で描く式
    // （字の A + 輪の A。字の縁の滑らかな所で後ろの色が透けない）と同じにする。o ≤ 1 と字の A ≤ 1 なので、割った値は 1 を超えない
    const float fillAlpha = fillColor.a * fillCoverage;
    const float overlayAlpha = overlayFillAlpha * fillCoverage;
    const float ringAlpha = outlineColor.a * saturate(saturate(outlineCoverage - fillCoverage) / max(1.0f - overlayAlpha, 1e-5f));
    const float alpha = fillAlpha + ringAlpha;
    if (alpha <= 0.0f)
    {
        return float4(0.0f, 0.0f, 0.0f, 0.0f);
    }
    // 色は、字と輪の A で重みを付けて混ぜる（乗算済みでないアルファで返す）
    const float3 color = (fillColor.rgb * fillAlpha + outlineColor.rgb * ringAlpha) / alpha;
    return float4(color, alpha);
}

#endif // SPRITE_TEXT_SHADING_HLSLI
