#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "Engine/Graphics/Animation/ArmBodySolver.h"
#include "Engine/Graphics/Animation/ModelBodyColliders.h"
#include "Engine/Graphics/Animation/ModelMorphState.h"
#include "Engine/Graphics/Animation/ModelPhysicsWorld.h"
#include "Engine/Graphics/Animation/ModelPose.h"
#include "Engine/Graphics/Animation/SpringBoneSolver.h"
#include "Engine/Graphics/Animation/MotionBinding.h"
#include "Engine/Graphics/Animation/MotionInertializer.h"
#include "Engine/Graphics/Animation/MotionMorphBinding.h"
#include "Engine/Scene/Component.h"
#include "Engine/Scene/Reflection/TypeBuilderFwd.h"
#include "Engine/Utility/Math/Matrix.h"
#include "Engine/Utility/Math/Quaternion.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Engine/Utility/Math/Vector4.h"

namespace Engine {
    class Material;
    class Mesh;
    class ModelMorphs;
    class ModelPhysics;
    class ModelSkeleton;
    class MorphOffsetStream;
    class SkinnedRaytracingResources;
    class MotionClip;

    /// @brief 骨のポーズとモーフの重みを持ち、スキンの行と頂点モーフの差分を作り、材質モーフを Material に当てる（同じ GameObject の
    ///        MeshRenderer は、Mesh の骨の表がこの Animator の骨の表と同じなら、この行でスキンして描き、Mesh のモーフの表もこの Animator の
    ///        モーフの表と同じなら（CanApplyMorphsTo）、頂点モーフの差分も描く）。d3d12 を含まない（FW12-ARC-002。MorphOffsetStream は前方宣言だけ）。
    /// @note  ポーズは Update で置く（LateUpdate で、ポーズが変わったときだけ計算する。物理で揺らす物と、揺れもの（SetSpringBones）で揺らす物は毎フレーム計算する。ほかの Component の
    ///        LateUpdate で置くと、付けた順によっては 1 フレーム遅れる）。インスペクターで直したポーズは、次のフレームから見える。
    ///        VMD のモーション（SetMotion）を付けると、LateUpdate の最初で、再生中なら時刻を進め、キーのある骨をモーションの値に置き換える
    ///        （再生中も止めている間も、Update で置いた値とインスペクターの値に勝つ。移動は「移動できる」骨だけ）。キーの無い骨には触らない。
    ///        時刻は Time の倍率を掛けた deltaTime で進む（速さが負なら戻る）。CrossFadeMotion で、今の姿勢から次のモーションへ、前のモーションを
    ///        進めながら決めた秒数で混ぜて切り替えられる（全身の 2 本まで。剛体は置き直さない）。
    ///        モーションは、VMD のクリップと、小数のフレームのキーのクリップ（glTF、FBX など。MotionClipKind::Sampled。9m1）のどちらも付けられ、
    ///        2 つの形の間でも混ぜられる（標本は、どちらも休みの姿勢からの差）。時刻はどちらも 30 fps のフレームで、端はクリップの長さ
    ///        （MotionClip::GetDurationFrames。小数のフレームのクリップでは小数もある）。
    ///        骨の番号は PMX の番号のまま。回転と移動は、このフレームワークの軸（MMD の値とは x と z の符号が逆）で、骨の休みの位置を中心にした、
    ///        親の空間の値（ModelPose の BoneLocalPose）。
    ///        一般の骨の表（ModelSkeletonKind::General。glTF、VRM、FBX。9m1）も同じ口で動かせる。骨の番号は読み手の番号で、回転と移動は
    ///        休みの姿勢のモデルの軸の値（BoneLocalPose の注）。付与と IK は無く（SetIkEnabled は何もしない）、PMX の剛体とジョイントの表（SetPhysics）は使えない。
    ///        骨は FK、回転の付与、IK（CCD。計算の順で IK の骨の番に解く）で動く。読み込んだモデルの IK は既定で全部 on（SetIkEnabled で
    ///        IK の骨ごとに切る）。IK の目標（足ＩＫ など）も骨のポーズとモーションのキーで動くので、ポーズも on/off も変わらなければ解き直さない。
    ///        モーションに表示/IK のキーがある IK の骨は、骨のキーと同じく、LateUpdate の最初で on/off をモーションの値に置き換える
    ///        （再生中も止めている間も、SetIkEnabled とインスペクターの値に勝つ）。キーの無い IK の骨は、コードとインスペクターの値のまま。
    ///        無効の間は LateUpdate が呼ばれないので、最後に計算した行のまま描かれる（ポーズもモーションの時刻も、物理も止まる）。
    ///        Transform を動かしても、スキンの行は変わらない（モデルの空間の行列なので。物理で揺らす物も、Transform を動かしても揺れない。
    ///        重力の向きだけは、GameObject のワールドの回転から決める）。ただし、揺れもの（VRM の SpringBone。SetSpringBones）はワールドで計算するので、
    ///        物を動かすと揺れる（9m3 の ③）。
    ///        一般の骨の表で、体の当たりの表（SetBodyColliders）があれば、ポーズを置いた後、揺れものと行の前に、腕を体の当たりから外へ逃がす
    ///        （上腕のポーズの回転だけを書き直す。効く時は SetArmBodyPushMode で、既定は人型の骨で移したトラックのあるモーションのときだけ。ArmBodySolver）。
    ///        剛体とジョイントの表（SetPhysics で渡した PMX の物理の表）があれば、髪やスカートなどを物理（Jolt Physics。物ごとの小さな世界）で揺らす。
    ///        物理で揺らす物は、LateUpdate で毎フレーム、物理の前の骨を計算し、剛体を固定の刻み（ModelPhysicsWorld）で動かし、物理で動く骨に剛体の
    ///        姿勢を置き、物理後変形の骨を計算する（モーションを止めている間も揺れは続き、落ち着いていく。時間の倍率 0 では刻まない）。
    ///        物理で動く骨では、物理の結果がモーション、Update で置いた値、インスペクターの値に勝つ（物理の結果は GetBonePose に入らない）。
    ///        その子孫のうち剛体の無い骨は、自分の回転と移動（モーション、コード、インスペクターの値）が効いたまま、物理で動いた親に付いて動く。
    ///        シーク、モーションの付け替え、ResetPose などでは、剛体を骨の姿勢へ置き直す（ResetPhysics の説明）。
    ///        揺れの柔らかさは、減衰、移動のばね、回転のばね、回転の制限の倍率（SetPhysicsDampingScale など。既定はどれも 1 で、PMX の値のまま）で変えられる。
    ///        モーフ（SetMorphs で渡した PMX のモーフの表。番号は PMX の番号のまま）の重みは、SetMorphWeight で置く（ポーズと同じく Update で置き、
    ///        LateUpdate で、重みが変わったときだけ当てる。重みが変わらなければ、差分を足し直さない）。当てるのは頂点、材質、
    ///        グループのモーフ（グループは、子に「グループの重み × 子の重み」を配る）。頂点モーフは、重みを掛けた差分を足した列（MorphOffsetStream）を
    ///        MeshRenderer が描く要求に貸し、スキンの版のシェーダーが位置に足す。材質モーフは、同じ GameObject の MeshRenderer の Material
    ///        （GetMaterials の番号）の基本色、輪郭線の色、輪郭線の太さを setter で書く（元の値 × 乗算 + 加算。効き始めるときに元の値を覚え、
    ///        効く重みが全部 0 に戻ったとき、SetMorphs、CanApplyMorphsTo が false になったとき、Animator を取り除いたときに書き戻す。
    ///        効いている間に Game とインスペクターで直したその 3 つの値は、重みが変わると、覚えた元の値から作り直した値で上書きされる。
    ///        1 つの Material を 2 つの物の Animator で共有すると、表情が移り、書き戻しても元の値に戻らないことがある）。
    ///        頂点と材質のモーフは、どちらも CanApplyMorphsTo が true のときだけ効く。
    ///        モーションにモーフのキーがあるモーフは、骨のキーと同じく、LateUpdate の最初で重みをモーションの値に置き換える（キーとキーの間は線形。
    ///        再生中も止めている間も、SetMorphWeight とインスペクターの値に勝つ。値が変わらなければ、差分を足し直さない。
    ///        ただし、そのモーフに Game のコードが毎フレーム SetMorphWeight で別の重みを置くと、重みがフレームの中でモーションの値との間を
    ///        行き来するので、見た目は変わらないのに、毎フレーム差分の足し直し（材質モーフなら Material の書き直し）が起きる）。
    ///        キーの無いモーフは、コードとインスペクターの重みのまま。
    class Animator final : public Component {
    public:
        Animator();

        /// @brief 欄の表（モーションのループと速さ、揺れものの物理で揺らすかと調整の倍率、揺れもの（SpringBone）で揺らすかと 3 つの倍率、腕を体から出す
        ///        押し出しの効く時と余白（と保存しない補正の角度）。骨・モーフ・IK の
        ///        数の変わる欄と、時刻と再生は OnDebugGui。骨の表・モーフ・物理の表・揺れものの表・モーションは資産なので E2 で足す。エンジン化の E1）。
        static void Describe(TypeBuilder<Animator>& t);
        ~Animator() override;

        /// @brief 骨の表を付け替え、全部の骨を休みの姿勢にして、行を作り直す（休みの姿勢で 1 回計算するので、最初の LateUpdate の前に
        ///        描かれても正しい行がある）。nullptr で外す（骨 0 本。行は空）。モーションを付けていれば、新しい骨の表に結びつけ直し、
        ///        次の LateUpdate で置き直す（時刻と再生の状態はそのまま）。IK は全部 on に戻る。剛体とジョイントの表（SetPhysics）は変えず、
        ///        次の LateUpdate で物理の世界を新しい骨の表で作り直す（剛体は骨の姿勢へ置き直す）。
        /// @param skeleton 骨の表（ふつうは Mesh::FindSkeleton()。MeshRenderer の Mesh と同じものを渡すと、スキンして描く）
        /// @note  行の列を作り直すのはここだけ。描画の要求が行を借りている間（OnDebugGui の中など）には呼ばない（Mesh と Material と同じ前提）。
        void SetSkeleton(std::shared_ptr<const ModelSkeleton> skeleton);

