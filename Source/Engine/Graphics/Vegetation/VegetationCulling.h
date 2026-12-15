#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "Engine/Graphics/HiZOcclusion.h"
#include "Engine/Graphics/Vegetation/VegetationGpuLayout.h"
#include "Engine/Graphics/Vegetation/VegetationInstances.h"
#include "Engine/Utility/Math/Matrix.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Engine/Utility/Math/Vector4.h"

// 草木のカリング（見えない 1 本を外し、残りを群に分ける）の値と決まり（9 の段の 9e2n の b②。D3D12 に触れない）。
// 計算シェーダー（EngineAssets/Shaders/VegetationCullCS.hlsl）が GPU で行い、ここには、その定数を作る所と、同じ決まりの CPU の写し（式の確かめ用）を置く。
// 決まり（1 本ごと。この順）:
// 1. 大きさが 0 以下の 1 本は描かない。
// 2. 囲む球（中心は根元をワールドへ写した点、半径は 型の半径 × 1 本の大きさ × ワールド行列の拡大）が、視錐台の 6 面のどれかの外に丸ごと出ていれば描かない。
// 3. カメラから球の中心までの距離 − 半径 が、描く距離を超えていれば描かない。
// 3b. 深度の山（DOD-2 の ⑦。メインの視点で、このフレームの山があるときだけ）で、囲む球が隠れていれば描かない（式は Graphics/HiZOcclusion.h）。
// 3c. 間引き（型の VegetationThinning。残る割合が 1 より小さい距離だけ）: 1 本の決まった乱れ h（位置から作る 0〜1。HashVegetationInstancePosition）が、
//     しきい T = 残る割合 × (1 + kVegetationThinningFade) 以上なら描かない。T − h が kVegetationThinningFade より小さい 1 本は、その分だけ縮めて描く
//     （縮める量を見える列の値の上の 8 ビットに書く。頂点シェーダーが大きさに掛ける。縮めきる 1 本は描かない）。遠ざかると、少しずつ細くなって消える。
// 4. LOD の段は、カメラから球の中心までの距離が「段を下げる距離」の i 番以上なら i + 1（大きい i が勝つ。距離は小さい順に並べる）。
// 5. 群は 変種 × LOD の数 + LOD（変種は、型の変種の数 − 1 に収める）。

namespace Engine {
    /// @brief 視錐台の面の数（左・右・下・上・近い・遠い）。
    inline constexpr std::size_t kVegetationFrustumPlaneCount = 6;

    /// @brief 間引きで縮めながら消す幅（残る割合の単位。決まり 3c。VegetationCullCS.hlsl の VEGETATION_THINNING_FADE と同じ）。
    inline constexpr float kVegetationThinningFade = 0.1f;

    /// @brief 遠くほど本数を減らす間引き（決まり 3c。草のように数の多い型の重さを下げる）。既定は間引かない。
    struct VegetationThinning final {
        float m_startDistance = 0.0f; ///< 間引き始める距離（m。カメラから 1 本を包む球の中心まで）
        float m_endDistance = 0.0f;   ///< 残る割合が m_endKeep になる距離（m。m_startDistance 以下なら、m_startDistance から先は、すぐ m_endKeep）
        float m_endKeep = 1.0f;       ///< m_endDistance より先に残る割合（0〜1。1 なら間引かない）

        [[nodiscard]] bool operator==(const VegetationThinning&) const = default;
    };

    /// @brief 間引きの値が置いてよいか（距離は有限で 0 以上、残る割合は 0〜1）。
    [[nodiscard]] bool IsValidVegetationThinning(const VegetationThinning& thinning);

