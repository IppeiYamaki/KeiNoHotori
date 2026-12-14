#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "Engine/Scene/GameObjectHandle.h"
#include "Engine/Scene/Physics/CollisionContact.h"
#include "Engine/Scene/Physics/ContactManifold.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    /// @brief 前の固定ステップで接触していた Collider の組の表と、温めた始めの衝撃、前に見た重力。Scene が持ち、PhysicsSystem が読み書きする。
    /// @note  Enter / Stay / Exit を呼び分けるために使う。Scene と寿命が同じなので、Scene を下ろすと一緒に消える。
    class ContactTable final {
    public:
        /// @brief 接触していた組 1 つ。
        struct Record final {
            std::uint64_t m_key = 0;    ///< 2 つの Collider の番号の組（MakeKey で作る）
            GameObjectHandle m_first;   ///< 番号が小さい Collider の GameObject
            GameObjectHandle m_second;  ///< 番号が大きい Collider の GameObject
            CollisionContact m_contact; ///< 最後の接触（法線は m_second から m_first へ向く）
            bool m_isTrigger = false;   ///< どちらかが Trigger の組か
            float m_impulse = 0.0f;     ///< 押し戻しの法線の衝撃の合計（ニュートン秒。Trigger の組と、解かなかった組は 0）
        };

        /// @brief 温めた始めのために持ち越す、接点 1 つ分の衝撃。
        struct CachedPoint final {
            Vector3 m_position;         ///< 接点（ワールド。接触を調べた形の上）
            float m_normalImpulse = 0.0f; ///< 法線の衝撃
            Vector3 m_frictionImpulse;  ///< 摩擦の衝撃（ワールドの向き）
        };

        /// @brief 温めた始めのために持ち越す、組 1 つ分の衝撃（解いた組だけ）。
        struct CachedManifold final {
            std::uint64_t m_key = 0;    ///< Record と同じ組の番号
            std::array<CachedPoint, ContactManifold::kMaxPoints> m_points {}; ///< 接点（先頭から m_pointCount 個）
            int m_pointCount = 0;       ///< 接点の数
            Vector3 m_rollingImpulse;   ///< 転がりの抵抗の角の衝撃（ワールド）
        };

        /// @brief 2 つの Collider の番号から、組の番号を作る。
        /// @param idA 一方の Collider の番号
        /// @param idB もう一方の Collider の番号
        /// @return 上位 32 ビットが小さいほうの番号、下位 32 ビットが大きいほうの番号の値（順番に関係なく同じ値）
        [[nodiscard]] static std::uint64_t MakeKey(std::uint32_t idA, std::uint32_t idB);

        /// @brief Collider に付ける新しい番号を出す。
        /// @return 1 から順に付ける番号（使い回さない。1 つの Scene で約 42 億個を出し切ると、アサートで止まる）
        [[nodiscard]] std::uint32_t IssueColliderId();

        /// @brief 前の固定ステップの組（m_key の昇順）。
        [[nodiscard]] const std::vector<Record>& GetRecords() const { return m_records; }

        /// @brief 組を入れ替える。
        /// @param records m_key の昇順に並べた組
        void SetRecords(std::vector<Record> records);

        /// @brief 前の固定ステップで解いた組の衝撃（m_key の昇順）。
        [[nodiscard]] const std::vector<CachedManifold>& GetCachedManifolds() const { return m_cachedManifolds; }

        /// @brief 解いた組の衝撃を入れ替える。
        /// @param manifolds m_key の昇順に並べた組
        void SetCachedManifolds(std::vector<CachedManifold> manifolds);

        /// @brief 物理の重力を覚え、前に覚えた値から変わったかを返す（PhysicsSystem が、固定ステップごとに 1 回呼ぶ。変われば眠った物を起こす）。
        /// @return 前に覚えた値と違えば true（初めての呼び出しは、既定の重力と比べる）
        bool UpdateGravity(const Vector3& gravity) {
            const bool hasChanged = !(m_lastGravity == gravity);
            m_lastGravity = gravity;
            return hasChanged;
        }

        /// @brief 組を全部消す（番号は使い回さないので、次に出す番号と固定ステップの番号は戻さない）。
        void Clear() {
            m_records.clear();
            m_cachedManifolds.clear();
        }

        /// @brief 次の固定ステップに進める（PhysicsSystem が、組を調べる前に 1 回呼ぶ）。
        /// @return 進めた後の固定ステップの番号
        std::uint64_t AdvanceStep() { return ++m_stepCount; }

        /// @brief 最後に進めた固定ステップの番号（1 から順に増える。まだ一度も進めていなければ 0）。
        /// @note  GetRecords の組は、この番号の固定ステップで調べたもの。Component は、動き始めたときにこの番号を覚える（Component::m_readyStep）。
        [[nodiscard]] std::uint64_t GetStepCount() const { return m_stepCount; }

    private:
        std::vector<Record> m_records;
        std::vector<CachedManifold> m_cachedManifolds;
        Vector3 m_lastGravity = { 0.0f, -9.81f, 0.0f };
        std::uint32_t m_nextColliderId = 1;
        std::uint64_t m_stepCount = 0;
    };
} // namespace Engine