        /// @brief モデルの Mesh の骨・モーフ・物理・揺れる骨・体の当たりの表を、まとめて置く（SetSkeleton → SetMorphs → SetPhysics → SetSpringBones →
        ///        SetBodyColliders の順。nullptr で全部外す。エンジン化の E2 ②）。
        /// @note  Scene のファイルにはこの Mesh（の参照）で書く。
        void SetModel(std::shared_ptr<Mesh> model);

        /// @brief 骨の表の持ち主の Mesh（SetModel で置いた物。SetSkeleton で組んだ物は、AssetManager が読んだ Mesh から逆に引く。コードで作った骨の表は nullptr）。
        [[nodiscard]] std::shared_ptr<Mesh> GetModel() const;

        /// @brief 骨の表（SetSkeleton で渡したもの。無ければ nullptr。CPP-VOC-015 の Find）。
        [[nodiscard]] const ModelSkeleton* FindSkeleton() const { return m_skeleton.get(); }

        /// @brief 骨を名前で探す（同じ名前が 2 つ以上なら、番号の小さい方）。
        /// @param name 骨の名前（UTF-8。PMX の骨の表は日本語の名前（例: "左腕"）、一般の骨の表はファイルの名前（例: "mixamorig:Hips"））
        /// @return 骨の番号（骨の表が無いか、名前が無ければ std::nullopt）
        [[nodiscard]] std::optional<std::uint32_t> TryGetBoneIndex(std::string_view name) const;

        /// @brief 骨のローカルの回転を置く（休みの姿勢からの回転。次の LateUpdate で行列に入る。今と同じ回転なら計算し直さない）。
        /// @param boneIndex 骨の番号（骨の数より小さい。範囲の外はプログラムの誤りとしてアサートし、何もしない）
        /// @param rotation  回転（長さ 1 に直して持つ。長さ 0 と有限でない値はアサートし、何もしない）
        void SetBoneRotation(std::uint32_t boneIndex, const Quaternion& rotation);

        /// @brief 骨のローカルの移動を置く（休みの位置からの移動。m。PMX の骨の表は親の空間、一般の骨の表は休みの姿勢のモデルの軸（BoneLocalPose）。
        ///        次の LateUpdate で行列に入る）。
        /// @param boneIndex   骨の番号（骨の数より小さい。範囲の外はアサートし、何もしない）
        /// @param translation 移動（有限でない値はアサートし、何もしない）
        /// @note  PMX の「移動できる」の印が無い骨も動かせる（インスペクターは、印のある骨にだけ移動の欄を出す）。
        void SetBoneTranslation(std::uint32_t boneIndex, const Vector3& translation);

        /// @brief 骨のローカルのポーズ（SetBoneRotation と SetBoneTranslation で置いた値。付与は含まない）。
        /// @param boneIndex 骨の番号（骨の数より小さい）
        [[nodiscard]] const BoneLocalPose& GetBonePose(std::uint32_t boneIndex) const;

        /// @brief 全部の骨を休みの姿勢に戻す（骨の数と行の列は変えない。次の LateUpdate で行列に入る）。
        /// @note  ポーズだけを戻し、IK の on/off とモーフの重みは変えない。物理で揺らす物は、剛体も骨の姿勢へ置き直す（ResetPhysics）。
        void ResetPose();

        /// @brief IK の骨の IK を解くかを置く（値が変わったときだけ、次の LateUpdate で計算し直す）。
        /// @param boneIndex 骨の番号（骨の数より小さい。範囲の外はプログラムの誤りとしてアサートし、何もしない。鎖の無い骨（IK でない骨と、
        ///                  データが使えない IK の骨）では何もしない）
        /// @param isEnabled false にすると、その IK のリンクは骨のポーズ（FK）のまま動く
        /// @note  SetSkeleton は全部の IK を on に戻すので、SetSkeleton の後に呼ぶ。モーションが on/off を決める IK の骨（表示/IK のキーがある骨）は、
        ///        次の LateUpdate でモーションの値に置き直される。
        void SetIkEnabled(std::uint32_t boneIndex, bool isEnabled);

        /// @brief IK の骨の IK を解くか（鎖の無い骨では false。範囲の外はアサートし、false）。
        [[nodiscard]] bool IsIkEnabled(std::uint32_t boneIndex) const;

        /// @brief 骨のモデルの空間の行列（前の LateUpdate か SetSkeleton の結果。GameObject のワールド行列を後に掛けるとワールドになる）。
        /// @param boneIndex 骨の番号（骨の数より小さい）
        [[nodiscard]] const Matrix& GetBoneModelMatrix(std::uint32_t boneIndex) const;

        /// @brief スキンの行（骨 1 本に float4 の 3 行。骨が無ければ空）。MeshRenderer が RenderItem に貸す。
        /// @note  列の場所が変わるのは SetSkeleton のときだけ（LateUpdate は中身だけを書き直す）。
        [[nodiscard]] std::span<const Vector4> GetSkinRows() const { return m_skinRows; }

        /// @brief モーフの表を付け替え、全部の重みを 0 にして、頂点モーフの差分の列を作り直す（全部 0）。覚えている材質の元の値は、
        ///        前に効いていた Material に書き戻す。nullptr で外す（モーフ 0 個。差分の列も無い）。モーションを付けていれば、モーフのトラックを
        ///        新しい表に結びつけ直し、次の LateUpdate で置き直す（時刻と再生の状態はそのまま。前の表の番号は使わない）。
        /// @param morphs モーフの表（ふつうは Mesh::FindMorphs()。SetSkeleton に渡した骨の表と同じ Mesh のものを渡す。CanApplyMorphsTo）
        /// @note  SetSkeleton とは別に、SetSkeleton の次に呼ぶ（SetSkeleton はモーフの表と重みを変えない）。同じ表を渡しても重みは 0 に戻る。
        ///        SetMotion の前に呼んでも後に呼んでも、同じ結果になる（キーのあるモーフは、次の LateUpdate でモーションの値になる）。
        ///        差分の列を作り直すのはここだけ（描画の要求が差分を借りている間（OnDebugGui の中など）には呼ばない。SetSkeleton と同じ前提）。
        void SetMorphs(std::shared_ptr<const ModelMorphs> morphs);

        /// @brief モーフの表（SetMorphs で渡したもの。無ければ nullptr。CPP-VOC-015 の Find）。
        [[nodiscard]] const ModelMorphs* FindMorphs() const { return m_morphs.get(); }

        /// @brief モーフを名前で探す（同じ名前が 2 つ以上なら、番号の小さい方）。
        /// @param name 日本語の名前（UTF-8。例: "まばたき"）
        /// @return モーフの番号（モーフの表が無いか、名前が無ければ std::nullopt）
        [[nodiscard]] std::optional<std::uint32_t> TryGetMorphIndex(std::string_view name) const;

        /// @brief モーフの重みを置く（次の LateUpdate で当てる。今と同じ重みなら何もしない）。
        /// @param morph  モーフの番号（モーフの数より小さい。範囲の外はプログラムの誤りとしてアサートし、何もしない）
        /// @param weight 重み（ふつうは 0〜1。範囲の外の有限の値もそのまま受ける。有限でない値はアサートし、何もしない）
        /// @note  当てない種類（骨、UV など）のモーフは、重みを持つだけで何も変えない。モーションがキーで動かすモーフは、次の LateUpdate で
        ///        モーションの値に置き直される（効かないのに、毎フレーム別の重みを置くと、毎フレーム差分の足し直しが起きる。
        ///        そのモーフをコードで動かすときは、モーションを外す）。
        void SetMorphWeight(std::uint32_t morph, float weight);

        /// @brief モーフの重み（SetMorphWeight か、モーション（LateUpdate でキーのあるモーフに置いた値と、SetMotion で 0 に戻した値）が
        ///        最後に置いた値。グループから配られた分は含まない。範囲の外はアサートし、0）。
        [[nodiscard]] float GetMorphWeight(std::uint32_t morph) const;

        /// @brief 頂点モーフの差分の列（モーフの表が無ければ nullptr。CPP-VOC-015 の Find）。MeshRenderer が、CanApplyMorphsTo のときだけ RenderItem に貸す。
        /// @note  列の場所が変わるのは SetMorphs のときだけ（LateUpdate は、重みが変わったときだけ中身を書き直し、版を進める）。
        [[nodiscard]] const MorphOffsetStream* FindMorphOffsetStream() const { return m_morphOffsets.get(); }

        /// @brief mesh をこの Animator でスキンして描くときの、レイの影の BLAS の覚え（スキンした位置と BLAS。7c-1 の ③）。Mesh ごとに 1 つ持ち（同じ骨の表の
        ///        Mesh を 2 つ以上この Animator で描いても取り合わない）、初めての Mesh なら作る。MeshRenderer がスキンの要求に貸し、RaytracingScene がレイの影の
        ///        フレームに作って更新する。GPU の物の覚えなので、const の Animator からも書き換えられる物を返す（中身は使われるまで空）。
        [[nodiscard]] SkinnedRaytracingResources* GetSkinnedRaytracingResources(const Mesh& mesh) const;

        /// @brief mesh にモーフを当てられるか（モーフの表があり、mesh の骨の表とモーフの表が、どちらもこの Animator のものと同じで、スキンの行がある）。
        /// @note  頂点モーフ（MeshRenderer が差分を貸すか）と材質モーフ（この Animator が Material に書くか）は、どちらもこの 1 つの条件で決める
        ///        （片方だけが効く形を作らない）。
        [[nodiscard]] bool CanApplyMorphsTo(const Mesh& mesh) const;

