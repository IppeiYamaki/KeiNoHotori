// 切り抜き（Cutout）の Material のアルファの扱い（Lit・Toon・Pbr・MToon のピクセルシェーダーが共有する。Game のシェーダーも、LitPixel.hlsli か PbrPixel.hlsli を include すれば呼べる）。
// 1 サンプルの的では、境目より小さい画素を clip で捨てる。多重サンプル（MSAA）の的では、アルファ・トゥ・カバレッジ用に、境目の前後を 0〜1 に広げた A を出す（9aa）。
// fwidth を使うので、ピクセルシェーダーだけが include する。
#ifndef ENGINE_ALPHA_CUTOUT_HLSLI
#define ENGINE_ALPHA_CUTOUT_HLSLI

#include "Common.hlsli"

// アルファ・トゥ・カバレッジで、アルファの画面の上の変化（1 画素あたり）とみなす値の下限。テクスチャの A は 8 ビット（1 / 255 刻み）なので、その 1 / 16 より
// 小さい変化は、変化が無い所（穴の中か外）とみなす（0 で割らない）
static const float ALPHA_TO_COVERAGE_MIN_CHANGE_PER_PIXEL = 1.0f / (255.0f * 16.0f);

// 切り抜きを当てて、画素が出す A を返す。alpha はテクスチャの A × 基本色の A。
// ふつう（g_alphaToCoverage が 0）: アルファが境目（g_alphaCutoff）より小さい画素を捨て（境目ちょうどは残す。Cutout でない Material は境目が 0 なので、何も捨てない）、
// alpha をそのまま返す。
// アルファ・トゥ・カバレッジ（g_alphaToCoverage が 1。多重サンプルの的に描く、不透明の切り抜きの Material。RenderItemDrawer が、PSO の印と一緒に立てる）:
// 捨てずに、画素の中心が穴の縁（アルファが境目になる線）から何画素だけ内側にあるかを、アルファと境目の差 ÷ アルファの 1 画素あたりの変化（fwidth）で求め、
// 縁の上で 0.5、半画素だけ内側で 1、半画素だけ外側で 0 になる値を返す（画素のうち、穴でない側にある割合）。PSO が、その値を画素のサンプルのうち覆う数にするので、
// 穴の縁が、サンプルの数の段でなめらかになる（0 なら、どのサンプルにも色も深度も書かない）。アルファが画素の中でほとんど変わらない所（変化が下限より小さい所。
// 穴の中か外）は、clip と同じく、境目以上なら 1、小さければ 0 を返す（境目とちょうど同じ値の面（境目 1 の Material と A が 1 のテクスチャなど）を、半分だけ覆わない）。
// g_alphaToCoverage は描く物ごとに同じ値なので、if の中で fwidth と clip を呼んでよい
float ApplyAlphaCutoutPS(float alpha)
{
    // return は 1 つにする（ToneMapping.hlsli の ApplyToneMappingShoulder と同じ書き方）
    float result = alpha;
    if (g_alphaToCoverage != 0.0f)
    {
        const float changePerPixel = fwidth(alpha);
        const float pixelsInsideEdge = (alpha - g_alphaCutoff) / max(changePerPixel, ALPHA_TO_COVERAGE_MIN_CHANGE_PER_PIXEL);
        result = changePerPixel < ALPHA_TO_COVERAGE_MIN_CHANGE_PER_PIXEL ? (alpha >= g_alphaCutoff ? 1.0f : 0.0f) : saturate(pixelsInsideEdge + 0.5f);
    }
    else
    {
        clip(alpha - g_alphaCutoff);
    }
    return result;
}

#endif // ENGINE_ALPHA_CUTOUT_HLSLI
