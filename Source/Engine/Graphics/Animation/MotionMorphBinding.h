#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace Engine {
    class ModelMorphs;
    class MotionClip;

    /// @brief モーションのモーフのキーのトラックを、モーフの表のモーフに結びつけた表（モーフのトラックごとのモーフの番号）。d3d12 を含まない
    ///        （Scene の Animator が持つ。FW12-ARC-002）。
    /// @note  モーフの UTF-8 の名前を cp932 のバイトにして先頭の 15 バイトに切り（TryMakeMotionNameKey。骨のトラックと同じ鍵）、トラックの名前
    ///        （cp932 のバイト）とバイトで比べる（書き手が 2 バイトの字の途中で切った名前も当たる）。切った名前が 2 つ以上のモーフで同じなら、
    ///        番号の小さいモーフに当てる（ModelMorphs::TryGetMorphIndex と同じ）。cp932 にできない名前のモーフと、名前が空のモーフとトラックは、
    ///        どれにも当てない。似た名前（半角と全角など）では当てない。
    ///        当てない種類（骨、UV など。IsSupportedMorphKind が false）のモーフにも当て（重みを持つだけで何も変えない）、その数を数える。
    ///        作るのは結びつけるときの 1 回だけ（毎フレームの名前の比べは無い）。ログは出さない（数を見て、使う側が Warn を出す）。
    ///        クリップとモーフの表は覚えない（作った後に手放してよい）。
    ///        小数のフレームのキーのクリップ（MotionClipKind::Sampled。9m1）は、トラックの名前（UTF-8）を、モーフの UTF-8 の名前とバイトで比べる
    ///        （切らない）。同じ名前のモーフが 2 つ以上なら、番号の小さいモーフに当てる。同じモーフに当たるトラックが 2 本以上あれば、後のトラックは
    ///        当たらないトラックとして数える。名前が空のモーフとトラックは、どれにも当てない。
    class MotionMorphBinding final {
    public:
        /// @brief 何も結びつけない（トラック 0 本、モーフ 0 個）。
        MotionMorphBinding() = default;

        /// @param clip   モーション
        /// @param morphs モーフの表
        MotionMorphBinding(const MotionClip& clip, const ModelMorphs& morphs);

        /// @brief モーフのトラックが当たったモーフ。
        /// @param trackIndex モーフのトラックの番号（クリップの GetMorphTracks の順）
        /// @return モーフの番号（当たらないトラックと、結びつけた表の外の番号は std::nullopt）
        [[nodiscard]] std::optional<std::uint32_t> TryGetTrackMorph(std::size_t trackIndex) const;

        /// @brief モーフにトラックが当たっているか（モーションが重みを動かすモーフか）。
        /// @param morph モーフの番号（結びつけたモーフの表の外の番号は false）
        [[nodiscard]] bool IsMorphDriven(std::uint32_t morph) const;

        /// @brief どのモーフにも当たらないトラックの数（名前が空のトラックを含む。先のトラックが動かすモーフに当たったトラックは数えない。
        ///        GetDuplicateTrackCount）。
        [[nodiscard]] std::size_t GetUnmatchedTrackCount() const { return m_unmatchedTrackCount; }

        /// @brief 小数のフレームのクリップで、先のトラックが動かすモーフに当たったトラックの数（使わない。同じ名前のトラックが 2 本あるクリップ。
        ///        単位 ① のレビューの C7）。
        [[nodiscard]] std::size_t GetDuplicateTrackCount() const { return m_duplicateTrackCount; }

        /// @brief GetDuplicateTrackCount のトラックのキーの数（再生しないキー）。
        [[nodiscard]] std::size_t GetDuplicateKeyCount() const { return m_duplicateKeyCount; }

        /// @brief 当たらないトラックのキーの数（再生しないキー）。
        [[nodiscard]] std::size_t GetUnmatchedKeyCount() const { return m_unmatchedKeyCount; }

        /// @brief 当たらないトラックの名前（UTF-8。トラックの順に最初の 5 つまで。名前が空のトラックは空の文字列。ログと表示用）。
        [[nodiscard]] std::span<const std::string> GetUnmatchedNameSamples() const { return m_unmatchedNameSamples; }

        /// @brief 切った名前が 2 つ以上のモーフで同じ名前に当たったトラックの数（番号の小さいモーフに当ててある）。
        [[nodiscard]] std::size_t GetAmbiguousTrackCount() const { return m_ambiguousTrackCount; }

        /// @brief 当てない種類（骨、UV、追加 UV、フリップ、インパルス）のモーフに当たったトラックの数（重みは置くが、何も変わらない）。
        [[nodiscard]] std::size_t GetUnsupportedKindTrackCount() const { return m_unsupportedKindTrackCount; }

    private:
        std::vector<std::optional<std::uint32_t>> m_trackMorphs; ///< トラックごとのモーフの番号（当たらなければ std::nullopt）
        std::vector<bool> m_isMorphDriven;                       ///< モーフごとに、トラックが当たっているか
        std::vector<std::string> m_unmatchedNameSamples;
        std::size_t m_unmatchedTrackCount = 0;
        std::size_t m_unmatchedKeyCount = 0;
        std::size_t m_duplicateTrackCount = 0;
        std::size_t m_duplicateKeyCount = 0;
        std::size_t m_ambiguousTrackCount = 0;
        std::size_t m_unsupportedKindTrackCount = 0;
    };
} // namespace Engine
