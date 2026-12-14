#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Engine/Graphics/Animation/ModelPose.h"

namespace Engine {
    class ModelSkeleton;
    class MotionClip;
    struct ModelBone;

    /// @brief モデルの名前（骨やモーフの UTF-8 の名前）から、VMD のトラックの名前と比べる鍵を作る（cp932 のバイトにして、先頭の nameSize バイトに切る）。
    /// @param utf8Name モデルの名前（UTF-8）
    /// @param nameSize VMD の名前の欄の大きさ（骨とモーフのトラックは 15、IK のトラックは 20）
    /// @return 鍵（cp932 のバイト。2 バイトの字の途中でも、書き手と同じく切る）。cp932 にできない名前（置き換えの「?」どうしで偽の一致を
    ///         作らない）と空の名前（空のトラックと当てない）は std::nullopt
    /// @note  骨（MotionBinding）とモーフ（MotionMorphBinding）で共有する。鍵とトラックの名前はバイトのまま比べる（似た名前では当てない）。
    [[nodiscard]] std::optional<std::string> TryMakeMotionNameKey(std::string_view utf8Name, std::size_t nameSize);

    /// @brief モーションのトラックを骨の表の骨に結びつけた表（骨のトラックと IK の on/off のトラックごとの骨の番号）。d3d12 を含まない
    ///        （Scene の Animator が持つ。FW12-ARC-002）。
    /// @note  骨の UTF-8 の名前を cp932 のバイトにして先頭の 15 バイト（IK のトラックは 20 バイト）に切り（TryMakeMotionNameKey）、トラックの名前
    ///        （cp932 のバイト）とバイトで比べる（書き手が 2 バイトの字の途中で切った名前も当たる）。IK のトラックは、鎖のある IK の骨（ModelSkeleton::FindIkChain）
    ///        にだけ当てる。切った名前が 2 本以上の骨で同じなら、番号の小さい骨に当てる（ModelSkeleton::TryGetBoneIndex と同じ）。
    ///        cp932 にできない名前の骨と、名前が空の骨とトラックは、どれにも当てない。
    ///        似た名前（半角と全角など）では当てない。作るのは結びつけるときの 1 回だけ（毎フレームの名前の比べは無い）。
    ///        ログは出さない（数を見て、使う側が Warn を出す）。クリップと骨の表は覚えない（作った後に手放してよい）。
    ///        小数のフレームのキーのクリップ（MotionClipKind::Sampled。9m1）は、トラックの名前（UTF-8）を、骨の UTF-8 の名前とバイトで比べる。
    ///        名前の全部で当たらなければ、両方から名前空間の印（最後の ':' まで。FBX の "mixamorig:" など）を外した名前どうしで比べる
    ///        （"mixamorig:Hips" のトラックは、"Hips" や "mixamorig1:Hips" の骨にも当たる）。同じ名前の骨が 2 本以上なら、番号の小さい骨に当てる。
    ///        1 本の骨に当たるトラックは 1 本だけ（先のトラックが当たった骨に、後のトラックも当たるときは、後のトラックを当たらないトラックとして数える）。
    ///        名前が空の骨とトラックは、どれにも当てない。IK の on/off のトラックは無い。
    ///        人型の移し（9m6）: 小数のフレームのクリップで、名前で当たらないトラックのうち、人型の骨の印（MotionSampledBoneTrack::m_humanoidBone）のある
    ///        トラックは、骨の表の同じ人型の骨（ModelSkeleton::TryGetHumanoidBoneIndex）に当てる（名前が先。同じ形の骨の表では、今までどおり名前で当たる。
    ///        名前で当たった骨は同じリグとみなし、下の直しをしない。名前は同じで体の大きさが違うモデルでは、hips の移動を縮めない）。
    ///        ポーズの回転は休みの姿勢のモデルの軸の値なので、元と先の休みの姿勢がどちらも T ポーズなら、標本の回転をそのまま置ける。
    ///        人型の骨で当てたトラックの標本は SampleTrack が直す: hips の移動は休みの hips の高さの比（先 ÷ 元）で縮め、ほかの骨の移動は置かない（0）。
    ///        先の骨の表に無い人型の骨（upperChest など）のトラックの回転は、子の人型の骨のトラックの回転に掛ける（VRMA の文書の決まり）。
    class MotionBinding final {
    public:
        /// @brief 何も結びつけない（トラック 0 本、骨 0 本）。
        MotionBinding() = default;

