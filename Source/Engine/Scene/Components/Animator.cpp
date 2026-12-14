#include "Engine/Scene/Components/Animator.h"
#include "Engine/Graphics/Resources/AssetManager.h"
#include "Engine/Scene/Reflection/ComponentRegistration.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <format>
#include <string>
#include <utility>

#include "Engine/Graphics/Animation/ModelMorphs.h"
#include "Engine/Graphics/Animation/ModelPhysics.h"
#include "Engine/Graphics/Animation/ModelPhysicsRuntime.h"
#include "Engine/Graphics/Animation/ModelPhysicsWorld.h"
#include "Engine/Graphics/Animation/ModelSkeleton.h"
#include "Engine/Graphics/Animation/ModelSpringBones.h"
#include "Engine/Graphics/Animation/MotionClip.h"
#include "Engine/Graphics/Material.h"
#include "Engine/Graphics/Mesh.h"
#include "Engine/Graphics/MorphOffsetStream.h"
#include "Engine/Graphics/SkinnedRaytracingResources.h"
#include "Engine/Scene/Components/MeshRenderer.h"
#include "Engine/Scene/EngineServices.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/Transform.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"

#if ENGINE_DEBUG_TOOLS
#include <string_view>

#include "Engine/Render/DebugDraw.h"
#include "Engine/Scene/DebugCode.h"
#include "Engine/Scene/IDebugGui.h"
#include "Engine/Utility/CodeLiteral.h"
#include "Engine/Utility/DebugLanguage.h"
#include "Engine/Utility/Math/MathConstants.h"
#endif

namespace Engine {
    namespace {
        /// @brief 骨 1 本のスキンの行の数（ModelPose::WriteSkinRows が書く float4 の行の数）。
        constexpr std::size_t kRowsPerBone = 3;

        /// @brief 回転が有限で、長さが 0 でないか（ModelPose::SetLocal のアサートと同じ条件。Release でも壊れた値を置かないために見る）。
        [[nodiscard]] bool IsUsableRotation(const Quaternion& rotation) {
            const bool isFinite = std::isfinite(rotation.x) && std::isfinite(rotation.y) && std::isfinite(rotation.z) && std::isfinite(rotation.w);
            return isFinite && rotation.x * rotation.x + rotation.y * rotation.y + rotation.z * rotation.z + rotation.w * rotation.w > 0.0f;
        }

        /// @brief モーションをログに出す名前（モデルの名前とパス。例: "PmxDoll" (Models/PmxDoll/PmxDollWave.vmd)）。
        [[nodiscard]] std::string FormatMotionName(const MotionClip& motion) { return std::format("\"{}\" ({})", motion.GetModelName(), PathToUtf8(motion.GetSourcePath())); }

        /// @brief 名前の列を ", " でつなぐ（全部の数より少なければ、終わりに ", ..." を付ける）。
        /// @param names      出す名前
        /// @param totalCount 全部の数
        [[nodiscard]] std::string JoinNameSamples(std::span<const std::string> names, std::size_t totalCount) {
            std::string text;
            for (const std::string& name : names) {
                text += (text.empty() ? "" : ", ") + name;
            }
            if (totalCount > names.size()) {
                text += ", ...";
            }
            return text;
        }

        /// @brief Material の、材質モーフが当てる 3 つの欄の今の値（元の値として覚える）。
        [[nodiscard]] MaterialMorphValues ReadMaterialMorphValues(const Material& material) {
            return MaterialMorphValues{ material.GetBaseColor(), material.GetOutlineColor(), material.GetOutlineSize() };
        }

        /// @brief Material の、材質モーフが当てる 3 つの欄を setter で書く（太さは 0 以上の有限の値。MaterialMorphFactors::Apply が収めてある）。
        void WriteMaterialMorphValues(Material& material, const MaterialMorphValues& values) {
            material.SetBaseColor(values.m_baseColor);
            material.SetOutlineColor(values.m_outlineColor);
            material.SetOutlineSize(values.m_outlineSize);
        }

        /// @brief モーションの速さの欄の速さと範囲（負は逆に再生する）。欄の表（Describe）が使うので、全部の構成に置く。
        constexpr float kMotionSpeedDragSpeed = 0.01f;
        constexpr float kMinDebugMotionSpeed = -4.0f;
        constexpr float kMaxDebugMotionSpeed = 4.0f;

        /// @brief 揺れものの調整の倍率の欄の速さ（1 ピクセルのドラッグで変わる倍率）と範囲（減衰と 2 つのばねは 0〜2、回転の制限は 1〜3）。
        ///        範囲を決めないと、欄が値を収めず、ドラッグで setter のアサートに当たる値（負、回転の制限の 1 未満）になる。欄の表（Describe）が使う。
        constexpr float kPhysicsScaleDragSpeed = 0.01f;
        constexpr float kMaxDebugPhysicsScale = 2.0f;
        constexpr float kMinDebugRotationLimitScale = 1.0f;
        constexpr float kMaxDebugRotationLimitScale = 3.0f;

        /// @brief 体の当たりの余白の欄の速さ（1 ピクセルのドラッグで変わる m）と範囲（0〜0.05 m。負は setter のアサートに当たる）。欄の表（Describe）が使う。
        constexpr float kBodyMarginDragSpeed = 0.0005f;
        constexpr float kMaxDebugBodyMargin = 0.05f;

#if ENGINE_DEBUG_TOOLS
        /// @brief 回転の欄の速さ（1 ピクセルのドラッグで変わる度。Transform の回転の欄と同じ）。
        constexpr float kRotationDragSpeedDegrees = 0.5f;

        /// @brief 骨の線の色（橙）と、選んだ骨の軸の長さ（m）。
        constexpr Vector4 kBoneLineColor(1.0f, 0.55f, 0.0f, 1.0f);
        constexpr float kBoneAxisLength = 0.1f;

        /// @brief 剛体の線の色（演算ごと。骨に付いて動くは青、物理は赤、物理と骨の位置は黄）。
        constexpr Vector4 kFollowBoneBodyColor(0.3f, 0.5f, 1.0f, 1.0f);
        constexpr Vector4 kPhysicsBodyColor(1.0f, 0.3f, 0.3f, 1.0f);
        constexpr Vector4 kPhysicsWithBonePositionBodyColor(1.0f, 0.9f, 0.2f, 1.0f);

        /// @brief 回転を度のオイラー角（pitch、yaw、roll）にする（Quaternion::ToEuler の度の版）。
        [[nodiscard]] Vector3 ToEulerDegrees(const Quaternion& rotation) {
            const Vector3 radians = rotation.ToEuler();
            return Vector3(Math::ToDegrees(radians.x), Math::ToDegrees(radians.y), Math::ToDegrees(radians.z));
        }

        /// @brief 骨の名前を、そのまま C++ の文字列のリテラルの中に書けるか（空でなく、" と \ と制御文字を含まない。コピーのコメントでは
        ///        \ と制御文字が空白になるので、エスケープでは書けない）。
        [[nodiscard]] bool IsLiteralSafeName(std::string_view name) {
            if (name.empty()) {
                return false;
            }
            return std::none_of(name.begin(), name.end(), [](char c) {
                const unsigned char byte = static_cast<unsigned char>(c);
                return c == '"' || c == '\\' || byte < 0x20 || byte == 0x7F;
            });
        }

        /// @brief ベクトルの、軸の番号（0 が X、1 が Y、2 が Z）の成分（IK のリンクの平面の軸の制限を出すのに使う）。
        [[nodiscard]] float GetAxisComponent(const Vector3& vector, std::uint32_t axis) { return axis == 0 ? vector.x : axis == 1 ? vector.y
                                                                                                                                  : vector.z; }

        /// @brief 回転が回転なし（x、y、z が 0。w は 1 か -1）か。
        [[nodiscard]] bool IsIdentityRotation(const Quaternion& rotation) { return rotation.x == 0.0f && rotation.y == 0.0f && rotation.z == 0.0f; }

        /// @brief モーションのフレームの欄の速さ（1 ピクセルのドラッグで変わるフレーム）。
        constexpr float kMotionFrameDragSpeed = 0.1f;

        /// @brief モーフの重みの欄の速さ（1 ピクセルのドラッグで変わる重み）と上限（下限は 0）。
        constexpr float kMorphWeightDragSpeed = 0.01f;
        constexpr float kMaxDebugMorphWeight = 1.0f;


#endif
    } // namespace

    Animator::Animator() = default;

    SkinnedRaytracingResources* Animator::GetSkinnedRaytracingResources(const Mesh& mesh) const {
        for (const std::pair<const Mesh*, std::unique_ptr<SkinnedRaytracingResources>>& entry : m_skinnedRaytracing) {
            if (entry.first == &mesh) {
                return entry.second.get();
            }
        }
        m_skinnedRaytracing.emplace_back(&mesh, std::make_unique<SkinnedRaytracingResources>());
        return m_skinnedRaytracing.back().second.get();
    }

    Animator::~Animator() = default; // MorphOffsetStream と ModelPhysicsWorld と SkinnedRaytracingResources を unique_ptr で持つので、型の中身が見える .cpp で定義する

    std::shared_ptr<Mesh> Animator::GetModel() const {
        if (m_model != nullptr) {
            return m_model;
        }
        return m_skeleton != nullptr ? GetServices().GetAssetManager().FindMeshWithSkeleton(m_skeleton.get()) : nullptr;
    }

    void Animator::SetModel(std::shared_ptr<Mesh> model) {
        SetSkeleton(model != nullptr ? model->FindSkeleton() : nullptr);
        SetMorphs(model != nullptr ? model->FindMorphs() : nullptr);
        SetPhysics(model != nullptr ? model->FindPhysics() : nullptr);
        SetSpringBones(model != nullptr ? model->FindSpringBones() : nullptr);
        SetBodyColliders(model != nullptr ? model->FindBodyColliders() : nullptr);
        m_model = std::move(model); // SetSkeleton がモデルを外した後に置く
    }

    void Animator::SetSkeleton(std::shared_ptr<const ModelSkeleton> skeleton) {
        // モデル（SetModel）と違う骨の表に替えたら、覚えたモデルを捨てる（GetModel は新しい骨の表から逆に引く。エンジン化の E2 ②）
        if (m_model != nullptr && m_model->FindSkeleton() != skeleton) {
            m_model = nullptr;
        }
        // 混ぜている途中なら、混ぜを終える（混ぜの表の骨の番号と混ぜ始めの値は、前の骨の表のもの）。前のモーションだけが動かしていたモーフは
        // 0 に戻す（骨は、この後に全部を休みの姿勢にする）
        if (m_crossFade.m_isActive) {
            RestCrossFadeMorphs(true);
            ClearCrossFade();
        }
        m_skeleton = std::move(skeleton);
        // 大きさ（骨の数）を決めるのは ModelPose のコンストラクターだけ（休みの姿勢で 1 回計算してある）
        m_pose = m_skeleton != nullptr ? ModelPose(*m_skeleton) : ModelPose();
        // 前の骨の表の姿勢の覚えは使えない（慣性化の速さは、次の LateUpdate まで 0）
        m_previousLocalPoses.clear();
        const std::size_t boneCount = m_skeleton != nullptr ? m_skeleton->GetBones().size() : 0;
        m_skinRows.assign(boneCount * kRowsPerBone, Vector4());
        if (m_skeleton != nullptr) {
            m_pose.WriteSkinRows(*m_skeleton, m_skinRows);
        }
        // 揺れもの（9m3）は、新しい骨の表の姿勢から置き直す（揺らすなら、次の LateUpdate で計算する）
        m_springBoneSolver.Reset();
        ReportSpringBoneMismatch();
        // 腕の押し出しの補正は、休みの姿勢に戻したポーズには無い（押し出すなら、次の LateUpdate で、新しい骨の表で測り直す）
        m_armBodySolver.Reset();
        m_wasArmBodyPushActive = false;
        m_isPoseDirty = m_springBones != nullptr;
#if ENGINE_DEBUG_TOOLS
        // 選んでいる骨の番号は残す（欄に渡すときに範囲に収める）。覚えは、その骨の休みの姿勢から作り直す
        const std::uint32_t shownBone = boneCount > 0 ? static_cast<std::uint32_t>(std::clamp(m_debugSelectedBone, 0, static_cast<int>(boneCount) - 1)) : 0;
        ResetDebugRotation(shownBone);
#endif
        // モーションは新しい骨の表に結びつけ直し、次の LateUpdate で置き直す（全部の骨が休みの姿勢なので、前の骨を戻すことは要らない。
        // モーフの結びつけは骨の表によらないので、そのまま）
        BindMotionBones();
        // 物理の世界は、次の LateUpdate で新しい骨の表で作り直す（骨の数が物理の表と合わなければ、そこで Error を出して揺らさない）。
        // 行は休みの姿勢で作り直したので、物理の結果は残らない
        m_isPhysicsWorldDirty = m_physics != nullptr || m_physicsWorld != nullptr;
        m_isPhysicsResetPending = true;
    }

    std::optional<std::uint32_t> Animator::TryGetBoneIndex(std::string_view name) const {
        if (m_skeleton == nullptr) {
            return std::nullopt;
        }
        return m_skeleton->TryGetBoneIndex(name);
    }

    void Animator::SetBoneRotation(std::uint32_t boneIndex, const Quaternion& rotation) {
        if (!ApplyBoneRotation(boneIndex, rotation)) {
            return;
        }
#if ENGINE_DEBUG_TOOLS
        // インスペクターの回転の欄の覚えは、選んでいる骨の回転が変わったときだけ読み直す
        RefreshDebugRotation(boneIndex);
#endif
    }

    bool Animator::ApplyBoneRotation(std::uint32_t boneIndex, const Quaternion& rotation) {
        const bool isInRange = boneIndex < m_skinRows.size() / kRowsPerBone;
        ENGINE_ASSERT(isInRange, "The bone index is out of range.");
        const bool isUsable = IsUsableRotation(rotation);
        ENGINE_ASSERT(isUsable, "A bone rotation must be finite and not zero.");
        // 範囲の外と壊れた値は、Release でもポーズに入れない（ほかの骨の値と行列まで壊れるため）
        if (!isInRange || !isUsable) {
            return false;
        }
        // 置く前の値は写して持つ（GetLocal の参照は SetLocal が書き直す場所を指すので、参照のまま置いた後に比べると、両方が新しい値になる）
        const BoneLocalPose before = m_pose.GetLocal(boneIndex);
        const Quaternion normalized = rotation.Normalized();
        // 同じ回転を毎フレーム置く物（止めた時間の BoneSwing、止めているモーションなど）は、計算し直さない
        if (normalized == before.m_rotation) {
            return true;
        }
        // SetLocal はもう一度長さ 1 に直すので、しまった後の値で比べる（直した値どうしで比べると、同じ標本を毎フレーム違うと見ることがある）
        m_pose.SetLocal(boneIndex, BoneLocalPose{ normalized, before.m_translation });
        if (m_pose.GetLocal(boneIndex).m_rotation != before.m_rotation) {
            m_isPoseDirty = true;
        }
        return true;
    }

    void Animator::SetBoneTranslation(std::uint32_t boneIndex, const Vector3& translation) { ApplyBoneTranslation(boneIndex, translation); }

    void Animator::ApplyBoneTranslation(std::uint32_t boneIndex, const Vector3& translation) {
        const bool isInRange = boneIndex < m_skinRows.size() / kRowsPerBone;
        ENGINE_ASSERT(isInRange, "The bone index is out of range.");
        const bool isFinite = std::isfinite(translation.x) && std::isfinite(translation.y) && std::isfinite(translation.z);
        ENGINE_ASSERT(isFinite, "A bone translation must be finite.");
        if (!isInRange || !isFinite) {
            return;
        }
        const BoneLocalPose& current = m_pose.GetLocal(boneIndex);
        if (translation == current.m_translation) {
            return;
        }
        m_pose.SetLocal(boneIndex, BoneLocalPose{ current.m_rotation, translation });
        m_isPoseDirty = true;
    }

    const BoneLocalPose& Animator::GetBonePose(std::uint32_t boneIndex) const { return m_pose.GetLocal(boneIndex); }

    void Animator::ResetPose() {
        const std::size_t boneCount = m_skinRows.size() / kRowsPerBone;
        for (std::size_t i = 0; i < boneCount; ++i) {
            m_pose.SetLocal(static_cast<std::uint32_t>(i), BoneLocalPose{});
        }
        m_isPoseDirty = boneCount > 0;
        // 剛体も、休みの姿勢の骨へ置き直す（物理で揺らしていなければ、次に揺らし始めるときに置き直す）
        m_isPhysicsResetPending = true;
#if ENGINE_DEBUG_TOOLS
        RefreshDebugRotation(m_debugRotationBone);
#endif
    }

    void Animator::SetIkEnabled(std::uint32_t boneIndex, bool isEnabled) {
        const bool isInRange = boneIndex < m_skinRows.size() / kRowsPerBone;
        ENGINE_ASSERT(isInRange, "The bone index is out of range.");
        if (!isInRange) {
            return;
        }
        // 値が変わったときだけ計算し直す（鎖の無い骨は、ModelPose が何もしないので変わらない）。off にした IK の前の値は、
        // 次の Evaluate で IK の回転が単位から始まるので残らない
        const bool wasEnabled = m_pose.IsIkEnabled(boneIndex);
        m_pose.SetIkEnabled(boneIndex, isEnabled);
        if (m_pose.IsIkEnabled(boneIndex) != wasEnabled) {
            m_isPoseDirty = true;
        }
    }

    bool Animator::IsIkEnabled(std::uint32_t boneIndex) const {
        const bool isInRange = boneIndex < m_skinRows.size() / kRowsPerBone;
        ENGINE_ASSERT(isInRange, "The bone index is out of range.");
        return isInRange && m_pose.IsIkEnabled(boneIndex);
    }

    const Matrix& Animator::GetBoneModelMatrix(std::uint32_t boneIndex) const { return m_pose.GetModelMatrix(boneIndex); }

