#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "Engine/Utility/Math/Matrix.h"
#include "Engine/Utility/Math/Quaternion.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Engine/Utility/Math/Vector4.h"

namespace Engine {
    class ModelPhysics;
    class ModelSkeleton;
    struct ModelBone;
    struct ModelIkChain;
    struct ModelRigidBody;

    /// @brief 1 本の骨のローカルのポーズ（休みの姿勢からの回転と移動。このフレームワークの座標）。
    /// @note  PMX の骨は休みの回転を持たないので、親の空間の値がそのまま、休みの姿勢のモデルの軸の値になる。一般の骨
    ///        （ModelSkeletonKind::General。9m1）も、同じく休みの姿勢のモデルの軸で書く（親がポーズで回れば、一緒に回る軸）。休みの回転を持つ骨でも
    ///        同じ値で同じ向きに動くように、ModelPose が、休みの姿勢のモデルの空間の回転で挟んで親の空間の値に直す（骨の向きの決め方が違う
    ///        モデルの間で、同じ値を置ける）。
    struct BoneLocalPose {
        Quaternion m_rotation = Quaternion::Identity(); ///< 骨の休みの位置を中心にした回転（PMX の骨は親の空間。一般の骨は、休みの姿勢のモデルの軸）
        Vector3 m_translation;                          ///< 休みの位置からの移動（m。PMX の骨は親の空間。一般の骨は、休みの姿勢のモデルの軸）
    };

    /// @brief 1 つの IK の骨の、前の計算（Evaluate か、EvaluateBeforePhysics から EvaluateAfterPhysics まで）での解きの結果（インスペクターとテストが読む）。
    struct IkSolveResult {
        std::int32_t m_iterationCount = 0; ///< 回した回数（off か、初めからターゲットが近ければ 0。良くならずに戻した回も数える）
        float m_remainingDistance = 0.0f;  ///< 解いた後のターゲットと IK の骨の距離（m。off のときも、全部の骨を計算した後に測る）
    };

    /// @brief 物ごとの骨のポーズと、そこから作るモデルの空間の行列とスキンの行。d3d12 も物理エンジンも使わない（Scene の Animator が持つ。FW12-ARC-002）。
    /// @note  骨の表は持たず、計算の関数と WriteSkinRows の引数で受ける（コンストラクターに渡したものと同じ表を渡す）。
    ///        計算は 2 つの道がある。物理の無い物は Evaluate で全部の骨を計算する。物理で動く物は、EvaluateBeforePhysics（物理の前の骨）→
    ///        ApplyPhysics（物理の結果を置く）→ EvaluateAfterPhysics（物理後変形の骨）の順に呼ぶ（Evaluate は、ApplyPhysics を挟まずに
    ///        前と後を続けて呼ぶのと同じ）。物理の結果は SetLocal で置いたポーズ（GetLocal）に書かない。
    ///        骨ごとに、付与を含めたローカルの回転（付与の鎖のため）と、IK の回転（計算のたびに単位から解いて書く）を持つ。
    ///        IK の on/off は、鎖のある IK の骨ごとに持つ（既定は on）。
    ///        一般の骨の表（ModelSkeletonKind::General。9m1）は、付与、IK、物理（ApplyPhysics）を使わず、親が先の順に、休みのローカルの回転と位置に
    ///        ポーズを足して行列を作る。スキンの行は、逆バインド行列 × 骨の行列。PMX の骨の表の計算は、一般の骨の表を足す前の式のまま。
    class ModelPose final {
    public:
        /// @brief 骨 0 本（骨の無い Animator が持つ）。
        ModelPose() = default;

        /// @brief 骨の数だけ休みの姿勢で用意し、行列も計算しておく（骨の数と IK の作業用の列の大きさを決めるのはここだけ）。
        ///        鎖のある IK の骨は on にする（休みの姿勢では、ふつうはターゲットが IK の骨と同じ位置にあるので解かない）。
        explicit ModelPose(const ModelSkeleton& skeleton);

        /// @brief 骨のローカルのポーズを置く（次の計算（Evaluate か EvaluateBeforePhysics と EvaluateAfterPhysics）で行列に入る）。
        /// @param boneIndex 骨の番号（骨の数より小さい）
        /// @param pose      回転は長さ 1 に直して持つ（長さ 0 と有限でない値は、プログラムの誤りとしてアサート）
        void SetLocal(std::uint32_t boneIndex, const BoneLocalPose& pose);