        /// @brief モーションを付け替える（時刻を 0 にして止め、次の LateUpdate でキーのある骨とモーフに置く。再生は始めない。PlayMotion で始める）。
        ///        nullptr で外す。
        /// @param motion モーション（ふつうは AssetManager::LoadMotion。nullptr 可。共有する資産。CPP-OWN-002）
        /// @note  骨の表があれば、トラックを骨の名前（cp932 の先頭 15 バイト）で、IK の on/off のトラックを鎖のある IK の骨の名前（cp932 の
        ///        先頭 20 バイト）で結びつける（MotionBinding）。骨の表が無ければ、SetSkeleton のときに結びつける。結びつけるたびに、原因ごとに
        ///        Warn を 1 回出す（骨に無い名前（数、キーの数、最初の 5 つの名前）、どの骨にも当たらない、15 バイトで切って同じ名前になる骨に当たった、
        ///        移動できない骨の 0 でない移動、IK の骨に無い IK の名前（数と最初の 5 つの名前））。
        ///        モーフの表があれば、モーフのトラックをモーフの名前（cp932 の先頭 15 バイト）で結びつける（MotionMorphBinding）。モーフの表が無ければ、
        ///        SetMorphs のときに結びつける。結びつけるたびに、原因ごとに Warn を 1 回出す（モーフに無い名前（数、キーの数、最初の 5 つの名前）、
        ///        15 バイトで切って同じ名前になるモーフに当たった（数）、当てない種類のモーフに当たった（数））。
        ///        小数のフレームのキーのクリップ（glTF、FBX など。9m1）は、骨のトラックを UTF-8 の名前（当たらなければ、最後の ':' までの名前空間の印を
        ///        外した名前）で、モーフのトラックを UTF-8 の名前で結びつける（切らない。MotionBinding と MotionMorphBinding の注。Warn の出し方は同じ）。
        ///        名前で当たらない骨のトラックのうち、人型の骨の印のあるトラックは、骨の表の同じ人型の骨に当てる（人型の移し。9m6。hips の移動を高さの比で
        ///        縮め、先に無い親の骨の回転を子へ移す。当てたトラックがあれば Info を 1 回出す）。
        ///        付け替えると、前のモーションが動かしていた骨だけを休みの値に戻し（回転は単位、移動は「移動できる」骨だけ 0）、前のモーションが
        ///        on/off を決めていた IK の骨だけを on に戻し（コードで置いた off には戻らない）、前のモーションが動かしていたモーフだけを重み 0 に戻す
        ///        （コードで置いたほかのモーフの重みは残る）。CrossFadeMotion で混ぜている間なら、混ぜをやめ、混ぜていた骨・IK・モーフ（次と前の
        ///        どちらかのモーションが動かしていた物）を全部、休みの値に戻す。剛体を骨の姿勢へ置き直す。
        void SetMotion(std::shared_ptr<const MotionClip> motion);

        /// @brief 今の姿勢から motion へ、fadeSeconds 秒かけて混ぜて切り替え、motion を再生の向きの始め（速さが 0 以上なら 0 フレーム、負なら最後の
        ///        フレーム）から再生する（混ぜている間も、前のモーションはそれまでの時刻、再生の状態、速さ、ループのまま進む）。nullptr なら、
        ///        今のモーションが動かしている骨、IK、モーフを休みの値へ混ぜてから外す。剛体は置き直さない（揺れが続く）。
        /// @param motion      次のモーション（nullptr 可。共有する資産。CPP-OWN-002）
        /// @param fadeSeconds 混ぜる秒数（0 以上の有限の値。0 なら、SetMotion の後に、時刻を再生の向きの始めに置いて PlayMotion を呼ぶのと同じ（剛体も
        ///                    置き直す）。有限でない値と負の値は、プログラムの誤りとしてアサートし、何もしない）
        /// @note  重み w は、経過の秒数（Time の倍率を掛けた deltaTime を足した物。モーションの速さは掛けない）÷ fadeSeconds。混ぜる物と値:
        ///        - 両方のモーションにキーのある骨とモーフ: 前のモーションの値から次のモーションの値へ（回転は Slerp、移動は Lerp、重みは Lerp）。
        ///        - 前のモーションだけ: 休みの値へ（回転は単位、移動は 0、モーフは 0。SetMotion が戻す値と同じ）。
        ///        - 次のモーションだけ: 混ぜ始めの値（呼んだときにコード、BoneSwing、インスペクターが置いていた値）から。混ぜている間は、その骨とモーフに
        ///          コードで置いた値は効かない。
        ///        - IK の on/off（混ぜられない）: w が 0.5 より小さい間は前の値、0.5 以上で次の値（前のモーションだけの IK は on）。
        ///        - 移動は「移動できる」骨だけ。w が 1 のフレームは、補間を通さずに次の値と休みの値を置き、混ぜを終える（前のモーションを外す）。
        ///        結びつけと Warn は SetMotion と同じく、次のモーションを結びつけるときに出す（前のモーションは結びつけ直さない）。
        ///        混ぜている間にもう一度呼ぶと、その時の姿勢（前のフレームに置いた混ぜた値。骨、IK、モーフ）を凍らせて混ぜ始めの値にし、前のモーションを
        ///        外す（3 本目を持たない。同じフレームの Update でコードが置いた値は凍らせない）。ただし、混ぜ始めから LateUpdate を 1 回も通っていない間
        ///        （同じフレームに 2 回呼んだときと、Animator を無効にしている間）は、呼んだときの値（その Update でコードが置いた値も含む）を凍らせる。
        ///        PlayMotion、PauseMotion、SetMotionFrame、SetMotionLooping、SetMotionSpeed は、次のモーションにだけ効く（次のモーションの速さとループは、
        ///        呼ぶ前の値を引き継ぐ）。SetSkeleton と SetMorphs は混ぜを終える（前のモーションだけが動かしていた物は休みの値になる）。
        ///        混ぜている間は、重みが毎フレーム変わるので、止めている間もポーズの計算とモーフの書き直しが毎フレーム起きる。
        void CrossFadeMotion(std::shared_ptr<const MotionClip> motion, float fadeSeconds);

        /// @brief 今の姿勢から motion へ、blendSeconds 秒かけて慣性化で切り替え、motion を再生の向きの始めから再生する（Backlog 21）。前のモーションは
        ///        外し、骨は次のモーションの標本だけを取る。nullptr なら、今のモーションが動かしている骨、IK、モーフを休みの値へ移してから外す。
        ///        剛体は置き直さない（揺れが続く）。
        /// @param motion       次のモーション（nullptr 可。共有する資産。CPP-OWN-002）
        /// @param blendSeconds 切り替える秒数（0 以上の有限の値。0 なら CrossFadeMotion の 0 秒と同じ。有限でない値と負の値は、プログラムの誤りとして
        ///                     アサートし、何もしない）
        /// @note  骨ごとに、呼んだ時の今の姿勢（前のフレームに置いた値。混ぜか慣性化の途中なら、その出力）と、次のモーションの最初の標本（キーの無い骨は
        ///        休みの値）の差を作り（回転は軸と角度、移動は向きと長さ）、前のフレームの姿勢との差から始めの速さを作る（MakeInertialBoneOffset）。
        ///        毎フレーム、差を 5 次の多項式で blendSeconds 秒で 0 へ減らし（行き過ぎない。速い骨は早く着く）、次のモーションの標本に足して置く。
        ///        骨の表は CrossFadeMotion と同じ（前のモーションだけの骨は休みの値へ、次だけの骨は呼んだ時の値から）。移動は「移動できる」骨だけ。
        ///        IK の on/off は、始めから次の値（前のモーションだけの IK は on）。モーフは CrossFadeMotion と同じく、前のモーションのモーフの標本だけを
        ///        進めながら、重み（経過 ÷ 秒数）で線形に混ぜる。経過が秒数に着いたフレームは、次の標本と休みの値をそのまま置き、前のモーションを外す。
        ///        途中でもう一度呼ぶと、その時の出力と、その前のフレームの出力から差と速さを作り直す（凍らせない。速さが続く）。途中の CrossFadeMotion は、
        ///        その時の出力を混ぜ始めの値にする。PlayMotion などと SetSkeleton・SetMorphs・SetMotion の扱いは CrossFadeMotion と同じ。
        ///        前のフレームの秒数が 0（倍率 0 の間）・有限でない・kInertialMaxVelocityDeltaSeconds より長いときと、前のフレームが無いときは、速さを 0 にする。
        void InertializeMotion(std::shared_ptr<const MotionClip> motion, float blendSeconds);

        /// @brief CrossFadeMotion か InertializeMotion で切り替えている途中か（慣性化の途中は IsMotionInertializing も true）。
        [[nodiscard]] bool IsMotionCrossFading() const { return m_crossFade.m_isActive; }

        /// @brief InertializeMotion で切り替えている途中か。
        [[nodiscard]] bool IsMotionInertializing() const { return m_crossFade.m_isActive && m_crossFade.m_isInertial; }

        /// @brief 次のモーションの重み（0〜1。切り替えていなければ 1。慣性化の途中は、モーフを混ぜる重みと同じく、経過 ÷ 秒数）。
        [[nodiscard]] float GetMotionCrossFadeWeight() const;

        /// @brief 付けているモーション（無ければ nullptr。CPP-VOC-015 の Find）。
        [[nodiscard]] const MotionClip* FindMotion() const { return m_motion.m_clip.get(); }

        /// @brief 付けているモーション（共有の参照。欄の表が読む。エンジン化の E2 ②）。
        [[nodiscard]] const std::shared_ptr<const MotionClip>& GetMotion() const { return m_motion.m_clip; }