    void Animator::SetMotion(std::shared_ptr<const MotionClip> motion) {
        // 混ぜている途中なら、混ぜていた骨・IK・モーフ（次と前のどちらかのモーションが動かしていた物）を全部、休みの値に戻して混ぜをやめる
        // （次のモーションが動かしていた物は、この後の今のモーションの戻しでも戻る）
        if (m_crossFade.m_isActive) {
            RestCrossFadeBones(false);
            RestCrossFadeMorphs(false);
            ClearCrossFade();
        }
        // 前のモーションが動かしていた値だけを休みの値に戻す（前の最後のポーズが、新しいモーションにキーの無い骨に残らないように）。
        // 移動できない骨の移動は、前のモーションも置いていないので、Game が置いた値のまま残す
        if (m_skeleton != nullptr) {
            const std::span<const ModelBone> bones = m_skeleton->GetBones();
            for (const MotionBoneSample& sample : m_motion.m_boneSamples) {
                ApplyBoneRotation(sample.m_boneIndex, Quaternion::Identity());
                if (bones[sample.m_boneIndex].m_isTranslatable) {
                    ApplyBoneTranslation(sample.m_boneIndex, Vector3::Zero());
                }
            }
            // 前のモーションが on/off を決めていた IK の骨は、既定の on に戻す（前にコードが置いた off は覚えていないので、戻らない）
            for (const MotionIkSample& sample : m_motion.m_ikSamples) {
                SetIkEnabled(sample.m_boneIndex, true);
            }
        }
        // 前のモーションが動かしていたモーフだけを 0 に戻す（前の最後の表情が、新しいモーションにキーの無いモーフに残らないように。
        // コードで置いたほかのモーフの重みは残る）。標本の番号は、今のモーフの表で結びつけたもの（SetMorphs が結び直す）
        for (const MotionMorphSample& sample : m_motion.m_morphSamples) {
            ApplyMorphWeight(sample.m_morphIndex, 0.0f);
        }
        m_motion.m_clip = std::move(motion);
        m_motion.m_frame = 0.0f;
        m_motion.m_isPlaying = false;
        BindMotionBones();
        BindMotionMorphs();
        // 姿勢が飛ぶので、次の LateUpdate で剛体を新しいモーションの姿勢の骨へ置き直す
        m_isPhysicsResetPending = true;
    }

    void Animator::CrossFadeMotion(std::shared_ptr<const MotionClip> motion, float fadeSeconds) { StartMotionTransition(std::move(motion), fadeSeconds, false); }

    void Animator::InertializeMotion(std::shared_ptr<const MotionClip> motion, float blendSeconds) { StartMotionTransition(std::move(motion), blendSeconds, true); }

    void Animator::StartMotionTransition(std::shared_ptr<const MotionClip> motion, float fadeSeconds, bool isInertial) {
        const bool isUsable = std::isfinite(fadeSeconds) && fadeSeconds >= 0.0f;
        ENGINE_ASSERT(isUsable, "A cross-fade time must be finite and not negative.");
        if (!isUsable) {
            return;
        }
        // 再生の向きの始め（速さが負なら最後のフレーム）
        const auto startFrame = [this]() { return m_motion.m_speed < 0.0f ? m_motion.m_clip->GetDurationFrames() : 0.0f; };
        if (fadeSeconds == 0.0f) {
            // 0 秒は、SetMotion の後に、時刻を再生の向きの始めに置いて PlayMotion を呼ぶのと同じ（前の骨を休みの値に戻し、剛体を置き直す）
            SetMotion(std::move(motion));
            if (m_motion.m_clip != nullptr) {
                m_motion.m_frame = startFrame();
                m_motion.m_isSampleNeeded = true;
                PlayMotion();
            }
            return;
        }
        const bool isInterrupting = m_crossFade.m_isActive;
        // モーションも混ぜも無ければ、外す物が無いので、nullptr への混ぜは何もしない
        if (!isInterrupting && m_motion.m_clip == nullptr && motion == nullptr) {
            return;
        }
        const std::size_t boneCount = m_skinRows.size() / kRowsPerBone;
        const std::size_t morphCount = m_morphState.GetMorphCount();
        // 割り込みで凍らせる値は、前のフレームに置いた混ぜた値（m_pose には、このフレームの Update でコードが置いた値が入っていることがあるので、
        // 前の LateUpdate と同じ重みと標本で混ぜ直す。標本と経過は、次の LateUpdate まで変わらない）。混ぜ始めからまだ一度も置いていなければ
        // （同じフレームに 2 回呼んだときと、Animator を無効にしている間）、置いてある値（m_pose。その Update でコードが置いた値も含む）のまま。
        // そのときの前のモーションの標本は、まだ取っていないことがあり、画面に出ていた値とは限らないため
        std::vector<std::pair<std::uint32_t, BoneLocalPose>> frozenBones;
        std::vector<std::pair<std::uint32_t, bool>> frozenIks;
        std::vector<std::pair<std::uint32_t, float>> frozenMorphs;
        if (isInterrupting && m_crossFade.m_hasApplied) {
            const float weight = GetMotionCrossFadeWeight();
            for (std::size_t position = 0; position < m_crossFade.m_bones.size(); ++position) {
                frozenBones.emplace_back(m_crossFade.m_bones[position].m_index, GetTransitionBone(position, weight));
            }
            for (const CrossFadeTarget& target : m_crossFade.m_iks) {
                frozenIks.emplace_back(target.m_index, IsTransitionIkEnabled(target, weight));
            }
            for (const CrossFadeTarget& target : m_crossFade.m_morphs) {
                frozenMorphs.emplace_back(target.m_index, BlendCrossFadeMorph(target, weight));
            }
        }
        // 前の側（骨、IK の骨、モーフごとの、前の標本の番号か印）。混ぜている途中なら、混ぜていた物を全部凍らせる（割り込み。3 本目を持たない）。
        // そうでなければ、今のモーションを前のモーションにして、その標本の番号を使う（結びつけ直さないので、Warn は 2 回出ない）
        std::vector<std::size_t> sourceBones(boneCount, kNoMotionSample);
        std::vector<std::size_t> sourceIks(boneCount, kNoMotionSample);
        std::vector<std::size_t> sourceMorphs(morphCount, kNoMotionSample);
        if (isInterrupting) {
            for (const CrossFadeTarget& target : m_crossFade.m_bones) {
                sourceBones[target.m_index] = kFrozenMotionSample;
            }
            for (const CrossFadeTarget& target : m_crossFade.m_iks) {
                sourceIks[target.m_index] = kFrozenMotionSample;
            }
            for (const CrossFadeTarget& target : m_crossFade.m_morphs) {
                sourceMorphs[target.m_index] = kFrozenMotionSample;
            }
        }
        else {
            for (std::size_t i = 0; i < m_motion.m_boneSamples.size(); ++i) {
                sourceBones[m_motion.m_boneSamples[i].m_boneIndex] = i;
            }
            for (std::size_t i = 0; i < m_motion.m_ikSamples.size(); ++i) {
                sourceIks[m_motion.m_ikSamples[i].m_boneIndex] = i;
            }
            for (std::size_t i = 0; i < m_motion.m_morphSamples.size(); ++i) {
                sourceMorphs[m_motion.m_morphSamples[i].m_morphIndex] = i;
            }
        }
        // 混ぜ始めの値（前のフレームに置いた値と、このフレームの Update でコードが置いた値）。凍らせた物と、次のモーションだけが動かす物の前の側になる
        m_crossFade.m_startPoses.resize(boneCount);
        m_crossFade.m_startIks.resize(boneCount);
        for (std::size_t i = 0; i < boneCount; ++i) {
            m_crossFade.m_startPoses[i] = m_pose.GetLocal(static_cast<std::uint32_t>(i));
            m_crossFade.m_startIks[i] = m_pose.IsIkEnabled(static_cast<std::uint32_t>(i)) ? 1 : 0;
        }
        m_crossFade.m_startMorphWeights.resize(morphCount);
        for (std::size_t i = 0; i < morphCount; ++i) {
            m_crossFade.m_startMorphWeights[i] = m_morphState.GetWeight(static_cast<std::uint32_t>(i));
        }
        // 割り込みで凍らせる物は、前のフレームに置いた混ぜた値にする（回転は置くときと同じく長さ 1 に直す。移動は「移動できる」骨だけ。
        // 移動できない骨の移動は、混ぜが触らないので、m_pose の値のまま）
        if (!frozenBones.empty()) {
            const std::span<const ModelBone> bones = m_skeleton->GetBones();
            for (const auto& [index, pose] : frozenBones) {
                m_crossFade.m_startPoses[index].m_rotation = pose.m_rotation.Normalized();
                if (bones[index].m_isTranslatable) {
                    m_crossFade.m_startPoses[index].m_translation = pose.m_translation;
                }
            }
        }
        for (const auto& [index, isEnabled] : frozenIks) {
            m_crossFade.m_startIks[index] = isEnabled ? 1 : 0;
        }
        for (const auto& [index, weight] : frozenMorphs) {
            m_crossFade.m_startMorphWeights[index] = weight;
        }
        // 次のモーションは、今の速さとループを引き継ぎ、再生の向きの始めから再生する
        const float speed = m_motion.m_speed;
        const bool isLooping = m_motion.m_isLooping;
        m_crossFadeSource = isInterrupting ? MotionLayer() : std::move(m_motion);
        m_motion = MotionLayer();
        m_motion.m_clip = std::move(motion);
        m_motion.m_speed = speed;
        m_motion.m_isLooping = isLooping;
        BindMotionBones();
        BindMotionMorphs();
        if (m_motion.m_clip != nullptr) {
            m_motion.m_frame = startFrame();
            m_motion.m_isPlaying = true;
        }
        BuildCrossFadeTargets(sourceBones, sourceIks, sourceMorphs);
        m_crossFade.m_isInertial = isInertial;
        m_crossFade.m_inertialOffsets.clear();
        if (isInertial && !m_crossFade.m_bones.empty()) {
            // 慣性化: 骨ごとに、混ぜ始めの値（今の出力）と、次のモーションの始めの標本（キーの無い骨は休みの値）の差を作り、前のフレームの姿勢から
            // 始めの速さを作る（Backlog 21）。次のモーションの標本は、再生の向きの始めで取る（LateUpdate は、この後に時刻を進めてから置く）
            SampleMotion(m_motion);
            const std::span<const ModelBone> bones = m_skeleton->GetBones();
            const bool hasPrevious = m_previousLocalPoses.size() == boneCount;
            m_crossFade.m_inertialOffsets.reserve(m_crossFade.m_bones.size());
            for (const CrossFadeTarget& target : m_crossFade.m_bones) {
                const BoneLocalPose next = target.m_targetSample != kNoMotionSample ? m_motion.m_boneSamples[target.m_targetSample].m_pose : BoneLocalPose{};
                const std::optional<BoneLocalPose> previous = hasPrevious ? std::optional<BoneLocalPose>(m_previousLocalPoses[target.m_index]) : std::nullopt;
                m_crossFade.m_inertialOffsets.push_back(MakeInertialBoneOffset(m_crossFade.m_startPoses[target.m_index], previous, m_previousDeltaTime, next, fadeSeconds,
                    bones[target.m_index].m_isTranslatable));
            }
        }
        m_crossFade.m_isActive = true;
        m_crossFade.m_hasApplied = false;
        m_crossFade.m_elapsedSeconds = 0.0f;
        m_crossFade.m_durationSeconds = fadeSeconds;
        // 姿勢は飛ばないので、剛体は置き直さない（揺れが続く）
    }

    float Animator::GetMotionCrossFadeWeight() const {
        return m_crossFade.m_isActive ? std::min(m_crossFade.m_elapsedSeconds / m_crossFade.m_durationSeconds, 1.0f) : 1.0f;
    }

    void Animator::BuildCrossFadeTargets(std::span<const std::size_t> sourceBones, std::span<const std::size_t> sourceIks, std::span<const std::size_t> sourceMorphs) {
        // 次のモーションの標本の番号（骨、IK の骨、モーフごと）
        std::vector<std::size_t> targetBones(sourceBones.size(), kNoMotionSample);
        std::vector<std::size_t> targetIks(sourceIks.size(), kNoMotionSample);
        std::vector<std::size_t> targetMorphs(sourceMorphs.size(), kNoMotionSample);
        for (std::size_t i = 0; i < m_motion.m_boneSamples.size(); ++i) {
            targetBones[m_motion.m_boneSamples[i].m_boneIndex] = i;
        }
        for (std::size_t i = 0; i < m_motion.m_ikSamples.size(); ++i) {
            targetIks[m_motion.m_ikSamples[i].m_boneIndex] = i;
        }
        for (std::size_t i = 0; i < m_motion.m_morphSamples.size(); ++i) {
            targetMorphs[m_motion.m_morphSamples[i].m_morphIndex] = i;
        }
        // 次か前のどちらかが動かす物だけを、番号の順に表にする（どちらも動かさない物には触らない）
        const auto build = [](std::vector<CrossFadeTarget>& targets, std::span<const std::size_t> next, std::span<const std::size_t> source) {
            targets.clear();
            for (std::size_t i = 0; i < next.size(); ++i) {
                if (next[i] != kNoMotionSample || source[i] != kNoMotionSample) {
                    targets.push_back(CrossFadeTarget{ static_cast<std::uint32_t>(i), next[i], source[i] });
                }
            }
        };
        build(m_crossFade.m_bones, targetBones, sourceBones);
        build(m_crossFade.m_iks, targetIks, sourceIks);
        build(m_crossFade.m_morphs, targetMorphs, sourceMorphs);
    }

    void Animator::ApplyCrossFade(float weight) {
        // IK → 骨（移動を先に置く。ApplyMotion と同じ）→ モーフの順に置く。表に骨があるのは骨の表があるとき、モーフがあるのはモーフの表があるときだけ
        for (const CrossFadeTarget& target : m_crossFade.m_iks) {
            SetIkEnabled(target.m_index, IsTransitionIkEnabled(target, weight));
        }
        if (!m_crossFade.m_bones.empty()) {
            const std::span<const ModelBone> bones = m_skeleton->GetBones();
            for (std::size_t position = 0; position < m_crossFade.m_bones.size(); ++position) {
                const CrossFadeTarget& target = m_crossFade.m_bones[position];
                const BoneLocalPose blended = GetTransitionBone(position, weight);
                if (bones[target.m_index].m_isTranslatable) {
                    ApplyBoneTranslation(target.m_index, blended.m_translation);
                }
                ApplyBoneRotation(target.m_index, blended.m_rotation);
            }
        }
        for (const CrossFadeTarget& target : m_crossFade.m_morphs) {
            ApplyMorphWeight(target.m_index, BlendCrossFadeMorph(target, weight));
        }
        m_crossFade.m_hasApplied = true;
    }

    // 前の側の値は、前のモーションの標本か、混ぜ始めの値（凍らせた物と、次のモーションだけが動かす物）。次の側の値は、次のモーションの標本か、
    // 休みの値（前のモーションだけが動かす物。SetMotion が戻す値と同じ）
    BoneLocalPose Animator::BlendCrossFadeBone(const CrossFadeTarget& target, float weight) const {
        const BoneLocalPose& source = target.m_sourceSample < m_crossFadeSource.m_boneSamples.size() ? m_crossFadeSource.m_boneSamples[target.m_sourceSample].m_pose
                                                                                                     : m_crossFade.m_startPoses[target.m_index];
        const BoneLocalPose next = target.m_targetSample != kNoMotionSample ? m_motion.m_boneSamples[target.m_targetSample].m_pose : BoneLocalPose{};
        // 回転は Slerp（短い方を回る）、移動は Lerp
        return BoneLocalPose{ Slerp(source.m_rotation, next.m_rotation, weight), Lerp(source.m_translation, next.m_translation, weight) };
    }

    BoneLocalPose Animator::GetTransitionBone(std::size_t position, float weight) const {
        const CrossFadeTarget& target = m_crossFade.m_bones[position];
        if (!m_crossFade.m_isInertial) {
            return BlendCrossFadeBone(target, weight);
        }
        // 慣性化: 次の標本（前のモーションだけの骨は休みの値）に、経過の分だけ減らした差を足す（経過が秒数に着けば、差は 0）
        const BoneLocalPose next = target.m_targetSample != kNoMotionSample ? m_motion.m_boneSamples[target.m_targetSample].m_pose : BoneLocalPose{};
        return ApplyInertialBoneOffset(m_crossFade.m_inertialOffsets[position], next, m_crossFade.m_elapsedSeconds);
    }

    bool Animator::IsTransitionIkEnabled(const CrossFadeTarget& target, float weight) const {
        // 慣性化は、目標の骨も滑らかに動くので、始めから次の側の値にする
        return IsCrossFadeIkEnabled(target, m_crossFade.m_isInertial ? 1.0f : weight);
    }

    bool Animator::IsCrossFadeIkEnabled(const CrossFadeTarget& target, float weight) const {
        const bool isSourceEnabled = target.m_sourceSample < m_crossFadeSource.m_ikSamples.size() ? m_crossFadeSource.m_ikSamples[target.m_sourceSample].m_isEnabled
                                                                                                  : m_crossFade.m_startIks[target.m_index] != 0;
        const bool isNextEnabled = target.m_targetSample != kNoMotionSample ? m_motion.m_ikSamples[target.m_targetSample].m_isEnabled : true;
        // IK の on/off は混ぜられないので、重みの大きい方の値にする（0.5 で次の値へ切り替わる）
        return weight < 0.5f ? isSourceEnabled : isNextEnabled;
    }

    float Animator::BlendCrossFadeMorph(const CrossFadeTarget& target, float weight) const {
        const float source = target.m_sourceSample < m_crossFadeSource.m_morphSamples.size() ? m_crossFadeSource.m_morphSamples[target.m_sourceSample].m_weight
                                                                                             : m_crossFade.m_startMorphWeights[target.m_index];
        const float next = target.m_targetSample != kNoMotionSample ? m_motion.m_morphSamples[target.m_targetSample].m_weight : 0.0f;
        // 重みは線形に混ぜる（材質モーフの元の値の覚え方は、重みだけを見るので変わらない）
        return source + (next - source) * weight;
    }

