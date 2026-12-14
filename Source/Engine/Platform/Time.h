#pragma once

#include <cstdint>

namespace Engine {
    /// @brief フレームの時間を扱う static なクラス（読むだけで差し替える場面がないので static にする。FW12-ARC-006）。
    /// @note  単位は秒（CPP-VOC-005）。
    class Time final {
    public:
        /// @brief 1 フレームの経過時間の上限（処理落ちやブレークポイントの後に大きな値が入らないようにする）。
        static constexpr float kMaxDeltaTime = 0.1f;

        Time() = delete;

        /// @brief 計測を最初からやり直す。
        static void Reset();

        /// @brief フレームの区切りで 1 回呼び、経過時間を更新する。
        static void Tick();

        /// @brief Tick の代わりに呼び、経過時間を固定の秒にする（性能と描画の回帰テスト（RegressionRun）の間、毎フレーム同じ量の仕事にするため。
        ///        最初のフレーム（Reset の後の 1 回目）は 0 秒）。測った時間は使わない。
        /// @param stepSeconds 1 フレームの秒（負の値は 0。kMaxDeltaTime で切らない）
        /// @note  Tick の中身は変えない（LT12 の絵の比べの差分が Tick の行を書き換えるため）。
        static void TickFixed(float stepSeconds);

        /// @brief 時間の倍率を掛けた、前のフレームからの経過時間（秒）。RequestStep で頼んだフレームは、倍率と測った時間に関わらず頼んだ秒（8c-1）。
        [[nodiscard]] static float GetDeltaTime();

        /// @brief 時間の倍率を掛けない、前のフレームからの経過時間（秒）。
        [[nodiscard]] static float GetUnscaledDeltaTime();

        /// @brief Reset からの合計の時間（秒。時間の倍率を掛けない）。
        [[nodiscard]] static double GetTotalTime();

        /// @brief Reset からのフレーム数。
        [[nodiscard]] static std::uint64_t GetFrameCount();

        /// @brief 時間の倍率（1 が等速。スローモーションに使う）。
        [[nodiscard]] static float GetTimeScale();

        /// @brief 時間の倍率を設定する（0 以上）。
        static void SetTimeScale(float timeScale);

        /// @brief 次のフレームだけ、倍率に関わらず GetDeltaTime が stepSeconds を返すようにする（8c-1。Debug では、画面の一番上の帯の ▷|（PlayModeToolbar。
        ///        8c-2b）が、固定ステップの 1 回分を渡す）。
        /// @param stepSeconds 進める秒（負の値は 0）。経過時間を変えるだけで、World を進めるかは決めない（Debug の停止と一時停止の間は、Application が
        ///        World::Update を呼ばない。一時停止の間の 1 フレームは、PlayModeState::RequestStep と組で頼む）。World を進めるフレームに固定ステップの
        ///        1 回分を渡すと、FixedUpdate が 1 回だけ走り、Update も同じ秒だけ進む（「デバッグ」の窓の時間の倍率を 0 にしているときも）
        /// @note  「次のフレーム」は、次の Tick の後のフレーム（呼んだフレームの GetDeltaTime は変えない）。GetUnscaledDeltaTime と GetTotalTime は変えない。
        ///        そのフレームの前にもう一度呼ぶと、後の秒になる。Reset で取り消す。
        static void RequestStep(float stepSeconds);
    };
} // namespace Engine