        /// @brief 骨のローカルのポーズ（SetLocal で置いたもの。付与、IK、物理の結果は含まない）。
        [[nodiscard]] const BoneLocalPose& GetLocal(std::uint32_t boneIndex) const;

        /// @brief IK の骨の IK を解くかを置く（次の計算から効く。off の IK のリンクは、IK の回転なしで計算する）。
        /// @param boneIndex 骨の番号（骨の数より小さい。範囲の外はプログラムの誤りとしてアサートし、何もしない。鎖の無い骨では何もしない）
        void SetIkEnabled(std::uint32_t boneIndex, bool isEnabled);

        /// @brief IK の骨の IK を解くか（鎖の無い骨では false。範囲の外はアサートし、false）。
        [[nodiscard]] bool IsIkEnabled(std::uint32_t boneIndex) const;

        /// @brief IK の骨の、前の計算での解きの結果。
        /// @return 結果（鎖の無い骨と範囲の外の番号では nullptr）
        [[nodiscard]] const IkSolveResult* FindIkSolveResult(std::uint32_t boneIndex) const;

        /// @brief 物理なしで全部の骨を計算する（物理の無い物の道）。計算の順（ModelSkeleton::GetEvaluationOrder）に、付与 → ローカルの行列 →
        ///        モデルの空間の行列を作り、IK の骨の番が来たら、その骨を計算した後に IK を解く。
        /// @note  EvaluateBeforePhysics と EvaluateAfterPhysics を続けて呼ぶのと同じ（結果はビットまで同じ）。
        ///        IK の回転は最初に全部を単位に戻す（前のフレームの値を持ち越さないので、同じ入力からはいつも同じ結果になる）。
        ///        親か付与の元が後に計算される骨は、その骨の前の計算の値を読む（PmxParser が Warn を出してある）。
        void Evaluate(const ModelSkeleton& skeleton);

        /// @brief 物理の前の骨（計算の順の [0, ModelSkeleton::GetPhysicsBoundary())）を、Evaluate と同じく計算する（付与と IK も）。
        /// @note  IK の回転は最初に全部を単位に戻す。物理後変形の骨の行列は、EvaluateAfterPhysics まで前の計算の値のまま。
        ///        骨に付いて動く剛体（演算が FollowBone）の目標は、この計算の後の行列（GetModelMatrix）から決める（MMD と同じ）。
        void EvaluateBeforePhysics(const ModelSkeleton& skeleton);

        /// @brief 物理の結果（剛体の今の姿勢）を骨に置き、物理で動く骨の子孫と付与の先を計算し直す（EvaluateBeforePhysics の後、EvaluateAfterPhysics の前に呼ぶ）。
        /// @param skeleton          コンストラクターに渡したものと同じ骨の表
        /// @param physics           skeleton と同じ骨の数で作った剛体とジョイントの表
        /// @param bodyModelMatrices 剛体の今の姿勢（剛体の番号の順。モデルの空間、m。回転と移動だけの有限の行列）。physics の剛体の数と同じ数
        /// @note  ModelPhysics::GetRefreshOrder の骨を、計算の順に回す。
        ///        - 骨を動かす剛体（ModelPhysics::TryGetDrivingBody）がある骨: 演算が Physics なら、骨のモデルの空間の行列を
        ///          T(骨の休みの位置) × 剛体の休みの姿勢⁻¹ × 剛体の今の姿勢 にする（位置と回転）。PhysicsWithBonePosition なら、回転だけをこの式から取り、
        ///          位置は今の親から計算した位置にする（親が物理で動けば、その結果から）。物理で動く骨では、物理の結果がモーションとコードの値に勝つ
        ///          （例外は、EvaluateAfterPhysics で物理後変形の IK が計算し直す骨）。
        ///        - 剛体の無い骨（髪の先など）と付与の先: 今の親と付与の元から計算し直す。
        ///        - 付与の元に使うローカルの回転も、置いた行列から作り直す（親の回転を除いた物）。
        ///        - 物理後変形の骨は置かない（骨を動かす剛体があっても、EvaluateAfterPhysics が計算した値になる）。IK は解き直さない。
        ///        物理の結果は SetLocal で置いたポーズに書かない。数の合わない引数は、プログラムの誤りとしてアサートし、何もしない。
        ///        剛体の行列が「剛体の休みの姿勢 × 骨のスキンの行列」なら、物理なしの行列と（float の誤差の中で）同じになる。
        void ApplyPhysics(const ModelSkeleton& skeleton, const ModelPhysics& physics, std::span<const Matrix> bodyModelMatrices);

