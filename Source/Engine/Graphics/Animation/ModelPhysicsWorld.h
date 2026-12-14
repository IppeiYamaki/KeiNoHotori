#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

#include "Engine/Utility/Math/Matrix.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    class ModelPhysics;
    class ModelPhysicsRuntime;
    class ModelPose;
    class ModelSkeleton;

    /// @brief 揺れもの（ModelPhysicsWorld）の調整の倍率。既定はどれも 1 で、PMX の値のまま揺れる（MMD に近い揺れ）。
    /// @note  減衰とばねの倍率は 0 以上、回転の制限の倍率は 1 以上の有限の値。Animator が持ち、物理の世界を作るとき（ModelPhysicsWorld::Initialize）と、
    ///        倍率を変えたとき（ModelPhysicsWorld::SetTuning）に当てる。
    struct ModelPhysicsTuning {
        float m_dampingScale = 1.0f;       ///< 減衰の倍率（剛体の移動と回転の減衰（PMX の値を換算した Jolt の係数）に掛ける。下げると速度が残り、ゆったり大きく揺れる。0 なら減衰なし）
        float m_linearSpringScale = 1.0f;  ///< 移動のばねの倍率（ジョイントの移動のばねの硬さに掛ける。下げると休みの姿勢へ引く力が弱まる。0 なら移動のばねを切る）
        float m_angularSpringScale = 1.0f; ///< 回転のばねの倍率（ジョイントの回転のばねの硬さに掛ける。0 なら回転のばねを切る）
        float m_rotationLimitScale = 1.0f; ///< 回転の制限の倍率（範囲のある回転の軸の範囲を、広げる向きにだけ掛ける。固定と自由の軸は変えない。上げるとよく回るが、
                                           ///< MMD のデータから離れる。0 を含まない範囲は、0 に近い端をそのままにして、遠い端だけを倍率倍にする）

        [[nodiscard]] constexpr bool operator==(const ModelPhysicsTuning& rhs) const = default;
    };

    /// @brief 物 1 つ（Animator 1 つ）の揺れもの（PMX の剛体とジョイント）の物理の世界。Jolt Physics で、剛体を固定の刻みで動かす（Animator が持つ）。
    /// @note  世界は物ごとに 1 つで、ほかの物の剛体とゲームの物理（PhysicsSystem、Rigidbody、Collider）とは当たらない。床も無い。
    ///        世界の向きはモデルの空間のまま、長さは PMX の単位（m × kUnitsPerMeter）。重力は kGravity（PMX の単位/s²）で、向きは Step と Reset の引数。
    ///        剛体: 演算が FollowBone の剛体は、骨に付いて動く運動学の剛体（Kinematic。ほかの剛体を押すが、押し返されない）。Physics と
    ///        PhysicsWithBonePosition の剛体は、物理で動く剛体（Dynamic。質量は PMX の値、慣性は Bullet 2.75（MMD）の calculateLocalInertia と同じ式。
    ///        眠らせない）。骨が -1 の剛体は骨 0 番に付く。
    ///        溶接: Physics と PhysicsWithBonePosition の剛体のうち、6 軸とも固定（下限 = 上限）のジョイントだけで、FollowBone の剛体へつながる物
    ///        （溶接した剛体を経てつながる物も）は、溶接した剛体として骨に付いて動く剛体（Kinematic）にする（Jolt の反復では、固定のジョイントの鎖を
    ///        固く保てないため）。剛体の表の演算はそのままなので、骨は剛体の姿勢に合わせる（ModelPose::ApplyPhysics）。動く剛体どうしで FollowBone の剛体に
    ///        届かない固定の鎖は溶接しない。
    ///        剛体の姿勢の目標は「剛体の休みの姿勢 × 骨のスキンの行列」（骨の行列は ModelPose の、物理の前の計算の後の値）。溶接した剛体の目標は
    ///        「つながる元の剛体の目標 × 元の剛体に対する休みの姿勢」（自分の骨のポーズは使わない。モーションのキーがあっても、元の剛体に付いて動く）。
    ///        減衰は、PMX（Bullet）の 1 刻みに (1 − d)^h を掛ける形に合わせた Jolt の係数 (1 − (1 − d)^h) ÷ h（d は 0〜1 に収める。d = 1 なら毎刻み速度が 0）に、
    ///        調整の減衰の倍率を掛けた値（Jolt は 1 刻みに max(0, 1 − 係数 × h) を掛けるので、d = 1 の剛体は、1 刻みで速度の「1 − 倍率」（負なら 0）が残る）。
    ///        摩擦と反発は、2 つの剛体の値の積（摩擦は 0〜10 に収める）。当たるかは、グループとマスクを両向きに見る（ジョイントでつないだ剛体どうしも当たる）。
    ///        ジョイントは 6 軸の拘束（休みの姿勢で作る。軸ごとに、下限 = 上限は固定、下限 < 上限は範囲、下限 > 上限は自由。回転の X はねじれ、Y と Z は
    ///        振り（Bullet 2.75 の 6DOF の角と同じ順に分ける）で、振りは上下が非対称のピラミッドの形、範囲は [−π, π] に収める）。回転の制限は、Bullet 2.75
    ///        （MMD）の 6DOF と同じ向きに読む（Bullet の角は B から見た A の回転、Jolt の角は A から見た B の回転なので、回転の X・Y・Z の下限と上限の符号を
    ///        変えて入れ替えて Jolt へ渡す。移動の制限はそのまま。物理の表は PMX の値のまま）。範囲のある回転の軸（下限 < 上限）は、読んだ後の下限と上限に
    ///        調整の回転の制限の倍率を、範囲を広げる向きにだけ掛ける（[−π, π] に収めるのは掛けた後。0 を含まない範囲（下限と上限が同じ符号）は、0 に近い端が
    ///        そのままで、遠い端だけが倍率倍になる）。ばね（PMX の値に調整のばねの倍率を掛けた硬さが 0 より大きい、固定でない軸）は、
    ///        休みの姿勢へ引く位置のモーター（減衰 0）。調整の倍率は ModelPhysicsTuning（既定はどれも 1 で、PMX の値のまま）。
    ///        両方が骨に付いて動く剛体（溶接した剛体を含む）のジョイントは作らない（骨が姿勢を決める）。
    ///        刻みは kStepSeconds の固定（Step を見る）。解きの反復は、1 刻みに速度 kVelocitySteps 回、位置 kPositionSteps 回。
    ///        Jolt を include するのは .cpp だけ（pimpl）。
    class ModelPhysicsWorld final {
    public:
        static constexpr float kStepSeconds = 1.0f / 120.0f;     ///< 1 刻みの時間（秒）
        static constexpr std::uint32_t kMaxStepsPerFrame = 12;   ///< 1 回の Step で刻む数の上限（超えた分の時間は捨てる）
        static constexpr std::uint32_t kWarmUpSteps = 30;        ///< Reset で、骨を止めたまま刻む数（温め）
        static constexpr float kJumpDistance = 1.0f;             ///< 骨に付いて動く剛体が 1 回の Step でこれ（m。モデルの空間）より大きく動いたら、刻む前に Reset する
        static constexpr float kUnitsPerMeter = 12.5f;           ///< 物理の世界の長さの単位（PMX の単位。1 / 0.08）
        static constexpr float kGravity = 98.0f;                 ///< 重力の大きさ（PMX の単位/s²。MMD と同じ。m に直すと 7.84 m/s²）
        static constexpr std::uint32_t kMinPairCapacity = 64;    ///< 剛体の組と接触の拘束の容量の下限
        static constexpr std::uint32_t kMaxPairCapacity = 65536; ///< 剛体の組と接触の拘束の容量の上限
        static constexpr std::uint32_t kVelocitySteps = 30;      ///< 1 刻みの、速度の解きの反復の数（Jolt の既定は 10。質量の比の大きい鎖の制限を守る値）
        static constexpr std::uint32_t kPositionSteps = 8;       ///< 1 刻みの、位置の解きの反復の数（Jolt の既定は 2）

        ModelPhysicsWorld();
        ~ModelPhysicsWorld(); ///< Finalize を呼ぶ
        ModelPhysicsWorld(const ModelPhysicsWorld&) = delete;
        ModelPhysicsWorld& operator=(const ModelPhysicsWorld&) = delete;

        /// @brief 剛体とジョイントを、休みの姿勢で世界に置く（初期化済みなら何もせずに true）。
        /// @param runtime  プロセスに 1 回の準備（EngineServices::GetModelPhysicsRuntime。初期化していなければ Error で false）
        /// @param physics  剛体とジョイントの表（必要な値は写して持つ。参照は持たない）
        /// @param skeleton physics と同じ骨の数の骨の表（骨の数が違えば Error で false。参照は持たない）
        /// @param tuning   調整の倍率（既定はどれも 1。使えない値（有限でない、減衰とばねが負、回転の制限が 1 未満）は、プログラムの誤りとしてアサートし、
        ///                 既定の倍率で作る。初期化済みなら使わない（SetTuning で当てる））
        /// @return 作れたら true。失敗したら Error を出し、作ったものを片付けて false
        /// @note  容量（Jolt の剛体の組と接触の拘束の数）は、マスクで当たり得る組（少なくとも片方が物理で動く。溶接した剛体は骨に付いて動く側に数える）の数を、
        ///        [kMinPairCapacity, kMaxPairCapacity] に収めた値（上限を超えれば Warn を 1 回。超えた組と接触は、同時に触れたときに捨てられ、剛体が通り抜ける）。
        ///        刻みの一時のメモリ（Jolt が刻みのたびに、接触の拘束の列などに使う）は、容量に合わせた大きさ（1 MB + 容量 × (接触の拘束 1 つの最大の
        ///        大きさ + 8 バイト)。容量 1 つあたり約 0.5 KB）を、ここで 1 回だけ取る（刻みのたびに取り直さない。足りなければ Jolt が malloc に戻る）。
        ///        作った後の最初の Step の前に Reset を呼ぶ（呼ばなければ、最初の Step が Reset する）。
        [[nodiscard]] bool Initialize(const ModelPhysicsRuntime& runtime, const ModelPhysics& physics, const ModelSkeleton& skeleton, const ModelPhysicsTuning& tuning = {});

        /// @brief 調整の倍率を、今の世界の剛体とジョイントに当てる（剛体の減衰、ジョイントのばねの硬さと回転の制限を、その場で書き替える。剛体の姿勢と
        ///        速度は変えず、置き直さないので、揺れは続く）。今の倍率と同じか、初期化していなければ何もしない（作るときは Initialize の引数で渡す）。
        /// @param tuning 倍率（使えない値（有限でない、減衰とばねが負、回転の制限が 1 未満）は、プログラムの誤りとしてアサートし、何もしない）
        /// @note  当てた倍率は、次の Reset と Step から効く（Animator は、倍率の setter が立てた印を見て、LateUpdate で Reset と Step の前に呼ぶ）。
        ///        書き替えた制限とばねの値は、同じ倍率で Initialize したときと同じ（ばねの倍率を 0 にした軸はモーターを止め、0 から戻すと付け直す）。
        ///        Jolt の温め始めの力（前の刻みから引き継ぐ拘束の力）は、基本は残る。ただし、モーターを止めた軸と付け直した軸と、回転の制限の倍率で
        ///        自由かどうかが変わったジョイント（範囲が [−π, π] に届いた軸と、そこから戻った軸）では、Jolt が捨てる（そのときは、刻む前に元の倍率へ
        ///        戻しても、変えなかったときとビットまで同じ揺れにはならない）。
        void SetTuning(const ModelPhysicsTuning& tuning);

        /// @brief 剛体とジョイントと Jolt の世界を壊す。何度呼んでもよい。
        void Finalize();

        /// @brief Initialize が成功し、まだ Finalize していないか。
        [[nodiscard]] bool IsInitialized() const { return m_impl != nullptr; }

        /// @brief 全部の剛体を骨の姿勢へ置き直して速度を 0 にし、骨を止めたまま kWarmUpSteps 刻み温めて、物理で動く剛体の速度をもう一度 0 にする
        ///        （ためた時間も 0 にする）。シーク、モーションの付け替え、ポーズを戻したとき、物理を on にしたときなどに、剛体が暴れないように使う。
        /// @param skeleton         Initialize に渡したものと同じ骨の数の骨の表
        /// @param pose             物理の前の計算（ModelPose::EvaluateBeforePhysics）を済ませたポーズ
        /// @param gravityDirection 重力の向き（モデルの空間。長さ 1。有限でなければ下（−Y））
        void Reset(const ModelSkeleton& skeleton, const ModelPose& pose, const Vector3& gravityDirection);

        /// @brief 時間を deltaTime だけためて、kStepSeconds の刻みで回す（1 フレームに 1 回呼ぶ）。
        /// @param skeleton         Initialize に渡したものと同じ骨の数の骨の表
        /// @param pose             このフレームの物理の前の計算（ModelPose::EvaluateBeforePhysics）を済ませたポーズ
        /// @param deltaTime        前のフレームからの時間（秒。0 以下か有限でなければ、何もせずに 0 を返す）
        /// @param gravityDirection 重力の向き（モデルの空間。長さ 1。有限でなければ下（−Y））
        /// @return 刻んだ数（0〜kMaxStepsPerFrame）
        /// @note  刻む数は floor((ためた時間 + kStepSeconds × 1e-6) ÷ kStepSeconds)（ためた時間は double）。kMaxStepsPerFrame を超えたら
        ///        kMaxStepsPerFrame にし、余りの時間は 0 にする。
        ///        骨に付いて動く剛体は、刻みごとに、刻みの時刻での骨の姿勢へ動かす（前のフレームの骨の姿勢と今の姿勢の間を、時刻の比で補間する。
        ///        位置は線形、回転は球面の線形。刻みの数を上限で切ったフレームは i ÷ kMaxStepsPerFrame の所）。溶接した剛体は、元の剛体のその刻みの
        ///        姿勢 × 元の剛体に対する休みの姿勢へ動かす（FollowBone の剛体に近い順に決める）。
        ///        GetBodyModelMatrices の物理で動く剛体の姿勢は、最後の刻みの姿勢を、その速度で余りの時間だけ前へ進めたもの（今のフレームの時刻にそろう。
        ///        剛体そのものは動かさないので、当たりと制限の手前で最大 1 刻み分はみ出し得る。刻みが 0 回のフレームでも動いて見える）。
        ///        刻む前に、骨に付いて動く剛体のどれかが前の Step から kJumpDistance より大きく動いていれば Reset する（ループの継ぎ目で姿勢が大きく
        ///        違うモーション、コードでの瞬間移動）。刻んだ後に有限でない姿勢の剛体があれば、Warn を 1 回出して Reset する。
        ///        Jolt の Update の誤り（剛体の組の列、接触の拘束、接触の覚えが満ちて、接触を捨てた）は、原因ごとに世界ごとに Warn を 1 回出す。
        std::uint32_t Step(const ModelSkeleton& skeleton, const ModelPose& pose, float deltaTime, const Vector3& gravityDirection);

        /// @brief 剛体の今の絵の姿勢（剛体の番号の順。モデルの空間、m。回転と移動だけの行列）。ModelPose::ApplyPhysics と剛体の線に渡す。
        /// @note  物理で動く剛体は Step の説明の、余りの時間だけ前へ進めた姿勢。骨に付いて動く剛体は、最後の Step か Reset の骨の姿勢
        ///        （溶接した剛体は、元の剛体の絵の姿勢 × 元の剛体に対する休みの姿勢）。
        ///        Initialize の後、最初の Reset か Step までは休みの姿勢。初期化していなければ空。
        [[nodiscard]] std::span<const Matrix> GetBodyModelMatrices() const;

        /// @brief 溶接した剛体（固定のジョイントの鎖で、骨に付いて動く剛体として扱う Physics と PhysicsWithBonePosition の剛体）の数
        ///        （インスペクターとテスト用。初期化していなければ 0）。
        [[nodiscard]] std::size_t GetWeldedBodyCount() const;

        /// @brief ためた時間の余り（秒。ためた時間 − 刻んだ数 × kStepSeconds で、最後の刻みから今のフレームまでの時間。刻む数を出すときの許し
        ///        （kStepSeconds × 1e-6）の分だけ負になることがある（0 に切り上げず、時間をずらさない）。Reset と、刻む数を上限で切った Step で 0。
        ///        初期化していなければ 0）。
        [[nodiscard]] double GetPendingSeconds() const;

    private:
        struct Impl;
        std::unique_ptr<Impl> m_impl; ///< 初期化している間だけある（Jolt の世界、剛体、ジョイント、刻みの状態）
    };
} // namespace Engine
