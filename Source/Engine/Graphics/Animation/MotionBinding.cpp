#include "Engine/Graphics/Animation/MotionBinding.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>
#include <unordered_map>
#include <utility>

#include "Engine/Graphics/Animation/ModelSkeleton.h"
#include "Engine/Graphics/Animation/MotionClip.h"
#include "Engine/Utility/StringConvert.h"

namespace Engine {
    namespace {
        /// @brief VMD の骨の名前の欄の大きさ（VmdParser と同じ 15 バイト。骨の名前はこの長さに切って比べる）。
        constexpr std::size_t kBoneNameSize = 15;

        /// @brief VMD の表示/IK の節の IK の名前の欄の大きさ（VmdParser と同じ 20 バイト。IK の骨の名前はこの長さに切って比べる）。
        constexpr std::size_t kIkNameSize = 20;

        /// @brief GetUnmatchedNameSamples と GetUnmatchedIkNameSamples に入れる名前の数。
        constexpr std::size_t kUnmatchedNameSampleCount = 5;

        /// @brief 骨の名前の鍵（cp932 の先頭の決まったバイト）で引く骨。
        struct BoneOfName {
            std::uint32_t m_boneIndex = 0; ///< 鍵が同じ骨のうち、番号のいちばん小さい骨
            bool m_isAmbiguous = false;    ///< 鍵が同じ骨が 2 本以上ある
        };

        /// @brief 骨を cp932 にして先頭の nameSize バイトに切った鍵で、鍵 → 骨の表に入れる（番号の順に入れれば、先に入った小さい番号が勝つ）。
        /// @param boneOfName 鍵 → 骨の表
        /// @param bones      骨の表
        /// @param boneIndex  入れる骨の番号
        /// @param nameSize   切るバイトの数（骨のトラックは 15、IK のトラックは 20）
        void AddBoneOfName(std::unordered_map<std::string, BoneOfName>& boneOfName, std::span<const ModelBone> bones, std::size_t boneIndex, std::size_t nameSize) {
            std::optional<std::string> name = TryMakeMotionNameKey(bones[boneIndex].m_name, nameSize);
            // cp932 にできない名前と空の名前は、どれにも当てない
            if (!name) {
                return;
            }
            const auto [it, isInserted] = boneOfName.try_emplace(std::move(*name), BoneOfName{ static_cast<std::uint32_t>(boneIndex), false });
            if (!isInserted) {
                it->second.m_isAmbiguous = true;
            }
        }

        /// @brief 当たらないトラックの名前を、最初の 5 つまで UTF-8 にして足す。
        void AddUnmatchedNameSample(std::vector<std::string>& samples, std::string_view cp932Name) {
            if (samples.size() < kUnmatchedNameSampleCount) {
                samples.push_back(Cp932ToUtf8(cp932Name));
            }
        }

        /// @brief 名前から、名前空間の印（最後の ':' まで。FBX の "mixamorig:" など）を外した名前（':' が無ければ、名前のまま）。
        [[nodiscard]] std::string_view StripNameSpace(std::string_view name) {
            const std::size_t colon = name.rfind(':');
            return colon == std::string_view::npos ? name : name.substr(colon + 1);
        }

        /// @brief 名前 → 骨の表に入れる（番号の順に入れれば、先に入った小さい番号が勝つ。空の名前は入れない）。
        /// @param boneOfName 名前 → 骨の表（鍵は骨の表の名前を指す。骨の表が生きている間だけ使う）
        void AddBoneOfUtf8Name(std::unordered_map<std::string_view, BoneOfName>& boneOfName, std::string_view name, std::size_t boneIndex) {
            if (name.empty()) {
                return;
            }
            const auto [it, isInserted] = boneOfName.try_emplace(name, BoneOfName{ static_cast<std::uint32_t>(boneIndex), false });
            if (!isInserted) {
                it->second.m_isAmbiguous = true;
            }
        }
    } // namespace

    std::optional<std::string> TryMakeMotionNameKey(std::string_view utf8Name, std::size_t nameSize) {
        std::optional<std::string> key = TryUtf8ToCp932(utf8Name);
        // cp932 にできない名前（置き換えの「?」どうしで偽の一致を作らない）と空の名前（空のトラックと当てない）は、鍵を作らない
        if (!key || key->empty()) {
            return std::nullopt;
        }
        if (key->size() > nameSize) {
            key->resize(nameSize); // 2 バイトの字の途中でも切る（書き手と同じ切り方）
        }
        return key;
    }

