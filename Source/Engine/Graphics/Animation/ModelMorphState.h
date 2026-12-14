#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "Engine/Utility/Math/Vector3.h"
#include "Engine/Utility/Math/Vector4.h"

namespace Engine {
    class ModelMorphs;

    /// @brief 材質モーフが当てる、Material の 3 つの欄の値（基本色、輪郭線の色、輪郭線の太さ）。
    /// @note  Animator が、材質モーフの元の値を覚えるのと、当てた後の値を setter に渡すのに使う。
    struct MaterialMorphValues {
        Vector4 m_baseColor;        ///< 基本色 RGBA（Material::GetBaseColor / SetBaseColor）
        Vector4 m_outlineColor;     ///< 輪郭線の色 RGBA（Material::GetOutlineColor / SetOutlineColor）
        float m_outlineSize = 0.0f; ///< 輪郭線の太さ（Material::GetOutlineSize / SetOutlineSize）
    };

    /// @brief 1 つの材質に当てる、材質モーフの係数（乗算と加算）。結果 = 元の値 × 乗算 + 加算。
    /// @note  既定の値は、何も変えない係数（乗算は 1、加算は 0）で、効いていない（m_isActive が false）。
    struct MaterialMorphFactors {
        bool m_isActive = false;                                     ///< 重みが 0 でない材質モーフ（グループの経路を含む）が、この材質に当たっているか
        Vector4 m_baseColorMultiply = { 1.0f, 1.0f, 1.0f, 1.0f };    ///< 基本色の乗算（経路ごとの「1 から値への補間」の積）
        Vector4 m_baseColorAdd;                                      ///< 基本色の加算（値 × 葉の重み の和）
        Vector4 m_outlineColorMultiply = { 1.0f, 1.0f, 1.0f, 1.0f }; ///< 輪郭線の色の乗算
        Vector4 m_outlineColorAdd;                                   ///< 輪郭線の色の加算
        float m_outlineSizeMultiply = 1.0f;                          ///< 輪郭線の太さの乗算
        float m_outlineSizeAdd = 0.0f;                               ///< 輪郭線の太さの加算

        /// @brief 元の値に係数を当てる（元の値 × 乗算 + 加算）。
        /// @param baseValues 元の値（モーフを当てる前に Material から写した値）
        /// @return 当てた値。基本色の A と輪郭線の色の A は [0, 1] に、太さは 0 以上に収める（RGB は収めない）。
        ///         有限でない成分（範囲の外の大きな重みで溢れたとき）は、元の値の成分にする
        [[nodiscard]] MaterialMorphValues Apply(const MaterialMorphValues& baseValues) const;
    };

    /// @brief 物ごとのモーフの重みと、そこから作る頂点の差分と材質の係数。d3d12 を含まない（Scene の Animator が持つ。FW12-ARC-002）。
    /// @note  モーフの表は持たず、各関数の引数で受ける（Reset に渡したものと同じ表を渡す）。番号は PMX のモーフの番号のまま。
    ///        グループモーフは葉に配る: 頂点モーフと材質の加算は、葉の重み = 直に置いた重み + Σ（グループの重み × 子の重み）で 1 回当てる。
    ///        材質の乗算は、経路ごと（直に置いた重みと、グループの重み × 子の重みのそれぞれ）に「1 から値への補間」を掛ける。
    ///        当てない種類（骨、UV など）のモーフの重みも持つが、何にも効かない。
    class ModelMorphState final {
    public:
        /// @brief モーフ 0 個（モーフの無い Animator が持つ）。
        ModelMorphState() = default;

        /// @brief モーフの数だけ重みを用意し、全部 0 にする（前に足した頂点の覚えも消す）。
        /// @param morphs モーフの表（nullptr なら 0 個）
        void Reset(const ModelMorphs* morphs);

        /// @brief 重みを置く。
        /// @param morph  モーフの番号（GetMorphCount より小さい。範囲の外はプログラムの誤りとしてアサートし、何もしない）
        /// @param weight 重み（有限の値。範囲 [0, 1] の外も受ける。有限でない値はアサートし、何もしない）
        /// @return 重みが変わったら true（同じ値と、置かなかったときは false）
        bool SetWeight(std::uint32_t morph, float weight);

        /// @brief 直に置いた重み（グループから配られた分は含まない。範囲の外はアサートし、0）。
        [[nodiscard]] float GetWeight(std::uint32_t morph) const;

        /// @brief モーフの数（Reset に渡した表のモーフの数）。
        [[nodiscard]] std::uint32_t GetMorphCount() const { return static_cast<std::uint32_t>(m_weights.size()); }

        /// @brief 頂点の差分の列を、今の重みの値にする（前に重みが 0 でなかった頂点モーフの頂点だけを 0 に戻し、今 0 でない葉を足す）。
        /// @param morphs     モーフの表（Reset に渡したもの）
        /// @param outOffsets 頂点の差分（頂点の数。前の呼び出しで書いた列をそのまま渡す。初めは全部 0）
        /// @return 列を書き換えたら true（前も今も、0 でない頂点モーフが 1 つも無ければ false で、何も書かない）
        /// @note  費用は触る頂点の数に比例するので、重みが変わったときだけ呼ぶ。足す順はモーフの番号の順。
        bool WriteVertexOffsets(const ModelMorphs& morphs, std::span<Vector3> outOffsets);

        /// @brief 材質ごとの係数を作る（乗算は経路ごとに掛け、加算は葉の重みで足す。対象 -1 は全部の材質）。
        /// @param morphs     モーフの表（Reset に渡したもの）
        /// @param outFactors 材質ごとの係数（材質の数。全部を書き直す）
        void ComputeMaterialFactors(const ModelMorphs& morphs, std::span<MaterialMorphFactors> outFactors);

    private:
        /// @brief 葉の重み（直に置いた重み + Σ（グループの重み × 子の重み））を、重みが変わっていれば作り直す。
        void RefreshLeafWeights(const ModelMorphs& morphs);

        std::vector<float> m_weights;                     ///< 直に置いた重み（モーフの番号の順）
        std::vector<float> m_leafWeights;                 ///< 葉の重み（グループのモーフは 0。RefreshLeafWeights が作る）
        std::vector<std::uint32_t> m_writtenVertexMorphs; ///< 前の WriteVertexOffsets で足した（葉の重みが 0 でなかった）頂点モーフの番号
        bool m_isLeafWeightDirty = false;                 ///< 重みが変わり、葉の重みを作り直すか
    };
} // namespace Engine