        /// @param clip     モーション
        /// @param skeleton 骨の表
        MotionBinding(const MotionClip& clip, const ModelSkeleton& skeleton);

        /// @brief 結びつけたクリップの、1 本のトラックのあるフレームの標本（人型の骨で当てたトラックは、移動の縮めと、先に無い親の骨の回転を足した値。
        ///        名前で当てたトラックは MotionClip::SampleTrack のまま）。
        /// @param clip       結びつけたときのクリップ（別のクリップを渡さない）
        /// @param trackIndex トラックの番号（クリップの GetBoneTrackCount より小さい）
        /// @param frame      フレーム（30 fps。小数可。有限の値）
        /// @return 標本（回転の長さは直さない。直すのは置く側。MotionClip::SampleTrack と同じ）
        [[nodiscard]] BoneLocalPose SampleTrack(const MotionClip& clip, std::size_t trackIndex, float frame) const;

        /// @brief トラックが当たった骨。
        /// @param trackIndex トラックの番号（クリップの GetTracks の順）
        /// @return 骨の番号（当たらないトラックと、結びつけた表の外の番号は std::nullopt）
        [[nodiscard]] std::optional<std::uint32_t> TryGetTrackBone(std::size_t trackIndex) const;

        /// @brief 骨にトラックが当たっているか（モーションが動かす骨か）。
        /// @param boneIndex 骨の番号（結びつけた骨の表の外の番号は false）
        [[nodiscard]] bool IsBoneDriven(std::uint32_t boneIndex) const;

        /// @brief どの骨にも当たらないトラックの数（名前が空のトラックを含む。先のトラックが動かす骨に当たったトラックは数えない。GetDuplicateTrackCount）。
        [[nodiscard]] std::size_t GetUnmatchedTrackCount() const { return m_unmatchedTrackCount; }

        /// @brief 小数のフレームのクリップで、先のトラックが動かす骨に当たったトラックの数（1 本の骨に当てるトラックは 1 本だけなので、使わない。
        ///        "mixamorig:Hips" と "mixamorig1:Hips" の両方を持つモーションなど。単位 ① のレビューの C7）。
        [[nodiscard]] std::size_t GetDuplicateTrackCount() const { return m_duplicateTrackCount; }

        /// @brief 人型の骨で当てたトラックの数（名前で当たらず、人型の骨の印で当たったトラック。9m6）。
        [[nodiscard]] std::size_t GetHumanoidTrackCount() const { return m_humanoidTrackCount; }

        /// @brief 先の骨の表に無い人型の骨のトラックで、回転を子の人型の骨へ移したトラックの数（当たらないトラックには数えない）。
        [[nodiscard]] std::size_t GetFoldedTrackCount() const { return m_foldedTrackCount; }

        /// @brief 人型の骨で当てた hips の移動の縮めの比（先 ÷ 元の、休みの hips の高さ。どちらかの高さが分からなければ 1）。
        [[nodiscard]] float GetHumanoidHipsScale() const { return m_humanoidHipsScale; }

        /// @brief GetDuplicateTrackCount のトラックのキーの数（再生しないキー）。
        [[nodiscard]] std::size_t GetDuplicateKeyCount() const { return m_duplicateKeyCount; }

        /// @brief 当たらないトラックのキーの数（再生しないキー）。
        [[nodiscard]] std::size_t GetUnmatchedKeyCount() const { return m_unmatchedKeyCount; }

        /// @brief 当たらないトラックの名前（UTF-8。トラックの順に最初の 5 つまで。名前が空のトラックは空の文字列。ログと表示用）。
        [[nodiscard]] std::span<const std::string> GetUnmatchedNameSamples() const { return m_unmatchedNameSamples; }

        /// @brief 切った名前が 2 本以上の骨で同じ名前に当たったトラックの数（番号の小さい骨に当ててある）。小数のフレームのクリップでは、同じ名前
        ///        （名前の全部か、名前空間の印を外した名前）の骨が 2 本以上ある名前に当たったトラックの数。
        [[nodiscard]] std::size_t GetAmbiguousTrackCount() const { return m_ambiguousTrackCount; }