    MotionBinding::MotionBinding(const MotionClip& clip, const ModelSkeleton& skeleton) {
        const std::span<const ModelBone> bones = skeleton.GetBones();
        m_isBoneDriven.assign(bones.size(), false);
        m_isIkDriven.assign(bones.size(), false);

        if (clip.GetKind() == MotionClipKind::Sampled) {
            BindSampled(clip, skeleton);
            return;
        }

        // 骨を番号の順に cp932 にして 15 バイトで切り、鍵 → 骨の表に入れる。IK の名前の表には、鎖のある IK の骨だけを 20 バイトで切って入れる
        std::unordered_map<std::string, BoneOfName> boneOfName;
        boneOfName.reserve(bones.size());
        std::unordered_map<std::string, BoneOfName> ikBoneOfName;
        for (std::size_t i = 0; i < bones.size(); ++i) {
            AddBoneOfName(boneOfName, bones, i, kBoneNameSize);
            if (skeleton.FindIkChain(static_cast<std::uint32_t>(i)) != nullptr) {
                AddBoneOfName(ikBoneOfName, bones, i, kIkNameSize);
            }
        }

        // トラックごとに引く（空の名前は表に無いので当たらない）
        const std::span<const MotionBoneTrack> tracks = clip.GetTracks();
        m_trackBones.reserve(tracks.size());
        for (const MotionBoneTrack& track : tracks) {
            const auto it = boneOfName.find(track.m_name);
            if (it == boneOfName.end()) {
                m_trackBones.push_back(std::nullopt);
                ++m_unmatchedTrackCount;
                m_unmatchedKeyCount += track.m_keys.size();
                AddUnmatchedNameSample(m_unmatchedNameSamples, track.m_name);
                continue;
            }
            const std::uint32_t boneIndex = it->second.m_boneIndex;
            m_trackBones.push_back(boneIndex);
            m_isBoneDriven[boneIndex] = true;
            if (it->second.m_isAmbiguous) {
                ++m_ambiguousTrackCount;
            }
            // 移動できない骨には移動を置かないので、0 でない移動を持つトラックを数える（-0 は 0 と同じ）
            if (!bones[boneIndex].m_isTranslatable && std::ranges::any_of(track.m_keys, [](const MotionBoneKey& key) { return key.m_translation != Vector3(); })) {
                ++m_ignoredTranslationTrackCount;
            }
        }

        // IK のトラックも同じく引く（IK でない骨の名前と無い名前は、当たらない名前として数える）
        const std::span<const MotionIkTrack> ikTracks = clip.GetIkTracks();
        m_ikTrackBones.reserve(ikTracks.size());
        for (const MotionIkTrack& track : ikTracks) {
            const auto it = ikBoneOfName.find(track.m_name);
            if (it == ikBoneOfName.end()) {
                m_ikTrackBones.push_back(std::nullopt);
                ++m_unmatchedIkTrackCount;
                AddUnmatchedNameSample(m_unmatchedIkNameSamples, track.m_name);
                continue;
            }
            m_ikTrackBones.push_back(it->second.m_boneIndex);
            m_isIkDriven[it->second.m_boneIndex] = true;
        }
    }