        /// @brief モーションを再生する（LateUpdate ごとに、deltaTime × 30 × 速さ のフレームだけ進む。速さが負なら戻る）。
        /// @note  ループしないモーションで、時刻が再生の向きの終わりにあれば、反対の端から始める（速さが 0 以上で最後のフレームにあれば 0 フレームから、
        ///        負で 0 フレームにあれば最後のフレームから）。モーションが無ければ何もしない（IsMotionPlaying は false のまま）。
        void PlayMotion();

        /// @brief モーションを止める（時刻はそのまま。キーのある骨とモーフは、止めている間もその時刻の値に置き換える）。
        void PauseMotion();

        /// @brief モーションを再生しているか（ループしないモーションは、再生の向きの終わり（速さが負なら 0 フレーム）に着くと false になる）。
        [[nodiscard]] bool IsMotionPlaying() const { return m_motion.m_isPlaying; }

        /// @brief モーションの時刻を置く（次の LateUpdate で、その時刻の値を置く）。
        /// @param frame フレーム（30 fps。小数可。[0, 最後のフレーム] に収める（最後のフレームは MotionClip::GetDurationFrames。小数のフレームの
        ///              クリップでは小数もある）。モーションが無ければ 0。有限でない値はアサートし、何もしない）
        void SetMotionFrame(float frame);

        /// @brief モーションの時刻（フレーム。30 fps）。
        [[nodiscard]] float GetMotionFrame() const { return m_motion.m_frame; }

        /// @brief 最後のフレームに着いたら 0 フレームに戻って続けるか（既定は false。false なら、最後のフレームで止まる）。速さが負なら、
        ///        0 フレームの手前で最後のフレームの側へ回って続ける（false なら、0 フレームで止まる）。
        void SetMotionLooping(bool isLooping) { m_motion.m_isLooping = isLooping; }

        /// @brief ループするか。
        [[nodiscard]] bool IsMotionLooping() const { return m_motion.m_isLooping; }

        /// @brief 再生の速さを置く。
        /// @param speed 倍率（既定は 1。負の値で逆に再生する。0 なら進まない。有限でない値はアサートし、何もしない）
        void SetMotionSpeed(float speed);

        /// @brief 再生の速さ。
        [[nodiscard]] float GetMotionSpeed() const { return m_motion.m_speed; }

        /// @brief 剛体とジョイントの表を付け替える（次の LateUpdate で物理の世界を作り直し、剛体を骨の姿勢へ置き直して揺らし始める）。
        ///        nullptr で外す（次の LateUpdate から物理なしで計算する）。
        /// @param physics 剛体とジョイントの表（ふつうは Mesh::FindPhysics()。SetSkeleton に渡した骨の表と同じ Mesh のものを渡す。共有する資産。CPP-OWN-002）
        /// @note  SetSkeleton の後に呼ぶ（SetSkeleton は物理の表を変えず、物理の世界を作り直す）。物理の世界は LateUpdate で、GetServices() の
        ///        ModelPhysicsRuntime を使って作る（ここでは作らない）。骨の表の骨の数が物理の表を作ったときの骨の数と違うか、ModelPhysicsRuntime が
        ///        初期化されていなければ、作るときに Error を 1 回出し、表は持つが揺らさない（物理なしで計算する）。
        void SetPhysics(std::shared_ptr<const ModelPhysics> physics);

        /// @brief 剛体とジョイントの表（SetPhysics で渡したもの。無ければ nullptr。CPP-VOC-015 の Find）。
        [[nodiscard]] const ModelPhysics* FindPhysics() const { return m_physics.get(); }

        /// @brief 物理で揺らすかを置く（既定は true）。false にすると、次の LateUpdate から物理なしで計算する（モーションを止めている間でも、
        ///        物理の結果の行と GetBoneModelMatrix は残らない）。false から true に戻すと、剛体を骨の姿勢へ置き直してから揺らし始める。
        void SetPhysicsEnabled(bool isEnabled);

        /// @brief 物理で揺らすか（SetPhysicsEnabled の値。物理の表や世界が無くて揺らしていないときも、置いた値を返す）。
        [[nodiscard]] bool IsPhysicsEnabled() const { return m_isPhysicsEnabled; }

        /// @brief 次の LateUpdate で、剛体を骨の姿勢へ置き直して速度を 0 にし、骨を止めたまま少し刻んで落ち着かせる（ModelPhysicsWorld::Reset）。
        /// @note  SetPhysics、SetSkeleton、ResetPose、SetMotion、SetMotionFrame（時刻が変わったとき）、終わりからの PlayMotion、SetPhysicsEnabled（false から
        ///        true）、0 秒の CrossFadeMotion も、同じく置き直す。ループの継ぎ目（逆向きも）と、0 秒より長い CrossFadeMotion では置き直さない
        ///        （骨に付いて動く剛体が 1 フレームで 1 m より大きく動いたときは、ModelPhysicsWorld が置き直す）。物理で揺らしていなければ、次に揺らし始める
        ///        ときに置き直す。
        void ResetPhysics();

        /// @brief 揺れものの減衰の倍率を置く（剛体の移動と回転の減衰（PMX の値を換算した Jolt の係数）に掛ける。既定は 1 で、PMX の値のまま）。
        /// @param scale 倍率（0 以上。下げると速度が残り、スカートなどがゆったり大きく揺れ、減衰が 1 の剛体（回った後に傾いたままになる飾りなど）も
        ///              戻りやすくなる（どれだけ戻るかは README の「調整の口」の数）。0 なら減衰なし。有限でない値と負の値は、プログラムの誤りとして
        ///              アサートし、何もしない）
        /// @note  調整の倍率の 4 つの setter は、値を持って印を立てるだけ（今と同じ値なら何もしない）。次の LateUpdate で、刻む前に物理の世界へ当てる
        ///        （ModelPhysicsWorld::SetTuning。剛体は置き直さないので、揺れは続く）。物理の世界を作り直すとき（SetPhysics、SetSkeleton）も、この値で作る。
        ///        物理の表が無い間や、物理を off にしている間も、値は持つ。
        void SetPhysicsDampingScale(float scale);

        /// @brief 揺れものの減衰の倍率（既定は 1）。
        [[nodiscard]] float GetPhysicsDampingScale() const { return m_physicsTuning.m_dampingScale; }

        /// @brief 揺れものの移動のばねの倍率を置く（ジョイントの移動のばねの硬さに掛ける。既定は 1。当て方は SetPhysicsDampingScale の説明）。
        /// @param scale 倍率（0 以上。下げると休みの位置へ引く力が弱まり、スカートなどが広がる。0 なら移動のばねを切る。有限でない値と負の値はアサートし、何もしない）
        void SetPhysicsLinearSpringScale(float scale);

        /// @brief 揺れものの移動のばねの倍率（既定は 1）。
        [[nodiscard]] float GetPhysicsLinearSpringScale() const { return m_physicsTuning.m_linearSpringScale; }

        /// @brief 揺れものの回転のばねの倍率を置く（ジョイントの回転のばねの硬さに掛ける。既定は 1。当て方は SetPhysicsDampingScale の説明）。
        /// @param scale 倍率（0 以上。下げると休みの向きへ戻す力が弱まる。0 なら回転のばねを切る。有限でない値と負の値はアサートし、何もしない）
        void SetPhysicsAngularSpringScale(float scale);

        /// @brief 揺れものの回転のばねの倍率（既定は 1）。
        [[nodiscard]] float GetPhysicsAngularSpringScale() const { return m_physicsTuning.m_angularSpringScale; }

        /// @brief 揺れものの回転の制限の倍率を置く（ジョイントの、範囲のある回転の軸の範囲を、広げる向きにだけ掛ける。固定と自由の軸は変えない。既定は 1。
        ///        当て方は SetPhysicsDampingScale の説明）。
        /// @param scale 倍率（1 以上。上げると髪などがよく回って大きく揺れるが、MMD のデータ（PMX の回転の制限）から離れ、範囲のある軸の全部（髪のほかの
        ///              飾りなども）が大きく回る。0 を含む範囲は両端が倍率倍になり、0 を含まない範囲（下限と上限が同じ符号）は、0 に近い端を
        ///              そのままにして、遠い端だけが倍率倍になる（PMX の値で [10°, 30°] の軸は、倍率 2 で [10°, 60°] になる）。
        ///              回転の範囲は [−π, π] に収める。有限でない値と 1 より小さい値はアサートし、何もしない）
        void SetPhysicsRotationLimitScale(float scale);

        /// @brief 揺れものの回転の制限の倍率（既定は 1）。
        [[nodiscard]] float GetPhysicsRotationLimitScale() const { return m_physicsTuning.m_rotationLimitScale; }

        /// @brief 揺れもの（VRM の SpringBone。9 の段の 9m3 の ③）の表を付け替える（次の LateUpdate から、今の姿勢から置き直して揺らす）。
        ///        nullptr で外す。
        /// @param springBones 揺れものの表（ふつうは Mesh::FindSpringBones()。SetSkeleton に渡した骨の表と同じ Mesh のものを渡す。共有する資産。CPP-OWN-002）
        /// @note  一般の骨の表（ModelSkeletonKind::General）で、骨の数が表を作ったときと同じときだけ揺らす（違えば Error を 1 回出し、表は持つが揺らさない）。
        ///        PMX の剛体の揺れもの（SetPhysics）とは別の道で、Jolt を使わない。ワールドで計算するので、物を動かすと揺れる。
        void SetSpringBones(std::shared_ptr<const ModelSpringBones> springBones);

        /// @brief 揺れものの表（SetSpringBones で渡したもの。無ければ nullptr。CPP-VOC-015 の Find）。
        [[nodiscard]] const ModelSpringBones* FindSpringBones() const { return m_springBones.get(); }