    void Animator::RestCrossFadeBones(bool shouldRestOnlySourceDriven) {
        for (const CrossFadeTarget& target : m_crossFade.m_iks) {
            if (!shouldRestOnlySourceDriven || target.m_targetSample == kNoMotionSample) {
                SetIkEnabled(target.m_index, true);
            }
        }
        if (m_crossFade.m_bones.empty()) {
            return;
        }
        const std::span<const ModelBone> bones = m_skeleton->GetBones();
        for (const CrossFadeTarget& target : m_crossFade.m_bones) {
            if (shouldRestOnlySourceDriven && target.m_targetSample != kNoMotionSample) {
                continue;
            }
            ApplyBoneRotation(target.m_index, Quaternion::Identity());
            if (bones[target.m_index].m_isTranslatable) {
                ApplyBoneTranslation(target.m_index, Vector3::Zero());
            }
        }
    }

    void Animator::RestCrossFadeMorphs(bool shouldRestOnlySourceDriven) {
        for (const CrossFadeTarget& target : m_crossFade.m_morphs) {
            if (!shouldRestOnlySourceDriven || target.m_targetSample == kNoMotionSample) {
                ApplyMorphWeight(target.m_index, 0.0f);
            }
        }
    }

    void Animator::ClearCrossFade() {
        m_crossFadeSource = MotionLayer();
        m_crossFade.m_isActive = false;
        m_crossFade.m_hasApplied = false;
        m_crossFade.m_elapsedSeconds = 0.0f;
        m_crossFade.m_durationSeconds = 0.0f;
        m_crossFade.m_bones.clear();
        m_crossFade.m_iks.clear();
        m_crossFade.m_morphs.clear();
        m_crossFade.m_isInertial = false;
        m_crossFade.m_inertialOffsets.clear();
    }

    void Animator::PlayMotion() {
        if (m_motion.m_clip == nullptr) {
            return;
        }
        // ループしないモーションは、再生の向きの終わりにいれば反対の端から（動画の再生と同じ形。逆に再生するなら、0 フレームから最後のフレームへ）。
        // 最後のフレームは、クリップの長さ（小数のフレームのクリップでは小数もある）
        const float lastFrame = m_motion.m_clip->GetDurationFrames();
        const bool isReversed = m_motion.m_speed < 0.0f;
        if (!m_motion.m_isLooping && (isReversed ? m_motion.m_frame <= 0.0f : m_motion.m_frame >= lastFrame)) {
            m_motion.m_frame = isReversed ? lastFrame : 0.0f;
            m_motion.m_isSampleNeeded = true;
            // 終わりから始めへ飛ぶので、剛体を骨の姿勢へ置き直す
            m_isPhysicsResetPending = true;
        }
        m_motion.m_isPlaying = true;
    }

    void Animator::PauseMotion() { m_motion.m_isPlaying = false; }

    void Animator::SetMotionFrame(float frame) {
        const bool isFinite = std::isfinite(frame);
        ENGINE_ASSERT(isFinite, "A motion frame must be finite.");
        if (!isFinite) {
            return;
        }
        const float lastFrame = m_motion.m_clip != nullptr ? m_motion.m_clip->GetDurationFrames() : 0.0f;
        const float clamped = std::clamp(frame, 0.0f, lastFrame);
        if (clamped != m_motion.m_frame) {
            m_motion.m_frame = clamped;
            m_motion.m_isSampleNeeded = true;
            // シークは姿勢が飛ぶので、剛体を骨の姿勢へ置き直す（同じ時刻を置き直しても置き直さない）
            m_isPhysicsResetPending = true;
        }
    }

    void Animator::SetMotionSpeed(float speed) {
        const bool isFinite = std::isfinite(speed);
        ENGINE_ASSERT(isFinite, "A motion speed must be finite.");
        if (!isFinite) {
            return;
        }
        // 負の値は逆に再生する（向きを決めるのは速さだけ。Time の倍率は 0 以上）
        m_motion.m_speed = speed;
    }

    void Animator::BindMotionBones() {
        m_motion.m_binding = MotionBinding();
        m_motion.m_boneSamples.clear();
        m_motion.m_ikSamples.clear();
        m_motion.m_isSampleNeeded = true;
        // 骨の表が無い間は結びつけず、ログも出さない（SetSkeleton のときに結びつける）
        if (m_motion.m_clip == nullptr || m_skeleton == nullptr) {
            return;
        }
        m_motion.m_binding = MotionBinding(*m_motion.m_clip, *m_skeleton);
        // 骨のトラックの数と名前の比べ方は、クリップの形（VMD か、小数のフレームのキー）で違う（MotionBinding が形を見て結びつける）
        const std::size_t trackCount = m_motion.m_clip->GetBoneTrackCount();
        const bool isSampled = m_motion.m_clip->GetKind() == MotionClipKind::Sampled;
        for (std::size_t i = 0; i < trackCount; ++i) {
            if (const std::optional<std::uint32_t> bone = m_motion.m_binding.TryGetTrackBone(i)) {
                m_motion.m_boneSamples.push_back(MotionBoneSample{ i, *bone, BoneLocalPose{} });
            }
        }
        const std::size_t ikTrackCount = m_motion.m_clip->GetIkTracks().size();
        for (std::size_t i = 0; i < ikTrackCount; ++i) {
            if (const std::optional<std::uint32_t> bone = m_motion.m_binding.TryGetIkTrackBone(i)) {
                m_motion.m_ikSamples.push_back(MotionIkSample{ i, *bone, true });
            }
        }
        // 結びつけるたびに、原因ごとに 1 回だけ知らせる。骨のトラックが 1 つも無いクリップは知らせない（表情や IK の on/off だけのモーションもある。
        // 骨、モーフ、IK のキーのどれも無いクリップは、TryParseVmd が知らせてある）
        const std::string motionName = FormatMotionName(*m_motion.m_clip);
        const std::size_t unmatchedCount = m_motion.m_binding.GetUnmatchedTrackCount();
        if (unmatchedCount > 0) {
            ENGINE_LOG_WARN(std::format("{} bone names in the motion {} are not in the skeleton; {} keys are not played ({}).", unmatchedCount, motionName,
                m_motion.m_binding.GetUnmatchedKeyCount(), JoinNameSamples(m_motion.m_binding.GetUnmatchedNameSamples(), unmatchedCount)));
        }
        // 先のトラックが動かす骨に当たったトラック（骨の表に名前はある。単位 ① のレビューの C7）
        if (const std::size_t duplicateCount = m_motion.m_binding.GetDuplicateTrackCount(); duplicateCount > 0) {
            ENGINE_LOG_WARN(std::format("{} tracks of the motion {} move bones that earlier tracks already move; they are not played ({} keys).", duplicateCount, motionName,
                m_motion.m_binding.GetDuplicateKeyCount()));
        }
        if (trackCount > 0 && m_motion.m_boneSamples.empty()) {
            ENGINE_LOG_WARN(std::format("the motion {} moves no bone of the skeleton (no track matches a bone name{}).", motionName,
                isSampled ? " or a humanoid bone" : ""));
        }
        // 人型の移し（9m6）: 名前で当たらず、人型の骨で当てたトラック（骨の対応の違うモデルへのモーション）
        if (const std::size_t humanoidCount = m_motion.m_binding.GetHumanoidTrackCount(); humanoidCount > 0) {
            ENGINE_LOG_INFO(std::format("{} tracks of the motion {} are retargeted by humanoid bones (hips translation x {:.3f}; {} tracks of missing parents fold into children).",
                humanoidCount, motionName, m_motion.m_binding.GetHumanoidHipsScale(), m_motion.m_binding.GetFoldedTrackCount()));
        }
        if (const std::size_t ambiguousCount = m_motion.m_binding.GetAmbiguousTrackCount(); ambiguousCount > 0) {
            // VMD は cp932 の先頭 15 バイトで比べ、小数のフレームのクリップは UTF-8 の名前（か、名前空間の印を外した名前）で比べる
            ENGINE_LOG_WARN(std::format("{} tracks of the motion {} match a name that bones share{}; the bone with the smallest index is used.", ambiguousCount, motionName,
                isSampled ? "" : " in their first 15 bytes (cp932)"));
        }
        if (const std::size_t ignoredCount = m_motion.m_binding.GetIgnoredTranslationTrackCount(); ignoredCount > 0) {
            ENGINE_LOG_WARN(std::format("{} tracks of the motion {} move bones that are not translatable; their translations are not applied.", ignoredCount, motionName));
        }
        if (const std::size_t unmatchedIkCount = m_motion.m_binding.GetUnmatchedIkTrackCount(); unmatchedIkCount > 0) {
            ENGINE_LOG_WARN(std::format("{} IK names in the motion {} are not IK bones of the skeleton; their on/off keys are not applied ({}).", unmatchedIkCount, motionName,
                JoinNameSamples(m_motion.m_binding.GetUnmatchedIkNameSamples(), unmatchedIkCount)));
        }
    }

    void Animator::BindMotionMorphs() {
        m_motion.m_morphBinding = MotionMorphBinding();
        m_motion.m_morphSamples.clear();
        m_motion.m_isSampleNeeded = true;
        // モーフの表が無い間は結びつけず、ログも出さない（SetMorphs のときに結びつける）
        if (m_motion.m_clip == nullptr || m_morphs == nullptr) {
            return;
        }
        m_motion.m_morphBinding = MotionMorphBinding(*m_motion.m_clip, *m_morphs);
        const std::size_t morphTrackCount = m_motion.m_clip->GetMorphTrackCount();
        for (std::size_t i = 0; i < morphTrackCount; ++i) {
            if (const std::optional<std::uint32_t> morph = m_motion.m_morphBinding.TryGetTrackMorph(i)) {
                m_motion.m_morphSamples.push_back(MotionMorphSample{ i, *morph, 0.0f });
            }
        }
        // 結びつけるたびに、原因ごとに 1 回だけ知らせる
        const std::string motionName = FormatMotionName(*m_motion.m_clip);
        if (const std::size_t unmatchedCount = m_motion.m_morphBinding.GetUnmatchedTrackCount(); unmatchedCount > 0) {
            ENGINE_LOG_WARN(std::format("{} morph names in the motion {} are not in the morphs of the model; {} keys are not played ({}).", unmatchedCount, motionName,
                m_motion.m_morphBinding.GetUnmatchedKeyCount(), JoinNameSamples(m_motion.m_morphBinding.GetUnmatchedNameSamples(), unmatchedCount)));
        }
        // 先のトラックが動かすモーフに当たったトラック（モーフの表に名前はある。単位 ① のレビューの C7）
        if (const std::size_t duplicateCount = m_motion.m_morphBinding.GetDuplicateTrackCount(); duplicateCount > 0) {
            ENGINE_LOG_WARN(std::format("{} morph tracks of the motion {} move morphs that earlier tracks already move; they are not played ({} keys).", duplicateCount,
                motionName, m_motion.m_morphBinding.GetDuplicateKeyCount()));
        }
        if (const std::size_t ambiguousCount = m_motion.m_morphBinding.GetAmbiguousTrackCount(); ambiguousCount > 0) {
            // VMD は cp932 の先頭 15 バイトで比べ、小数のフレームのクリップは UTF-8 の名前の全部で比べる
            ENGINE_LOG_WARN(std::format("{} morph tracks of the motion {} match a name that morphs share{}; the morph with the smallest index is used.", ambiguousCount, motionName,
                m_motion.m_clip->GetKind() == MotionClipKind::Sampled ? "" : " in their first 15 bytes (cp932)"));
        }
        if (const std::size_t unsupportedCount = m_motion.m_morphBinding.GetUnsupportedKindTrackCount(); unsupportedCount > 0) {
            ENGINE_LOG_WARN(std::format("{} morph tracks of the motion {} match morphs of a kind that is not applied (bone, UV, additional UV, flip or impulse); their weights change nothing.",
                unsupportedCount, motionName));
        }
    }

    void Animator::AdvanceMotion(MotionLayer& layer, float deltaTime) {
        if (!layer.m_isPlaying || layer.m_clip == nullptr) {
            return;
        }
        // 倍率 0（止めた時間）と速さ 0 では進まない（有限でない deltaTime でも進めない）。向きを決めるのは速さの符号だけ
        const float step = deltaTime * kMotionFramesPerSecond * layer.m_speed;
        if (!(deltaTime > 0.0f) || !std::isfinite(step) || step == 0.0f) {
            return;
        }
        const float lastFrame = layer.m_clip->GetDurationFrames();
        float frame = layer.m_frame + step;
        if (step > 0.0f && frame >= lastFrame) {
            if (layer.m_isLooping) {
                // [0, 最後のフレーム) に収める（足し算が長く積もっても桁が落ちない）。長さ 0 のクリップは 0 のまま
                frame = lastFrame > 0.0f ? std::fmod(frame, lastFrame) : 0.0f;
            }
            else {
                frame = lastFrame;
                layer.m_isPlaying = false;
            }
        }
        else if (step < 0.0f && frame <= 0.0f) {
            if (layer.m_isLooping && frame < 0.0f) {
                // 逆向きは、0 の手前で最後のフレームの側へ回す（fmod は (−最後のフレーム, 0] を返すので、(0, 最後のフレーム] に収まる。
                // ループの継ぎ目なので、前向きと同じく剛体は置き直さない）。長さ 0 のクリップは 0 のまま
                frame = lastFrame > 0.0f ? lastFrame + std::fmod(frame, lastFrame) : 0.0f;
            }
            else if (!layer.m_isLooping) {
                frame = 0.0f;
                layer.m_isPlaying = false;
            }
        }
        if (frame != layer.m_frame) {
            layer.m_frame = frame;
            layer.m_isSampleNeeded = true;
        }
    }

    void Animator::SampleMotion(MotionLayer& layer, bool shouldSampleBones) {
        // 標本を取るのは、時刻か結びつけが変わったときだけ（止めている間は、覚えた標本を置き直すだけ）。骨と IK の標本は骨の表があるときだけ、
        // モーフの標本はモーフの表があるときだけある（無い間は、結びつけが標本を作らない）
        if (layer.m_clip == nullptr || !layer.m_isSampleNeeded) {
            return;
        }
        if (shouldSampleBones) {
            for (MotionBoneSample& sample : layer.m_boneSamples) {
                // 人型の骨で当てたトラックは、結びつけが移動の縮めと親の骨の回転を足す（9m6。名前で当てたトラックはクリップの標本のまま）
                sample.m_pose = layer.m_binding.SampleTrack(*layer.m_clip, sample.m_trackIndex, layer.m_frame);
            }
            for (MotionIkSample& sample : layer.m_ikSamples) {
                sample.m_isEnabled = layer.m_clip->IsIkTrackEnabledAt(sample.m_trackIndex, layer.m_frame);
            }
        }
        for (MotionMorphSample& sample : layer.m_morphSamples) {
            sample.m_weight = layer.m_clip->SampleMorphTrack(sample.m_trackIndex, layer.m_frame);
        }
        layer.m_isSampleNeeded = false;
    }

    void Animator::ApplyMotion() {
        SampleMotion(m_motion);
        if (m_crossFade.m_isActive) {
            // 慣性化の前のモーションは、モーフの重みだけを混ぜるので、骨と IK の標本は取らない
            SampleMotion(m_crossFadeSource, !m_crossFade.m_isInertial);
            const float weight = GetMotionCrossFadeWeight();
            if (weight < 1.0f) {
                ApplyCrossFade(weight);
                return;
            }
            // 混ぜ終わり: 前のモーションだけが動かしていた物は、補間を通さずに休みの値に置き、前のモーションを外す。次のモーションの値は、この後の
            // ふつうの道で標本のまま置く（t = 1 の Slerp と Lerp は、次の値とビットまで同じとは限らないため）
            RestCrossFadeBones(true);
            RestCrossFadeMorphs(true);
            ClearCrossFade();
        }
        if (m_motion.m_clip == nullptr) {
            return;
        }
        if (m_skeleton != nullptr) {
            // 表示/IK のキーのある IK の骨も、骨のキーと同じく、コードとインスペクターの on/off に勝つ（値が変わったときだけ計算の印を付ける）
            for (const MotionIkSample& sample : m_motion.m_ikSamples) {
                SetIkEnabled(sample.m_boneIndex, sample.m_isEnabled);
            }
            // キーのある骨は、Update で置いた値とインスペクターの値に勝つ。値が変わった骨だけが計算の印を付ける
            const std::span<const ModelBone> bones = m_skeleton->GetBones();
            for (const MotionBoneSample& sample : m_motion.m_boneSamples) {
                // 移動は「移動できる」骨だけに置く（それ以外の骨の 0 でない移動は、MotionBinding が数えてある）。
                // 移動を先に置く（移動の SetLocal は、しまった回転をもう一度長さ 1 に直す。回転を後に置けば、しまう回転が
                // ApplyBoneRotation の置いた値にそろい、止めた最初のフレームから回転の比べが変化を見ない）
                if (bones[sample.m_boneIndex].m_isTranslatable) {
                    ApplyBoneTranslation(sample.m_boneIndex, sample.m_pose.m_translation);
                }
                ApplyBoneRotation(sample.m_boneIndex, sample.m_pose.m_rotation);
            }
        }
        // キーのあるモーフも、SetMorphWeight とインスペクターの重みに勝つ（W1）。同じ重みなら印を立てないので、止めている間は、差分の足し直しも
        // 材質の setter も 0 回（そのフレームにコードが別の重みを置いたモーフは、ここで戻すときにも印が立つ）。
        // 標本の番号は、今のモーフの表で結びつけたもの（SetMorphs が結び直す）で、重みは有限の値
        for (const MotionMorphSample& sample : m_motion.m_morphSamples) {
            ApplyMorphWeight(sample.m_morphIndex, sample.m_weight);
        }
    }