    void MotionBinding::BindSampled(const MotionClip& clip, const ModelSkeleton& skeleton) {
        const std::span<const ModelBone> bones = skeleton.GetBones();
        // 1 回目: 名前は UTF-8 のまま比べる。名前の全部の表と、名前空間の印を外した名前の表を、骨の番号の順に作る
        std::unordered_map<std::string_view, BoneOfName> boneOfFullName;
        std::unordered_map<std::string_view, BoneOfName> boneOfStrippedName;
        boneOfFullName.reserve(bones.size());
        boneOfStrippedName.reserve(bones.size());
        for (std::size_t i = 0; i < bones.size(); ++i) {
            AddBoneOfUtf8Name(boneOfFullName, bones[i].m_name, i);
            AddBoneOfUtf8Name(boneOfStrippedName, StripNameSpace(bones[i].m_name), i);
        }
        const std::size_t trackCount = clip.GetBoneTrackCount();
        m_trackBones.assign(trackCount, std::nullopt);
        // 名前で当たらないトラック（トラックの順。2 回目に人型の骨で当てる）
        std::vector<std::size_t> nameUnmatched;
        for (std::size_t i = 0; i < trackCount; ++i) {
            const std::string_view name = clip.GetBoneTrackName(i);
            // 名前の全部で引き、無ければ、印を外した名前で引く（空の名前は表に無いので当たらない）
            const BoneOfName* found = nullptr;
            if (const auto full = boneOfFullName.find(name); full != boneOfFullName.end()) {
                found = &full->second;
            }
            else if (const auto stripped = boneOfStrippedName.find(StripNameSpace(name)); stripped != boneOfStrippedName.end()) {
                found = &stripped->second;
            }
            if (found == nullptr) {
                nameUnmatched.push_back(i);
                continue;
            }
            // 先のトラックが当たった骨には当てない（1 本の骨に当たるトラックは 1 本だけ）。骨の表には名前があるので、当たらないトラックとは別に数える
            // （単位 ① のレビューの C7）
            if (m_isBoneDriven[found->m_boneIndex]) {
                ++m_duplicateTrackCount;
                m_duplicateKeyCount += clip.GetBoneTrackKeyCount(i);
                continue;
            }
            BindTrack(clip, bones, i, found->m_boneIndex);
            if (found->m_isAmbiguous) {
                ++m_ambiguousTrackCount;
            }
        }

        // 2 回目（9m6）: 名前で当たらず、人型の骨の印のあるトラックを、骨の表の同じ人型の骨に当てる。骨の表に無い人型の骨のトラックは、
        // 回転を子の人型の骨へ移す候補として覚える（同じ人型の骨のトラックが 2 本以上なら、最初の 1 本）
        std::array<std::int32_t, kHumanoidBoneCount> foldTrackOfHumanoid{};
        foldTrackOfHumanoid.fill(-1);
        std::vector<std::size_t> humanoidTracks;
        std::vector<std::size_t> unmatched;
        for (const std::size_t i : nameUnmatched) {
            const HumanoidBone humanoid = clip.GetBoneTrackHumanoidBone(i);
            const auto humanoidIndex = static_cast<std::size_t>(humanoid);
            const std::optional<std::uint32_t> bone = humanoidIndex < kHumanoidBoneCount ? skeleton.TryGetHumanoidBoneIndex(humanoid) : std::nullopt;
            if (bone.has_value()) {
                if (m_isBoneDriven[*bone]) {
                    ++m_duplicateTrackCount;
                    m_duplicateKeyCount += clip.GetBoneTrackKeyCount(i);
                    continue;
                }
                BindTrack(clip, bones, i, *bone);
                humanoidTracks.push_back(i);
                continue;
            }
            if (humanoidIndex < kHumanoidBoneCount && foldTrackOfHumanoid[humanoidIndex] < 0) {
                foldTrackOfHumanoid[humanoidIndex] = static_cast<std::int32_t>(i);
            }
            unmatched.push_back(i);
        }

        // 人型の骨で当てたトラックの直し: hips の移動は、休みの hips の高さの比で縮め、ほかの骨の移動は置かない（休みの位置。VRMA の決まりと同じく、
        // 人型の移しで動かす移動は hips だけ）。先の骨の表に無い人型の親の骨（chest、upperChest など）の回転は、子の側から根の側への順に掛ける
        // （ポーズの回転は休みの姿勢のモデルの軸なので、子のモデルの軸の回転 = 子 × 親 × … の順。名前で当てたトラックは直さない）
        if (!humanoidTracks.empty()) {
            const float sourceHipsHeight = clip.GetHumanoidHipsHeight();
            const float targetHipsHeight = skeleton.GetHumanoidHipsHeight();
            if (sourceHipsHeight > 0.0f && targetHipsHeight > 0.0f && std::isfinite(targetHipsHeight / sourceHipsHeight)) {
                m_humanoidHipsScale = targetHipsHeight / sourceHipsHeight;
            }
            std::vector<bool> isFolded(trackCount, false);
            m_trackRetargets.assign(trackCount, TrackRetarget{});
            for (const std::size_t i : humanoidTracks) {
                const HumanoidBone humanoid = clip.GetBoneTrackHumanoidBone(i);
                TrackRetarget& retarget = m_trackRetargets[i];
                retarget.m_translationScale = humanoid == HumanoidBone::Hips ? m_humanoidHipsScale : 0.0f;
                retarget.m_firstParentTrack = static_cast<std::uint32_t>(m_parentTracks.size());
                for (HumanoidBone parent = GetHumanoidBoneParent(humanoid); parent != HumanoidBone::None; parent = GetHumanoidBoneParent(parent)) {
                    // 先の骨の表にある親で止める（その親の回転は、その親の骨が持つ）
                    if (skeleton.TryGetHumanoidBoneIndex(parent).has_value()) {
                        break;
                    }
                    if (const std::int32_t fold = foldTrackOfHumanoid[static_cast<std::size_t>(parent)]; fold >= 0) {
                        m_parentTracks.push_back(static_cast<std::uint32_t>(fold));
                        isFolded[static_cast<std::size_t>(fold)] = true;
                    }
                }
                retarget.m_parentTrackCount = static_cast<std::uint32_t>(m_parentTracks.size()) - retarget.m_firstParentTrack;
            }
            m_humanoidTrackCount = humanoidTracks.size();
            // 回転を子へ移したトラックは、当たらないトラックとして数えない
            std::erase_if(unmatched, [&isFolded](std::size_t i) { return static_cast<bool>(isFolded[i]); });
            m_foldedTrackCount = static_cast<std::size_t>(std::ranges::count(isFolded, true));
        }

        // どれにも当たらないトラック（トラックの順）
        for (const std::size_t i : unmatched) {
            ++m_unmatchedTrackCount;
            m_unmatchedKeyCount += clip.GetBoneTrackKeyCount(i);
            if (m_unmatchedNameSamples.size() < kUnmatchedNameSampleCount) {
                m_unmatchedNameSamples.emplace_back(clip.GetBoneTrackName(i));
            }
        }
        // IK の on/off のトラックは無い
    }