    /// @brief 距離 distance で残る割合（間引き始める距離までは 1、そこから終わりの距離まで線形に m_endKeep へ。0〜1）。
    [[nodiscard]] constexpr float ComputeVegetationThinningKeep(const VegetationThinning& thinning, float distance) {
        const float endKeep = std::clamp(thinning.m_endKeep, 0.0f, 1.0f);
        if (endKeep >= 1.0f || distance <= thinning.m_startDistance) {
            return 1.0f;
        }
        if (thinning.m_endDistance <= thinning.m_startDistance) {
            return endKeep;
        }
        const float t = std::clamp((distance - thinning.m_startDistance) / (thinning.m_endDistance - thinning.m_startDistance), 0.0f, 1.0f);
        return 1.0f + (endKeep - 1.0f) * t;
    }

    /// @brief 32 ビットのハッシュ（PCG の 1 段。VegetationCullCS.hlsl の HashVegetationPcg と同じ）。
    [[nodiscard]] constexpr std::uint32_t HashVegetationPcg(std::uint32_t value) {
        const std::uint32_t state = value * 747796405u + 2891336453u;
        const std::uint32_t word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
        return (word >> 22u) ^ word;
    }

    /// @brief 1 本の決まった乱れ（位置のビットから作る 0〜1 未満。並びや数が変わっても、同じ場所の 1 本は同じ値。VegetationCullCS.hlsl と同じ式）。
    [[nodiscard]] constexpr float HashVegetationInstancePosition(const Vector3& position) {
        std::uint32_t hash = HashVegetationPcg(std::bit_cast<std::uint32_t>(position.x));
        hash = HashVegetationPcg(hash ^ std::bit_cast<std::uint32_t>(position.z));
        hash = HashVegetationPcg(hash ^ std::bit_cast<std::uint32_t>(position.y));
        return static_cast<float>(hash >> 8u) * (1.0f / 16777216.0f);
    }

    /// @brief 間引きの縮める量（見える列の値の上の 8 ビット。0 = 縮めない、255 = 縮めきる = 描かない）。決まり 3c。
    /// @param keep 残る割合（ComputeVegetationThinningKeep）
    /// @param hash 1 本の決まった乱れ（HashVegetationInstancePosition）
    [[nodiscard]] constexpr std::uint32_t ComputeVegetationThinningShrink(float keep, float hash) {
        if (keep >= 1.0f) {
            return 0u;
        }
        const float threshold = keep * (1.0f + kVegetationThinningFade);
        const float size = std::clamp((threshold - hash) / kVegetationThinningFade, 0.0f, 1.0f);
        return static_cast<std::uint32_t>((1.0f - size) * 255.0f + 0.5f);
    }