        /// @brief 揺れもの（SpringBone）で揺らすかを置く（既定は true）。false にすると、次の LateUpdate から揺れものなしで計算し、true に戻すと、
        ///        今の姿勢から置き直して揺らし始める。
        void SetSpringBoneEnabled(bool isEnabled);

        /// @brief 揺れもの（SpringBone）で揺らすか（SetSpringBoneEnabled の値）。
        [[nodiscard]] bool IsSpringBoneEnabled() const { return m_isSpringBoneEnabled; }

        /// @brief 揺れもの（SpringBone）の硬さの倍率を置く（作者の stiffness に掛ける。既定は 1）。
        /// @param scale 倍率（0 以上。有限でない値と負の値は、プログラムの誤りとしてアサートし、何もしない）
        void SetSpringBoneStiffnessScale(float scale);

        /// @brief 揺れもの（SpringBone）の重力の倍率を置く（作者の gravityPower に掛ける。既定は 1。範囲は SetSpringBoneStiffnessScale と同じ）。
        void SetSpringBoneGravityScale(float scale);

        /// @brief 揺れもの（SpringBone）の抵抗の倍率を置く（作者の dragForce に掛け、0〜1 に収める。既定は 1。範囲は SetSpringBoneStiffnessScale と同じ）。
        void SetSpringBoneDragScale(float scale);

        /// @brief 揺れもの（SpringBone）の調整の倍率。
        [[nodiscard]] const SpringBoneTuning& GetSpringBoneTuning() const { return m_springBoneTuning; }

        /// @brief 次の LateUpdate で、揺れもの（SpringBone）を今の姿勢から置き直す（揺れを捨てる）。
        void ResetSpringBones() { m_springBoneSolver.Reset(); }

        /// @brief 揺れもの（SpringBone）で揺らしているか（表があり、揺らす設定で、骨の表が一般の骨の表で骨の数が合う）。
        [[nodiscard]] bool IsSpringBoneActive() const;

        /// @brief 体の当たりの表（腕を体から出す押し出し）を付け替える（今の補正はポーズから外し、次の LateUpdate から新しい表で押し出す）。nullptr で外す。
        /// @param colliders 体の当たりの表（ふつうは Mesh::FindBodyColliders()。SetSkeleton に渡した骨の表と同じ Mesh のものを渡す。共有する資産。CPP-OWN-002）
        /// @note  一般の骨の表（ModelSkeletonKind::General）で、骨の数が表を作ったときと同じときだけ押し出す（違えば押し出さない。Error は出さない）。
        void SetBodyColliders(std::shared_ptr<const ModelBodyColliders> colliders);

        /// @brief 体の当たりの表（SetBodyColliders で渡したもの。無ければ nullptr。CPP-VOC-015 の Find）。
        [[nodiscard]] const ModelBodyColliders* FindBodyColliders() const { return m_bodyColliders.get(); }

        /// @brief 腕を体から出す押し出しの効く時を置く（既定は Auto。効かなくなったら、次の LateUpdate で補正をポーズから外す）。
        void SetArmBodyPushMode(ArmBodyPushMode mode);

        /// @brief 腕を体から出す押し出しの効く時（SetArmBodyPushMode の値）。
        [[nodiscard]] ArmBodyPushMode GetArmBodyPushMode() const { return m_armBodyPushMode; }

        /// @brief 腕と体の間に空ける幅を置く（m。既定は 0.01。体の当たりの測りの誤差を吸う）。
        /// @param margin 幅（0 以上。有限でない値と負の値は、プログラムの誤りとしてアサートし、何もしない）
        void SetBodyMargin(float margin);

        /// @brief 腕と体の間に空ける幅（m。SetBodyMargin の値）。
        [[nodiscard]] float GetBodyMargin() const { return m_bodyMargin; }

        /// @brief 腕を体から出す押し出しが効いているか（体の当たりの表と骨の表が合い、効く時の設定に当たる）。
        [[nodiscard]] bool IsArmBodyPushActive() const;

        /// @brief 前の LateUpdate の後の、腕の補正の角度（度。効いていなければ 0）。
        [[nodiscard]] float GetArmBodyCorrectionDegrees(BodyArmSide side) const { return m_armBodySolver.GetCorrectionDegrees(side); }

        /// @brief 前の LateUpdate で物理を刻んだ数（物理で揺らしていないフレームと、時間の倍率 0 のフレームでは 0）。
        [[nodiscard]] std::uint32_t GetPhysicsStepCount() const { return m_physicsStepCount; }

        /// @brief 物理の世界（作れているときだけ。物理を off にしている間も持つ。無ければ nullptr。テストとデバッグで剛体の姿勢を読む口）。
        [[nodiscard]] const ModelPhysicsWorld* FindPhysicsWorld() const { return m_physicsWorld.get(); }

        /// @brief 揺れものの調整の倍率（SetPhysicsDampingScale などで置いた値）。
        [[nodiscard]] const ModelPhysicsTuning& GetPhysicsTuning() const { return m_physicsTuning; }

    private:
        /// @brief 結びついたトラック 1 本の、骨の番号と、覚えた標本。
        struct MotionBoneSample {
            std::size_t m_trackIndex = 0;  ///< クリップのトラックの番号
            std::uint32_t m_boneIndex = 0; ///< 当たった骨の番号
            BoneLocalPose m_pose;          ///< MotionLayer の時刻の標本（時刻か結びつけが変わったときだけ取り直す）
        };

        /// @brief 結びついた IK の on/off のトラック 1 本の、IK の骨の番号と、覚えた標本。
        struct MotionIkSample {
            std::size_t m_trackIndex = 0;  ///< クリップの IK のトラックの番号
            std::uint32_t m_boneIndex = 0; ///< 当たった IK の骨の番号
            bool m_isEnabled = true;       ///< MotionLayer の時刻の標本（時刻か結びつけが変わったときだけ取り直す）
        };

        /// @brief 結びついたモーフのトラック 1 本の、モーフの番号と、覚えた標本。
        struct MotionMorphSample {
            std::size_t m_trackIndex = 0;   ///< クリップのモーフのトラックの番号
            std::uint32_t m_morphIndex = 0; ///< 当たったモーフの番号
            float m_weight = 0.0f;          ///< MotionLayer の時刻の標本（時刻か結びつけが変わったときだけ取り直す）
        };

        /// @brief 混ぜる物 1 つ（骨、IK の骨、モーフ）の番号と、次と前のモーションの標本の番号。
        /// @note  次の標本が無い物（kNoMotionSample）は、前のモーションだけが動かす物（休みの値へ混ぜる）。前の標本が無い物（kNoMotionSample か
        ///        kFrozenMotionSample）は、混ぜ始めの値から混ぜる（次のモーションだけが動かす物と、割り込みで凍らせた物）。
        struct CrossFadeTarget {
            std::uint32_t m_index = 0;      ///< 骨の番号（IK は IK の骨の番号）かモーフの番号
            std::size_t m_targetSample = 0; ///< 次のモーションの標本の番号（m_motion の標本の列）
            std::size_t m_sourceSample = 0; ///< 前のモーションの標本の番号（m_crossFadeSource の標本の列）
        };

        /// @brief CrossFadeMotion の混ぜの状態（混ぜ始めに作り、毎フレームは読むだけ。列は次の混ぜで使い回す）。
        struct MotionCrossFade {
            bool m_isActive = false;                           ///< 混ぜている途中か
            bool m_hasApplied = false;                         ///< 混ぜ始めから、混ぜた値を 1 回でも置いたか（割り込みで凍らせる値の取り方を決める）
            float m_elapsedSeconds = 0.0f;                     ///< 経過の秒数（Time の倍率を掛けた deltaTime を足した物）
            float m_durationSeconds = 0.0f;                    ///< 混ぜる秒数（0 より大きい）
            std::vector<BoneLocalPose> m_startPoses;           ///< 混ぜ始めの、全部の骨のローカルのポーズ
            std::vector<std::uint8_t> m_startIks;              ///< 混ぜ始めの、全部の骨の IK の on/off（1 が on）
            std::vector<float> m_startMorphWeights;            ///< 混ぜ始めの、全部のモーフの重み
            std::vector<CrossFadeTarget> m_bones;              ///< 混ぜる骨（次か前のモーションが動かす骨。骨の番号の順）
            std::vector<CrossFadeTarget> m_iks;                ///< 混ぜる IK の骨（同じ）
            std::vector<CrossFadeTarget> m_morphs;             ///< 混ぜるモーフ（同じ）
            bool m_isInertial = false;                         ///< 慣性化か（InertializeMotion。骨は m_inertialOffsets で置き、IK は始めから次の値）
            std::vector<InertialBoneOffset> m_inertialOffsets; ///< 慣性化の骨ごとの差（m_bones と同じ順。慣性化でなければ空）
        };

        /// @brief 標本の番号の印: 動かさない（kNoMotionSample）と、動かすが凍らせた値を使う（kFrozenMotionSample。割り込みの前に混ぜていた物）。
        static constexpr std::size_t kNoMotionSample = static_cast<std::size_t>(-1);
        static constexpr std::size_t kFrozenMotionSample = static_cast<std::size_t>(-2);

        /// @brief 1 本のモーションの再生の状態（クリップ、結びつけ、トラックごとの標本の覚え、時刻、速さ、再生中か、ループか）。
        struct MotionLayer {
            std::shared_ptr<const MotionClip> m_clip;      ///< モーション（AssetManager と共有する資産。CPP-OWN-002）
            MotionBinding m_binding;                       ///< トラックごとの骨の番号（SetMotion と SetSkeleton で作り直す）
            MotionMorphBinding m_morphBinding;             ///< モーフのトラックごとのモーフの番号（SetMotion と SetMorphs で作り直す）
            std::vector<MotionBoneSample> m_boneSamples;   ///< 結びついたトラックごとの標本（トラックの順）
            std::vector<MotionIkSample> m_ikSamples;       ///< 結びついた IK の on/off のトラックごとの標本（トラックの順）
            std::vector<MotionMorphSample> m_morphSamples; ///< 結びついたモーフのトラックごとの標本（トラックの順）
            float m_frame = 0.0f;                          ///< 時刻（フレーム。[0, 最後のフレーム]）
            float m_speed = 1.0f;                          ///< 再生の速さ（有限の値。負なら逆に再生する）
            bool m_isPlaying = false;                      ///< 再生しているか
            bool m_isLooping = false;                      ///< 再生の向きの終わりで、反対の端へ回って続けるか
            bool m_isSampleNeeded = false;                 ///< 次に置くときに標本を取り直すか（時刻か結びつけが変わった）
        };