    void MotionBinding::BindTrack(const MotionClip& clip, std::span<const ModelBone> bones, std::size_t trackIndex, std::uint32_t boneIndex) {
        m_trackBones[trackIndex] = boneIndex;
        m_isBoneDriven[boneIndex] = true;
        // 移動できない骨には移動を置かないので、0 でない移動を持つトラックを数える（VMD のクリップと同じ）
        if (!bones[boneIndex].m_isTranslatable && clip.HasBoneTrackTranslation(trackIndex)) {
            ++m_ignoredTranslationTrackCount;
        }
    }

    BoneLocalPose MotionBinding::SampleTrack(const MotionClip& clip, std::size_t trackIndex, float frame) const {
        BoneLocalPose pose = clip.SampleTrack(trackIndex, frame);
        // 名前で当てたトラック（直しの表の無い結びつけを含む）は、クリップの標本のまま
        if (trackIndex >= m_trackRetargets.size()) {
            return pose;
        }
        const TrackRetarget& retarget = m_trackRetargets[trackIndex];
        if (retarget.m_translationScale != 1.0f) {
            pose.m_translation = pose.m_translation * retarget.m_translationScale;
        }
        for (std::uint32_t k = 0; k < retarget.m_parentTrackCount; ++k) {
            pose.m_rotation = pose.m_rotation * clip.SampleTrack(m_parentTracks[retarget.m_firstParentTrack + k], frame).m_rotation;
        }
        return pose;
    }

    std::optional<std::uint32_t> MotionBinding::TryGetTrackBone(std::size_t trackIndex) const {
        return trackIndex < m_trackBones.size() ? m_trackBones[trackIndex] : std::nullopt;
    }

    bool MotionBinding::IsBoneDriven(std::uint32_t boneIndex) const { return boneIndex < m_isBoneDriven.size() && m_isBoneDriven[boneIndex]; }

    std::optional<std::uint32_t> MotionBinding::TryGetIkTrackBone(std::size_t ikTrackIndex) const {
        return ikTrackIndex < m_ikTrackBones.size() ? m_ikTrackBones[ikTrackIndex] : std::nullopt;
    }

    bool MotionBinding::IsIkDriven(std::uint32_t boneIndex) const { return boneIndex < m_isIkDriven.size() && m_isIkDriven[boneIndex]; }
} // namespace Engine
