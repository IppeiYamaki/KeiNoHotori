#pragma once

#include <cstddef>
#include <array>
#include <cstdint>
#include <span>
#include <vector>

#include "Game/River/ValleyData.h"

/// @brief 渓流の浅い水の計算（水の作り方の見直しの ws1。D3D12 にも Scene にも触れない CPU の版。GPU の版の答え合わせにも使う）。
/// @note  浅い水の方程式（深さ h と、深さ × 速さ hu・hv）を、有限体積の 1 次の HLL の流束と、静水圧の再構成（段のある川床でも、
///        静かな水が静かなまま。段の落ち口でも壊れにくい）で解く。底の摩擦はマニングの式を陰に入れる。
///        格子は谷の 1 m の格子より細かい正方形（既定 0.5 m）で、水のある範囲と周りの余白だけを持つ（Engine の座標。x が東、z が北）。
///        水は北の端の水の点から決まった量で入り、南の端から流れ出る（試作の流れの焼き方と同じ入口と出口）。ほかの端は壁。
class RiverShallowWater final {
public:
    /// @brief 重力（m/s²）。
    static constexpr float kGravity = 9.81f;
    /// @brief 乾いたとみなす深さ（m）。
    static constexpr float kDryDepth = 1.0e-3f;
    /// @brief 速さの上限（m/s。段の落ち口で暴れないように）。
    static constexpr float kMaxSpeed = 8.0f;
    /// @brief マニングの粗さ（s/m^(1/3)。石の多い渓流）。
    static constexpr float kManning = 0.05f;
    /// @brief 時間の刻みを決めるクーラン数。
    static constexpr float kCourant = 0.45f;
    /// @brief 北の端から入れる水の量（m³/s。試作の焼いた水深に水面が合う量。LT の測りで、試作の水面 ±0.1 m に入る点が 89%。名目の試作の inflowMain 3 より少ない）。
    static constexpr float kInflow = 0.5f;
    /// @brief 入口にする、北の端からの帯の幅（m）。
    static constexpr float kInflowBand = 2.5f;

    /// @brief 谷の格子から作る。
    /// @param data     谷の格子の値（水位から初めの深さを、高さから川床を取る）
    /// @param cellSize 計算の格子の大きさ（m。0.1〜1）
    /// @param margin   水のある範囲の周りに足す余白（m）
    /// @param inflow   北の端から入れる水の量（m³/s。既定は kInflow。ほかの値は LT で量を比べて測る時だけ使う。落ち着いた水の照らし値と焼いたファイルは、いつも kInflow を使う）
    /// @return 作れたか（格子の大きさが合わない、水が無い、値が範囲の外なら false で、何も持たない）
    [[nodiscard]] bool Create(const ValleyData& data, float cellSize = 0.5f, float margin = 2.0f, float inflow = kInflow);

    /// @brief 決めた格子と値で作る（確かめ用。川床と深さは cellsX × cellsZ 個、z の行ごとに x の順）。入口の量は inflow（m³/s。0 なら入れない）。
    [[nodiscard]] bool CreateFromGrid(std::uint32_t cellsX, std::uint32_t cellsZ, float cellSize, float originX, float originZ, std::vector<float> bed,
        std::vector<float> depth, float inflow, bool hasOutflow);

    /// @brief 時間を進める（クーラン数で刻みを決め、何回かに分ける）。
    /// @param seconds 進める時間（秒。0 以下なら何もしない）
    /// @return 使った刻みの数
    std::uint32_t Advance(float seconds);

    /// @brief 刻み dt で 1 回進める（GPU の版と同じ刻みで比べるため）。
    void Step(float dt);

    /// @brief CPU の計算の底の摩擦に使うマニングの粗さを変える（LT で値を比べて測る時だけ使う。既定は kManning。GPU の計算は、いつも kManning を使う）。
    void SetManning(float manning) { m_manning = manning; }
    /// @brief CPU の計算の底の摩擦に使うマニングの粗さ。
    [[nodiscard]] float GetManning() const { return m_manning; }

    /// @brief 今の値でのいちばん安全な刻み（秒。クーラン数から）。
    [[nodiscard]] float ComputeStableTimeStep() const;

    /// @brief 水の体積の和（m³）。
    [[nodiscard]] double ComputeVolume() const;
    /// @brief 一番速い速さ（m/s）。
    [[nodiscard]] float ComputeMaxSpeed() const;
    /// @brief 値が全部有限か。
    [[nodiscard]] bool IsFinite() const;

