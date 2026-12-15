#pragma once

#include <array>
#include <cstdint>
#include <span>

#include "Engine/Graphics/Vegetation/VegetationCulling.h"
#include "Engine/Graphics/Vegetation/VegetationGpuLayout.h"
#include "Engine/Utility/Math/Matrix.h"
#include "Engine/Utility/Math/Vector2.h"

namespace Engine {
    class GpuBuffer;
    class Material;
    class Mesh;

    /// @brief 草木の 1 つの型の描画の要求（9 の段の 9e2n の b②）。1 フレームだけ生きる値型。VegetationComponent が積み、VegetationPass が、視点ごとに
    ///        計算シェーダーでカリングしてから ExecuteIndirect で描く（1 本ずつの要求にしない）。
    /// @note  ポインタの先（形、材質、バッファ）は、積んだ Component が shared_ptr で持っている前提（借用。RenderItem と同じ）。
    ///        バッファの並びは Graphics/Vegetation/VegetationGpuLayout.h の決まり。バッファは、区切りの外では COMMON（GpuBuffer の状態の決まり）。
    ///        インスタンスのバッファは読むだけなので、パスは状態を移さない（COMMON のまま読む）。見える列と引数は、パスが明示に移して、描いた後に COMMON へ戻す。
    ///        引数のひな形は、写しの元にする間だけ COPY_SOURCE へ移して、COMMON へ戻す。
    ///        視点が 2 つ（Debug の Scene の窓）でも同じバッファを使う（視点ごとに「カリング → 描く」を続けて記録し、GPU も順に流すので、足りる）。
    struct VegetationItem {
        /// 群（変種 × m_lodCount + LOD）ごとの形（借用。数は m_variantCount × m_lodCount。nullptr の群は描かない）。全部のインデックスを 1 回で描く（サブメッシュに分けない）
        std::span<const Mesh* const> m_groupMeshes;
        const Material* m_material = nullptr;     ///< 材質（値とテクスチャを使う。シェーダーは使わず、草木の標準のシェーダーで描く）
        GpuBuffer* m_instances = nullptr;         ///< インスタンスのバッファ（VegetationInstance の並び。要素の数は m_instanceCapacity 以上）
        GpuBuffer* m_visibleInstances = nullptr;  ///< 見える列（32 ビットの値。要素の数は m_instanceCapacity × 群の数 以上。UAV を許す物）
        GpuBuffer* m_drawArguments = nullptr;     ///< 引数（生のバッファ。VegetationDrawArguments × 群の数 以上。UAV を許す物）
        /// 引数のひな形（生のバッファ。群ごとに「形のインデックスの数、描く数 0」の VegetationDrawArguments。パスが、カリングの前に m_drawArguments へ写す。中身は変えない）
        GpuBuffer* m_drawArgumentsTemplate = nullptr;
        std::uint32_t m_instanceCount = 0;        ///< GPU に写してある 1 本の数（0 の要求は積まれない）
        std::uint32_t m_instanceCapacity = 0;     ///< 見える列の、群ごとの区画の大きさ（m_instanceCount 以上）
        std::uint32_t m_variantCount = 1;         ///< 変種の数（1 以上）
        std::uint32_t m_lodCount = 1;             ///< LOD の段の数（1〜kVegetationMaxLodCount）
        std::array<float, kVegetationMaxLodCount - 1> m_lodDistances{}; ///< 段を下げる距離（m。小さい順。使うのは m_lodCount − 1 個）
        float m_maxDistance = 0.0f;               ///< 描く距離（m。カメラから 1 本を包む球までの距離が、これを超えたら描かない。0 以下なら限りなし）
        VegetationThinning m_thinning;            ///< 遠くほど本数を減らす間引き（既定は間引かない。VegetationCulling.h の決まり 3c）
        float m_boundingRadius = 0.0f;            ///< 大きさ 1 の 1 本を、根元を中心に包む球の半径（形のローカルの長さ）
        Matrix m_world;                           ///< 草木を持つ GameObject のワールド行列（インスタンスの位置は、この GameObject のローカル）
        bool m_shouldReceiveShadows = true;       ///< 影を受けるか（物の表の、この要求の行に書く）
        bool m_shouldCastShadows = false;         ///< 影を落とすか（VegetationPass が影の束で、段ごとにカリングして深度を描く。b③）
        std::uint32_t m_shadowLodShift = 0;       ///< 影の絵に描く形を、本体より何段粗い LOD にするか（T1）
        bool m_hasTreeWind = false;               ///< 木の型か（全部の形が風の重みの流れを持つ。標準の VegetationTree で描く。b③ の風）
        Vector2 m_windDirection = Vector2(1.0f, 0.0f); ///< 風の吹いていく向き（GameObject のローカルの xz。長さ 1）
        float m_windStrength = 0.0f;              ///< 風の強さ（0 で止まる）
        Vector2 m_windFlow;                       ///< 流れるノイズのずらし（m）
        float m_windBend = 0.0f;                  ///< 木でない型の曲がりの倍率（0 なら曲げない）
        float m_windBendHeight = 0.0f;            ///< 曲がりの重みが 1 になる高さ（形の空間の m）
        /// このフレームの物の表（ObjectData）の番号（RenderSystem::Draw が、並べ替えの後に RenderQueue::AssignObjectIndices で置く。不透明と透明の要求の後ろに続く番号。
        /// 草木のパスが、RenderContext::BindObject で b1 に置く。物の行列 m_world と影を受ける印は、表のこの行から読まれる。DOD-1 の ③）
        std::uint32_t m_objectIndex = 0;
    };
} // namespace Engine