        /// @brief 物理後変形の骨（計算の順の [ModelSkeleton::GetPhysicsBoundary(), 骨の数)）を、Evaluate と同じく計算し（付与と IK も）、
        ///        最後に off の IK の距離を、全部の骨を計算した後の行列で測る。
        /// @note  EvaluateBeforePhysics の後に呼ぶ（ApplyPhysics を挟まなければ、2 つを続けた結果は Evaluate とビットまで同じ）。
        ///        物理後変形の IK の骨の番では、IK の鎖の道と、解いた後に計算し直す骨（ModelIkChain::m_refreshBones。物理の前に計算される、
        ///        道の骨の子孫も入る。道に頭が入る IK なら髪など）を、ApplyPhysics が置いた値ではなく、付与、SetLocal のポーズ、IK の回転から
        ///        計算し直す。それらの骨では物理が勝たず、そのフレームの物理の結果が消える（簡易にしている所。手元のモデルには物理後変形の骨が無い）。
        void EvaluateAfterPhysics(const ModelSkeleton& skeleton);

        /// @brief 骨のモデルの空間の行列（前の計算の結果。休みの姿勢では、PMX の骨は休みの位置への平行移動、一般の骨は休みの姿勢のモデルの空間の
        ///        回転と位置）。
        [[nodiscard]] const Matrix& GetModelMatrix(std::uint32_t boneIndex) const;

        /// @brief 骨のモデルの空間の行列を直に置く（揺れもの（SpringBoneSolver）が、関節の骨に置く。9 の段の 9m3 の ③）。
        /// @note  ポーズ（GetLocal）には書かず、子孫も計算し直さない（呼ぶ側が、親が先の順に、動かす骨の全部に置く）。次の Evaluate で、置いたポーズから
        ///        計算し直される。範囲の外の番号は、プログラムの誤りとしてアサートし、何もしない。
        void SetModelMatrix(std::uint32_t boneIndex, const Matrix& modelMatrix);

        /// @brief 骨 1 本に float4 の 3 行を書く（PMX の骨は S = T(-休みの位置) × モデルの空間の行列、一般の骨は S = 逆バインド行列 × モデルの空間の
        ///        行列の、0〜2 列。骨 i は outRows[3i]〜outRows[3i + 2]）。
        /// @param outRows 骨の数 × 3。休みの姿勢では、PMX の骨は単位行列の 0〜2 列になる（一般の骨は、休みの姿勢がバインドの姿勢と同じなら、丸めの中で単位行列）
        /// @note  呼ぶ側（Animator）が持つ列に毎フレーム書く（毎フレーム確保しないため、戻り値にしない。CPP-CON-009 から外れる理由）。
        void WriteSkinRows(const ModelSkeleton& skeleton, std::span<Vector4> outRows) const;

    private:
        /// @brief 骨ごとの IK の状態。
        enum class IkBoneState : std::uint8_t {
            None,     ///< 鎖の無い骨（IK でない骨と、データが使えない IK の骨）
            Enabled,  ///< 鎖のある IK の骨で、解く
            Disabled, ///< 鎖のある IK の骨で、解かない
        };

        /// @brief 計算の順の一部（order）を順に計算し、IK の骨の番が来たら、その骨を計算した後に IK を解く。
        void EvaluateBones(const ModelSkeleton& skeleton, std::span<const std::uint32_t> order);

        /// @brief 骨 1 本の付与 → ローカルの行列 → モデルの空間の行列を作る（親と付与の元は、そのときの値を読む）。
        void EvaluateBone(std::span<const ModelBone> bones, std::uint32_t boneIndex);

        /// @brief 一般の骨 1 本の、ローカルの行列 → モデルの空間の行列を作る（親は計算の順で先に計算してある。付与と IK は無い）。
        /// @note  ローカルの回転 = 休みのモデルの空間の回転 × ポーズの回転 × 親の休みのモデルの空間の回転の逆（行ベクトルの順。ポーズが回転なしなら、
        ///        休みのローカルの回転）。ローカルの位置 = 休みのローカルの位置 + 親の休みのモデルの空間の回転の逆で回したポーズの移動。
        void EvaluateGeneralBone(const ModelSkeleton& skeleton, std::uint32_t boneIndex);

