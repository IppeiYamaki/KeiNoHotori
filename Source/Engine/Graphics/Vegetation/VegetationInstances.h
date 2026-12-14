#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "Engine/Utility/Math/Matrix.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    /// @brief 草木の 1 本（ゲームが置く。32 バイト。GPU へもこの形のまま写す。9 の段の 9e2n の b①）。
    /// @note  1 本ずつ GameObject にしない（roadmap09 の線引き）。位置は、草木を持つ GameObject のローカルの空間（地形と同じ空間に置けば、
    ///        TerrainHeightField の高さをそのまま y に使える）。大きさ 0 の物は描かない（数だけ先に増やした所など）。
    ///        物の向きは、「Y 軸を上向きの軸（m_burnAndTilt の傾き）へ最短で倒す回転」×「Y 軸の周りの m_yaw の回転」（先に Y 軸の周りに回し、それから倒す）。
    struct VegetationInstance final {
        Vector3 m_position;               ///< 根元の位置
        float m_yaw = 0.0f;               ///< 向き（倒す前の、Y 軸の周りの回転。ラジアン）
        float m_scale = 1.0f;             ///< 大きさの倍率（0 以上。0 なら描かない）
        float m_age = 1.0f;               ///< 年齢（0〜1。手続きの木の育ち。ほかの草木は使わない）
        std::uint32_t m_burnAndTilt = 0;  ///< 焼けた度合いと傾き（PackVegetationInstanceBurnAndTilt。0 は、焼けていなくて、まっすぐ立つ）
        std::uint32_t m_packed = 0;       ///< 変種・色のゆらぎ・風の位相・印（PackVegetationInstanceExtras）
    };
    static_assert(sizeof(VegetationInstance) == 32, "VegetationInstance must be 32 bytes (the GPU instance layout).");

    /// @brief VegetationInstance::m_burnAndTilt の中身（焼けた度合い（0〜1 を 0〜65535）は下の 16 ビット、上向きの軸の x（−1〜1 を −127〜127）は次の
    ///        8 ビット、上向きの軸の z は上の 8 ビット。上向きの軸の y は、長さ 1 になる 0 以上の値）。
    struct VegetationInstanceBurnAndTilt final {
        float m_burn = 0.0f;                      ///< 焼けた度合い（0〜1）
        Vector3 m_up = Vector3(0.0f, 1.0f, 0.0f); ///< 上向きの軸（長さ 1。y は 0 以上。地面に沿わせる石や落ち葉は、地面の法線。まっすぐ立つ物は (0, 1, 0)）
    };

    /// @brief 焼けた度合いと上向きの軸を 32 ビットに詰める（焼けた度合いは 0〜1 に収め、NaN は 0。上向きの軸は長さ 1 に直してから x と z を詰める。
    ///        長さが 0 か有限でない軸は (0, 1, 0)）。
    [[nodiscard]] std::uint32_t PackVegetationInstanceBurnAndTilt(const VegetationInstanceBurnAndTilt& value);

    /// @brief 32 ビットから焼けた度合いと上向きの軸を戻す（焼けた度合いは 16 ビットの刻み。上向きの軸の x と z は 8 ビットの刻みで、傾きにして約 0.5 度）。
    [[nodiscard]] VegetationInstanceBurnAndTilt UnpackVegetationInstanceBurnAndTilt(std::uint32_t packed);

    /// @brief VegetationInstance::m_packed の中身（変種は下の 8 ビット、色のゆらぎ（−1〜1 を 0〜255）は次の 8 ビット、風の位相（0〜1 を 0〜255）は次の
    ///        8 ビット、印は上の 8 ビット）。
    struct VegetationInstanceExtras final {
        std::uint32_t m_variant = 0;  ///< 変種の番号（0〜255。型の変種の数より小さい）
        float m_colorVariation = 0.0f; ///< 色のゆらぎ（−1〜1）
        float m_windPhase = 0.0f;     ///< 風の位相（0〜1。木ごとに揺れをずらす）
        std::uint8_t m_flags = 0;     ///< 印（今は使わない。0）
    };

    /// @brief 変種・色のゆらぎ・風の位相・印を 32 ビットに詰める（範囲の外は収める。NaN は 0）。
    [[nodiscard]] std::uint32_t PackVegetationInstanceExtras(const VegetationInstanceExtras& extras);

    /// @brief 32 ビットから変種・色のゆらぎ・風の位相・印を戻す（色のゆらぎと位相は 8 ビットの刻み）。
    [[nodiscard]] VegetationInstanceExtras UnpackVegetationInstanceExtras(std::uint32_t packed);

    /// @brief 置いてよい 1 本か（位置と向きが有限、大きさが 0 以上の有限、年齢が 0〜1。詰めた値（m_burnAndTilt と m_packed）は、どの値でも受ける）。
    [[nodiscard]] bool IsValidVegetationInstance(const VegetationInstance& instance);

    /// @brief 向き direction を、1 本の向きで回す（先に Y 軸の周りに yaw 回し、それから Y 軸を up へ最短で倒す。大きさは掛けない）。
    /// @param up 上向きの軸（長さ 1。y は 0 以上。UnpackVegetationInstanceBurnAndTilt の m_up）
    /// @note  草木のシェーダー（EngineAssets/Shaders/Vegetation.hlsli の RotateVegetationVector）と同じ式。どちらかを変えたら、同じコミットでもう一方も直す。
    ///        Y 軸の周りの回転は、行列と四元数（Quaternion::FromAxisAngle(Vector3::Up(), yaw)）と同じ向き（+Z が +X へ回る）。
    [[nodiscard]] Vector3 RotateVegetationVector(const Vector3& direction, float yaw, const Vector3& up);

    /// @brief 1 本の置き方の行列（形のローカルの空間 → 草木を持つ GameObject のローカルの空間。行ベクトルに右から掛ける。大きさを掛け、
    ///        RotateVegetationVector で回し、位置へ動かす）。
    /// @note  描画はシェーダーが同じ式で作る（この関数は、CPU の側で 1 本の場所を知りたい所と、式の確かめに使う）。
    [[nodiscard]] Matrix MakeVegetationInstanceMatrix(const VegetationInstance& instance);

    /// @brief インスタンスの表の、続いた範囲。
    struct VegetationInstanceRange final {
        std::uint32_t m_first = 0;
        std::uint32_t m_count = 0;

        [[nodiscard]] bool operator==(const VegetationInstanceRange& other) const = default;
    };

    /// @brief 1 つの型のインスタンスの表（CPU の写し）と、変わった範囲。持ち主（Scene の VegetationComponent）が、変わった範囲だけを GPU へ写す
    ///        （Game の計算の口 GpuCompute に頼み、前の束で写る。9e2n の b①）。
    /// @note  D3D12 に触れない値（Render のパスは、この表を読まない。GPU のバッファだけを読む）。主のスレッドで使う。
    class VegetationInstanceTable final {
    public:
        /// @brief 1 つの型の数の上限（2^20 = 約 105 万。ゲームの谷の木は 1〜2 万本の見込み）。
        static constexpr std::uint32_t kMaxInstances = 1u << 20;

        /// @brief 全部を置き換える（変わった範囲は全部）。
        /// @return 数が kMaxInstances を超える、置いてよくない 1 本がある（IsValidVegetationInstance）ときは、Error を出して何も変えずに false
        bool SetInstances(std::span<const VegetationInstance> instances);

        /// @brief first 番から instances の数だけを書き換える（変わった範囲に足す）。
        /// @return 範囲が今の数の外か、置いてよくない 1 本があるときは、Error を出して何も変えずに false
        bool WriteInstances(std::uint32_t first, std::span<const VegetationInstance> instances);

        /// @brief 数を変える。増えた分は大きさ 0（描かない）の 1 本で埋め、変わった範囲に足す。減らすと後ろを捨てる（変わった範囲は今の数に収める）。
        /// @return 数が kMaxInstances を超えるときは、Error を出して何も変えずに false
        bool ResizeInstances(std::uint32_t count);

        [[nodiscard]] std::span<const VegetationInstance> GetInstances() const { return m_instances; }
        [[nodiscard]] std::uint32_t GetInstanceCount() const { return static_cast<std::uint32_t>(m_instances.size()); }

        /// @brief まだ写していない変わった範囲があるか。
        [[nodiscard]] bool HasDirtyRanges() const { return !m_dirtyRanges.empty(); }

        /// @brief 変わった範囲を、番号の順に、重なりと隣り合いをまとめて返し、空にする（今の数の外は切る）。
        [[nodiscard]] std::vector<VegetationInstanceRange> TakeDirtyRanges();

        /// @brief range を、変わった範囲として印す（中身は変えない。取り出した範囲を写せなかったときに戻す所と、GPU へ写し直したい所に使う。今の数の外は切る）。
        void MarkDirty(const VegetationInstanceRange& range);

        /// @brief ためておく変わった範囲の数の上限（取り出されないまま書き換えが続いても、列が増え続けないようにする。超えたら、その場でまとめる）。
        static constexpr std::size_t kMaxPendingDirtyRanges = 1024;

    private:
        /// @brief 変わった範囲を足す。数が kMaxPendingDirtyRanges に届いたら、重なりと隣り合いをまとめ、それでも半分より多ければ、全部を包む 1 つの範囲にする。
        void AddDirtyRange(const VegetationInstanceRange& range);

        /// @brief 変わった範囲を、今の数の外を切り、番号の順に並べ、重なりと隣り合いをまとめる。
        void MergeDirtyRanges();

        std::vector<VegetationInstance> m_instances;
        std::vector<VegetationInstanceRange> m_dirtyRanges; ///< 足した順（TakeDirtyRanges と、数が上限に届いたときにまとめる）
    };
} // namespace Engine