        /// @brief 材質モーフの元の値の覚え（モーフの表の材質の番号ごと）。
        struct MaterialMorphBase {
            std::weak_ptr<Material> m_material; ///< 元の値を写した Material（写していなければ空。手放された Material には書き戻さない）
            MaterialMorphValues m_values;       ///< 写した元の値（基本色、輪郭線の色、輪郭線の太さ）
            bool m_isActive = false;            ///< 前に当てたとき、この番号に効く材質モーフがあったか（Material が無くても立てる）
        };

        /// @brief 物理の世界を作り直した結果（揺らしていない理由を、インスペクターに出す）。
        enum class PhysicsWorldState : std::uint8_t {
            None,               ///< 物理の表が無い（世界を作らない）
            Ready,              ///< 世界がある
            BoneCountMismatch,  ///< 骨の表の骨の数が、物理の表を作ったときの骨の数と違う（骨の表が無いときも）
            GeneralSkeleton,    ///< 骨の表が一般の骨の表（物理の表は PMX の骨の表の物だけを揺らす。単位 ① のレビューの C11）
            RuntimeUnavailable, ///< 物理の準備（ModelPhysicsRuntime）が初期化されていない
            CreationFailed,     ///< 世界を作れなかった（ModelPhysicsWorld::Initialize が Error を出してある）
        };

        /// @brief モーションを置いた後に、ポーズを計算してスキンの行に詰める。物理で揺らす物は UpdatePhysics（毎フレーム）、ほかの物は
        ///        ポーズが変わったときだけ、計算の順に行列を作る（変わっていなければ何もしない）。物理の世界を作り直す印があれば、先に作り直し、
        ///        調整の倍率の印があれば、その後、刻む前に物理の世界へ当てる。
        ///        モーフの重みが変わっていれば、頂点モーフの差分を書き直し、材質モーフを当てる（材質の覚えがある間は、当てる条件と Material が
        ///        変わっていないかも確かめ、変わっていれば書き戻すか当て直す）。
        void LateUpdate(float deltaTime) override;

        /// @brief 材質の元の値を書き戻す（Animator を取り除くときと、GameObject を破棄するとき）。
        void OnDestroy() override;

        /// @brief 回転を確かめて置き、変わったら計算の印を付ける（インスペクターの回転の欄の覚えは読み直さない）。
        /// @return 置いたら true（範囲の外と、使えない回転では false）
        /// @note  長さ 1 に直した回転が今の回転と同じなら置かない。置いたときは、ModelPose がしまった後の値と、置く前の値（値で写したもの）を比べ、
        ///        違うときだけ計算の印を付ける（ModelPose::SetLocal も長さ 1 に直すので、直した値どうしで比べると、同じ回転を違うと見ることがある）。
        bool ApplyBoneRotation(std::uint32_t boneIndex, const Quaternion& rotation);

        /// @brief 移動を確かめて置き、変わったら計算の印を付ける（SetBoneTranslation とモーションが使う）。
        void ApplyBoneTranslation(std::uint32_t boneIndex, const Vector3& translation);

        /// @brief モーションと骨の表がそろっていれば、骨と IK の on/off のトラックを結びつけて Warn を出し、骨と IK の標本の覚えを作り直す
        ///        （次の LateUpdate で標本を取る。SetSkeleton と SetMotion が呼ぶ）。
        void BindMotionBones();

        /// @brief モーションとモーフの表がそろっていれば、モーフのトラックを結びつけて Warn を出し、モーフの標本の覚えを作り直す
        ///        （次の LateUpdate で標本を取る。SetMorphs と SetMotion が呼ぶ。前の表の番号を残さない）。
        void BindMotionMorphs();

        /// @brief layer が再生中なら、時刻を deltaTime × 30 × 速さ だけ進める（速さが負なら戻す）。ループなら反対の端の側へ回し（前向きは最後のフレームで
        ///        割った余り、逆向きは 0 の手前で最後のフレームから引いた所）、ループしないなら再生の向きの終わり（最後のフレームか 0 フレーム）で止める。
        static void AdvanceMotion(MotionLayer& layer, float deltaTime);

        /// @brief layer の時刻か結びつけが変わっていれば、骨・IK・モーフの標本を取り直す（変わっていなければ何もしない）。
        /// @param shouldSampleBones false なら、骨と IK の標本は取らない（慣性化の前のモーションは、モーフの標本だけを使う）
        static void SampleMotion(MotionLayer& layer, bool shouldSampleBones = true);

        /// @brief 今のモーションの標本を取り直してから（SampleMotion）、覚えた標本を結びついた骨に置く（移動は「移動できる」骨だけ。IK の on/off は
        ///        結びついた IK の骨に置く）。その後に、モーフの重みを結びついたモーフに置く（同じ値なら印を立てない）。
        void ApplyMotion();

        /// @brief 混ぜの表（m_crossFade の骨、IK、モーフ）を、次のモーション（m_motion。結びつけた後）の標本と、前の側の印から作る。
        /// @param sourceBones  骨ごとの、前の標本の番号か印（骨の数。kNoMotionSample は前の側が動かさない骨、kFrozenMotionSample は凍らせた骨）
        /// @param sourceIks    IK の骨ごと（骨の数。同じ）
        /// @param sourceMorphs モーフごと（モーフの数。同じ）
        void BuildCrossFadeTargets(std::span<const std::size_t> sourceBones, std::span<const std::size_t> sourceIks, std::span<const std::size_t> sourceMorphs);

        /// @brief 混ぜの表の骨、IK、モーフに、重み weight（0 以上 1 未満）で混ぜた値を置く（ApplyMotion が、混ぜている途中に呼ぶ）。
        void ApplyCrossFade(float weight);

        /// @brief 混ぜの表の骨 1 本の、重み weight で混ぜた回転と移動（移動は、呼ぶ側が「移動できる」骨にだけ使う）。
        [[nodiscard]] BoneLocalPose BlendCrossFadeBone(const CrossFadeTarget& target, float weight) const;

        /// @brief 混ぜの表の position 番目の骨の、切り替えの出力（混ぜなら BlendCrossFadeBone、慣性化なら次の標本か休みの値に差を足した値）。
        [[nodiscard]] BoneLocalPose GetTransitionBone(std::size_t position, float weight) const;

        /// @brief 混ぜの表の IK の骨 1 本が、重み weight で on か（0.5 より小さければ前の側、以上なら次の側の on/off）。
        [[nodiscard]] bool IsCrossFadeIkEnabled(const CrossFadeTarget& target, float weight) const;

        /// @brief 混ぜの表の IK の骨 1 本の、切り替えの出力の on/off（慣性化なら、始めから次の側の値）。
        [[nodiscard]] bool IsTransitionIkEnabled(const CrossFadeTarget& target, float weight) const;

        /// @brief CrossFadeMotion と InertializeMotion の本体（seconds の決まりは CrossFadeMotion の fadeSeconds と同じ。isInertial で、骨の置き方と
        ///        IK の切り替えを選ぶ）。
        void StartMotionTransition(std::shared_ptr<const MotionClip> motion, float seconds, bool isInertial);

        /// @brief 混ぜの表のモーフ 1 つの、重み weight で混ぜた重み。
        [[nodiscard]] float BlendCrossFadeMorph(const CrossFadeTarget& target, float weight) const;

        /// @brief 混ぜの表の骨と IK の骨を休みの値に置く（回転は単位、移動は「移動できる」骨だけ 0、IK は on）。
        /// @param shouldRestOnlySourceDriven true なら、前のモーションだけが動かす物（次の標本が無い物）だけ
        void RestCrossFadeBones(bool shouldRestOnlySourceDriven);

        /// @brief 混ぜの表のモーフを重み 0 に置く（shouldRestOnlySourceDriven は RestCrossFadeBones と同じ）。
        void RestCrossFadeMorphs(bool shouldRestOnlySourceDriven);

        /// @brief 混ぜをやめる（前のモーションを外し、表を空にする。値は置かない。列の確保は残す）。
        void ClearCrossFade();

        /// @brief 重みを置き、変わったら、そのモーフの種類で頂点か材質の印を立てる（グループは子の種類で。SetMorphWeight とモーション（ApplyMotion、SetMotion）が使う）。
        /// @note  範囲と有限かは、呼ぶ側が確かめてある。
        void ApplyMorphWeight(std::uint32_t morph, float weight);

        /// @brief 頂点モーフの差分の列を今の重みにし、書き換えたら版を進める（LateUpdate が、頂点の印が立っているときだけ呼ぶ）。
        void WriteMorphs();

        /// @brief LateUpdate が、材質の印が立っているか、材質の覚えがあるときに呼ぶ。MeshRenderer の Mesh に CanApplyMorphsTo が true なら、
        ///        印が立っているか Material が差し替わっていれば ApplyMaterialMorphs で当て、false なら RestoreMaterialMorphBases で書き戻す
        ///        （印は立てたままにし、また true になったときに当てる）。
        void UpdateMaterialMorphs();