    /// @brief カリングの計算シェーダーの定数（b11。VegetationCullCS.hlsl の cbuffer VegetationCullBuffer と同じ並び。どちらかを変えたら、同じコミットでもう一方も直す）。
    struct alignas(16) VegetationCullCB final {
        Matrix g_cullWorld;                                                    ///< 草木を持つ GameObject のワールド行列（インスタンスの位置をワールドへ写す）
        std::array<Vector4, kVegetationFrustumPlaneCount> g_cullFrustumPlanes; ///< 視錐台の面（ワールド。xyz は内側を向く長さ 1 の法線、w は距離。法線 · 点 + w が 0 以上の側が内側）
        Vector3 g_cullCameraPosition;                                          ///< カメラの位置（ワールド）
        float g_cullBoundingRadius = 0.0f;                                     ///< 大きさ 1 の 1 本を、根元を中心に包む球の半径（ワールド行列の拡大を掛けた物）
        Vector3 g_cullLodDistances;                                            ///< 段を下げる距離（x が段 0 → 1。使うのは LOD の数 − 1 個）
        float g_cullMaxDistance = 0.0f;                                        ///< 描く距離（限りなしは float の最大）
        std::uint32_t g_cullInstanceCount = 0;                                 ///< インスタンスの数（これ以上の番号は読まない）
        std::uint32_t g_cullInstanceCapacity = 0;                              ///< 見える列の、群ごとの区画の大きさ
        std::uint32_t g_cullVariantCount = 1;                                  ///< 変種の数（1 以上）
        std::uint32_t g_cullLodCount = 1;                                      ///< LOD の段の数（1〜kVegetationMaxLodCount）
        Matrix g_cullHiZView;                                                  ///< 深度の山の試しのビュー（HiZTestParams::m_view。DOD-2 の ⑦）
        Vector4 g_cullHiZProjection;                                           ///< 射影の (0,0)、(1,1)、(2,2)、(3,2)（HiZTestParams の 4 つ）
        float g_cullHiZScreenWidth = 0.0f;                                     ///< 山を作った画面の幅（画素）
        float g_cullHiZScreenHeight = 0.0f;                                    ///< 山を作った画面の高さ（画素）
        float g_cullHiZNearZ = 0.0f;                                           ///< 近い面のビューの z
        std::uint32_t g_cullHiZMipCount = 0;                                   ///< 山の段の数（0 なら遮蔽で試さない）
        float g_cullThinStart = 0.0f;                                          ///< 間引き始める距離（決まり 3c）
        float g_cullThinEnd = 0.0f;                                            ///< 残る割合が g_cullThinKeep になる距離
        float g_cullThinKeep = 1.0f;                                           ///< 終わりの距離より先に残る割合（1 なら間引かない）
        float g_cullThinPadding = 0.0f;                                        ///< 16 バイトにそろえる詰め物
    };
    static_assert(sizeof(VegetationCullCB) == 320, "VegetationCullCB must match VegetationCullBuffer in VegetationCullCS.hlsl.");

    /// @brief 1 つの型を、1 つの視点でカリングするための値（TryMakeVegetationCullConstants に渡す）。
    struct VegetationCullDesc final {
        Matrix m_world;                                                  ///< 草木を持つ GameObject のワールド行列
        Matrix m_viewProjection;                                         ///< 視点の ビュー × 射影（行ベクトルに右から掛ける。左手系で深度 0〜1）
        Vector3 m_cameraPosition;                                        ///< カメラの位置（ワールド）
        float m_boundingRadius = 0.0f;                                   ///< 大きさ 1 の 1 本を、根元を中心に包む球の半径（形のローカルの長さ）
        std::array<float, kVegetationMaxLodCount - 1> m_lodDistances{}; ///< 段を下げる距離（小さい順。使うのは LOD の数 − 1 個）
        float m_maxDistance = 0.0f;                                      ///< 描く距離（0 以下なら限りなし）
        std::uint32_t m_instanceCount = 0;
        std::uint32_t m_instanceCapacity = 0;
        std::uint32_t m_variantCount = 1;
        std::uint32_t m_lodCount = 1;
        std::optional<HiZTestParams> m_hiZ; ///< このフレームの深度の山の試しの値（無ければ遮蔽で試さない。DOD-2 の ⑦）
        VegetationThinning m_thinning;      ///< 間引き（決まり 3c。既定は間引かない）
    };

    /// @brief ビュー × 射影の行列から、視錐台の 6 面（ワールド。並びは 左・右・下・上・近い・遠い）を作る。
    /// @return 行列に有限でない値があるか、遠い面のほかの面の法線の長さが 0 に近い（行列がつぶれている）ときは std::nullopt
    /// @note  クリップの成分 j は「点 × 列 j」。左は w + x ≥ 0、右は w − x ≥ 0、下は w + y ≥ 0、上は w − y ≥ 0、近いは z ≥ 0、遠いは w − z ≥ 0。
    ///        透視投影でも平行投影でも同じ式（レーン D の Utility/Math/Frustum.h と同じ決まり。main に入ったら、そちらを使う形に替えられる）。
    ///        遠い面だけは、法線の長さが 0 に近ければ（透視投影で far ÷ near が約 100 万以上。長さは near ÷ (far − near)）、「いつも内側」の面
    ///        (0, 0, 0, 1) にする（遠い側は切らない。描く距離のカリングは別にある）。
    [[nodiscard]] std::optional<std::array<Vector4, kVegetationFrustumPlaneCount>> TryMakeVegetationFrustumPlanes(const Matrix& viewProjection);

