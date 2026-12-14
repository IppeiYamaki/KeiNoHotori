#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Engine/Utility/Math/Vector3.h"
#include "Engine/Utility/Math/Vector4.h"

namespace Engine {
    /// @brief モーフの種類（PMX の種類の番号のまま）。
    /// @note  当てるのはグループ、頂点、材質だけ（IsSupportedMorphKind）。ほかの種類は名前と種類だけを持ち、要素は持たない（PmxParser が読み飛ばして数える）。
    enum class ModelMorphKind : std::uint8_t {
        Group = 0,         ///< グループ（ほかのモーフを、それぞれの重みで動かす）
        Vertex = 1,        ///< 頂点（位置の差分）
        Bone = 2,          ///< 骨（持たない）
        Uv = 3,            ///< UV（持たない）
        AdditionalUv1 = 4, ///< 追加 UV 1（持たない）
        AdditionalUv2 = 5, ///< 追加 UV 2（持たない）
        AdditionalUv3 = 6, ///< 追加 UV 3（持たない）
        AdditionalUv4 = 7, ///< 追加 UV 4（持たない）
        Material = 8,      ///< 材質（拡散色、エッジの色、エッジサイズに掛けるか足す）
        Flip = 9,          ///< フリップ（PMX 2.1。持たない）
        Impulse = 10,      ///< インパルス（PMX 2.1。持たない）
    };

    /// @brief モーフを出す MMD の操作パネル（PMX のパネルの番号のまま）。
    enum class ModelMorphPanel : std::uint8_t {
        System = 0,  ///< システム（MMD の操作パネルには出ない）
        Eyebrow = 1, ///< 眉
        Eye = 2,     ///< 目
        Mouth = 3,   ///< 口
        Other = 4,   ///< その他（PMX の 5 以上の値も、PmxParser がここにする）
    };

    /// @brief VRM 1.0 の表情の上書きの仕方（ModelMorph の m_overrideBlink など。9m8a）。
    enum class ModelMorphOverride : std::uint8_t {
        None,  ///< 上書きしない
        Block, ///< このモーフの重みが 0 より大きい間、上書きされる側のモーフを 0 にする
        Blend, ///< このモーフの重み w の分だけ、上書きされる側のモーフを (1 − w) 倍にする
    };

    /// @brief 上書きされる側の組（VRM 1.0 の表情の名前で決める。まばたき blink・blinkLeft・blinkRight、視線 lookUp・lookDown・lookLeft・lookRight、
    ///        口 aa・ih・ou・ee・oh。9m8a）。
    enum class ModelMorphOverrideTarget : std::uint8_t {
        None,   ///< 上書きされない
        Blink,  ///< まばたき
        LookAt, ///< 視線
        Mouth,  ///< 口
    };

    /// @brief 当てる種類（グループ、頂点、材質）か。
    [[nodiscard]] constexpr bool IsSupportedMorphKind(ModelMorphKind kind) {
        return kind == ModelMorphKind::Group || kind == ModelMorphKind::Vertex || kind == ModelMorphKind::Material;
    }

    /// @brief 1 つのモーフ（PMX のモーフの番号の順）。
    struct ModelMorph {
        std::string m_name;                                                         ///< 日本語の名前（UTF-8。空の名前と、同じ名前もある）
        ModelMorphPanel m_panel = ModelMorphPanel::Other;                           ///< 操作パネル
        ModelMorphKind m_kind = ModelMorphKind::Vertex;                             ///< 種類
        std::uint32_t m_firstElement = 0;                                           ///< 種類ごとの要素の列（頂点の差分、材質の値、グループの子）の中の、最初の要素の位置（要素の無い種類は 0）
        std::uint32_t m_elementCount = 0;                                           ///< 要素の数（グループ、頂点、材質のほかは 0）
        std::string m_alias;                                                        ///< 別の名前（TryGetMorphIndex が、名前の次に引く。VRM 0.x の表情の名前（"Joy" など）。空なら無し。9m3）
        bool m_isBinary = false;                                                    ///< 重みを 0.5 で 0 か 1 に切って当てるか（VRM の表情の isBinary。PMX のモーフは false。9m3）
        ModelMorphOverride m_overrideBlink = ModelMorphOverride::None;              ///< まばたきの組の上書き（VRM 1.0 の overrideBlink。ほかは None。9m8a）
        ModelMorphOverride m_overrideLookAt = ModelMorphOverride::None;             ///< 視線の組の上書き（VRM 1.0 の overrideLookAt）
        ModelMorphOverride m_overrideMouth = ModelMorphOverride::None;              ///< 口の組の上書き（VRM 1.0 の overrideMouth）
        ModelMorphOverrideTarget m_overrideTarget = ModelMorphOverrideTarget::None; ///< このモーフが上書きされる側の組（グループのモーフだけ）
    };

    /// @brief 頂点モーフの、1 つの頂点の差分（このフレームワークの座標に直したもの）。
    struct ModelVertexMorphOffset {
        std::uint32_t m_vertex = 0; ///< 頂点の番号（Mesh の頂点の番号。表の頂点の数より小さい）
        Vector3 m_offset;           ///< 重み 1 のときの位置の差分（m。(-x, y, -z) × 0.08。有限の値）
    };

    /// @brief 材質モーフの演算（PMX の値のまま）。
    enum class ModelMaterialMorphOperation : std::uint8_t {
        Multiply = 0, ///< 元の値に、1 から値への補間を掛ける
        Add = 1,      ///< 元の値に、値 × 重みを足す
    };