        /// @brief 材質ごとの係数を作り、効く材質モーフのある Material に、覚えた元の値に係数を当てた値を setter で書く（効き始める Material は、
        ///        書く前に元の値を写して覚える。効かなくなった Material と、差し替わる前の Material には元の値を書き戻す）。
        ///        同じ Material をほかの番号で覚えていれば、Material からでなく、その覚えから元の値を写す（2 つの番号に同じ Material を
        ///        置いても二重に当てず、書き戻すと元の値に戻る。書く値は後の番号が勝つ）。
        /// @param materials MeshRenderer の Material（サブメッシュの番号の順。番号が無いか nullptr の材質には当てない）
        void ApplyMaterialMorphs(std::span<const std::shared_ptr<Material>> materials);

        /// @brief 覚えた元の値を、生きている Material に書き戻し、覚えを全部消す。
        void RestoreMaterialMorphBases();

        /// @brief 前に当てた番号のどれかで、Material が materials の同じ番号の Material から差し替わったか（どれも同じままなら false）。
        [[nodiscard]] bool HasMaterialMorphTargetChanged(std::span<const std::shared_ptr<Material>> materials) const;

        /// @brief 物理の世界を作り直す（LateUpdate が、作り直す印のときだけ呼ぶ。setter の中では GetServices() を使わないため）。
        ///        前の世界は壊す（あれば、物理の結果の行を残さないように、ポーズの計算の印を立てる）。物理の表があり、骨の数が同じで、
        ///        GetServices() の ModelPhysicsRuntime が初期化されていれば、世界を作ってリセットの印を立てる。作れなければ Error を 1 回出す。
        void RebuildPhysicsWorld();

        /// @brief 物理で揺らしているか（物理の表と骨の表と世界があり、作り直す印が無く、有効）。
        [[nodiscard]] bool IsPhysicsActive() const;

        /// @brief 調整の倍率の 1 つ（m_physicsTuning のメンバ）を置き、変わったら、次の LateUpdate で物理の世界へ当てる印を立てる（4 つの setter が、
        ///        値を確かめてから呼ぶ）。
        void ApplyPhysicsTuningScale(float& target, float scale);

        /// @brief 物理で揺らす物の 1 フレーム: 物理の前の骨を計算し、リセットの印があれば剛体を骨の姿勢へ置き直し、deltaTime が 0 より大きければ刻み、
        ///        物理で動く骨に剛体の姿勢を置き、物理後変形の骨を計算して、スキンの行に詰める（時間の倍率 0 で、リセットもポーズの変化も無ければ何もしない）。
        void UpdatePhysics(float deltaTime);

        /// @brief 揺れものの表が骨の表に合うか（どちらもあり、骨の表が一般の骨の表で、骨の数が同じ）。
        [[nodiscard]] bool IsSpringBoneTableMatched() const;

        /// @brief 揺れものの表と骨の表が両方あって合わなければ、Error を 1 回出す（SetSkeleton と SetSpringBones が、表を置いた後に呼ぶ）。
        void ReportSpringBoneMismatch() const;

        /// @brief 腕を体から出す 1 フレーム（LateUpdate が、モーションを置いた後、物理と揺れものの前に呼ぶ）。効いていれば、ポーズが変わったか補正が残って
        ///        いるときだけ、ポーズを計算して押し出す。効いていなければ、前に書いた補正をポーズから外す。上腕のポーズを書き直したら m_isPoseDirty を立てる。
        void UpdateArmBodyPush(float deltaTime);

#if ENGINE_DEBUG_TOOLS
        /// @brief 骨の数と、骨を選ぶ欄（「番号: 名前」。PMX の番号の順に全部）、骨を線で出す欄を出す。選んだ骨は、親、変形階層、付与（元と比）、
        ///        IK の骨なら IK の文（ターゲット、回数、単位角、リンクごとの骨と制限）と「IK を解く」の欄と前の計算（回数と残りの距離。off なら距離）と、
        ///        モーションが on/off を決める IK の骨ならそのこと、
        ///        on の IK のリンクならそのこと、回転（度。このフレームワークの軸のオイラー角。FromEuler と ToEuler）、移動（移動できる骨だけ）を出す。
        /// @note  回転の欄は、表示している度とそれを作った回転を覚えて出す（毎フレーム ToEuler で読み直すと、表示が跳ねる）。
        ///        覚えを書き換えるのは、回転の欄の if の中、骨を選ぶ欄の if の中、SetSkeleton、SetBoneRotation、ResetPose の中だけ（FW12-DBG-003。
        ///        窓に出さない IDebugGui で呼ばれても覚えは変わらない）。コードで回し続けている骨（BoneSwing など）を選ぶと、
        ///        SetBoneRotation のたびに読み直すので、欄で直してもすぐ上書きされる。
        void OnDebugGui(IDebugGui& gui) override;

        /// @brief 休みの姿勢と違う骨だけを、1 本 1 行の、名前で骨を引いて SetBoneRotation と SetBoneTranslation を呼ぶ文にする
        ///        （`animator` を Animator の参照の名前にした文。受け手の後に続けて書けないので m_comments に入れる）。
        ///        名前で引けない骨（同じ名前の骨が前にある、名前が空、" と \ と制御文字を含む）は、番号で呼ぶ文にする。
        ///        全部の骨が休みの姿勢なら、そのことを 1 行で書く。off の IK の骨は、骨の行とは別に SetIkEnabled(..., false) を呼ぶ文にする
        ///        （ポーズが休みの姿勢でも、モーションの骨のキーで動く骨でも出す。IK の on/off は骨のキーでは決まらないため）。
        ///        モーションが on/off を決める IK の骨は出さない（貼っても、次のフレームでモーションの値に置き直される。その数をコメントに書く）。
        ///        IK の行の後に、モーフの重みの行を出す（AppendMorphDebugCode）。
        ///        物理の表があり、物理を off にしていれば、貼れば効く行に SetPhysicsEnabled(false) を足す（on は既定の値なので出さない）。
        ///        調整の倍率も、物理の表があり、既定の 1 でない物だけ、貼れば効く行（SetPhysicsDampingScale など）にする。
        [[nodiscard]] DebugCode BuildDebugCode() const override;

        /// @brief 「剛体を線で出す」が on のときだけ剛体の線を積み（DrawRigidBodies）、「骨を線で出す」が on のときだけ、親のある骨から親へ線を積み、
        ///        選んだ骨に軸を積む。「揺れものを線で出す」が on のときだけ、揺れものの関節と当たりの線を積む（DrawSpringBones）。
        ///        「体の当たりを線で出す」が on のときだけ、体の当たりの線を積む（DrawBodyColliders）。
        void OnDebugDraw(DebugDraw& draw) const override;

        /// @brief 剛体の形（球、箱、カプセル）を、演算ごとの色（骨に付いて動くは青、物理は赤、物理と骨の位置は黄）の線で積む。物理で揺らしていれば
        ///        剛体の絵の姿勢、揺らしていなければ骨の姿勢（剛体の休みの姿勢 × 骨のスキンの行列。骨が -1 の剛体は骨 0 番）で積む。ジョイントは積まない。
        void DrawRigidBodies(DebugDraw& draw) const;
        /// @brief 揺れもの（SpringBone）の関節（前の LateUpdate の頭から尾。揺らしたことがあるときだけ）と、当たりの球（今の骨の行列）を積む（9m3 の ③）。
        void DrawSpringBones(DebugDraw& draw) const;
        /// @brief 体の当たり（胴のカプセルと出っ張りの球と、腕の 3 本の線分のカプセル。今の骨の行列）を積む（腕を体から出す押し出し）。
        void DrawBodyColliders(DebugDraw& draw) const;

        /// @brief 物理の欄（「物理で揺らす」、「剛体を線で出す」、調整の倍率の 4 つの欄（減衰、移動のばね、回転のばねは 0〜2、回転の制限は 1〜3）、
        ///        剛体の数（演算ごと）とジョイントの数と前のフレームの刻みの数か揺らしていない理由の文）を出す
        ///        （OnDebugGui が表情の欄の後、骨を選ぶ欄の前に呼ぶ。物理の表が無ければ何も出さない。状態を変えるのは、欄が true を返したときだけ。FW12-DBG-003）。
        void ShowPhysicsDebugGui(IDebugGui& gui);
        /// @brief インスペクターの「揺れもの（SpringBone）」の欄（線を出すか、鎖・関節・当たりの数、揺らしているか。揺れものの表が無ければ何も出さない。
        ///        状態を変えるのは、欄が true を返したときだけ。9m3 の ③）。
        void ShowSpringBoneDebugGui(IDebugGui& gui);
        /// @brief インスペクターの「体の当たり」の欄（線を出すか、胴のカプセル・出っ張りの球・腕の数、押し出しが効いているか。体の当たりの表が無ければ
        ///        何も出さない。効く時・余白・補正の角度は Describe の欄。状態を変えるのは、欄が true を返したときだけ）。
        void ShowBodyColliderDebugGui(IDebugGui& gui);

        /// @brief 回転の欄の覚えが boneIndex の骨の値で、その骨の回転が覚えと違えば、ToEuler で読み直す（SetBoneRotation と ResetPose が呼ぶ）。
        void RefreshDebugRotation(std::uint32_t boneIndex);

        /// @brief 回転の欄の覚えを、boneIndex の骨の今の回転から作り直す（SetSkeleton と、骨を選ぶ欄の if の中が呼ぶ）。
        void ResetDebugRotation(std::uint32_t boneIndex);

        /// @brief 骨の回転を、欄に出す度にする（覚えがその骨の今の回転のものなら覚えた度、違えば ToEuler で読んだ度）。
        [[nodiscard]] Vector3 GetDebugRotationDegrees(std::uint32_t boneIndex) const;

        /// @brief モーションの文（名前とパス、トラックとキーの数、長さ、骨に無い名前、IK の on/off のトラックがあればその数、モーフのトラックが
        ///        あればその数とモーフに無い名前）と、再生する、フレーム、ループ、速さの欄を出す
        ///        （OnDebugGui がモーションを付けているときだけ呼ぶ。状態を変えるのは、欄が true を返したときだけ。FW12-DBG-003）。
        void ShowMotionDebugGui(IDebugGui& gui);

