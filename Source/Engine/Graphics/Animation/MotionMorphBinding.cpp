#include "Engine/Graphics/Animation/MotionMorphBinding.h"

#include <string_view>
#include <unordered_map>
#include <utility>

#include "Engine/Graphics/Animation/ModelMorphs.h"
#include "Engine/Graphics/Animation/MotionBinding.h"
#include "Engine/Graphics/Animation/MotionClip.h"
#include "Engine/Utility/StringConvert.h"

namespace Engine {
    namespace {
        /// @brief VMD のモーフの名前の欄の大きさ（VmdParser と同じ 15 バイト。モーフの名前はこの長さに切って比べる）。
        constexpr std::size_t kMorphNameSize = 15;

        /// @brief GetUnmatchedNameSamples に入れる名前の数。
        constexpr std::size_t kUnmatchedNameSampleCount = 5;

        /// @brief モーフの名前の鍵（cp932 の先頭の 15 バイト）で引くモーフ。
        struct MorphOfName {
            std::uint32_t m_morph = 0;  ///< 鍵が同じモーフのうち、番号のいちばん小さいモーフ
            bool m_isAmbiguous = false; ///< 鍵が同じモーフが 2 つ以上ある
        };
    } // namespace

    MotionMorphBinding::MotionMorphBinding(const MotionClip& clip, const ModelMorphs& morphs) {
        const std::span<const ModelMorph> table = morphs.GetMorphs();
        m_isMorphDriven.assign(table.size(), false);

        if (clip.GetKind() == MotionClipKind::Sampled) {
            // 小数のフレームのクリップ: 名前は UTF-8 のまま、バイトで比べる（鍵はモーフの表の名前を指す。この関数の間だけ使う。空の名前は入れない）
            std::unordered_map<std::string_view, MorphOfName> morphOfUtf8Name;
            morphOfUtf8Name.reserve(table.size());
            for (std::size_t i = 0; i < table.size(); ++i) {
                if (table[i].m_name.empty()) {
                    continue;
                }
                const auto [it, isInserted] = morphOfUtf8Name.try_emplace(std::string_view(table[i].m_name), MorphOfName{ static_cast<std::uint32_t>(i), false });
                if (!isInserted) {
                    it->second.m_isAmbiguous = true;
                }
            }
            const std::size_t trackCount = clip.GetMorphTrackCount();
            m_trackMorphs.reserve(trackCount);
            for (std::size_t i = 0; i < trackCount; ++i) {
                const std::string_view name = clip.GetMorphTrackName(i);
                const auto it = morphOfUtf8Name.find(name);
                if (it == morphOfUtf8Name.end()) {
                    m_trackMorphs.push_back(std::nullopt);
                    ++m_unmatchedTrackCount;
                    m_unmatchedKeyCount += clip.GetMorphTrackKeyCount(i);
                    if (m_unmatchedNameSamples.size() < kUnmatchedNameSampleCount) {
                        m_unmatchedNameSamples.emplace_back(name);
                    }
                    continue;
                }
                // 先のトラックが当たったモーフには当てない（1 つのモーフに当たるトラックは 1 本だけ。同じ名前のトラックが 2 本あるクリップ）。モーフの表には
                // 名前があるので、当たらないトラックとは別に数える（単位 ① のレビューの C7）
                if (m_isMorphDriven[it->second.m_morph]) {
                    m_trackMorphs.push_back(std::nullopt);
                    ++m_duplicateTrackCount;
                    m_duplicateKeyCount += clip.GetMorphTrackKeyCount(i);
                    continue;
                }
                const std::uint32_t morph = it->second.m_morph;
                m_trackMorphs.push_back(morph);
                m_isMorphDriven[morph] = true;
                if (it->second.m_isAmbiguous) {
                    ++m_ambiguousTrackCount;
                }
                if (!IsSupportedMorphKind(table[morph].m_kind)) {
                    ++m_unsupportedKindTrackCount;
                }
            }
            return;
        }

        // モーフを番号の順に鍵にして、鍵 → モーフの表に入れる（先に入った小さい番号が勝つ。cp932 にできない名前と空の名前は入れない）
        std::unordered_map<std::string, MorphOfName> morphOfName;
        morphOfName.reserve(table.size());
        for (std::size_t i = 0; i < table.size(); ++i) {
            std::optional<std::string> key = TryMakeMotionNameKey(table[i].m_name, kMorphNameSize);
            if (!key) {
                continue;
            }
            const auto [it, isInserted] = morphOfName.try_emplace(std::move(*key), MorphOfName{ static_cast<std::uint32_t>(i), false });
            if (!isInserted) {
                it->second.m_isAmbiguous = true;
            }
        }

        // トラックごとに引く（空の名前は表に無いので当たらない）。TryParseVmd はトラックを名前ごとにまとめるので、1 つのモーフに当たるトラックは 1 本だけ
        const std::span<const MotionMorphTrack> tracks = clip.GetMorphTracks();
        m_trackMorphs.reserve(tracks.size());
        for (const MotionMorphTrack& track : tracks) {
            const auto it = morphOfName.find(track.m_name);
            if (it == morphOfName.end()) {
                m_trackMorphs.push_back(std::nullopt);
                ++m_unmatchedTrackCount;
                m_unmatchedKeyCount += track.m_keys.size();
                if (m_unmatchedNameSamples.size() < kUnmatchedNameSampleCount) {
                    m_unmatchedNameSamples.push_back(Cp932ToUtf8(track.m_name));
                }
                continue;
            }
            const std::uint32_t morph = it->second.m_morph;
            m_trackMorphs.push_back(morph);
            m_isMorphDriven[morph] = true;
            if (it->second.m_isAmbiguous) {
                ++m_ambiguousTrackCount;
            }
            if (!IsSupportedMorphKind(table[morph].m_kind)) {
                ++m_unsupportedKindTrackCount;
            }
        }
    }

    std::optional<std::uint32_t> MotionMorphBinding::TryGetTrackMorph(std::size_t trackIndex) const {
        return trackIndex < m_trackMorphs.size() ? m_trackMorphs[trackIndex] : std::nullopt;
    }

    bool MotionMorphBinding::IsMorphDriven(std::uint32_t morph) const { return morph < m_isMorphDriven.size() && m_isMorphDriven[morph]; }
} // namespace Engine