        /// @brief 骨を動かす剛体の今の姿勢から、骨のモデルの空間の行列と、付与の元に使うローカルの回転を置く（ApplyPhysics の 1 本）。
        /// @param body            骨を動かす剛体（演算が Physics か PhysicsWithBonePosition）
        /// @param bodyModelMatrix 剛体の今の姿勢（モデルの空間、m）
        void PlacePhysicsBone(std::span<const ModelBone> bones, std::uint32_t boneIndex, const ModelRigidBody& body, const Matrix& bodyModelMatrix);

        /// @brief 鎖の道を、道の中の位置 fromPathIndex から子の側へ計算し直す。
        void RecomputePath(std::span<const ModelBone> bones, const ModelIkChain& chain, std::size_t fromPathIndex);

        /// @brief IK を CCD で解き、作り直す骨を計算し直して、結果を覚える（IK の骨を計算した直後に呼ぶ）。
        void SolveIk(std::span<const ModelBone> bones, const ModelIkChain& chain);

        /// @brief 1 本のリンクを 1 回回す（回したら、そのリンクからターゲットまでの道を計算し直す）。
        /// @param linkIndex        鎖のリンクの番号（PMX の順。ターゲットの側から）
        /// @param ikPosition       IK の骨の位置（モデルの空間）
        /// @param isFirstIteration 1 回目か（ひざの平面のリンクが、範囲の外の角度の符号を変えてみるのは 1 回目だけ）
        void RotateIkLink(std::span<const ModelBone> bones, const ModelIkChain& chain, std::size_t linkIndex, const Vector3& ikPosition, bool isFirstIteration);

        /// @brief ターゲットと IK の骨の距離（m。今の行列で測る）。
        [[nodiscard]] float MeasureIkDistance(const ModelIkChain& chain) const;

        std::vector<BoneLocalPose> m_localPoses;    ///< SetLocal で置いたポーズ（アニメの回転と移動）
        std::vector<Quaternion> m_ikRotations;      ///< IK の回転（EvaluateBeforePhysics が単位に戻してから、IK の骨の番で解いて書く）
        std::vector<Quaternion> m_localRotations;   ///< 付与 × アニメ × IK（付与の元の値として読む。計算の関数が書く。物理で動く骨は ApplyPhysics が置いた向きから作り直す）
        std::vector<Matrix> m_modelMatrices;        ///< モデルの空間の行列（計算の関数と ApplyPhysics と SetModelMatrix が書く）
        std::vector<IkBoneState> m_ikStates;        ///< 骨ごとの IK の状態（コンストラクターが鎖のある骨を Enabled にする）
        std::vector<IkSolveResult> m_ikResults;     ///< 骨ごとの前の解きの結果（鎖のある骨だけが意味を持つ）
        std::vector<Quaternion> m_ikSavedRotations; ///< 作業用（リンクの数）：いちばん良かった回のリンクの IK の回転
        std::vector<Quaternion> m_ikBaseRotations;  ///< 作業用（リンクの数）：リンクの 付与 × アニメ（解き始めに覚える）
        std::vector<float> m_ikPlaneAngles;         ///< 作業用（リンクの数）：ひざの平面のリンクの角度（ラジアン。0 から解く）
    };

    /// @brief 骨のローカルの回転と位置（親の空間の値。glTF のノードの rotation と translation、FBX の骨のローカルの値を、このフレームワークの座標に
    ///        直したもの）を、休みの姿勢からの差（BoneLocalPose）にする（モーションの読み手が、キーの値を骨のポーズにするのに使う。9m1）。
    /// @param skeleton         骨の表（ふつうは、モーションのファイルの中の骨から作った表。休みの姿勢の出どころ）
    /// @param boneIndex        骨の番号（骨の数より小さい。範囲の外はプログラムの誤りとしてアサートし、休みの姿勢のポーズを返す）
    /// @param localRotation    親の空間での回転（有限で長さが 0 でない値。呼ぶ側が確かめてある）
    /// @param localTranslation 親の空間での位置（m。有限の値）
    /// @return ModelPose の SetLocal に置くと、骨のローカルの回転と位置が引数の値になるポーズ（丸めの中で）。休みの値を渡すと、回転なし・移動 0
    /// @note  ModelPose が一般の骨の行列を作る式（EvaluateGeneralBone）の逆。PMX の骨の表では、回転はそのまま、移動は親からの休みの位置のずれを引いた値。
    [[nodiscard]] BoneLocalPose MakeBoneLocalPose(const ModelSkeleton& skeleton, std::uint32_t boneIndex, const Quaternion& localRotation, const Vector3& localTranslation);
} // namespace Engine
