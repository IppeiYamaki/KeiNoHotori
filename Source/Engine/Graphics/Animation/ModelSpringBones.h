#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    class ModelSkeleton;

    /// @brief 揺れものの 1 つの関節（骨 1 本と、その尾）。値は VRM の SpringBone の関節の値（9 の段の 9m3 の ③）。
    /// @note  このヘッダーには、揺れものの表の部品の型（ModelSpringJoint、ModelSpringCollider、ModelSpringChain）を一緒に置く（どれも 1 つの表の一揃いで、
    ///        別のヘッダーに分けると include が増えるだけのため。CPP-HDR-005 の SHOULD から外れる理由）。
    struct ModelSpringJoint final {
        std::uint32_t m_bone = 0;                        ///< 動かす骨の番号（骨の表の中）
        std::int32_t m_parentJoint = -1;                 ///< 同じ鎖の中の、親の関節の番号（表の中で自分より前。鎖の根は -1）
        Vector3 m_tailOffset;                            ///< 尾の位置（骨の休みの姿勢のローカルの空間。m。最初の子の骨の休みの位置か、末端は 7 cm 先の仮の尾。長さは 0 でない）
        float m_stiffness = 1.0f;                        ///< 硬さ（元の向きへ戻す力。0 以上）
        float m_gravityPower = 0.0f;                     ///< 重力の強さ（0 以上）
        Vector3 m_gravityDirection{ 0.0f, -1.0f, 0.0f }; ///< 重力の向き（ワールド。長さ 1）
        float m_dragForce = 0.4f;                        ///< 抵抗（0〜1。1 で前の動きを全く引き継がない）
        float m_hitRadius = 0.02f;                       ///< 尾の当たりの半径（m。0 以上）
        std::uint32_t m_chain = 0;                       ///< 鎖の番号
    };

    /// @brief 揺れものの当たり（骨に付いた球か、カプセル。カプセルは VRM 1.0 だけ。9m8b）。
    struct ModelSpringCollider final {
        std::uint32_t m_bone = 0; ///< 付く骨の番号（骨の表の中）
        Vector3 m_offset;         ///< 骨のローカルの空間での中心（m。カプセルは始めの端の球の中心）
        float m_radius = 0.0f;    ///< 半径（m。0 以上。カプセルは両端の球と筒の半径）
        bool m_isCapsule = false; ///< カプセルか（false は球）
        Vector3 m_tail;           ///< カプセルの終わりの端の球の中心（骨のローカルの空間。m。球では使わない）
    };

    /// @brief 揺れものの鎖（VRM 0.x の boneGroup の、根の骨 1 つ分か、VRM 1.0 の spring 1 つ分。関節は表の中で続けて並ぶ）。
    struct ModelSpringChain final {
        std::string m_name;                ///< 名前（VRM 0.x の boneGroup の comment か、1.0 の spring の name。空もある）
        std::int32_t m_centerBone = -1;    ///< center の骨（尾の前の位置を、この骨の空間で持つ。-1 はワールド）
        std::uint32_t m_firstJoint = 0;    ///< 最初の関節の番号
        std::uint32_t m_jointCount = 0;    ///< 関節の数（1 つ以上）
        std::uint32_t m_firstCollider = 0; ///< 当たりの番号の列（GetChainColliders）の中の、最初の位置
        std::uint32_t m_colliderCount = 0; ///< 当たる当たりの数
    };

    /// @brief 変わらない揺れものの表（Mesh が持つ、共有する資産。CPP-OWN-002）。d3d12 を含まない（Scene の部品からも include できるように。FW12-ARC-002）。
    /// @note  VRM 0.x の secondaryAnimation と、VRM 1.0 の VRMC_springBone（9m8b）から GltfParser が作る（9 の段の 9m3 の ③）。関節は鎖ごとに続けて並び、
    ///        鎖の中は親が先（前順）。値は関節ごと（0.x は組の値を関節へ配り、1.0 は joint の値のまま）。
    ///        計算は SpringBoneSolver（物ごとの状態を持つ。Animator が呼ぶ）。番号の範囲と値の約束は、作る側が確かめて直してある（アサートで見るだけ）。
    class ModelSpringBones final {
    public:
        /// @param joints          関節（鎖ごとに続けて並べ、鎖の中は親が先）
        /// @param colliders       当たり
        /// @param chains          鎖（関節の範囲が joints の中で、重ならずに続く）
        /// @param chainColliders  鎖ごとの当たりの番号の列（ModelSpringChain::m_firstCollider と m_colliderCount で指す。番号は colliders の中）
        /// @param boneCount       表を作ったときの骨の数（使う側が、骨の表の骨の数と比べる）
        ModelSpringBones(std::vector<ModelSpringJoint> joints, std::vector<ModelSpringCollider> colliders, std::vector<ModelSpringChain> chains,
            std::vector<std::uint32_t> chainColliders, std::uint32_t boneCount);

        [[nodiscard]] std::span<const ModelSpringJoint> GetJoints() const { return m_joints; }
        [[nodiscard]] std::span<const ModelSpringCollider> GetColliders() const { return m_colliders; }
        [[nodiscard]] std::span<const ModelSpringChain> GetChains() const { return m_chains; }

        /// @brief 鎖が当たる当たりの番号（colliders の番号）。
        /// @param chain 鎖の番号（GetChains の数より小さい）
        [[nodiscard]] std::span<const std::uint32_t> GetChainColliders(std::uint32_t chain) const;

        /// @brief 表を作ったときの骨の数（使う側が、骨の表の骨の数と比べる。Mesh の材料の確かめは、違えば断る）。
        [[nodiscard]] std::uint32_t GetBoneCount() const { return m_boneCount; }

    private:
        std::vector<ModelSpringJoint> m_joints;
        std::vector<ModelSpringCollider> m_colliders;
        std::vector<ModelSpringChain> m_chains;
        std::vector<std::uint32_t> m_chainColliders;
        std::uint32_t m_boneCount = 0;
    };
} // namespace Engine