    void Animator::SetMorphs(std::shared_ptr<const ModelMorphs> morphs) {
        // 混ぜている途中なら、混ぜを終える（混ぜの表のモーフの番号と混ぜ始めの重みは、前のモーフの表のもの）。前のモーションだけが動かしていた骨と
        // IK の骨は休みの値に戻す（モーフの重みは、この後に全部 0 にする）
        if (m_crossFade.m_isActive) {
            RestCrossFadeBones(true);
            ClearCrossFade();
        }
        // 前の表で効いていた Material は、元の値に戻す（新しい表では、材質の番号の意味も効くモーフも違う）
        RestoreMaterialMorphBases();
        m_morphs = std::move(morphs);
        m_morphState.Reset(m_morphs.get());
        // 差分の列の大きさ（頂点の数）を決めるのはここだけ。全部 0 で始まるので、書き直す印は要らない
        m_morphOffsets = m_morphs != nullptr ? std::make_unique<MorphOffsetStream>(m_morphs->GetVertexCount()) : nullptr;
        const std::size_t materialCount = m_morphs != nullptr ? m_morphs->GetMaterialCount() : 0;
        m_materialMorphBases.assign(materialCount, MaterialMorphBase{});
        m_materialMorphFactors.assign(materialCount, MaterialMorphFactors{});
        m_isMorphDirty = false;
        m_isMaterialMorphDirty = false;
        // モーションのモーフは新しい表に結びつけ直し、次の LateUpdate で置き直す（SetSkeleton が骨を結び直すのと同じ。SetMotion の前でも後でも
        // 同じ結果になり、前の表の番号を標本に残さない。全部の重みが 0 なので、前のモーフを戻すことは要らない）
        BindMotionMorphs();
    }

    std::optional<std::uint32_t> Animator::TryGetMorphIndex(std::string_view name) const {
        if (m_morphs == nullptr) {
            return std::nullopt;
        }
        return m_morphs->TryGetMorphIndex(name);
    }

    void Animator::SetMorphWeight(std::uint32_t morph, float weight) {
        const bool isInRange = morph < m_morphState.GetMorphCount();
        ENGINE_ASSERT(isInRange, "The morph index is out of range.");
        const bool isFinite = std::isfinite(weight);
        ENGINE_ASSERT(isFinite, "A morph weight must be finite.");
        // 範囲の外と壊れた値は、Release でも置かない（差分と材質の値まで壊れるため）
        if (!isInRange || !isFinite) {
            return;
        }
        ApplyMorphWeight(morph, weight);
    }

    float Animator::GetMorphWeight(std::uint32_t morph) const { return m_morphState.GetWeight(morph); }

    bool Animator::CanApplyMorphsTo(const Mesh& mesh) const {
        // 頂点モーフはスキンの版のシェーダーでしか効かないので、スキンして描くとき（骨の表が同じで、行がある）だけにする。
        // モーフの番号は Mesh の頂点と材質の番号なので、Mesh のモーフの表と同じ表でだけ当てる
        return m_morphs != nullptr && m_skeleton != nullptr && !m_skinRows.empty() && mesh.FindMorphs().get() == m_morphs.get() &&
            mesh.FindSkeleton().get() == m_skeleton.get();
    }

    void Animator::ApplyMorphWeight(std::uint32_t morph, float weight) {
        // 同じ重みなら印を立てない（止めている間は、差分を足し直さない）
        if (!m_morphState.SetWeight(morph, weight)) {
            return;
        }
        // 種類で、書き直すもの（頂点の差分か、材質の値か）を決める。グループは子の種類で決める（子にグループは無い）
        auto markKind = [this](ModelMorphKind kind) {
            if (kind == ModelMorphKind::Vertex) {
                m_isMorphDirty = true;
            }
            else if (kind == ModelMorphKind::Material) {
                m_isMaterialMorphDirty = true;
            }
        };
        const std::span<const ModelMorph> table = m_morphs->GetMorphs();
        if (table[morph].m_kind == ModelMorphKind::Group) {
            for (const ModelGroupMorphChild& child : m_morphs->GetGroupChildren(morph)) {
                if (child.m_morph < table.size()) {
                    markKind(table[child.m_morph].m_kind);
                }
            }
            return;
        }
        markKind(table[morph].m_kind);
    }

    void Animator::WriteMorphs() {
        m_isMorphDirty = false;
        if (m_morphs == nullptr || m_morphOffsets == nullptr) {
            return;
        }
        // 列の場所と大きさは変えずに中身だけを書き直し、書き換えたときだけ版を進める（描く側の GPU への写し方は、MorphOffsetStream の注釈）
        if (m_morphState.WriteVertexOffsets(*m_morphs, m_morphOffsets->EditOffsets())) {
            m_morphOffsets->MarkChanged();
        }
    }

    void Animator::UpdateMaterialMorphs() {
        // 当てる条件は、MeshRenderer が頂点モーフの差分を貸す条件と同じ（CanApplyMorphsTo）。MeshRenderer は Submit のたびに探す（覚えない）
        MeshRenderer* renderer = GetGameObject().FindComponent<MeshRenderer>();
        const Mesh* mesh = renderer != nullptr ? renderer->FindMesh() : nullptr;
        if (mesh == nullptr || !CanApplyMorphsTo(*mesh)) {
            // 当てられない間は、元の値に戻す（頂点モーフも描かれないので、材質だけが効く形を作らない）。重みは残るので、印を立てておき、
            // また当てられるようになったら当て直す
            if (m_hasMaterialMorphBases) {
                RestoreMaterialMorphBases();
                m_isMaterialMorphDirty = true;
            }
            return;
        }
        const std::span<const std::shared_ptr<Material>> materials = renderer->GetMaterials();
        // 重みが変わらず、Material も差し替わっていなければ、書き直さない（止めている間に setter を呼ばない）
        if (!m_isMaterialMorphDirty && !HasMaterialMorphTargetChanged(materials)) {
            return;
        }
        ApplyMaterialMorphs(materials);
        m_isMaterialMorphDirty = false;
    }

    void Animator::ApplyMaterialMorphs(std::span<const std::shared_ptr<Material>> materials) {
        m_morphState.ComputeMaterialFactors(*m_morphs, m_materialMorphFactors);
        // 先に、効かなくなった番号と、Material が差し替わった番号の、前の Material を元の値に戻す（並びが入れ替わっても、
        // 次の当てる段で、戻した後の値を元の値として写すように、戻すのを全部先に済ませる）
        for (std::size_t i = 0; i < m_materialMorphBases.size(); ++i) {
            MaterialMorphBase& base = m_materialMorphBases[i];
            const std::shared_ptr<Material> remembered = base.m_material.lock();
            const Material* current = i < materials.size() ? materials[i].get() : nullptr;
            if (remembered != nullptr && (remembered.get() != current || !m_materialMorphFactors[i].m_isActive)) {
                WriteMaterialMorphValues(*remembered, base.m_values);
            }
            if (remembered == nullptr || remembered.get() != current || !m_materialMorphFactors[i].m_isActive) {
                base.m_material.reset();
            }
        }
        // 効く番号の Material に当てる（効き始める Material は、書く前に元の値を写して覚える）。番号が無いか nullptr の材質には当てない
        // （0 番の Material で描かれる番号でも、0 番の Material は 0 番のモーフだけが変える）
        bool hasActive = false;
        for (std::size_t i = 0; i < m_materialMorphBases.size(); ++i) {
            MaterialMorphBase& base = m_materialMorphBases[i];
            const MaterialMorphFactors& factors = m_materialMorphFactors[i];
            base.m_isActive = factors.m_isActive;
            if (!factors.m_isActive) {
                continue;
            }
            hasActive = true;
            if (i >= materials.size() || materials[i] == nullptr) {
                continue;
            }
            Material& material = *materials[i];
            if (base.m_material.expired()) {
                // 同じ Material をほかの番号で覚えていれば、その元の値を写す（1 つの MeshRenderer の 2 つの番号に同じ Material を置いたとき、
                // 前の番号が当てた後の値を元の値にしない。同じ Material の覚えは、どれも当てる前の値になる。書く値は後の番号が勝つ）
                base.m_values = ReadMaterialMorphValues(material);
                for (const MaterialMorphBase& other : m_materialMorphBases) {
                    if (other.m_material.lock().get() == &material) {
                        base.m_values = other.m_values;
                        break;
                    }
                }
                base.m_material = materials[i];
            }
            WriteMaterialMorphValues(material, factors.Apply(base.m_values));
        }
        m_hasMaterialMorphBases = hasActive;
    }

    void Animator::RestoreMaterialMorphBases() {
        // 手放された Material には書かない（weak_ptr。共有していた Game の Material が先に消えても壊れない）
        for (MaterialMorphBase& base : m_materialMorphBases) {
            if (const std::shared_ptr<Material> material = base.m_material.lock()) {
                WriteMaterialMorphValues(*material, base.m_values);
            }
            base.m_material.reset();
            base.m_isActive = false;
        }
        m_hasMaterialMorphBases = false;
    }

    bool Animator::HasMaterialMorphTargetChanged(std::span<const std::shared_ptr<Material>> materials) const {
        for (std::size_t i = 0; i < m_materialMorphBases.size(); ++i) {
            const MaterialMorphBase& base = m_materialMorphBases[i];
            if (!base.m_isActive) {
                continue;
            }
            // 前に Material が無かった番号は、今も無いときだけ同じ（足された Material には、当て直す）
            const Material* current = i < materials.size() ? materials[i].get() : nullptr;
            if (base.m_material.lock().get() != current) {
                return true;
            }
        }
        return false;
    }

    void Animator::SetPhysics(std::shared_ptr<const ModelPhysics> physics) {
        m_physics = std::move(physics);
        // 世界は次の LateUpdate で作り直す（ここでは GetServices() を使わない。付ける前に呼ばれても壊れない）。作り直すときに、前の世界の
        // 物理の結果の行を残さないように計算し直し、作れたら剛体を骨の姿勢へ置き直す
        m_isPhysicsWorldDirty = true;
        m_isPhysicsResetPending = true;
    }

    void Animator::SetSpringBones(std::shared_ptr<const ModelSpringBones> springBones) {
        m_springBones = std::move(springBones);
        m_springBoneSolver.Reset();
        ReportSpringBoneMismatch();
        // 外したときは、次の LateUpdate で揺れものなしで計算し直す（揺れの行列を残さない）
        m_isPoseDirty = true;
    }

    bool Animator::IsSpringBoneActive() const { return m_isSpringBoneEnabled && IsSpringBoneTableMatched(); }

    bool Animator::IsSpringBoneTableMatched() const {
        return m_springBones != nullptr && m_skeleton != nullptr && m_skeleton->GetKind() == ModelSkeletonKind::General &&
            m_springBones->GetBoneCount() == m_skeleton->GetBones().size();
    }

    void Animator::ReportSpringBoneMismatch() const {
        if (m_springBones != nullptr && m_skeleton != nullptr && !IsSpringBoneTableMatched()) {
            ENGINE_LOG_ERROR(std::format("failed: the spring bone table was made for {} bones of a general skeleton, but the skeleton has {} bones ({}); the model does not "
                                         "swing.",
                m_springBones->GetBoneCount(), m_skeleton->GetBones().size(),
                m_skeleton->GetKind() == ModelSkeletonKind::General ? "general" : "PMX"));
        }
    }

    void Animator::SetSpringBoneEnabled(bool isEnabled) {
        if (isEnabled == m_isSpringBoneEnabled) {
            return;
        }
        m_isSpringBoneEnabled = isEnabled;
        // on に戻すときは、今の姿勢から置き直す。off にするときは、揺れの行列を残さないように計算し直す
        m_springBoneSolver.Reset();
        m_isPoseDirty = true;
    }

    void Animator::SetSpringBoneStiffnessScale(float scale) {
        ENGINE_ASSERT(std::isfinite(scale) && scale >= 0.0f, "The spring bone stiffness scale must be finite and zero or more.");
        if (std::isfinite(scale) && scale >= 0.0f) {
            m_springBoneTuning.m_stiffnessScale = scale;
        }
    }

    void Animator::SetSpringBoneGravityScale(float scale) {
        ENGINE_ASSERT(std::isfinite(scale) && scale >= 0.0f, "The spring bone gravity scale must be finite and zero or more.");
        if (std::isfinite(scale) && scale >= 0.0f) {
            m_springBoneTuning.m_gravityScale = scale;
        }
    }

    void Animator::SetSpringBoneDragScale(float scale) {
        ENGINE_ASSERT(std::isfinite(scale) && scale >= 0.0f, "The spring bone drag scale must be finite and zero or more.");
        if (std::isfinite(scale) && scale >= 0.0f) {
            m_springBoneTuning.m_dragScale = scale;
        }
    }

    void Animator::SetBodyColliders(std::shared_ptr<const ModelBodyColliders> colliders) {
        // 前の表で書いた補正はポーズから外す（次の LateUpdate で、新しい表で測り直す）
        if (m_skeleton != nullptr && m_armBodySolver.Restore(*m_skeleton, m_pose)) {
            m_isPoseDirty = true;
        }
        m_armBodySolver.Reset();
        m_bodyColliders = std::move(colliders);
        m_wasArmBodyPushActive = false; // 効くなら、次の LateUpdate で新しい表で測る
    }

    void Animator::SetArmBodyPushMode(ArmBodyPushMode mode) {
        // 効かなくなる向きの切り替えは、次の LateUpdate で補正をポーズから外し、効く向きは、次の LateUpdate で測る（UpdateArmBodyPush）
        m_armBodyPushMode = mode;
    }

    void Animator::SetBodyMargin(float margin) {
        ENGINE_ASSERT(std::isfinite(margin) && margin >= 0.0f, "The body margin must be finite and zero or more.");
        if (std::isfinite(margin) && margin >= 0.0f) {
            m_bodyMargin = margin;
            m_wasArmBodyPushActive = false; // 効いていれば、次の LateUpdate で新しい余白で測り直す
        }
    }

    bool Animator::IsArmBodyPushActive() const {
        if (m_armBodyPushMode == ArmBodyPushMode::Off || m_bodyColliders == nullptr || m_skeleton == nullptr || m_skeleton->GetKind() != ModelSkeletonKind::General ||
            m_bodyColliders->GetBoneCount() != m_skeleton->GetBones().size()) {
            return false;
        }
        if (m_armBodyPushMode == ArmBodyPushMode::Always) {
            return true;
        }
        // 自動: 今のモーション（混ぜている間は前のモーションも）に、人型の骨で移したトラックがあるときだけ
        const auto hasHumanoidTracks = [](const MotionLayer& layer) { return layer.m_clip != nullptr && layer.m_binding.GetHumanoidTrackCount() > 0; };
        return hasHumanoidTracks(m_motion) || (m_crossFade.m_isActive && hasHumanoidTracks(m_crossFadeSource));
    }

    void Animator::UpdateArmBodyPush(float deltaTime) {
        if (m_skeleton == nullptr) {
            return;
        }
        if (!IsArmBodyPushActive()) {
            // 効かなくなったら、前に書いた補正をポーズから外す（モーションが書き直した腕には触らない）
            if (m_armBodySolver.Restore(*m_skeleton, m_pose)) {
                m_isPoseDirty = true;
            }
            m_wasArmBodyPushActive = false;
            return;
        }
        // 効き始めたフレーム（モーションの付け替えなどで、ポーズは変わらないこともある）は必ず測る。その後は、ポーズが変わらず、補正も
        // 残っていなければ、前のフレームの押し出しのまま（止めている間は 0 回）
        const bool hasStarted = !m_wasArmBodyPushActive;
        m_wasArmBodyPushActive = true;
        if (!hasStarted && !m_isPoseDirty && !m_armBodySolver.HasCorrection()) {
            return;
        }
        // 今のポーズの行列で測る。上腕のポーズを書き直したら、後の計算（物理か揺れものか、ポーズが変わったときの計算）で計算し直す
        m_pose.Evaluate(*m_skeleton);
        if (m_armBodySolver.Update(*m_skeleton, *m_bodyColliders, m_pose, deltaTime, m_bodyMargin)) {
            m_isPoseDirty = true;
        }
    }

    void Animator::SetPhysicsEnabled(bool isEnabled) {
        if (isEnabled == m_isPhysicsEnabled) {
            return;
        }
        // 揺らすのをやめるときは、物理の結果の行と GetBoneModelMatrix を残さないように、次の LateUpdate で物理なしで計算し直す
        // （止めている間は、ポーズが変わったときだけ計算するので、印が無いと物理の結果が残る）
        if (!isEnabled && IsPhysicsActive()) {
            m_isPoseDirty = true;
        }
        m_isPhysicsEnabled = isEnabled;
        // 揺らし始めるときは、剛体を今の骨の姿勢へ置き直す（off の間に骨が動いている）
        if (isEnabled) {
            m_isPhysicsResetPending = true;
        }
    }

    void Animator::ResetPhysics() { m_isPhysicsResetPending = true; }

    void Animator::SetPhysicsDampingScale(float scale) {
        const bool isUsable = std::isfinite(scale) && scale >= 0.0f;
        ENGINE_ASSERT(isUsable, "A physics damping scale must be finite and not negative.");
        // 使えない値は、Release でも置かない（剛体の減衰が壊れるため）
        if (!isUsable) {
            return;
        }
        ApplyPhysicsTuningScale(m_physicsTuning.m_dampingScale, scale);
    }

    void Animator::SetPhysicsLinearSpringScale(float scale) {
        const bool isUsable = std::isfinite(scale) && scale >= 0.0f;
        ENGINE_ASSERT(isUsable, "A physics linear spring scale must be finite and not negative.");
        if (!isUsable) {
            return;
        }
        ApplyPhysicsTuningScale(m_physicsTuning.m_linearSpringScale, scale);
    }

    void Animator::SetPhysicsAngularSpringScale(float scale) {
        const bool isUsable = std::isfinite(scale) && scale >= 0.0f;
        ENGINE_ASSERT(isUsable, "A physics angular spring scale must be finite and not negative.");
        if (!isUsable) {
            return;
        }
        ApplyPhysicsTuningScale(m_physicsTuning.m_angularSpringScale, scale);
    }