    /// @brief 材質モーフの、1 つの材質への値（当てる 3 つの欄だけ。反射色、反射の強さ、環境色、テクスチャ・スフィア・トゥーンの係数は持たない）。
    /// @note  既定の値は、何も変えない加算（全部 0）。
    struct ModelMaterialMorphOffset {
        std::int32_t m_material = -1;                                               ///< 材質の番号（サブメッシュの番号。-1 は全部の材質）
        ModelMaterialMorphOperation m_operation = ModelMaterialMorphOperation::Add; ///< 演算
        Vector4 m_baseColor;                                                        ///< 拡散色 RGBA（Material の基本色に当てる。有限の値）
        Vector4 m_outlineColor;                                                     ///< エッジの色 RGBA（Material の輪郭線の色に当てる。有限の値）
        float m_outlineSize = 0.0f;                                                 ///< エッジサイズ（Material の輪郭線の太さに当てる。有限の値）
    };

    /// @brief グループモーフの 1 つの子。
    struct ModelGroupMorphChild {
        std::uint32_t m_morph = 0; ///< 子のモーフの番号（表の中。グループのモーフでない）
        float m_weight = 0.0f;     ///< グループの重みが 1 のときの、子の重み（有限の値。負と 1 より大きい値もある）
    };

    /// @brief 変わらないモーフの表（Mesh が持つ、共有する資産。CPP-OWN-002）。d3d12 を含まない（Scene の部品からも include できるように。FW12-ARC-002）。
    /// @note  番号は PMX のモーフの番号のまま。PmxParser の TryParsePmx が作る（番号の範囲とデータの癖は、作る側が確かめて直してある。
    ///        約束はアサートで確かめる）。重みは持たない（物ごとの重みは、使う側が持つ）。
    ///        頂点の差分、材質の値、グループの子は、それぞれ種類ごとの 1 本の列に、モーフの番号の順に続けて並べ、モーフが範囲（m_firstElement、
    ///        m_elementCount）で指す。グループの子は、グループでないモーフだけ（入れ子にならない）。
    class ModelMorphs final {
    public:
        /// @param morphs          モーフ（PMX の番号の順。1 つ以上）
        /// @param vertexOffsets   頂点モーフの差分（頂点の番号は vertexCount より小さい）
        /// @param materialOffsets 材質モーフの値（材質の番号は -1 か、materialCount より小さい）
        /// @param groupChildren   グループモーフの子（子はグループでないモーフ）
        /// @param expressionOrder 表情の並び（表示枠の特殊の枠に並ぶモーフの番号を、出た順に、重ねずに並べたもの）。
        ///                        空なら、当てる種類（IsSupportedMorphKind）の全部のモーフを番号の順に並べる
        /// @param vertexCount     モーフを読んだモデルの頂点の数（Mesh の頂点の数と比べる）
        /// @param materialCount   モーフを読んだモデルの材質の数（Mesh のサブメッシュの数と比べる）
        ModelMorphs(std::vector<ModelMorph> morphs, std::vector<ModelVertexMorphOffset> vertexOffsets, std::vector<ModelMaterialMorphOffset> materialOffsets,
            std::vector<ModelGroupMorphChild> groupChildren, std::vector<std::uint32_t> expressionOrder, std::uint32_t vertexCount, std::uint32_t materialCount);

        /// @brief モーフの表（PMX の番号の順）。
        [[nodiscard]] std::span<const ModelMorph> GetMorphs() const { return m_morphs; }

        /// @brief 頂点モーフの差分。
        /// @param morph モーフの番号（GetMorphs の数より小さい）
        /// @return 頂点モーフでなければ空
        [[nodiscard]] std::span<const ModelVertexMorphOffset> GetVertexOffsets(std::uint32_t morph) const;

        /// @brief 材質モーフの値。
        /// @param morph モーフの番号（GetMorphs の数より小さい）
        /// @return 材質モーフでなければ空
        [[nodiscard]] std::span<const ModelMaterialMorphOffset> GetMaterialOffsets(std::uint32_t morph) const;

        /// @brief グループモーフの子。
        /// @param morph モーフの番号（GetMorphs の数より小さい）
        /// @return グループモーフでなければ空
        [[nodiscard]] std::span<const ModelGroupMorphChild> GetGroupChildren(std::uint32_t morph) const;

        /// @brief 表情の並び（モーフの番号の列。PMX の表示枠の特殊の枠（「表情」）の順。読めた表示枠に並ぶモーフが無ければ、当てる種類の全部を番号の順）。
        /// @note  表示枠の並びには、当てない種類のモーフも入ることがある。どの枠にも無いモーフは入らない。
        [[nodiscard]] std::span<const std::uint32_t> GetExpressionOrder() const { return m_expressionOrder; }

        /// @brief 名前で探す（同じ名前が 2 つ以上なら、番号の小さい方）。名前に当たらなければ、別の名前（ModelMorph::m_alias）で探す（9m3）。
        /// @param name 名前（UTF-8。PMX は日本語の名前）
        /// @return モーフの番号（無ければ std::nullopt）
        [[nodiscard]] std::optional<std::uint32_t> TryGetMorphIndex(std::string_view name) const;

        /// @brief モーフを読んだモデルの頂点の数。
        [[nodiscard]] std::uint32_t GetVertexCount() const { return m_vertexCount; }

        /// @brief モーフを読んだモデルの材質の数。
        [[nodiscard]] std::uint32_t GetMaterialCount() const { return m_materialCount; }

    private:
        std::vector<ModelMorph> m_morphs;
        std::vector<ModelVertexMorphOffset> m_vertexOffsets;
        std::vector<ModelMaterialMorphOffset> m_materialOffsets;
        std::vector<ModelGroupMorphChild> m_groupChildren;
        std::vector<std::uint32_t> m_expressionOrder;
        std::uint32_t m_vertexCount = 0;
        std::uint32_t m_materialCount = 0;
    };
} // namespace Engine
