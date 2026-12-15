#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "Engine/Graphics/Water/WaterHeightField.h"
#include "Engine/Render/WaterItem.h"
#include "Engine/Scene/Component.h"
#include "Engine/Scene/IRenderable.h"
#include "Engine/Scene/Reflection/TypeBuilderFwd.h"
#include "Engine/Scene/WetnessSystem.h"

namespace Engine {
    /// @brief 水面（9 の段の 9e2w の c②）。水の高さ場（格子の点ごとの水面の高さ・深さ・流れ・泡。WaterSample）を 1 つ持ち、WaterPass が水面を描く。
    ///        点は、CPU の配列で渡す（SetGrid と SetSamples。Game00 の格子の水深や、川の線から作った点）か、GPU の StructuredBuffer の枡の番号で渡す
    ///        （SetGpuSamples。Game01 の浅い水の計算の結果を、写さずに毎フレーム読む）。問 c-1 の A。
    /// @note  格子はワールドに置く（GameObject の Transform は使わない）。動いている間（OnStart の後、無効にするまで）、Scene の濡れの仕組みに水面の高さの口を
    ///        登録する（問 c-4 の A）。CPU の点なら点から答え、GPU の点なら SetHeightQuery で渡された関数があるときだけ登録する。
    ///        見た目の欄（WaterLook）は保存する。格子と点は保存しない（ゲームが毎回作る）。
    class WaterSurface final : public Component, public IRenderable {
    public:
        WaterSurface();
        ~WaterSurface() override;

        /// @brief 欄の表（見た目の欄。インスペクター、コードとしてコピー、保存に使う）。
        static void Describe(TypeBuilder<WaterSurface>& t);

        /// @brief 格子の置き方を決める（点は全部「水なし」に戻る）。
        /// @return 置けたら true（IsValidWaterGridDesc が false なら、アサートで止め、前の格子のまま false）
        bool SetGrid(const WaterGridDesc& grid);
        [[nodiscard]] const WaterGridDesc& GetGrid() const { return m_grid; }

        /// @brief CPU の点を全部置き換える（数は 幅 × 高さ。合わなければアサートで止め、置かない）。変えたフレームに GPU へ写す。
        bool SetSamples(std::span<const WaterSample> samples);
        /// @brief CPU の点の行 firstRow から、rows の分を置き換える（Game00 の格子の水深が、一部だけ変わったとき。数は 幅 の倍数）。
        bool SetSampleRows(std::uint32_t firstRow, std::span<const WaterSample> rows);
        /// @brief CPU の点（読むだけ）。
        [[nodiscard]] std::span<const WaterSample> GetSamples() const;

        /// @brief GPU の点（StructuredBuffer<WaterSample> の SRV の枡の番号。点の数と並びは GetGrid と同じ）。0 なら CPU の点を使う。
        ///        渡した資源は、毎フレーム「画素と頂点のシェーダーが読む状態」にしておく（WaterPass は遷移させない）。
        void SetGpuSamples(std::uint32_t srvIndex) { m_gpuSamplesSrvIndex = srvIndex; }
        [[nodiscard]] std::uint32_t GetGpuSamples() const { return m_gpuSamplesSrvIndex; }
        /// @brief GPU の点のとき、濡れの仕組みに渡す水面の高さの関数（無ければ登録しない）。CPU の点のときは使わない。
        void SetHeightQuery(WaterHeightQuery query);

        /// @brief ワールドの (x, z) の水面の高さ（CPU の点から。GPU の点のときは SetHeightQuery の関数。無ければ std::nullopt）。
        [[nodiscard]] std::optional<float> FindSurfaceHeight(float x, float z) const;

        /// @brief 見た目（色は見た目の色、各成分 0〜1。透けて見える深さ・模様の大きさ・水際の溶け込みの深さは 0 より大きく、強さは 0 以上。範囲の外はアサートで止め、置かない）。
        void SetLook(const WaterLook& look);
        [[nodiscard]] const WaterLook& GetLook() const { return m_look; }
        void SetShallowColor(const Vector3& color);
        [[nodiscard]] const Vector3& GetShallowColor() const { return m_look.m_shallowColor; }
        void SetDeepColor(const Vector3& color);
        [[nodiscard]] const Vector3& GetDeepColor() const { return m_look.m_deepColor; }
        void SetClarity(float meters);
        [[nodiscard]] float GetClarity() const { return m_look.m_clarity; }
        void SetWaveStrength(float strength);
        [[nodiscard]] float GetWaveStrength() const { return m_look.m_waveStrength; }
        void SetWaveScale(float meters);
        [[nodiscard]] float GetWaveScale() const { return m_look.m_waveScale; }
        void SetFoamStrength(float strength);
        [[nodiscard]] float GetFoamStrength() const { return m_look.m_foamStrength; }
        void SetReflectionStrength(float strength);
        [[nodiscard]] float GetReflectionStrength() const { return m_look.m_reflectionStrength; }
        /// @brief 水際の溶け込みの深さ（m。0.01〜10）。既定 0.05。浅瀬が灰色の板に見える所（Game01 の谷）は広げる（9e2w の w1）。
        void SetEdgeBlendDepth(float meters);
        [[nodiscard]] float GetEdgeBlendDepth() const { return m_look.m_edgeBlendDepth; }

        void Update(float deltaTime) override;
        void Submit(RenderQueue& queue) const override;

    protected:
        /// @brief 濡れの仕組みに水面の口を登録する・外す（WetnessVolume と同じく、OnStart と OnEnable で登録し、OnDisable と OnDestroy で外す）。
        void OnStart() override;
        void OnEnable() override;
        void OnDisable() override;
        void OnDestroy() override;

    private:
        void RegisterWaterSurface();
        void UnregisterWaterSurface();
        /// @brief 書く前に、点を自分だけの物にする（描く要求が前のフレームの点を持っていれば写す）。
        std::vector<WaterSample>& EditSamples();

        std::uint64_t m_waterId = 0;
        std::uint64_t m_revision = 0;
        WaterGridDesc m_grid;
        std::shared_ptr<std::vector<WaterSample>> m_samples;
        std::uint32_t m_gpuSamplesSrvIndex = 0;
        WaterHeightQuery m_heightQuery;
        WaterLook m_look;
        float m_time = 0.0f;
        WaterSurfaceId m_wetnessId = 0;
    };
} // namespace Engine