    void Animator::SetPhysicsRotationLimitScale(float scale) {
        // 1 以上だけを受ける（髪などをよく回すための口なので、1 より小さくして範囲を縮めることはしない）。範囲を広げる向きにだけ掛けるので、0 を含まない
        // 範囲は、0 に近い端がそのままで、遠い端だけが倍率倍になる（ModelPhysicsWorld.cpp の ToJoltLimits）
        const bool isUsable = std::isfinite(scale) && scale >= 1.0f;
        ENGINE_ASSERT(isUsable, "A physics rotation limit scale must be finite and at least 1.");
        if (!isUsable) {
            return;
        }
        ApplyPhysicsTuningScale(m_physicsTuning.m_rotationLimitScale, scale);
    }

    void Animator::ApplyPhysicsTuningScale(float& target, float scale) {
        // 同じ値なら印を立てない（毎フレーム同じ値を置いても、物理の世界を書き替えない）
        if (target == scale) {
            return;
        }
        target = scale;
        // 世界はここでは書き替えず、次の LateUpdate で刻む前に当てる（setter を Update のどこで呼んでも、そのフレームの刻みの全部に同じ値が効く）
        m_isPhysicsTuningDirty = true;
    }

    bool Animator::IsPhysicsActive() const { return m_isPhysicsEnabled && !m_isPhysicsWorldDirty && m_physicsWorld != nullptr && m_physics != nullptr && m_skeleton != nullptr; }

    void Animator::RebuildPhysicsWorld() {
        m_isPhysicsWorldDirty = false;
        // 前の世界で揺らしていた行が残らないように、物理なしか新しい世界で計算し直す
        if (m_physicsWorld != nullptr) {
            m_isPoseDirty = true;
            m_physicsWorld.reset();
        }
        m_physicsStepCount = 0;
        if (m_physics == nullptr) {
            m_physicsWorldState = PhysicsWorldState::None;
            return;
        }
        const std::size_t boneCount = m_skeleton != nullptr ? m_skeleton->GetBones().size() : 0;
        if (m_skeleton == nullptr || boneCount != m_physics->GetBoneCount()) {
            ENGINE_LOG_ERROR(std::format("failed: the physics table was made for {} bones, but the skeleton has {} bones; the model does not swing.", m_physics->GetBoneCount(), boneCount));
            m_physicsWorldState = PhysicsWorldState::BoneCountMismatch;
            return;
        }
        // 物理の表は PMX の骨の表の物だけ（一般の骨の表では、ModelPose の物理の口がアサートに当たる。単位 ① のレビューの C11）
        if (m_skeleton->GetKind() != ModelSkeletonKind::Pmx) {
            ENGINE_LOG_ERROR("failed: the physics table can be used only with a PMX skeleton, but the skeleton is a general one (glTF, VRM or FBX); the model does not swing.");
            m_physicsWorldState = PhysicsWorldState::GeneralSkeleton;
            return;
        }
        // 準備（Jolt のプロセスに 1 回の準備）は Application が持ち、EngineServices で借りる。Jolt の中の static を見て判断しない
        const ModelPhysicsRuntime& runtime = GetServices().GetModelPhysicsRuntime();
        if (!runtime.IsInitialized()) {
            ENGINE_LOG_ERROR("failed: the physics runtime (ModelPhysicsRuntime) is not initialized; the model does not swing.");
            m_physicsWorldState = PhysicsWorldState::RuntimeUnavailable;
            return;
        }
        // 調整の倍率は、今の値で作る（作り直しても、setter で置いた値が残る）
        auto world = std::make_unique<ModelPhysicsWorld>();
        if (!world->Initialize(runtime, *m_physics, *m_skeleton, m_physicsTuning)) {
            // Error は ModelPhysicsWorld::Initialize が出してある
            m_physicsWorldState = PhysicsWorldState::CreationFailed;
            return;
        }
        m_physicsWorld = std::move(world);
        m_physicsWorldState = PhysicsWorldState::Ready;
        m_isPhysicsResetPending = true;
    }

    void Animator::UpdatePhysics(float deltaTime) {
        // 時間の倍率 0（止めた時間）では刻まない。そのフレームにリセットもポーズの変化も無ければ、行は前のまま
        const bool isTimeAdvancing = std::isfinite(deltaTime) && deltaTime > 0.0f;
        if (!isTimeAdvancing && !m_isPhysicsResetPending && !m_isPoseDirty) {
            return;
        }
        // 1. 物理の前の骨（付与と IK も）。骨に付いて動く剛体の目標は、この行列から決まる（MMD と同じ）
        m_pose.EvaluateBeforePhysics(*m_skeleton);
        // 重力は、ワールドの下（−Y）をモデルの空間に移した向き（GameObject を寝かせても、ワールドの下へ落ちる。位置と大きさは使わない）
        const Vector3 gravityDirection = GetTransform().GetWorldRotation().Inverse().Rotate(-Vector3::Up());
        // 2. 剛体を骨の姿勢へ置き直す（シーク、付け替えなど）→ 固定の刻みで回す
        if (m_isPhysicsResetPending) {
            m_physicsWorld->Reset(*m_skeleton, m_pose, gravityDirection);
            m_isPhysicsResetPending = false;
        }
        if (isTimeAdvancing) {
            m_physicsStepCount = m_physicsWorld->Step(*m_skeleton, m_pose, deltaTime, gravityDirection);
        }
        // 3. 物理で動く骨に剛体の絵の姿勢を置き、子孫と付与の先を計算し直す → 物理後変形の骨
        m_pose.ApplyPhysics(*m_skeleton, *m_physics, m_physicsWorld->GetBodyModelMatrices());
        m_pose.EvaluateAfterPhysics(*m_skeleton);
        m_pose.WriteSkinRows(*m_skeleton, m_skinRows);
        m_isPoseDirty = false;
    }

    void Animator::LateUpdate(float deltaTime) {
        // 慣性化の速さのために、前のフレームに置いた姿勢を覚える（InertializeMotion が、この写しと、このフレームに置く姿勢の差を、この deltaTime で割る）
        if (m_skeleton != nullptr) {
            const std::size_t boneCount = m_skinRows.size() / kRowsPerBone;
            m_previousLocalPoses.resize(boneCount);
            for (std::size_t i = 0; i < boneCount; ++i) {
                m_previousLocalPoses[i] = m_pose.GetLocal(static_cast<std::uint32_t>(i));
            }
            m_previousDeltaTime = deltaTime;
        }
        // モーションは、ポーズを計算する前に置く（Update で置いた値を上書きし、そのフレームの行に入る）
        AdvanceMotion(m_motion, deltaTime);
        if (m_crossFade.m_isActive) {
            // 前のモーションも、それまでの速さとループで進める。混ぜの経過は、Time の倍率を掛けた deltaTime（モーションの速さは掛けない。倍率 0 では進まない）
            AdvanceMotion(m_crossFadeSource, deltaTime);
            if (std::isfinite(deltaTime) && deltaTime > 0.0f) {
                m_crossFade.m_elapsedSeconds += deltaTime;
            }
        }
        ApplyMotion();
        // 物理の世界は、setter が立てた印を見てここで作り直す（GetServices() を使う）
        if (m_isPhysicsWorldDirty) {
            RebuildPhysicsWorld();
        }
        // 調整の倍率は、setter が立てた印を見て、刻む前に今の世界へ当てる（剛体は置き直さない。作り直した世界は、作るときに今の倍率を当ててあるので、
        // SetTuning は何もしない）。世界が無ければ、次に作るときに当たる
        if (m_isPhysicsTuningDirty) {
            if (m_physicsWorld != nullptr) {
                m_physicsWorld->SetTuning(m_physicsTuning);
            }
            m_isPhysicsTuningDirty = false;
        }
        // 腕を体から出す（モーションを置いた後、物理と揺れものの前。上腕のポーズを書き直したら、下の計算で計算し直す）
        UpdateArmBodyPush(deltaTime);
        m_physicsStepCount = 0;
        if (IsPhysicsActive()) {
            // 物理で揺らす物は、モーションを止めている間も毎フレーム刻む（揺れが続き、落ち着いていく）
            UpdatePhysics(deltaTime);
        }
        else if (IsSpringBoneActive()) {
            // 揺れもの（VRM の SpringBone。9m3）は、物理と同じく、モーションを止めている間も毎フレーム進める（物を動かすと揺れる）。
            // ポーズを計算し、関節の骨の行列を揺れもので置いてから、行を書く
            m_pose.Evaluate(*m_skeleton);
            m_springBoneSolver.Update(*m_skeleton, *m_springBones, m_pose, GetTransform().GetWorldMatrix(), deltaTime, m_springBoneTuning);
            m_pose.WriteSkinRows(*m_skeleton, m_skinRows);
            m_isPoseDirty = false;
        }
        else if (m_isPoseDirty && m_skeleton != nullptr) {
            // 物理の無い物は、ポーズが変わったときだけ計算する（止めている間は 0 回）。
            // 行の列の大きさは変えずに、中身だけを書き直す（MeshRenderer が RenderItem に貸す場所が変わらない）
            m_pose.Evaluate(*m_skeleton);
            m_pose.WriteSkinRows(*m_skeleton, m_skinRows);
            m_isPoseDirty = false;
        }
        // モーフは、重みが変わったときだけ当てる（骨とは別の印。止めている間は、差分の足し直しも 0 回）
        if (m_isMorphDirty) {
            WriteMorphs();
        }
        // 材質は、重みが変わったときと、覚えがある間（当てる条件が外れたら書き戻し、Material が差し替わったら当て直すため）だけ見る。
        // RenderQueue::Submit は、この後の CollectRender で A を見て列を決めるので、A が 0 から上がる材質も同じフレームに描かれる
        if (m_isMaterialMorphDirty || m_hasMaterialMorphBases) {
            UpdateMaterialMorphs();
        }
    }

    void Animator::OnDestroy() {
        // Animator を取り除くと、材質モーフを当て続ける物が無くなるので、元の値に戻す（MeshRenderer が先に取り除かれていても、
        // Material は weak_ptr で覚えているので、生きていれば戻る）
        RestoreMaterialMorphBases();
    }

#if ENGINE_DEBUG_TOOLS
    void Animator::RefreshDebugRotation(std::uint32_t boneIndex) {
        if (boneIndex != m_debugRotationBone || boneIndex >= m_skinRows.size() / kRowsPerBone) {
            return;
        }
        const Quaternion& current = m_pose.GetLocal(boneIndex).m_rotation;
        if (current == m_debugRotation) {
            return;
        }
        m_debugRotationDegrees = ToEulerDegrees(current);
        m_debugRotation = current;
    }

    void Animator::ResetDebugRotation(std::uint32_t boneIndex) {
        m_debugRotationBone = boneIndex;
        if (boneIndex >= m_skinRows.size() / kRowsPerBone) {
            m_debugRotation = Quaternion::Identity();
            m_debugRotationDegrees = Vector3::Zero();
            return;
        }
        m_debugRotation = m_pose.GetLocal(boneIndex).m_rotation;
        m_debugRotationDegrees = ToEulerDegrees(m_debugRotation);
    }

    Vector3 Animator::GetDebugRotationDegrees(std::uint32_t boneIndex) const {
        const Quaternion& current = m_pose.GetLocal(boneIndex).m_rotation;
        // 覚えがその骨の今の回転のものなら、覚えた度のまま出す（読み直すと、(100, 20, 0) が (80, -160, 180) に飛ぶ）
        if (boneIndex == m_debugRotationBone && current == m_debugRotation) {
            return m_debugRotationDegrees;
        }
        return ToEulerDegrees(current);
    }

    void Animator::OnDebugGui(IDebugGui& gui) {
        const DebugLanguage language = gui.GetLanguage();
        const bool isJapanese = language == DebugLanguage::Japanese;
        const std::size_t boneCount = m_skinRows.size() / kRowsPerBone;
        if (m_skeleton == nullptr || boneCount == 0) {
            gui.ShowText(SelectDebugText(language, "骨: 無し", "Bones: none"));
            if (m_crossFade.m_isActive) {
                ShowCrossFadeDebugText(gui);
            }
            if (m_motion.m_clip != nullptr) {
                ShowMotionDebugGui(gui);
            }
            ShowMorphDebugGui(gui);
            ShowPhysicsDebugGui(gui);
            ShowSpringBoneDebugGui(gui);
            ShowBodyColliderDebugGui(gui);
            return;
        }
        // std::format の書式は定数でないといけないので、言語ごとに書く
        const std::string countText = isJapanese ? std::format("骨: {} 本", boneCount) : std::format("Bones: {}", boneCount);
        gui.ShowText(countText.c_str());
        // 一般の骨の表（glTF、VRM、FBX）は、そのことを 1 行で出す（PMX の骨の表の行は、前のまま）
        const bool isGeneralSkeleton = m_skeleton->GetKind() == ModelSkeletonKind::General;
        if (isGeneralSkeleton) {
            gui.ShowText(SelectDebugText(language, "骨の形: 一般の骨（休みの回転を持つ。回転と移動の欄は、休みの姿勢のモデルの軸）",
                "Bone kind: general (bones have rest rotations; the rotation and translation fields use the model axes of the rest pose)"));
            // 人型の骨の数と、今のモーションを人型の骨で当てたトラックの数（9m7）
            if (const std::size_t humanoidCount = m_skeleton->GetHumanoidBoneCount(); humanoidCount > 0) {
                const std::size_t retargetedCount = m_motion.m_binding.GetHumanoidTrackCount();
                const std::string humanoidText = isJapanese ? std::format("人型の骨: {} / {} 本（モーションを人型で当てたトラック {}、腰の移動 × {:.3f}）", humanoidCount, kHumanoidBoneCount, retargetedCount,
                                                                  m_motion.m_binding.GetHumanoidHipsScale())
                                                            : std::format("Humanoid bones: {} / {} (motion tracks retargeted: {}, hips translation x {:.3f})", humanoidCount, kHumanoidBoneCount,
                                                                  retargetedCount, m_motion.m_binding.GetHumanoidHipsScale());
                gui.ShowText(humanoidText.c_str());
                // 人型の骨の対応の一覧（当たった骨だけ。「人型の骨の名前: 番号 骨の名前」）
                gui.Edit(SelectDebugText(language, "人型の骨の対応を出す###Show humanoid bone map", "Show humanoid bone map"), m_isHumanoidBoneMapVisible);
                if (m_isHumanoidBoneMapVisible) {
                    const std::span<const ModelBone> mapBones = m_skeleton->GetBones();
                    for (std::size_t i = 0; i < kHumanoidBoneCount; ++i) {
                        const HumanoidBone humanoidBone = static_cast<HumanoidBone>(i);
                        if (const std::optional<std::uint32_t> mappedBone = m_skeleton->TryGetHumanoidBoneIndex(humanoidBone); mappedBone.has_value()) {
                            const std::string mapText = std::format("{}: {} {}", GetHumanoidBoneName(humanoidBone), *mappedBone, mapBones[*mappedBone].m_name);
                            gui.ShowText(mapText.c_str());
                        }
                    }
                }
            }
        }
        gui.Edit(SelectDebugText(language, "骨を線で出す###Show bone lines", "Show bone lines"), m_isBoneLineVisible);
        // 混ぜている間は、モーションの欄の前に混ぜの 1 行を出す（混ぜて外す途中は、今のモーションが無いので、この 1 行だけ）
        if (m_crossFade.m_isActive) {
            ShowCrossFadeDebugText(gui);
        }
        if (m_motion.m_clip != nullptr) {
            ShowMotionDebugGui(gui);
        }
        // 表情の欄と物理の欄は、モーションの欄の後、骨を選ぶ欄の前（骨の欄は選んだ骨で長さが変わるので、後に置く）
        ShowMorphDebugGui(gui);
        ShowPhysicsDebugGui(gui);
        ShowSpringBoneDebugGui(gui);
        ShowBodyColliderDebugGui(gui);

        // 骨を選ぶ欄（全部の骨を PMX の番号の順に出す。名前はデータなので訳さない）
        const std::span<const ModelBone> bones = m_skeleton->GetBones();
        std::vector<std::string> choiceTexts;
        choiceTexts.reserve(boneCount);
        for (std::size_t i = 0; i < boneCount; ++i) {
            const std::string& name = bones[i].m_name;
            std::string choiceText = std::format("{}: {}", i, !name.empty() ? name : std::string(SelectDebugText(language, "（名前なし）", "(no name)")));
            // 人型の骨の印のある骨は、人型の骨の名前を後ろに出す（9m7）
            if (const std::string_view humanoidName = GetHumanoidBoneName(bones[i].m_humanoidBone); !humanoidName.empty()) {
                choiceText += std::format(" ({})", humanoidName);
            }
            choiceTexts.push_back(std::move(choiceText));
        }
        std::vector<const char*> choiceItems;
        choiceItems.reserve(boneCount);
        for (const std::string& text : choiceTexts) {
            choiceItems.push_back(text.c_str());
        }
        // 範囲に収めた写しを欄に渡し、メンバと回転の欄の覚えは、欄が true を返したときだけ書き換える（FW12-DBG-003）
        int shownIndex = std::clamp(m_debugSelectedBone, 0, static_cast<int>(boneCount) - 1);
        if (gui.EditChoice(SelectDebugText(language, "骨###Bone", "Bone"), shownIndex, choiceItems)) {
            m_debugSelectedBone = shownIndex;
            ResetDebugRotation(static_cast<std::uint32_t>(shownIndex));
        }

        // 選んだ骨の行
        const std::uint32_t boneIndex = static_cast<std::uint32_t>(shownIndex);
        const ModelBone& bone = bones[boneIndex];
        const bool hasParent = bone.m_parentIndex >= 0 && static_cast<std::size_t>(bone.m_parentIndex) < boneCount;
        const std::string parentText = hasParent ? (isJapanese ? std::format("親: {}", bones[static_cast<std::size_t>(bone.m_parentIndex)].m_name)
                                                               : std::format("Parent: {}", bones[static_cast<std::size_t>(bone.m_parentIndex)].m_name))
                                                 : std::string(SelectDebugText(language, "親: 無し（根）", "Parent: none (root)"));
        gui.ShowText(parentText.c_str());
        // 変形階層は PMX の骨の値（一般の骨は、親が先の順に計算するので出さない）
        if (!isGeneralSkeleton) {
            const std::string layerText = isJapanese ? std::format("変形階層: {}", bone.m_deformLayer) : std::format("Deform layer: {}", bone.m_deformLayer);
            gui.ShowText(layerText.c_str());
        }
        // 付与の骨は、元の骨の回転についてくる（この骨の欄の回転は、付与の後に足される）
        if (bone.m_isInheritRotation && bone.m_inheritSourceIndex >= 0 && static_cast<std::size_t>(bone.m_inheritSourceIndex) < boneCount) {
            const std::string& sourceName = bones[static_cast<std::size_t>(bone.m_inheritSourceIndex)].m_name;
            const std::string inheritText = isJapanese ? std::format("付与: {} × {}", sourceName, bone.m_inheritRatio) : std::format("Inherit: {} x {}", sourceName, bone.m_inheritRatio);
            gui.ShowText(inheritText.c_str());
        }
        ShowIkDebugGui(gui, boneIndex);
        // 回転は覚えている度で出す。欄で直した度は、読み直さずに覚える（公開の SetBoneRotation は覚えを読み直すので通さない）
        Vector3 degrees = GetDebugRotationDegrees(boneIndex);
        if (gui.Edit(SelectDebugText(language, "回転（度）###Rotation (deg)", "Rotation (deg)"), degrees, kRotationDragSpeedDegrees)) {
            const Quaternion rotation = Quaternion::FromEuler(Math::ToRadians(degrees.x), Math::ToRadians(degrees.y), Math::ToRadians(degrees.z));
            if (ApplyBoneRotation(boneIndex, rotation)) {
                m_debugRotationBone = boneIndex;
                m_debugRotation = m_pose.GetLocal(boneIndex).m_rotation;
                m_debugRotationDegrees = degrees;
            }
        }
        // 移動は、PMX の「移動できる」の印のある骨だけに出す
        if (bone.m_isTranslatable) {
            Vector3 translation = m_pose.GetLocal(boneIndex).m_translation;
            if (gui.Edit(SelectDebugText(language, "移動###Translation", "Translation"), translation)) {
                SetBoneTranslation(boneIndex, translation);
            }
        }
        // モーションのキーのある骨は、次の LateUpdate でモーションの値に置き直す（止めている間も）
        if (IsBoneDrivenByMotion(boneIndex)) {
            gui.ShowText(SelectDebugText(language, "この骨はモーションが動かす（欄で直しても、次のフレームに戻る）", "The motion moves this bone (edits return to the motion's value on the next frame)"));
        }
    }