        /// @brief 移動できない骨（PMX の bit2 が無い骨）に当たり、0 でない移動のキーを持つトラックの数（その移動は置かない）。
        [[nodiscard]] std::size_t GetIgnoredTranslationTrackCount() const { return m_ignoredTranslationTrackCount; }

        /// @brief IK の on/off のトラックが当たった IK の骨。
        /// @param ikTrackIndex IK のトラックの番号（クリップの GetIkTracks の順）
        /// @return 骨の番号（当たらないトラックと、結びつけた表の外の番号は std::nullopt）
        [[nodiscard]] std::optional<std::uint32_t> TryGetIkTrackBone(std::size_t ikTrackIndex) const;

        /// @brief IK の骨に IK のトラックが当たっているか（モーションが IK の on/off を決める骨か）。
        /// @param boneIndex 骨の番号（結びつけた骨の表の外の番号は false）
        [[nodiscard]] bool IsIkDriven(std::uint32_t boneIndex) const;

        /// @brief どの IK の骨にも当たらない IK のトラックの数（IK でない骨の名前、無い名前、空の名前）。
        [[nodiscard]] std::size_t GetUnmatchedIkTrackCount() const { return m_unmatchedIkTrackCount; }

        /// @brief 当たらない IK のトラックの名前（UTF-8。トラックの順に最初の 5 つまで。名前が空のトラックは空の文字列。ログと表示用）。
        [[nodiscard]] std::span<const std::string> GetUnmatchedIkNameSamples() const { return m_unmatchedIkNameSamples; }

    private:
        /// @brief 人型の骨で当てたトラックの、標本の直し（9m6）。
        struct TrackRetarget {
            float m_translationScale = 1.0f;      ///< 移動に掛ける値（hips は高さの比、ほかの人型の骨は 0、名前で当てたトラックは 1）
            std::uint32_t m_firstParentTrack = 0; ///< m_parentTracks の中の、回転を掛ける親のトラックの始まり
            std::uint32_t m_parentTrackCount = 0; ///< 回転を掛ける親のトラックの数（子の側から根の側への順）
        };

        /// @brief 小数のフレームのクリップを結びつける（名前で当て、当たらないトラックを人型の骨で当てる）。
        void BindSampled(const MotionClip& clip, const ModelSkeleton& skeleton);

        /// @brief トラックを骨に当て、移動を置けない骨に当たった移動のあるトラックを数える。
        void BindTrack(const MotionClip& clip, std::span<const ModelBone> bones, std::size_t trackIndex, std::uint32_t boneIndex);

        std::vector<std::optional<std::uint32_t>> m_trackBones;   ///< トラックごとの骨の番号（当たらなければ std::nullopt）
        std::vector<bool> m_isBoneDriven;                         ///< 骨ごとに、トラックが当たっているか
        std::vector<std::optional<std::uint32_t>> m_ikTrackBones; ///< IK のトラックごとの IK の骨の番号（当たらなければ std::nullopt）
        std::vector<bool> m_isIkDriven;                           ///< 骨ごとに、IK のトラックが当たっているか
        std::vector<std::string> m_unmatchedNameSamples;
        std::vector<std::string> m_unmatchedIkNameSamples;
        std::size_t m_unmatchedTrackCount = 0;
        std::size_t m_unmatchedKeyCount = 0;
        std::size_t m_duplicateTrackCount = 0;
        std::size_t m_duplicateKeyCount = 0;
        std::size_t m_ambiguousTrackCount = 0;
        std::size_t m_ignoredTranslationTrackCount = 0;
        std::size_t m_unmatchedIkTrackCount = 0;
        std::vector<TrackRetarget> m_trackRetargets; ///< トラックごとの直し（人型の骨で当てたトラックが無ければ空）
        std::vector<std::uint32_t> m_parentTracks;   ///< TrackRetarget が指す、回転を子へ移すトラックの番号
        std::size_t m_humanoidTrackCount = 0;
        std::size_t m_foldedTrackCount = 0;
        float m_humanoidHipsScale = 1.0f;
    };
} // namespace Engine