        /// @brief 混ぜている間の 1 行（前と次のモーションのファイルの名前、重み、経過と混ぜる秒数）を出す（OnDebugGui が、混ぜている途中だけ、
        ///        モーションの欄の前に呼ぶ）。
        void ShowCrossFadeDebugText(IDebugGui& gui) const;

        /// @brief 番号が、混ぜの表のどれかにあるか（インスペクターとコピーが、混ぜている間のモーションが動かす物を見るのに使う）。
        [[nodiscard]] static bool HasCrossFadeTarget(std::span<const CrossFadeTarget> targets, std::uint32_t index);

        /// @brief 骨をモーションが動かすか（今のモーションのキーがあるか、混ぜている骨か）。
        [[nodiscard]] bool IsBoneDrivenByMotion(std::uint32_t boneIndex) const;

        /// @brief IK の骨の on/off をモーションが決めるか（今のモーションのキーがあるか、混ぜている IK の骨か）。
        [[nodiscard]] bool IsIkDrivenByMotion(std::uint32_t boneIndex) const;

        /// @brief モーフの重みをモーションが動かすか（今のモーションのキーがあるか、混ぜているモーフか）。
        [[nodiscard]] bool IsMorphDrivenByMotion(std::uint32_t morph) const;

        /// @brief モーフの数と、表情の並び（ModelMorphs::GetExpressionOrder）の順に、当てる種類のモーフの重みの欄（0〜1。ラベルは
        ///        「名前###Morph 番号」）を出し、モーションが動かすモーフにはそのことを出す（OnDebugGui がモーションの欄の後、骨を選ぶ欄の前に呼ぶ。
        ///        モーフの表が無ければ何も出さない。状態を変えるのは、欄が true を返したときだけ。FW12-DBG-003）。
        void ShowMorphDebugGui(IDebugGui& gui);

        /// @brief 重みが 0 でなく、モーションが動かさないモーフを、1 つ 1 行の、名前でモーフを引いて SetMorphWeight を呼ぶ文にして code に足す
        ///        （名前で引けないモーフは番号で呼ぶ。骨の行と同じ決まり）。モーションが動かすモーフの数と、材質モーフが効いている材質の数を
        ///        コメントにする（BuildDebugCode が、骨と IK の行の後に呼ぶ。モーフの表が無ければ何も足さない）。
        void AppendMorphDebugCode(DebugCode& code) const;

        /// @brief 選んだ骨の IK の行を出す（鎖のある IK の骨なら IK の文と「IK を解く」の欄と前の計算（モーションが on/off を決める骨ならそのこと）、
        ///        データが使えない IK の骨ならそのこと、on の IK のリンクならそのこと。状態を変えるのは、欄が true を返したときだけ。FW12-DBG-003）。
        void ShowIkDebugGui(IDebugGui& gui, std::uint32_t boneIndex);
#endif

        std::shared_ptr<Mesh> m_model;                                                                                ///< SetModel で置いた Mesh（骨の表を別に替えると nullptr。エンジン化の E2 ②）
        std::shared_ptr<const ModelSkeleton> m_skeleton;                                                              ///< 骨の表（Mesh と共有する資産。CPP-OWN-002）
        ModelPose m_pose;                                                                                             ///< 骨ごとのポーズと、モデルの空間の行列
        std::vector<Vector4> m_skinRows;                                                                              ///< スキンの行（骨の数 × 3。作り直すのは SetSkeleton だけ）
        bool m_isPoseDirty = false;                                                                                   ///< ポーズが変わり、次の LateUpdate で計算し直すか
        MotionLayer m_motion;                                                                                         ///< 今のモーションの再生の状態（混ぜている間は次のモーション）
        MotionLayer m_crossFadeSource;                                                                                ///< 混ぜている間の前のモーション（割り込みの後と、混ぜていない間は m_clip が nullptr）
        MotionCrossFade m_crossFade;                                                                                  ///< 混ぜの状態
        std::vector<BoneLocalPose> m_previousLocalPoses;                                                              ///< 前の LateUpdate の始めの、全部の骨のローカルの姿勢（慣性化の速さに使う）
        float m_previousDeltaTime = 0.0f;                                                                             ///< 前の LateUpdate の deltaTime（m_previousLocalPoses から今の姿勢までの秒数）
        std::shared_ptr<const ModelMorphs> m_morphs;                                                                  ///< モーフの表（Mesh と共有する資産。CPP-OWN-002）
        ModelMorphState m_morphState;                                                                                 ///< モーフごとの重み
        std::unique_ptr<MorphOffsetStream> m_morphOffsets;                                                            ///< 頂点モーフの差分の列（モーフの表があるときだけ。作り直すのは SetMorphs だけ）
        mutable std::vector<std::pair<const Mesh*, std::unique_ptr<SkinnedRaytracingResources>>> m_skinnedRaytracing; ///< Mesh ごとのレイの影の BLAS の覚え（GetSkinnedRaytracingResources が足す。Mesh が消えても項目は残すが、同じ番地に別の Mesh が来ても SkinnedRaytracingResources が頂点の数とインデックスバッファの番地を見て作り直す。7c）
        std::vector<MaterialMorphBase> m_materialMorphBases;                                                          ///< 材質の元の値の覚え（モーフの表の材質の数）
        std::vector<MaterialMorphFactors> m_materialMorphFactors;                                                     ///< 材質ごとの係数（ApplyMaterialMorphs の作業用。モーフの表の材質の数）
        bool m_isMorphDirty = false;                                                                                  ///< 頂点モーフの重みが変わり、次の LateUpdate で差分を書き直すか
        bool m_isMaterialMorphDirty = false;                                                                          ///< 材質モーフの重みが変わり、次の LateUpdate で当て直すか（当てられない間は立てたまま）
        bool m_hasMaterialMorphBases = false;                                                                         ///< 前に当てた材質の番号（m_isActive）があるか（ある間は、LateUpdate で当てる条件と Material を確かめる）

        // 揺れもの（剛体とジョイント）
        std::shared_ptr<const ModelPhysics> m_physics;                   ///< 剛体とジョイントの表（Mesh と共有する資産。CPP-OWN-002）
        std::unique_ptr<ModelPhysicsWorld> m_physicsWorld;               ///< 物理の世界（作れたときだけ。作り直すのは RebuildPhysicsWorld だけ）
        PhysicsWorldState m_physicsWorldState = PhysicsWorldState::None; ///< 前の RebuildPhysicsWorld の結果
        std::uint32_t m_physicsStepCount = 0;                            ///< 前の LateUpdate で物理を刻んだ数
        bool m_isPhysicsEnabled = true;                                  ///< 物理で揺らすか（SetPhysicsEnabled）
        bool m_isPhysicsWorldDirty = false;                              ///< 次の LateUpdate で物理の世界を作り直すか（SetPhysics と SetSkeleton が立てる）
        bool m_isPhysicsResetPending = false;                            ///< 次に物理で揺らすフレームで、剛体を骨の姿勢へ置き直すか
        ModelPhysicsTuning m_physicsTuning;                              ///< 揺れものの調整の倍率（物理の世界を作るときと、印のある LateUpdate で当てる）
        std::shared_ptr<const ModelSpringBones> m_springBones;           ///< 揺れもの（VRM の SpringBone）の表（Mesh と共有する資産。9m3）
        SpringBoneSolver m_springBoneSolver;                             ///< 揺れものの物ごとの状態
        SpringBoneTuning m_springBoneTuning;                             ///< 揺れものの調整の倍率
        bool m_isSpringBoneEnabled = true;                               ///< 揺れもので揺らすか（SetSpringBoneEnabled）
        bool m_isPhysicsTuningDirty = false;                             ///< 次の LateUpdate で、調整の倍率を今の物理の世界へ当てるか（倍率の setter が立てる）

        // 腕を体から出す押し出し
        std::shared_ptr<const ModelBodyColliders> m_bodyColliders; ///< 体の当たりの表（Mesh と共有する資産）
        ArmBodySolver m_armBodySolver;                             ///< 押し出しの物ごとの状態
        ArmBodyPushMode m_armBodyPushMode = ArmBodyPushMode::Auto; ///< 効く時（SetArmBodyPushMode）
        float m_bodyMargin = 0.01f;                                ///< 腕と体の間に空ける幅（m。SetBodyMargin）
        bool m_wasArmBodyPushActive = false;                       ///< 前の LateUpdate で押し出しが効いていたか（効き始めたフレームは必ず測る）
#if ENGINE_DEBUG_TOOLS
        int m_debugSelectedBone = 0;              ///< インスペクターで選んでいる骨の番号（欄に渡すときは範囲に収めた写しにする）
        std::uint32_t m_debugRotationBone = 0;    ///< 回転の欄の覚えが、どの骨の値か
        Quaternion m_debugRotation;               ///< m_debugRotationDegrees を作った、または欄で置いた回転（置いた後の、長さ 1 に直した値）
        Vector3 m_debugRotationDegrees;           ///< 表示している回転（度。pitch、yaw、roll）
        bool m_isBoneLineVisible = false;         ///< 骨を線で出すか（既定は off）
        bool m_isRigidBodyLineVisible = false;    ///< 剛体を線で出すか（既定は off）
        bool m_isHumanoidBoneMapVisible = false;  ///< 人型の骨の対応の一覧を出すか（長いので既定は off。9m7）
        bool m_isSpringBoneLineVisible = false;   ///< 揺れもの（SpringBone）の関節と当たりを線で出すか（既定は off）
        bool m_isBodyColliderLineVisible = false; ///< 体の当たり（腕を体から出す押し出し）を線で出すか（既定は off）
#endif
    };
} // namespace Engine