    void Animator::ShowMotionDebugGui(IDebugGui& gui) {
        const DebugLanguage language = gui.GetLanguage();
        const bool isJapanese = language == DebugLanguage::Japanese;
        // 名前とパスはデータなので訳さない
        const std::string& modelName = m_motion.m_clip->GetModelName();
        const std::string shownName = !modelName.empty() ? modelName : std::string(SelectDebugText(language, "（名前なし）", "(no name)"));
        const std::string pathText = PathToUtf8(m_motion.m_clip->GetSourcePath());
        const std::string nameText = isJapanese ? std::format("モーション: {}（{}）", shownName, pathText) : std::format("Motion: {} ({})", shownName, pathText);
        gui.ShowText(nameText.c_str());
        // ファイルの形式と元のキーの刻み（9m7）
        if (const std::string_view formatName = m_motion.m_clip->GetFileFormatName(); !formatName.empty()) {
            std::string formatText = isJapanese ? std::format("形式: {}", formatName) : std::format("Format: {}", formatName);
            if (const float keyRate = m_motion.m_clip->ComputeSourceKeyRate(); keyRate > 0.0f) {
                formatText += isJapanese ? std::format("（元の刻み 約 {:.1f} fps）", keyRate) : std::format(" (source keys about {:.1f} fps)", keyRate);
            }
            gui.ShowText(formatText.c_str());
        }
        const std::size_t trackCount = m_motion.m_clip->GetBoneTrackCount();
        // 長さは、VMD のクリップは整数のフレーム（前のままの文）。小数のフレームのクリップ（glTF、FBX など）は、小数のフレームと秒
        std::string countText;
        if (m_motion.m_clip->GetKind() == MotionClipKind::Sampled) {
            const float durationFrames = m_motion.m_clip->GetDurationFrames();
            countText = isJapanese ? std::format("トラック {}（当たった {}）、キー {}、長さ {:.2f} フレーム（{:.2f} 秒）", trackCount, m_motion.m_boneSamples.size(), m_motion.m_clip->GetKeyCount(), durationFrames, durationFrames / kMotionFramesPerSecond)
                                   : std::format("Tracks: {} ({} matched), keys: {}, length: {:.2f} frames ({:.2f} s)", trackCount, m_motion.m_boneSamples.size(), m_motion.m_clip->GetKeyCount(), durationFrames, durationFrames / kMotionFramesPerSecond);
        }
        else {
            countText = isJapanese ? std::format("トラック {}（当たった {}）、キー {}、長さ {} フレーム", trackCount, m_motion.m_boneSamples.size(), m_motion.m_clip->GetKeyCount(), m_motion.m_clip->GetLastFrame())
                                   : std::format("Tracks: {} ({} matched), keys: {}, length: {} frames", trackCount, m_motion.m_boneSamples.size(), m_motion.m_clip->GetKeyCount(), m_motion.m_clip->GetLastFrame());
        }
        gui.ShowText(countText.c_str());
        if (const std::size_t unmatchedCount = m_motion.m_binding.GetUnmatchedTrackCount(); unmatchedCount > 0) {
            const std::string names = JoinNameSamples(m_motion.m_binding.GetUnmatchedNameSamples(), unmatchedCount);
            const std::string unmatchedText = isJapanese ? std::format("骨に無い名前: {}（キー {}）: {}", unmatchedCount, m_motion.m_binding.GetUnmatchedKeyCount(), names)
                                                         : std::format("Not in the skeleton: {} ({} keys): {}", unmatchedCount, m_motion.m_binding.GetUnmatchedKeyCount(), names);
            gui.ShowText(unmatchedText.c_str());
        }
        // IK の on/off のトラック（表示/IK の節）は、あるときだけ出す
        if (const std::size_t ikTrackCount = m_motion.m_clip->GetIkTracks().size(); ikTrackCount > 0) {
            const std::string ikText = isJapanese ? std::format("IK の on/off: {}（当たった {}）", ikTrackCount, m_motion.m_ikSamples.size())
                                                  : std::format("IK on/off: {} ({} matched)", ikTrackCount, m_motion.m_ikSamples.size());
            gui.ShowText(ikText.c_str());
        }
        // モーフのトラック（モーフの節）も、あるときだけ出す（モーフの表が無い間は、どれも当たらない）
        if (const std::size_t morphTrackCount = m_motion.m_clip->GetMorphTrackCount(); morphTrackCount > 0) {
            const std::string morphText = isJapanese ? std::format("モーフのトラック: {}（当たった {}）", morphTrackCount, m_motion.m_morphSamples.size())
                                                     : std::format("Morph tracks: {} ({} matched)", morphTrackCount, m_motion.m_morphSamples.size());
            gui.ShowText(morphText.c_str());
            if (const std::size_t unmatchedCount = m_motion.m_morphBinding.GetUnmatchedTrackCount(); unmatchedCount > 0) {
                const std::string names = JoinNameSamples(m_motion.m_morphBinding.GetUnmatchedNameSamples(), unmatchedCount);
                const std::string unmatchedText = isJapanese ? std::format("モーフに無い名前: {}（キー {}）: {}", unmatchedCount, m_motion.m_morphBinding.GetUnmatchedKeyCount(), names)
                                                             : std::format("Not in the morphs: {} ({} keys): {}", unmatchedCount, m_motion.m_morphBinding.GetUnmatchedKeyCount(), names);
                gui.ShowText(unmatchedText.c_str());
            }
        }

        // 写しを欄に渡し、欄が true を返したときだけ、公開の関数で状態を変える（FW12-DBG-003）
        bool isPlaying = m_motion.m_isPlaying;
        if (gui.Edit(SelectDebugText(language, "再生する###Play motion", "Play motion"), isPlaying)) {
            if (isPlaying) {
                PlayMotion();
            }
            else {
                PauseMotion();
            }
        }
        // 最後のフレームが 0 なら、min と max が同じなので範囲は付かない
        float frame = m_motion.m_frame;
        if (gui.Edit(SelectDebugText(language, "フレーム###Frame", "Frame"), frame, kMotionFrameDragSpeed, 0.0f, m_motion.m_clip->GetDurationFrames())) {
            SetMotionFrame(frame);
        }
        // ループと速さは欄の表（Describe）が出す（エンジン化の E1）
    }

    void Animator::ShowCrossFadeDebugText(IDebugGui& gui) const {
        const DebugLanguage language = gui.GetLanguage();
        // ファイルの名前はデータなので訳さない
        const auto fileName = [](const MotionLayer& layer) { return PathToUtf8(layer.m_clip->GetSourcePath().filename()); };
        const std::string source =
            m_crossFadeSource.m_clip != nullptr ? fileName(m_crossFadeSource) : std::string(SelectDebugText(language, "混ぜ始めの姿勢", "the pose at the start"));
        const std::string next = m_motion.m_clip != nullptr ? fileName(m_motion) : std::string(SelectDebugText(language, "なし", "none"));
        const float weight = GetMotionCrossFadeWeight();
        if (m_crossFade.m_isInertial) {
            // 慣性化: 差の残る骨の数と、残る角度の最大（度）
            std::size_t remainingCount = 0;
            float maxAngle = 0.0f;
            for (const InertialBoneOffset& offset : m_crossFade.m_inertialOffsets) {
                const float angle = EvaluateInertialCurve(offset.m_rotation, m_crossFade.m_elapsedSeconds);
                const float length = EvaluateInertialCurve(offset.m_translation, m_crossFade.m_elapsedSeconds);
                remainingCount += angle > 0.0f || length > 0.0f ? 1 : 0;
                maxAngle = std::max(maxAngle, angle);
            }
            const float maxDegrees = Math::ToDegrees(maxAngle);
            const std::string text = language == DebugLanguage::Japanese
                ? std::format("慣性化: {} → {}、{:.2f} / {:.2f} 秒、差の残る骨 {} / {}、最大 {:.1f} 度", source, next, m_crossFade.m_elapsedSeconds,
                      m_crossFade.m_durationSeconds, remainingCount, m_crossFade.m_inertialOffsets.size(), maxDegrees)
                : std::format("Inertialization: {} -> {}, {:.2f} / {:.2f} s, bones with an offset {} / {}, max {:.1f} deg", source, next, m_crossFade.m_elapsedSeconds,
                      m_crossFade.m_durationSeconds, remainingCount, m_crossFade.m_inertialOffsets.size(), maxDegrees);
            gui.ShowText(text.c_str());
            return;
        }
        const std::string text = language == DebugLanguage::Japanese
            ? std::format("混ぜ: {} → {}、重み {:.2f}（{:.2f} / {:.2f} 秒）", source, next, weight, m_crossFade.m_elapsedSeconds, m_crossFade.m_durationSeconds)
            : std::format("Cross-fade: {} -> {}, weight {:.2f} ({:.2f} / {:.2f} s)", source, next, weight, m_crossFade.m_elapsedSeconds, m_crossFade.m_durationSeconds);
        gui.ShowText(text.c_str());
    }

    bool Animator::HasCrossFadeTarget(std::span<const CrossFadeTarget> targets, std::uint32_t index) {
        return std::ranges::any_of(targets, [index](const CrossFadeTarget& target) { return target.m_index == index; });
    }

    bool Animator::IsBoneDrivenByMotion(std::uint32_t boneIndex) const { return m_motion.m_binding.IsBoneDriven(boneIndex) || HasCrossFadeTarget(m_crossFade.m_bones, boneIndex); }

    bool Animator::IsIkDrivenByMotion(std::uint32_t boneIndex) const { return m_motion.m_binding.IsIkDriven(boneIndex) || HasCrossFadeTarget(m_crossFade.m_iks, boneIndex); }

    bool Animator::IsMorphDrivenByMotion(std::uint32_t morph) const { return m_motion.m_morphBinding.IsMorphDriven(morph) || HasCrossFadeTarget(m_crossFade.m_morphs, morph); }

    void Animator::ShowMorphDebugGui(IDebugGui& gui) {
        if (m_morphs == nullptr) {
            return;
        }
        const DebugLanguage language = gui.GetLanguage();
        const bool isJapanese = language == DebugLanguage::Japanese;
        const std::span<const ModelMorph> morphs = m_morphs->GetMorphs();
        const std::span<const std::uint32_t> expressionOrder = m_morphs->GetExpressionOrder();
        // 欄に出すのは、表情の並びのうち当てる種類（頂点、材質、グループ）だけ（表示枠には当てない種類も並ぶことがあり、どの枠にも無いモーフは並ばない）
        const std::size_t fieldCount = static_cast<std::size_t>(std::ranges::count_if(expressionOrder, [&morphs](std::uint32_t morph) { return IsSupportedMorphKind(morphs[morph].m_kind); }));
        std::string countText = isJapanese ? std::format("モーフ: {} 個", morphs.size()) : std::format("Morphs: {}", morphs.size());
        if (fieldCount != morphs.size()) {
            countText += isJapanese ? std::format("（欄に出すのは {} 個）", fieldCount) : std::format(" ({} shown)", fieldCount);
        }
        gui.ShowText(countText.c_str());
        for (const std::uint32_t morph : expressionOrder) {
            const ModelMorph& entry = morphs[morph];
            if (!IsSupportedMorphKind(entry.m_kind)) {
                continue;
            }
            // 名前はデータなので訳さない。同じ名前と空の名前があり得るので、### の後ろの番号で ID を分ける（ID は言語で変わらない）
            const std::string shownName = !entry.m_name.empty() ? entry.m_name : std::string(SelectDebugText(language, "（名前なし）", "(no name)"));
            const std::string label = std::format("{}###Morph {}", shownName, morph);
            // 写しを欄に渡し、欄が true を返したときだけ、公開の関数で重みを置く（FW12-DBG-003）
            float weight = m_morphState.GetWeight(morph);
            if (gui.Edit(label.c_str(), weight, kMorphWeightDragSpeed, 0.0f, kMaxDebugMorphWeight)) {
                SetMorphWeight(morph, weight);
            }
            // モーションがキーで動かすモーフは、次の LateUpdate でモーションの重みに置き直す（止めている間も）
            if (IsMorphDrivenByMotion(morph)) {
                gui.ShowText(SelectDebugText(language, "このモーフはモーションが動かす（欄で直しても、次のフレームに戻る）",
                    "The motion moves this morph (edits return to the motion's value on the next frame)"));
            }
        }
    }

    void Animator::ShowSpringBoneDebugGui(IDebugGui& gui) {
        if (m_springBones == nullptr) {
            return;
        }
        const DebugLanguage language = gui.GetLanguage();
        const bool isJapanese = language == DebugLanguage::Japanese;
        // 揺らすかと調整の倍率は、欄の表（Describe）が出す（エンジン化の E1）
        gui.Edit(SelectDebugText(language, "揺れものの関節と当たりを線で出す###Show spring bone lines", "Show spring bone lines"), m_isSpringBoneLineVisible);
        const std::string_view stateText = IsSpringBoneActive() ? (isJapanese ? "揺らしている" : "swinging")
                                                                : (isJapanese ? "揺らしていない" : "not swinging");
        const std::string countText = isJapanese
            ? std::format("揺れもの（VRM の SpringBone）: 鎖 {}、関節 {}、当たり {}、{}", m_springBones->GetChains().size(), m_springBones->GetJoints().size(),
                  m_springBones->GetColliders().size(), stateText)
            : std::format("Spring bones (VRM): chains {}, joints {}, colliders {}, {}", m_springBones->GetChains().size(), m_springBones->GetJoints().size(),
                  m_springBones->GetColliders().size(), stateText);
        gui.ShowText(countText.c_str());
    }

    void Animator::ShowBodyColliderDebugGui(IDebugGui& gui) {
        if (m_bodyColliders == nullptr) {
            return;
        }
        const DebugLanguage language = gui.GetLanguage();
        const bool isJapanese = language == DebugLanguage::Japanese;
        // 効く時と余白と補正の角度は、欄の表（Describe）が出す
        gui.Edit(SelectDebugText(language, "体の当たりを線で出す###Show body collider lines", "Show body collider lines"), m_isBodyColliderLineVisible);
        std::size_t armCount = 0;
        for (std::size_t side = 0; side < static_cast<std::size_t>(BodyArmSide::Count); ++side) {
            armCount += m_bodyColliders->FindArm(static_cast<BodyArmSide>(side)) != nullptr ? 1 : 0;
        }
        const std::string_view stateText = IsArmBodyPushActive() ? (isJapanese ? "押し出している" : "pushing") : (isJapanese ? "押し出していない" : "not pushing");
        const std::string countText = isJapanese
            ? std::format("体の当たり: 胴 {}、出っ張り {}、腕 {}、{}", m_bodyColliders->GetCapsules().size(), m_bodyColliders->GetSpheres().size(), armCount, stateText)
            : std::format("Body colliders: torso {}, bulges {}, arms {}, {}", m_bodyColliders->GetCapsules().size(), m_bodyColliders->GetSpheres().size(), armCount, stateText);
        gui.ShowText(countText.c_str());
    }