    /// @brief カリングの定数を作る。
    /// @return 視錐台の面を作れないか、ワールド行列に有限でない値があるときは std::nullopt（その視点には描かない）
    /// @note  変種の数と LOD の数は 1 以上に、LOD の数は kVegetationMaxLodCount 以下に収める。
    [[nodiscard]] std::optional<VegetationCullCB> TryMakeVegetationCullConstants(const VegetationCullDesc& desc);

    /// @brief 影の段のカリング用に、近い面（並びの 4 番）を「いつも内側」の面 (0, 0, 0, 1) にする（b③）。
    /// @note  影の絵は深度のクリップをしないで描く（光の箱の手前にある木も、箱の近い面に押し付けて影を落とす。ShadowPass の ShadowDepth）ので、
    ///        近い面では切らない。ほかの 5 面と描く距離と LOD の段は、そのまま（LOD はメインの視点のカメラの位置で選ぶ）。
    constexpr void RemoveVegetationNearPlane(VegetationCullCB& constants) { constants.g_cullFrustumPlanes[4] = Vector4(0.0f, 0.0f, 0.0f, 1.0f); }

    /// @brief 1 本のカリングの結果。
    struct VegetationCullResult final {
        bool m_isVisible = false;   ///< 描くか
        std::uint32_t m_group = 0;  ///< 群（変種 × LOD の数 + LOD。描かないときは 0）
        std::uint32_t m_shrink = 0; ///< 間引きの縮める量（0〜254。見える列の値の上の 8 ビット。決まり 3c）
    };

    /// @brief 1 本をカリングする（計算シェーダーと同じ決まりの、CPU の写し。描画には使わない。式の確かめと、見える数を CPU で数えたい所に使う）。
    /// @param pyramid 深度の山の CPU の写し（nullptr か、定数の g_cullHiZMipCount が 0 なら、遮蔽で試さない）
    [[nodiscard]] VegetationCullResult CullVegetationInstance(const VegetationCullCB& constants, const VegetationInstance& instance, const HiZCpuPyramid* pyramid = nullptr);

    /// @brief 定数の深度の山の欄から、試しの値を作り直す（CPU の写しと Tests12 用）。g_cullHiZMipCount が 0 なら std::nullopt。
    [[nodiscard]] std::optional<HiZTestParams> FindVegetationCullHiZParams(const VegetationCullCB& constants);
    /// @brief 段を下げる距離に LOD の品質の偏り（QualitySettings::m_lodBias。小さいほど早く粗い段）を掛けた列（描く距離には掛けない）。
    [[nodiscard]] constexpr std::array<float, kVegetationMaxLodCount - 1> ApplyVegetationLodBias(std::array<float, kVegetationMaxLodCount - 1> distances, float lodBias) {
        for (float& distance : distances) {
            distance *= lodBias;
        }
        return distances;
    }
    /// @brief 段を下げる距離を、粗い向きへ shift 段ずらした列（影の絵に描く草木の LOD を、本体より粗くする。VegetationMeshTypeDesc::m_shadowLodShift。T1）。
    ///        前の shift 個の距離を 0 にする（その段は、どの距離でも選ばれない）。shift が段の数 − 1 以上なら、いつもいちばん粗い段になる。
    [[nodiscard]] constexpr std::array<float, kVegetationMaxLodCount - 1> ShiftVegetationLodDistances(const std::array<float, kVegetationMaxLodCount - 1>& distances, std::uint32_t shift) {
        std::array<float, kVegetationMaxLodCount - 1> shifted{};
        for (std::size_t i = 0; i < shifted.size(); ++i) {
            shifted[i] = i < shift ? 0.0f : distances[i - shift];
        }
        return shifted;
    }
} // namespace Engine