    /// @brief 位置の深さ（m。いちばん近い枡。範囲の外は 0）。
    [[nodiscard]] float SampleDepth(float x, float z) const;
    /// @brief 位置の水面の高さ（m。乾いていれば川床）。
    [[nodiscard]] float SampleSurface(float x, float z) const;
    /// @brief 位置の流れの速さ（m/s。x と z。周りの 4 枡のうち、水のある枡だけを重みで混ぜる。範囲の外と乾いた所は 0, 0。釣りの浮きを流す。釣りを戻す段の問 1）。
    [[nodiscard]] std::array<float, 2> SampleVelocity(float x, float z) const;
    /// @brief GPU から読み戻した状態（枡ごとに h, hu, hv, 0 の 4 つの float）を入れる（数が合わなければ false で、何もしない）。
    [[nodiscard]] bool ApplyPackedState(std::span<const float> packed);

    /// @brief 落ち着いた水のファイルの版（形を変えたら上げる）。
    static constexpr std::uint32_t kSettledVersion = 1;
    /// @brief 今の格子と値（大きさ・置き場所・川床・深さ・流れ・入口・入れる水の量）から出す照らし値（FNV-1a の 64 ビット）。
    ///        落ち着いた水を焼く時と読む時に、Create の直後の値で出して比べる（谷・入口・入れる水の量が変われば違う値になる）。
    [[nodiscard]] std::uint64_t ComputeStateKey() const;
    /// @brief 今の水を、落ち着いた水のファイルの形にする（水のある枡だけ。plan_river_settled_water.md の ②）。
    /// @param key     焼き始めた時（Create の直後）の ComputeStateKey
    /// @param seconds 進めた秒数（記録だけ）
    [[nodiscard]] std::vector<std::uint8_t> SaveSettled(std::uint64_t key, float seconds) const;
    /// @brief 落ち着いた水のファイルを読み、今の水を置き換える（版・格子・照らし値が合わない、壊れている時は false で、何もしない）。
    /// @param key 今の初めの水（Create の直後）の ComputeStateKey
    [[nodiscard]] bool LoadSettled(std::span<const std::uint8_t> bytes, std::uint64_t key);

    [[nodiscard]] std::uint32_t GetCellsX() const { return m_cellsX; }
    [[nodiscard]] std::uint32_t GetCellsZ() const { return m_cellsZ; }
    [[nodiscard]] float GetCellSize() const { return m_cellSize; }
    [[nodiscard]] float GetOriginX() const { return m_originX; }
    [[nodiscard]] float GetOriginZ() const { return m_originZ; }
    [[nodiscard]] const std::vector<float>& GetBed() const { return m_bed; }
    [[nodiscard]] const std::vector<float>& GetDepth() const { return m_h; }
    [[nodiscard]] const std::vector<float>& GetMomentumX() const { return m_hu; }
    [[nodiscard]] const std::vector<float>& GetMomentumZ() const { return m_hv; }
    /// @brief 入口の枡ごとの、入れる量（m/s。深さの増え方）。
    [[nodiscard]] const std::vector<float>& GetSource() const { return m_source; }
    /// @brief 南の端から流れ出た量の和（m³。Create から）。
    [[nodiscard]] double GetOutflowVolume() const { return m_outflowVolume; }
    /// @brief 入口から入れた量の和（m³。Create から）。
    [[nodiscard]] double GetInflowVolume() const { return m_inflowVolume; }

private:
    [[nodiscard]] std::size_t IndexOf(std::uint32_t x, std::uint32_t z) const { return static_cast<std::size_t>(z) * m_cellsX + x; }

    std::uint32_t m_cellsX = 0;
    std::uint32_t m_cellsZ = 0;
    float m_cellSize = 0.5f;
    float m_originX = 0.0f; ///< 枡 (0, 0) の真ん中の x（m）
    float m_originZ = 0.0f;
    bool m_hasOutflow = true;
    float m_manning = kManning;  ///< CPU の計算の底の摩擦（SetManning）
    std::vector<float> m_bed;    ///< 川床の高さ（m）
    std::vector<float> m_h;      ///< 深さ（m）
    std::vector<float> m_hu;     ///< 深さ × x の速さ（m²/s）
    std::vector<float> m_hv;     ///< 深さ × z の速さ（m²/s）
    std::vector<float> m_source; ///< 入口の深さの増え方（m/s）
    std::vector<float> m_nextH;
    std::vector<float> m_nextHu;
    std::vector<float> m_nextHv;
    double m_outflowVolume = 0.0;
    double m_inflowVolume = 0.0;
};