    void Animator::ShowPhysicsDebugGui(IDebugGui& gui) {
        if (m_physics == nullptr) {
            return;
        }
        const DebugLanguage language = gui.GetLanguage();
        const bool isJapanese = language == DebugLanguage::Japanese;
        // 物理で揺らすかと調整の倍率は、欄の表（Describe）が出す（エンジン化の E1）
        gui.Edit(SelectDebugText(language, "剛体を線で出す###Show rigid body lines", "Show rigid body lines"), m_isRigidBodyLineVisible);

        // 剛体の数（演算ごとと、溶接した数）、ジョイントの数、前のフレームの刻みの数（揺らしていなければ、その理由）
        std::size_t followBoneCount = 0;
        std::size_t physicsCount = 0;
        std::size_t physicsWithBonePositionCount = 0;
        for (const ModelRigidBody& body : m_physics->GetRigidBodies()) {
            followBoneCount += body.m_mode == ModelRigidBodyMode::FollowBone ? 1 : 0;
            physicsCount += body.m_mode == ModelRigidBodyMode::Physics ? 1 : 0;
            physicsWithBonePositionCount += body.m_mode == ModelRigidBodyMode::PhysicsWithBonePosition ? 1 : 0;
        }
        std::string stateText;
        if (IsPhysicsActive()) {
            stateText = isJapanese ? std::format("刻み {}", m_physicsStepCount) : std::format("steps {}", m_physicsStepCount);
        }
        else {
            const std::size_t boneCount = m_skeleton != nullptr ? m_skeleton->GetBones().size() : 0;
            std::string reason;
            if (m_isPhysicsWorldDirty) {
                reason = SelectDebugText(language, "次のフレームで物理の世界を作る", "the physics world is made on the next frame");
            }
            else if (m_physicsWorldState == PhysicsWorldState::BoneCountMismatch) {
                reason = isJapanese ? std::format("骨の数が違う: 骨の表 {}、物理の表 {}", boneCount, m_physics->GetBoneCount())
                                    : std::format("bone counts differ: skeleton {}, physics table {}", boneCount, m_physics->GetBoneCount());
            }
            else if (m_physicsWorldState == PhysicsWorldState::GeneralSkeleton) {
                reason = SelectDebugText(language, "一般の骨の表（物理は PMX の骨の表だけ）", "a general skeleton (physics is only for PMX skeletons)");
            }
            else if (m_physicsWorldState == PhysicsWorldState::RuntimeUnavailable) {
                reason = SelectDebugText(language, "物理の準備が無い", "no physics runtime");
            }
            else if (m_physicsWorldState == PhysicsWorldState::CreationFailed) {
                reason = SelectDebugText(language, "物理の世界を作れなかった", "the physics world could not be made");
            }
            else {
                reason = "off";
            }
            stateText = isJapanese ? std::format("揺らしていない（{}）", reason) : std::format("not simulated ({})", reason);
        }
        // 物理で動く演算（物理、物理と骨の位置）の剛体のうち、固定のジョイントの鎖で骨に付けた（溶接した）数。今の表で作った世界があり、1 つ以上のときだけ出す
        const std::size_t weldedCount = !m_isPhysicsWorldDirty && m_physicsWorld != nullptr ? m_physicsWorld->GetWeldedBodyCount() : 0;
        std::string weldedText;
        if (weldedCount > 0) {
            weldedText = isJapanese ? std::format("。うち固定でつないで骨に付けた {}", weldedCount) : std::format("; {} of them welded to bones by fixed joints", weldedCount);
        }
        const std::size_t jointCount = m_physics->GetJoints().size();
        const std::string countText = isJapanese
            ? std::format("剛体 {}（骨に付いて動く {}、物理 {}、物理と骨の位置 {}{}）、ジョイント {}、{}", m_physics->GetRigidBodies().size(), followBoneCount, physicsCount,
                  physicsWithBonePositionCount, weldedText, jointCount, stateText)
            : std::format("Rigid bodies {} (follow bone {}, physics {}, physics with bone position {}{}), joints {}, {}", m_physics->GetRigidBodies().size(), followBoneCount,
                  physicsCount, physicsWithBonePositionCount, weldedText, jointCount, stateText);
        gui.ShowText(countText.c_str());
    }

    void Animator::ShowIkDebugGui(IDebugGui& gui, std::uint32_t boneIndex) {
        const DebugLanguage language = gui.GetLanguage();
        const bool isJapanese = language == DebugLanguage::Japanese;
        const std::span<const ModelBone> bones = m_skeleton->GetBones();
        const ModelBone& bone = bones[boneIndex];
        // 骨の名前はデータなので訳さない
        auto formatBone = [&](std::uint32_t index) {
            const std::string& name = bones[index].m_name;
            return std::format("{}: {}", index, !name.empty() ? name : std::string(SelectDebugText(language, "（名前なし）", "(no name)")));
        };
        if (const ModelIkChain* chain = m_skeleton->FindIkChain(boneIndex)) {
            // 回数は PMX の値を出し、上限より多ければ、そこで止めることを添える
            const std::int32_t fileLoopCount = bone.m_ik ? bone.m_ik->m_loopCount : chain->m_loopCount;
            const std::string loopText = fileLoopCount > kMaxIkIterations
                ? (isJapanese ? std::format("{}（{} で止める）", fileLoopCount, kMaxIkIterations) : std::format("{} (stops at {})", fileLoopCount, kMaxIkIterations))
                : std::to_string(fileLoopCount);
            const float unitAngleDegrees = Math::ToDegrees(chain->m_unitAngle);
            const std::string ikText = isJapanese ? std::format("IK: ターゲット {}、回数 {}、単位角 {:.1f}°", formatBone(chain->m_targetIndex), loopText, unitAngleDegrees)
                                                  : std::format("IK: target {}, iterations {}, unit angle {:.1f}°", formatBone(chain->m_targetIndex), loopText, unitAngleDegrees);
            gui.ShowText(ikText.c_str());
            for (const ModelIkChainLink& link : chain->m_links) {
                std::string limitText;
                if (link.m_kind == ModelIkLinkKind::Plane) {
                    const char axisName = "XYZ"[link.m_planeAxis];
                    const float lower = Math::ToDegrees(GetAxisComponent(link.m_lowerLimit, link.m_planeAxis));
                    const float upper = Math::ToDegrees(GetAxisComponent(link.m_upperLimit, link.m_planeAxis));
                    limitText = isJapanese ? std::format("{} {:.1f}°〜{:.1f}°。ひざの平面", axisName, lower, upper) : std::format("{} {:.1f}° to {:.1f}°, knee plane", axisName, lower, upper);
                }
                else if (link.m_kind == ModelIkLinkKind::Fixed) {
                    limitText = SelectDebugText(language, "固定。回さない", "fixed; not rotated");
                }
                else if (link.m_lowerLimit == Vector3::Zero() && link.m_upperLimit == Vector3::Zero()) {
                    limitText = SelectDebugText(language, "制限なし", "no limit");
                }
                else {
                    // 制限なしの回し方で、制限の値を持つのは、2 つ以上の軸に制限があるリンクだけ
                    limitText = SelectDebugText(language, "2 軸以上の制限。制限なしとして解く", "limits on 2 or more axes; solved without limits");
                }
                const std::string linkText = isJapanese ? std::format("リンク {}（{}）", formatBone(link.m_boneIndex), limitText) : std::format("Link {} ({})", formatBone(link.m_boneIndex), limitText);
                gui.ShowText(linkText.c_str());
            }
            // 写しを欄に渡し、欄が true を返したときだけ、公開の関数で状態を変える（FW12-DBG-003）
            bool isIkEnabled = m_pose.IsIkEnabled(boneIndex);
            if (gui.Edit(SelectDebugText(language, "IK を解く###Solve IK", "Solve IK"), isIkEnabled)) {
                SetIkEnabled(boneIndex, isIkEnabled);
            }
            // 表示/IK のキーのある IK の骨は、次の LateUpdate でモーションの on/off に置き直す（止めている間も）
            if (IsIkDrivenByMotion(boneIndex)) {
                gui.ShowText(SelectDebugText(language, "この IK の on/off はモーションが決める（欄で直しても、次のフレームに戻る）",
                    "The motion decides whether this IK is solved (edits return to the motion's value on the next frame)"));
            }
            // 前の LateUpdate の計算の結果（届かない目標は、残りの距離で分かる）
            if (const IkSolveResult* result = m_pose.FindIkSolveResult(boneIndex)) {
                std::string resultText;
                if (m_pose.IsIkEnabled(boneIndex)) {
                    const float millimeters = result->m_remainingDistance * 1000.0f;
                    resultText = isJapanese ? std::format("前の計算: {} 回、残り {:.1f} mm", result->m_iterationCount, millimeters)
                                            : std::format("Last solve: {} iterations, {:.1f} mm left", result->m_iterationCount, millimeters);
                }
                else {
                    const float centimeters = result->m_remainingDistance * 100.0f;
                    resultText = isJapanese ? std::format("IK は off（ターゲットとの距離 {:.1f} cm）", centimeters) : std::format("IK is off (distance to the target: {:.1f} cm)", centimeters);
                }
                gui.ShowText(resultText.c_str());
            }
        }
        else if (bone.m_isIk) {
            gui.ShowText(SelectDebugText(language, "IK の印はあるが、データが使えないので解かない（読み込みの Warn を見る）",
                "The bone is marked as IK, but its data is unusable, so it is not solved (see the Warn when loading)"));
        }

        // on の IK のリンクなら、欄の回転が IK の解き始めにしか効かないことを出す（インスペクターでひざを回しても、ほとんど動かない理由）
        std::string ikNames;
        for (std::size_t i = 0; i < bones.size(); ++i) {
            const std::uint32_t ikBoneIndex = static_cast<std::uint32_t>(i);
            const ModelIkChain* chain = m_skeleton->FindIkChain(ikBoneIndex);
            if (chain == nullptr || !m_pose.IsIkEnabled(ikBoneIndex) ||
                std::ranges::none_of(chain->m_links, [boneIndex](const ModelIkChainLink& link) { return link.m_boneIndex == boneIndex; })) {
                continue;
            }
            const std::string& name = bones[i].m_name;
            ikNames += (ikNames.empty() ? "" : (isJapanese ? "、" : ", ")) + (!name.empty() ? name : std::to_string(i));
        }
        if (!ikNames.empty()) {
            const std::string linkText = isJapanese
                ? std::format("IK のリンク（{}）。IK が解いている間、ひざの平面のリンクは、欄の回転が最初の 1 回の向きにだけ効き（ひざの角度は 0 から解く）、ほかのリンクは欄の回転から解き始める", ikNames)
                : std::format("IK link ({}). While the IK solves, a knee-plane link's rotation in the field only sets the direction of the first step (the knee angle is solved from 0); "
                              "other links start solving from the field's rotation",
                      ikNames);
            gui.ShowText(linkText.c_str());
        }
    }

    DebugCode Animator::BuildDebugCode() const {
        DebugCode code;
        const std::size_t boneCount = m_skinRows.size() / kRowsPerBone;
        // モーションの設定は貼れば効く行、時刻と再生の状態はその瞬間の行にする（BoneSwing と同じく、既定の値でも出す）。
        // モーションは AssetManager から読むので、付ける文はコメントで出す
        if (m_motion.m_clip != nullptr) {
            code.m_snapshotCalls = { "SetMotionFrame(" + ToCodeLiteral(m_motion.m_frame) + ")", m_motion.m_isPlaying ? "PlayMotion()" : "PauseMotion()" };
        }
        // モーションが動かす骨と IK の数（混ぜて外す途中は今のモーションが無いが、混ぜている物はモーションが動かす物として数える）
        const bool isMotionDriving = m_motion.m_clip != nullptr || m_crossFade.m_isActive;
        if (isMotionDriving) {
            std::size_t drivenBoneCount = 0;
            std::size_t drivenIkCount = 0;
            for (std::size_t i = 0; i < boneCount; ++i) {
                drivenBoneCount += IsBoneDrivenByMotion(static_cast<std::uint32_t>(i)) ? 1 : 0;
                drivenIkCount += IsIkDrivenByMotion(static_cast<std::uint32_t>(i)) ? 1 : 0;
            }
            code.m_comments.push_back("モーションが動かす骨 " + std::to_string(drivenBoneCount) + " 本は出さない");
            if (drivenIkCount > 0) {
                code.m_comments.push_back("モーションが on/off を決める IK " + std::to_string(drivenIkCount) + " 本の SetIkEnabled は出さない");
            }
        }
        // 混ぜている途中は、そのことを書く（前のモーションは出さない。混ぜている骨・IK・モーフは、モーションが動かす物として行を出さない）
        if (m_crossFade.m_isActive) {
            code.m_comments.push_back(std::format("モーションを混ぜている途中（重み {:.2f}。前のモーションと、混ぜている骨・IK・モーフの行は出さない）", GetMotionCrossFadeWeight()));
        }
        // ループと速さ、物理で揺らすかと調整の倍率のセッターの呼び出しは、欄の表（Describe）から作る（エンジン化の E1 ④）
        if (m_skeleton == nullptr || boneCount == 0) {
            code.m_comments.push_back("骨の表なし");
            AppendMorphDebugCode(code);
            return code;
        }
        // 名前で骨を引く if の形は、受け手（<変数名>.GetComponent<Engine::Animator>().）の後に続けて書けないので、
        // Animator の参照を animator とした文にして、コメントで出す
        const std::span<const ModelBone> bones = m_skeleton->GetBones();
        bool hasBoneLine = false;
        for (std::size_t i = 0; i < boneCount; ++i) {
            const std::uint32_t boneIndex = static_cast<std::uint32_t>(i);
            // モーションが動かす骨は出さない（貼っても、次のフレームでモーションの値に置き直される）
            if (IsBoneDrivenByMotion(boneIndex)) {
                continue;
            }
            const BoneLocalPose& pose = m_pose.GetLocal(boneIndex);
            const bool hasRotation = !IsIdentityRotation(pose.m_rotation);
            const bool hasTranslation = !(pose.m_translation == Vector3::Zero());
            if (!hasRotation && !hasTranslation) {
                continue;
            }
            const std::string& name = bones[i].m_name;
            const bool isNamed = IsLiteralSafeName(name) && m_skeleton->TryGetBoneIndex(name) == std::optional<std::uint32_t>(boneIndex);
            const std::string bone = isNamed ? std::string("*bone") : std::to_string(i);
            std::string calls;
            if (hasRotation) {
                const Vector3 degrees = GetDebugRotationDegrees(boneIndex);
                calls += "animator.SetBoneRotation(" + bone + ", Engine::Quaternion::FromEuler(" + ToDegreeCodeLiteral(degrees.x) + ", " + ToDegreeCodeLiteral(degrees.y) + ", " +
                    ToDegreeCodeLiteral(degrees.z) + "));";
            }
            if (hasTranslation) {
                calls += std::string(calls.empty() ? "" : " ") + "animator.SetBoneTranslation(" + bone + ", " + ToCodeLiteral(pose.m_translation) + ");";
            }
            if (isNamed) {
                code.m_comments.push_back("if (const std::optional<std::uint32_t> bone = animator.TryGetBoneIndex(\"" + name + "\")) { " + calls + " }");
            }
            else {
                // 名前で引くと別の骨になるか、名前を文字列にできない骨は、番号で呼ぶ（同じモデルでだけ使える）
                code.m_comments.push_back(calls + " // 骨 " + std::to_string(i) + " は名前で引けないので、番号で呼ぶ");
            }
            hasBoneLine = true;
        }
        if (!hasBoneLine) {
            code.m_comments.push_back(isMotionDriving ? "モーションが動かさない骨は全部、休みの姿勢" : "骨は全部、休みの姿勢");
        }
        // off の IK は、骨の行とは別に出す（骨の行は、モーションの骨のキーで動く骨を飛ばすが、IK の on/off は骨のキーでは決まらない。
        // ポーズが休みの姿勢でも出す）。モーションが on/off を決める IK の骨は出さない（貼っても、次のフレームでモーションの値に置き直される）
        for (std::size_t i = 0; i < boneCount; ++i) {
            const std::uint32_t boneIndex = static_cast<std::uint32_t>(i);
            if (m_skeleton->FindIkChain(boneIndex) == nullptr || m_pose.IsIkEnabled(boneIndex) || IsIkDrivenByMotion(boneIndex)) {
                continue;
            }
            const std::string& name = bones[i].m_name;
            const bool isNamed = IsLiteralSafeName(name) && m_skeleton->TryGetBoneIndex(name) == std::optional<std::uint32_t>(boneIndex);
            const std::string call = "animator.SetIkEnabled(" + (isNamed ? std::string("*bone") : std::to_string(i)) + ", false);";
            if (isNamed) {
                code.m_comments.push_back("if (const std::optional<std::uint32_t> bone = animator.TryGetBoneIndex(\"" + name + "\")) { " + call + " }");
            }
            else {
                code.m_comments.push_back(call + " // 骨 " + std::to_string(i) + " は名前で引けないので、番号で呼ぶ");
            }
        }
        AppendMorphDebugCode(code);
        return code;
    }

