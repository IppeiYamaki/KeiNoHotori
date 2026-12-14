// 出口の曲線（トーンマップ）。合成（PostEffectCompositePS）が、露出を掛けた場面の色に掛ける（9e1。方式は C++ の Engine::ToneMappingMode と同じ番号）。
// どの方式も色の成分ごとに掛け、1 で切るのは、合成が 8 ビットの出す先に書くとき（切るだけの方式は何もしない）。
// 有理式の S 字の定数は、自分の決め（中間の灰色 0.18 を変えない、そこでの傾き 1.2、0 での傾き 0.6、明るさ 8 で白）から解いた値
// （LT12 の plan09e/trial/solve_filmic.py。c = 1 に固定。決めを変えたら解き直す。出どころのある定数の組は使わない。FW12-LIB-002）。
#ifndef ENGINE_TONE_MAPPING_HLSLI
#define ENGINE_TONE_MAPPING_HLSLI

// 方式の番号（C++ の ToneMappingMode と同じ値。PostEffectPass.cpp の static_assert が合わせる）
static const uint TONE_MAPPING_NONE = 0u;     // 切るだけ（Engine の既定）
static const uint TONE_MAPPING_SHOULDER = 1u; // 肩の曲線（肩の始まりまでは変えない）
static const uint TONE_MAPPING_FILMIC = 2u;   // 有理式の S 字

// 有理式の S 字 f(x) = x(ax + b) / (x(cx + d) + e) の定数（0〜8 で単調に増え、f(0.18) = 0.18、f(8) = 1）
static const float TONE_MAPPING_FILMIC_A = 1.021929f;
static const float TONE_MAPPING_FILMIC_B = 0.148263f;
static const float TONE_MAPPING_FILMIC_C = 1.0f;
static const float TONE_MAPPING_FILMIC_D = 0.292806f;
static const float TONE_MAPPING_FILMIC_E = 0.247105f;
// 有理式の S 字が白（1）になる明るさ（入力はここで収める。8 より上は 1 で同じ値。+inf でも inf / inf の NaN にならない）
static const float TONE_MAPPING_FILMIC_WHITE = 8.0f;

// 肩の曲線。肩の始まり s 以下の成分はそのままにし、s より上は s + (1 − s) × (1 − exp(−(x − s) / (1 − s))) で、1 へ近づくように縮める
// （s で傾きが 1 のままつながる。どんなに明るくても 1 を超えない。s = 0.8 なら 1.0 → 0.926、1.2 → 0.973、1.5 → 0.994 で、
// 合成の sRGB の出口の後に 8 ビットの白（254.5 / 255 より上）になるのは約 1.56 から）。s が 1 以上なら何もしない（1 − s で 0 で割らない）
float3 ApplyToneMappingShoulder(float3 color, float shoulderStart)
{
    // return は 1 つにする（FXC の頃からの書き方。途中で return すると、fxc が戻り値を未初期化と見て警告 X4000 を出した）
    float3 result = color;
    if (shoulderStart < 1.0f)
    {
        const float range = 1.0f - shoulderStart;
        // s より暗い成分は指数を 0 にして、exp があふれないようにする（選ばれない方の値も計算されるため）
        const float3 t = max(color - shoulderStart, 0.0f) / range;
        const float3 shoulder = shoulderStart + range * (1.0f - exp(-t));
        // 成分ごとに選ぶ（s 以下の成分はそのまま。NaN の成分は比べが偽になり、そのまま返る）。HLSL 2021 のベクトルの三項演算子は誤りなので select にする
        result = select(color > shoulderStart, shoulder, color);
    }
    return result;
}

// 有理式の S 字（入力を 0〜白の明るさ 8 に収めてから掛け、0〜1 に収める。負の値は 0、8 より上は 1。NaN の成分は 0）
float3 ApplyToneMappingFilmic(float3 color)
{
    const float3 x = clamp(color, 0.0f, TONE_MAPPING_FILMIC_WHITE);
    return saturate((x * (TONE_MAPPING_FILMIC_A * x + TONE_MAPPING_FILMIC_B)) / (x * (TONE_MAPPING_FILMIC_C * x + TONE_MAPPING_FILMIC_D) + TONE_MAPPING_FILMIC_E));
}

// 有理式の S 字の逆（y = f(x) を x について解いた 2 次方程式 (a − cy)x² + (b − dy)x − ey = 0 の正の根。y は 0〜1 に収めてから解き、0〜8 を返す。
// MSAA の解決が、曲線を掛けた後の色で平均してから戻すのに使う。1 に近い y では傾きが寝るので、戻した値の誤差は大きくなる（画面の値は白のまま）。a − c > 0 なので 0 で割らない）
float3 InvertToneMappingFilmic(float3 displayed)
{
    const float3 y = saturate(displayed);
    const float3 quadratic = TONE_MAPPING_FILMIC_A - TONE_MAPPING_FILMIC_C * y;
    const float3 linearTerm = TONE_MAPPING_FILMIC_B - TONE_MAPPING_FILMIC_D * y;
    const float3 constantTerm = -TONE_MAPPING_FILMIC_E * y;
    const float3 root = (-linearTerm + sqrt(max(linearTerm * linearTerm - 4.0f * quadratic * constantTerm, 0.0f))) / (2.0f * quadratic);
    return min(root, TONE_MAPPING_FILMIC_WHITE);
}

// 方式で選んで掛ける（exposedColor は露出を掛けた後の色。切るだけの方式と知らない番号は、そのまま返す）
float3 ApplyToneMapping(float3 exposedColor, uint mode, float shoulderStart)
{
    float3 result = exposedColor;
    if (mode == TONE_MAPPING_SHOULDER)
    {
        result = ApplyToneMappingShoulder(exposedColor, shoulderStart);
    }
    else if (mode == TONE_MAPPING_FILMIC)
    {
        result = ApplyToneMappingFilmic(exposedColor);
    }
    return result;
}

#endif // ENGINE_TONE_MAPPING_HLSLI
