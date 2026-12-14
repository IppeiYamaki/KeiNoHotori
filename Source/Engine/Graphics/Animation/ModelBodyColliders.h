#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    class ModelSkeleton;
    struct VertexPositionNormalTexture;
    struct VertexSkinWeights;

    /// @brief 腕の左右（ModelBodyColliders の腕の番号）。
    enum class BodyArmSide : std::uint8_t {
        Left,  ///< 左腕（人型の骨 leftUpperArm・leftLowerArm・leftHand）
        Right, ///< 右腕（人型の骨 rightUpperArm・rightLowerArm・rightHand）
        Count, ///< 腕の数（印ではない）
    };

    /// @brief 胴の当たりのカプセル（胴の骨に付く。線分を半径で太らせた形）。
    /// @note  このヘッダーには、体の当たりの表の部品の型（ModelBodyCapsule、ModelBodySphere、ModelBodyArm）を一緒に置く（どれも 1 つの表の一揃いで、
    ///        別のヘッダーに分けると include が増えるだけのため。CPP-HDR-005 の SHOULD から外れる理由）。
    struct ModelBodyCapsule final {
        std::uint32_t m_bone = 0; ///< 付く骨の番号（骨の表の中。胴の人型の骨）
        Vector3 m_start;          ///< 線分の始め（骨の空間。m。逆バインド行列で移した位置なので、今の骨の行列で戻すとスキンの絵と合う）
        Vector3 m_end;            ///< 線分の終わり（同じ空間）
        float m_radius = 0.0f;    ///< 半径（m。0 より大きい）
    };

    /// @brief 胴に付いた出っ張りの当たりの球（VRoid の胸など。胴の骨に付く）。
    struct ModelBodySphere final {
        std::uint32_t m_bone = 0; ///< 付く骨の番号（骨の表の中。胴の人型の骨）
        Vector3 m_center;         ///< 中心（骨の空間。m）
        float m_radius = 0.0f;    ///< 半径（m。0 より大きい）
    };

    /// @brief 片腕の形（上腕・前腕・手の骨と、線分ごとの太さ）。
    struct ModelBodyArm final {
        /// 上腕の線分から除く、付け根の側の割合（脇の下は腕を回しても離れないので、押し出しで見ない。上腕の太さもこの外の頂点で測る）
        static constexpr float kUpperArmRootTrimRatio = 0.3f;

        std::uint32_t m_upperArm = 0;  ///< 上腕の骨の番号（押し出しで回す骨）
        std::uint32_t m_lowerArm = 0;  ///< 前腕の骨の番号
        std::uint32_t m_hand = 0;      ///< 手の骨の番号
        Vector3 m_handTip;             ///< 手の先（手の骨の空間。m。指先までの長さ）
        float m_upperArmRadius = 0.0f; ///< 上腕の線分（上腕 → 前腕）の半径（m。0 より大きい）
        float m_lowerArmRadius = 0.0f; ///< 前腕の線分（前腕 → 手）の半径（m）
        float m_handRadius = 0.0f;     ///< 手の線分（手 → 手の先）の半径（m）
    };

    /// @brief 体の当たりの表（腕を体から出す押し出しが使う、読むときに頂点から測る形。Mesh と Animator が共有する資産）。
    /// @note  胴は輪切りの水平のカプセル（幅と奥行きの長い方の線分 + 短い方の半分の半径。上の端が脇の下を越える輪は作らず、左右は肩の関節
    ///        より外に出さない）、胴に付いた出っ張り（胸など）は球、腕は線分ごとの太さ（頂点の距離の中ほど）。
    ///        形は骨の空間で持つので、今の骨の行列で戻すと、スキンで動いた体の上に来る。作り方は BuildModelBodyColliders。
    class ModelBodyColliders final {
    public:
        /// @param capsules  胴のカプセル
        /// @param spheres   出っ張りの球
        /// @param arms      左右の腕（BodyArmSide の順。作れない腕は空）
        /// @param boneCount 表を作った骨の表の骨の数（Animator が、骨の表と合うかを見る）
        ModelBodyColliders(std::vector<ModelBodyCapsule> capsules, std::vector<ModelBodySphere> spheres,
            const std::array<std::optional<ModelBodyArm>, static_cast<std::size_t>(BodyArmSide::Count)>& arms, std::size_t boneCount);

        [[nodiscard]] std::span<const ModelBodyCapsule> GetCapsules() const { return m_capsules; }
        [[nodiscard]] std::span<const ModelBodySphere> GetSpheres() const { return m_spheres; }
        /// @brief 腕の形（作れなかった腕は nullptr。CPP-VOC-015 の Find）。
        [[nodiscard]] const ModelBodyArm* FindArm(BodyArmSide side) const;
        [[nodiscard]] std::size_t GetBoneCount() const { return m_boneCount; }

    private:
        std::vector<ModelBodyCapsule> m_capsules;
        std::vector<ModelBodySphere> m_spheres;
        std::array<std::optional<ModelBodyArm>, static_cast<std::size_t>(BodyArmSide::Count)> m_arms;
        std::size_t m_boneCount = 0;
    };

    /// @brief 頂点とスキンの重みから、体の当たりの表を作る（読むときに 1 回。腕を体から出す押し出しのため）。
    /// @param skeleton    骨の表（一般の骨の表で、人型の骨の印のある物だけ作る）
    /// @param vertices    頂点（休みの姿勢のモデルの空間）
    /// @param skinWeights 頂点ごとのスキンの重み（vertices と同じ数）
    /// @return 作った表。人型の胴（spine・chest・upperChest）か腕の骨が無い、頂点が足りない、数が合わないときは nullptr（Warn は出さない）
    /// @note  頂点は、4 本の重みのうちいちばん大きい骨（主な骨）で分ける。骨ごとに、自分か祖先のいちばん近い人型の骨（持ち主）を決める。
    ///        - 胴: 持ち主が spine・chest・upperChest で、主な骨がその人型の骨そのものの頂点を、spine の高さから上腕の付け根の高さまで 5 cm ずつ
    ///          輪切りにし、輪ごとに左右の幅と前後の奥行きを 2〜98 % の値で測って、横向きのカプセルにする（輪の中心の高さに近い胴の骨に付ける）
    ///        - 出っ張り: 持ち主が chest か upperChest で、主な骨が人型でない骨（VRoid の胸の骨など）の頂点を、持ち主のすぐ下の根の骨ごとに 1 つの球に
    ///          する（中心は平均、半径は中心からの距離の 90 % の値）。胴の輪切りには入れない
    ///        - 腕: 持ち主が上腕・前腕の頂点と、手と指の頂点から、骨の線分からの距離の 90 % の値を半径にする。手の先は、前腕から手への向きに、
    ///          手と指の頂点の 90 % の値の長さだけ伸ばした点
    [[nodiscard]] std::shared_ptr<const ModelBodyColliders> BuildModelBodyColliders(
        const ModelSkeleton& skeleton, std::span<const VertexPositionNormalTexture> vertices, std::span<const VertexSkinWeights> skinWeights
    );
} // namespace Engine