    void Animator::AppendMorphDebugCode(DebugCode& code) const {
        if (m_morphs == nullptr) {
            return;
        }
        const std::span<const ModelMorph> morphs = m_morphs->GetMorphs();
        // モーションが動かすモーフは出さない（貼っても、次のフレームでモーションの値に置き直される）。その数をコメントに書く（混ぜて外す途中も、
        // 混ぜているモーフは動かす物として数える）
        const bool isMotionDriving = m_motion.m_clip != nullptr || m_crossFade.m_isActive;
        if (isMotionDriving) {
            std::size_t drivenMorphCount = 0;
            for (std::size_t i = 0; i < morphs.size(); ++i) {
                drivenMorphCount += IsMorphDrivenByMotion(static_cast<std::uint32_t>(i)) ? 1 : 0;
            }
            code.m_comments.push_back("モーションが動かすモーフ " + std::to_string(drivenMorphCount) + " 個は出さない");
        }
        // 材質モーフが効いている材質は、MeshRenderer のコピーの色が、モーフを当てた後の値になる（貼ると、元の値の代わりにその値が入る）
        const auto isAppliedBase = [](const MaterialMorphBase& base) { return base.m_isActive && !base.m_material.expired(); };
        const std::size_t activeMaterialCount = static_cast<std::size_t>(std::ranges::count_if(m_materialMorphBases, isAppliedBase));
        if (activeMaterialCount > 0) {
            code.m_comments.push_back("材質モーフが効いている材質 " + std::to_string(activeMaterialCount) +
                " 個（MeshRenderer のコピーの基本色、輪郭線の色、輪郭線の太さは、モーフを当てた後の値）");
        }
        // 名前でモーフを引く if の形は、受け手の後に続けて書けないので、骨の行と同じく、Animator の参照を animator とした文にしてコメントで出す
        bool hasMorphLine = false;
        for (std::size_t i = 0; i < morphs.size(); ++i) {
            const std::uint32_t morph = static_cast<std::uint32_t>(i);
            const float weight = m_morphState.GetWeight(morph);
            if (weight == 0.0f || IsMorphDrivenByMotion(morph)) {
                continue;
            }
            const std::string& name = morphs[i].m_name;
            const bool isNamed = IsLiteralSafeName(name) && m_morphs->TryGetMorphIndex(name) == std::optional<std::uint32_t>(morph);
            const std::string call = "animator.SetMorphWeight(" + (isNamed ? std::string("*morph") : std::to_string(i)) + ", " + ToCodeLiteral(weight) + ");";
            if (isNamed) {
                code.m_comments.push_back("if (const std::optional<std::uint32_t> morph = animator.TryGetMorphIndex(\"" + name + "\")) { " + call + " }");
            }
            else {
                // 名前で引くと別のモーフになるか、名前を文字列にできないモーフは、番号で呼ぶ（同じモデルでだけ使える）
                code.m_comments.push_back(call + " // モーフ " + std::to_string(i) + " は名前で引けないので、番号で呼ぶ");
            }
            hasMorphLine = true;
        }
        if (!hasMorphLine) {
            code.m_comments.push_back(isMotionDriving ? "モーションが動かさないモーフの重みは全部 0" : "モーフの重みは全部 0");
        }
    }

    void Animator::OnDebugDraw(DebugDraw& draw) const {
        if (m_isRigidBodyLineVisible && m_physics != nullptr) {
            DrawRigidBodies(draw);
        }
        if (m_isSpringBoneLineVisible && m_springBones != nullptr) {
            DrawSpringBones(draw);
        }
        if (m_isBodyColliderLineVisible && m_bodyColliders != nullptr) {
            DrawBodyColliders(draw);
        }
        const std::size_t boneCount = m_skinRows.size() / kRowsPerBone;
        if (!m_isBoneLineVisible || m_skeleton == nullptr || boneCount == 0) {
            return;
        }
        // 骨の位置は、モデルの空間の行列の平行移動を、GameObject のワールド行列で移したもの
        const Matrix& world = GetTransform().GetWorldMatrix();
        const std::span<const ModelBone> bones = m_skeleton->GetBones();
        for (std::size_t i = 0; i < boneCount; ++i) {
            const std::int32_t parentIndex = bones[i].m_parentIndex;
            if (parentIndex < 0 || static_cast<std::size_t>(parentIndex) >= boneCount || static_cast<std::size_t>(parentIndex) == i) {
                continue;
            }
            const Vector3 position = world.TransformPoint(m_pose.GetModelMatrix(static_cast<std::uint32_t>(i)).TransformPoint(Vector3::Zero()));
            const Vector3 parentPosition = world.TransformPoint(m_pose.GetModelMatrix(static_cast<std::uint32_t>(parentIndex)).TransformPoint(Vector3::Zero()));
            draw.Line(position, parentPosition, kBoneLineColor);
        }
        // 選んだ骨の向き（行ベクトルなので、骨の行列の後にワールド行列）
        const std::uint32_t shownBone = static_cast<std::uint32_t>(std::clamp(m_debugSelectedBone, 0, static_cast<int>(boneCount) - 1));
        draw.Axis(m_pose.GetModelMatrix(shownBone) * world, kBoneAxisLength);
    }

    void Animator::DrawRigidBodies(DebugDraw& draw) const {
        const std::span<const ModelRigidBody> bodies = m_physics->GetRigidBodies();
        // 揺らしていれば剛体の絵の姿勢、揺らしていなければ骨の姿勢で積む
        const std::span<const Matrix> simulated = IsPhysicsActive() ? m_physicsWorld->GetBodyModelMatrices() : std::span<const Matrix>();
        const bool isSimulated = simulated.size() == bodies.size();
        const std::size_t boneCount = m_skinRows.size() / kRowsPerBone;
        const std::span<const ModelBone> bones = m_skeleton != nullptr ? m_skeleton->GetBones() : std::span<const ModelBone>();
        const Matrix& world = GetTransform().GetWorldMatrix();
        for (std::size_t i = 0; i < bodies.size(); ++i) {
            const ModelRigidBody& body = bodies[i];
            Matrix bodyMatrix;
            if (isSimulated) {
                bodyMatrix = simulated[i];
            }
            else {
                // 剛体の休みの姿勢 × 骨のスキンの行列（T(−骨の休みの位置) × 骨の行列）。骨が -1 の剛体は骨 0 番。骨が無ければ休みの姿勢
                const std::size_t boneIndex = body.m_boneIndex >= 0 ? static_cast<std::size_t>(body.m_boneIndex) : 0;
                const bool hasBone = boneIndex < boneCount && boneIndex < bones.size();
                const Matrix rest = Matrix::Rotation(body.m_rotation) * Matrix::Translation(body.m_position);
                bodyMatrix = hasBone ? rest * Matrix::Translation(-bones[boneIndex].m_restPosition) * m_pose.GetModelMatrix(static_cast<std::uint32_t>(boneIndex)) : rest;
            }
            // 行ベクトルなので、剛体の行列の後に GameObject のワールド行列
            const Matrix transform = bodyMatrix * world;
            const Vector4& color = body.m_mode == ModelRigidBodyMode::FollowBone ? kFollowBoneBodyColor
                : body.m_mode == ModelRigidBodyMode::Physics                     ? kPhysicsBodyColor
                                                                                 : kPhysicsWithBonePositionBodyColor;
            // 半径は、局所の X の向きの長さを GameObject の大きさで移した長さ
            const float radius = transform.TransformDirection(Vector3(body.m_size.x, 0.0f, 0.0f)).Length();
            switch (body.m_shape) {
            case ModelRigidBodyShape::Box:
                // 1 辺 1 の立方体を、全体の大きさ（半分の大きさの 2 倍）に伸ばしてから、剛体の姿勢へ移す
                draw.Box(Matrix::Scaling(body.m_size * 2.0f) * transform, color);
                break;
            case ModelRigidBodyShape::Capsule: {
                // 局所の Y の向きに、両端の球の中心の間が m_size.y
                const Vector3 halfAxis(0.0f, body.m_size.y * 0.5f, 0.0f);
                draw.Capsule(transform.TransformPoint(-halfAxis), transform.TransformPoint(halfAxis), radius, color);
                break;
            }
            case ModelRigidBodyShape::Sphere:
            default:
                draw.Sphere(transform.TransformPoint(Vector3::Zero()), radius, color);
                break;
            }
        }
    }
    void Animator::DrawSpringBones(DebugDraw& draw) const {
        // 関節は、前の LateUpdate の頭から尾への線（ワールド）。当たりは、今の骨の行列の球かカプセル（カプセルは VRM 1.0 だけ。9m8b）
        constexpr Vector4 kJointColor(1.0f, 0.55f, 0.1f, 1.0f);
        constexpr Vector4 kColliderColor(0.3f, 0.8f, 1.0f, 1.0f);
        if (m_springBoneSolver.IsInitialized()) {
            const std::span<const Vector3> heads = m_springBoneSolver.GetHeadPositions();
            const std::span<const Vector3> tails = m_springBoneSolver.GetTailPositions();
            for (std::size_t i = 0; i < heads.size() && i < tails.size(); ++i) {
                draw.Line(heads[i], tails[i], kJointColor);
            }
        }
        if (m_skeleton == nullptr || m_springBones->GetBoneCount() != m_skeleton->GetBones().size()) {
            return;
        }
        const Matrix& world = GetTransform().GetWorldMatrix();
        for (const ModelSpringCollider& collider : m_springBones->GetColliders()) {
            const Matrix colliderWorld = m_pose.GetModelMatrix(collider.m_bone) * world;
            const Vector3 center = colliderWorld.TransformPoint(collider.m_offset);
            if (collider.m_isCapsule) {
                draw.Capsule(center, colliderWorld.TransformPoint(collider.m_tail), collider.m_radius, kColliderColor);
            }
            else {
                draw.Sphere(center, collider.m_radius, kColliderColor);
            }
        }
    }

    void Animator::DrawBodyColliders(DebugDraw& draw) const {
        // 胴と出っ張りは今の骨の行列で移した形、腕は今の骨の位置を結ぶカプセル（半径はモデルの空間の値のまま）
        constexpr Vector4 kTorsoColor(0.4f, 1.0f, 0.4f, 1.0f);
        constexpr Vector4 kArmColor(1.0f, 0.4f, 0.8f, 1.0f);
        if (m_skeleton == nullptr || m_bodyColliders->GetBoneCount() != m_skeleton->GetBones().size()) {
            return;
        }
        const Matrix& world = GetTransform().GetWorldMatrix();
        const auto toWorld = [&](std::uint32_t bone, const Vector3& point) { return world.TransformPoint(m_pose.GetModelMatrix(bone).TransformPoint(point)); };
        for (const ModelBodyCapsule& capsule : m_bodyColliders->GetCapsules()) {
            draw.Capsule(toWorld(capsule.m_bone, capsule.m_start), toWorld(capsule.m_bone, capsule.m_end), capsule.m_radius, kTorsoColor);
        }
        for (const ModelBodySphere& sphere : m_bodyColliders->GetSpheres()) {
            draw.Sphere(toWorld(sphere.m_bone, sphere.m_center), sphere.m_radius, kTorsoColor);
        }
        for (std::size_t side = 0; side < static_cast<std::size_t>(BodyArmSide::Count); ++side) {
            const ModelBodyArm* arm = m_bodyColliders->FindArm(static_cast<BodyArmSide>(side));
            if (arm == nullptr) {
                continue;
            }
            const Vector3 shoulder = toWorld(arm->m_upperArm, Vector3::Zero());
            const Vector3 elbow = toWorld(arm->m_lowerArm, Vector3::Zero());
            const Vector3 wrist = toWorld(arm->m_hand, Vector3::Zero());
            const Vector3 tip = toWorld(arm->m_hand, arm->m_handTip);
            draw.Capsule(shoulder, elbow, arm->m_upperArmRadius, kArmColor);
            draw.Capsule(elbow, wrist, arm->m_lowerArmRadius, kArmColor);
            draw.Capsule(wrist, tip, arm->m_handRadius, kArmColor);
        }
    }
#endif
    void Animator::Describe(TypeBuilder<Animator>& t) {
        const auto hasMotion = [](const Animator& animator) { return animator.FindMotion() != nullptr; };
        const auto hasPhysics = [](const Animator& animator) { return animator.FindPhysics() != nullptr; };
        const auto hasSpringBones = [](const Animator& animator) { return animator.FindSpringBones() != nullptr; };
        // モーションの設定（モーションがあるときだけ出す。保存はいつもする。時刻と再生は、その瞬間の値なので OnDebugGui に残す）
        // モデル（骨・モーフ・物理の表をまとめて置く Mesh）とモーション（資産の欄。エンジン化の E2 ②）。モデル → モーション → モーションの設定 → 物理の順に入れる
        ENGINE_PROPERTY(t, "model", GetModel, SetModel).Label("モデル", "Model");
        ENGINE_PROPERTY(t, "motion", GetMotion, SetMotion).Label("モーション", "Motion");
        ENGINE_PROPERTY(t, "motionLooping", IsMotionLooping, SetMotionLooping).Label("ループ", "Loop").VisibleIf(hasMotion);
        ENGINE_PROPERTY(t, "motionSpeed", GetMotionSpeed, SetMotionSpeed)
            .Label("速さ", "Speed")
            .Speed(kMotionSpeedDragSpeed)
            .DragRange(kMinDebugMotionSpeed, kMaxDebugMotionSpeed)
            .VisibleIf(hasMotion);
        // 揺れものの物理（物理の表があるときだけ出す。調整の倍率は、次の LateUpdate で、刻む前に物理の世界へ当たる。剛体は置き直さない）
        t.BeginGroup("揺れもの", "Physics");
        ENGINE_PROPERTY(t, "physicsEnabled", IsPhysicsEnabled, SetPhysicsEnabled).Label("物理で揺らす", "Simulate physics").VisibleIf(hasPhysics);
        t.Property("physicsDampingScale", [](const Animator& a) { return a.GetPhysicsTuning().m_dampingScale; }, &Animator::SetPhysicsDampingScale)
            .Label("減衰の倍率", "Damping scale")
            .Speed(kPhysicsScaleDragSpeed)
            .DragRange(0.0, kMaxDebugPhysicsScale).Min(0.0)
            .Code("SetPhysicsDampingScale")
            .VisibleIf(hasPhysics);
        t.Property("physicsLinearSpringScale", [](const Animator& a) { return a.GetPhysicsTuning().m_linearSpringScale; }, &Animator::SetPhysicsLinearSpringScale)
            .Label("移動のばねの倍率", "Linear spring scale")
            .Speed(kPhysicsScaleDragSpeed)
            .DragRange(0.0, kMaxDebugPhysicsScale).Min(0.0)
            .Code("SetPhysicsLinearSpringScale")
            .VisibleIf(hasPhysics);
        t.Property("physicsAngularSpringScale", [](const Animator& a) { return a.GetPhysicsTuning().m_angularSpringScale; }, &Animator::SetPhysicsAngularSpringScale)
            .Label("回転のばねの倍率", "Angular spring scale")
            .Speed(kPhysicsScaleDragSpeed)
            .DragRange(0.0, kMaxDebugPhysicsScale).Min(0.0)
            .Code("SetPhysicsAngularSpringScale")
            .VisibleIf(hasPhysics);
        t.Property("physicsRotationLimitScale", [](const Animator& a) { return a.GetPhysicsTuning().m_rotationLimitScale; }, &Animator::SetPhysicsRotationLimitScale)
            .Label("回転の制限の倍率", "Rotation limit scale")
            .Speed(kPhysicsScaleDragSpeed)
            .DragRange(kMinDebugRotationLimitScale, kMaxDebugRotationLimitScale).Min(1.0)
            .Code("SetPhysicsRotationLimitScale")
            .VisibleIf(hasPhysics);
        t.EndGroup();
        // 揺れもの（VRM の SpringBone。9m3。表があるときだけ出す。倍率は次の LateUpdate から効く。揺れは捨てない）
        t.BeginGroup("揺れもの（SpringBone）", "Spring bones");
        ENGINE_PROPERTY(t, "springBoneEnabled", IsSpringBoneEnabled, SetSpringBoneEnabled).Label("揺れもので揺らす", "Swing spring bones").VisibleIf(hasSpringBones);
        t.Property("springBoneStiffnessScale", [](const Animator& a) { return a.GetSpringBoneTuning().m_stiffnessScale; }, &Animator::SetSpringBoneStiffnessScale).Label("硬さの倍率", "Stiffness scale").Speed(kPhysicsScaleDragSpeed).DragRange(0.0, kMaxDebugPhysicsScale).Min(0.0).Code("SetSpringBoneStiffnessScale").VisibleIf(hasSpringBones);
        t.Property("springBoneGravityScale", [](const Animator& a) { return a.GetSpringBoneTuning().m_gravityScale; }, &Animator::SetSpringBoneGravityScale).Label("重力の倍率", "Gravity scale").Speed(kPhysicsScaleDragSpeed).DragRange(0.0, kMaxDebugPhysicsScale).Min(0.0).Code("SetSpringBoneGravityScale").VisibleIf(hasSpringBones);
        t.Property("springBoneDragScale", [](const Animator& a) { return a.GetSpringBoneTuning().m_dragScale; }, &Animator::SetSpringBoneDragScale).Label("抵抗の倍率", "Drag scale").Speed(kPhysicsScaleDragSpeed).DragRange(0.0, kMaxDebugPhysicsScale).Min(0.0).Code("SetSpringBoneDragScale").VisibleIf(hasSpringBones);
        t.EndGroup();
        // 腕を体から出す押し出し（体の当たりの表があるときだけ出す。効く時と余白は保存し、補正の角度は読むだけ）
        const auto hasBodyColliders = [](const Animator& animator) { return animator.FindBodyColliders() != nullptr; };
        t.BeginGroup("腕と体", "Arm and body");
        ENGINE_PROPERTY(t, "armBodyPushMode", GetArmBodyPushMode, SetArmBodyPushMode)
            .Label("腕を体から出す", "Arm body push")
            .Enum({ EnumItem(ArmBodyPushMode::Auto, "Auto", "自動", "Auto"), EnumItem(ArmBodyPushMode::Always, "Always", "常に", "Always"),
                EnumItem(ArmBodyPushMode::Off, "Off", "しない", "Off") })
            .VisibleIf(hasBodyColliders);
        ENGINE_PROPERTY(t, "bodyMargin", GetBodyMargin, SetBodyMargin)
            .Label("体の当たりの余白", "Body margin")
            .Speed(kBodyMarginDragSpeed)
            .DragRange(0.0, kMaxDebugBodyMargin)
            .Min(0.0)
            .VisibleIf(hasBodyColliders);
        t.Property("armBodyCorrectionLeft", [](const Animator& a) { return a.GetArmBodyCorrectionDegrees(BodyArmSide::Left); }, [](Animator&, float) {}).Label("腕の補正（左。度）", "Arm correction left (deg)").ReadOnly().VisibleIf(hasBodyColliders);
        t.Property("armBodyCorrectionRight", [](const Animator& a) { return a.GetArmBodyCorrectionDegrees(BodyArmSide::Right); }, [](Animator&, float) {}).Label("腕の補正（右。度）", "Arm correction right (deg)").ReadOnly().VisibleIf(hasBodyColliders);
        t.EndGroup();
    }

    ENGINE_REGISTER_COMPONENT(Animator, "Animation");
} // namespace Engine
