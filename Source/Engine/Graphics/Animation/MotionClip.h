#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Engine/Graphics/Animation/HumanoidBones.h"
#include "Engine/Graphics/Animation/ModelPose.h"
#include "Engine/Utility/Math/Quaternion.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    /// @brief モーションのフレームの速さ（1 秒のフレームの数。VMD のフレームは 30 fps）。
    inline constexpr float kMotionFramesPerSecond = 30.0f;

    /// @brief キーとキーの間の補間の曲線（VMD の 3 次 Bezier。(0, 0) から (127, 127) への曲線の、2 つの制御点）。
    /// @note  既定は MMD の直線 (20, 20)、(107, 107)。値は 0〜127（VmdParser が収める）。
    struct MotionCurve {
        std::uint8_t m_x1 = 20;  ///< 1 つ目の制御点の x（時間の側）
        std::uint8_t m_y1 = 20;  ///< 1 つ目の制御点の y（値の側）
        std::uint8_t m_x2 = 107; ///< 2 つ目の制御点の x
        std::uint8_t m_y2 = 107; ///< 2 つ目の制御点の y
    };

    /// @brief 補間の曲線で、区間の中の時間の位置 x から、値を混ぜる比 y を求める。
    /// @param curve 曲線
    /// @param x     区間の中の位置（前のキーで 0、後ろのキーで 1）
    /// @return 0〜1。x ≤ 0 なら 0、x ≥ 1 なら 1（どちらもぴったり）。直線（x1 = y1 かつ x2 = y2）は解かずに x のまま。
    ///         それ以外は x(t) = x の t を float の二分法で 16 回（途中で止めない）挟んで求め、y(t) を返す（同じ入力ならいつも同じ値）
    [[nodiscard]] float EvaluateMotionCurve(const MotionCurve& curve, float x);

    /// @brief 1 本の骨の 1 つのキー（このフレームワークの座標に直したもの）。
    struct MotionBoneKey {
        std::uint32_t m_frame = 0;                      ///< フレーム（30 fps）
        Vector3 m_translation;                          ///< 休みの位置からの移動（m。親の空間。(-x, y, -z) × 0.08）
        Quaternion m_rotation = Quaternion::Identity(); ///< 親の空間での回転（長さ 1。(-x, y, -z, w)）
        std::array<MotionCurve, 4> m_curves;            ///< X、Y、Z、回転の曲線（前のキーからこのキーまでの区間で使う）
    };
    static_assert(sizeof(MotionBoneKey) == 48, "A bone key is kept small (it is the bulk of a motion).");

    /// @brief 1 本の骨のキーの列（VMD の骨の名前ごと）。
    struct MotionBoneTrack {
        std::string m_name;                ///< 骨の名前（cp932 のバイト。ファイルの 15 バイトのうち最初の NUL まで。空もある）
        std::vector<MotionBoneKey> m_keys; ///< frame の小さい順で、同じ frame のキーは無い（1 つ以上）
    };

    /// @brief 1 つの IK の 1 つのキー（VMD の表示/IK の節の、IK を解くかの値。補間しない）。
    struct MotionIkKey {
        std::uint32_t m_frame = 0; ///< フレーム（30 fps）。このフレームから次のキーの前まで、この値になる
        bool m_isEnabled = true;   ///< IK を解くか（ファイルの 0 が off、それ以外は on）
    };

    /// @brief 1 つの IK のキーの列（VMD の表示/IK の節の IK の名前ごと）。
    struct MotionIkTrack {
        std::string m_name;              ///< IK の骨の名前（cp932 のバイト。ファイルの 20 バイトのうち最初の NUL まで。空もある）
        std::vector<MotionIkKey> m_keys; ///< frame の小さい順で、同じ frame のキーは無い（1 つ以上）
    };

    /// @brief 1 つのモーフの 1 つのキー（VMD のモーフの節の重み。補間の曲線は無く、キーとキーの間は線形に混ぜる）。
    struct MotionMorphKey {
        std::uint32_t m_frame = 0; ///< フレーム（30 fps）
        float m_weight = 0.0f;     ///< 重み（有限の値。ふつうは 0〜1 だが、範囲の外の値も直さない）
    };

    /// @brief 1 つのモーフのキーの列（VMD のモーフの節のモーフの名前ごと）。
    struct MotionMorphTrack {
        std::string m_name;                 ///< モーフの名前（cp932 のバイト。ファイルの 15 バイトのうち最初の NUL まで。空もある）
        std::vector<MotionMorphKey> m_keys; ///< frame の小さい順で、同じ frame のキーは無い（1 つ以上）
    };

    /// @brief モーションのクリップの形（どの形のトラックを持つか）。
    enum class MotionClipKind : std::uint8_t {
        Vmd,     ///< VMD のクリップ（整数のフレームのキーと補間の曲線。骨とモーフの名前は cp932 のバイト。IK の on/off のトラックを持てる）
        Sampled, ///< 小数のフレームのキーのクリップ（glTF、VRMA、FBX のモーションを、読むときに休みからの差にした物。名前は UTF-8。IK のトラックは無い。9m1）
    };

    /// @brief 小数のフレームのトラックの、キーとキーの間の補い方。
    enum class MotionSampledInterpolation : std::uint8_t {
        Linear, ///< 線形（回転は Slerp で短い方を回る）
        Step,   ///< 段（次のキーの手前まで、前のキーの値のまま）
    };

    /// @brief 1 本の骨の、小数のフレームの 1 つのキー（休みの姿勢からの差。BoneLocalPose と同じ軸。読み手が MakeBoneLocalPose で作る）。
    struct MotionSampledBoneKey {
        float m_frame = 0.0f;                           ///< 時刻（フレーム。30 fps。小数可。0 以上の有限の値。読み手が、秒 × kMotionFramesPerSecond にする）
        Vector3 m_translation;                          ///< 休みの位置からの移動（m。有限の値）
        Quaternion m_rotation = Quaternion::Identity(); ///< 休みの姿勢からの回転（有限で、長さが 0 でない値。ふつうは長さ 1）
    };
    static_assert(sizeof(MotionSampledBoneKey) == 32, "A sampled bone key is kept small (it is the bulk of a motion).");

    /// @brief 1 本の骨の、小数のフレームのキーの列。
    /// @note  移動のキーを持たない骨（回転だけが動く骨）も、移動 0（休みの位置）のキーとして持つ（トラックのある骨は、回転も移動もモーションの値になる）。
    struct MotionSampledBoneTrack {
        std::string m_name;                                                              ///< 骨の名前（UTF-8。読んだファイルの名前のまま。空もある）
        std::vector<MotionSampledBoneKey> m_keys;                                        ///< m_frame の小さい順で、同じ m_frame のキーは無い（1 つ以上）
        MotionSampledInterpolation m_interpolation = MotionSampledInterpolation::Linear; ///< キーとキーの間の補い方
        HumanoidBone m_humanoidBone = HumanoidBone::None;                                ///< 人型の骨の印（9m6。読み手が、ファイルの骨の印を写す。MotionBinding が、
                                                                                         ///< 名前で当たらないトラックを人型の骨で当てるのに使う）
    };

    /// @brief 1 つのモーフの、小数のフレームの 1 つのキー。
    struct MotionSampledMorphKey {
        float m_frame = 0.0f;  ///< 時刻（フレーム。30 fps。小数可。0 以上の有限の値）
        float m_weight = 0.0f; ///< 重み（有限の値。ふつうは 0〜1 だが、範囲の外の値も直さない）
    };

    /// @brief 1 つのモーフの、小数のフレームのキーの列。
    struct MotionSampledMorphTrack {
        std::string m_name;                                                              ///< モーフの名前（UTF-8。空もある）
        std::vector<MotionSampledMorphKey> m_keys;                                       ///< m_frame の小さい順で、同じ m_frame のキーは無い（1 つ以上）
        MotionSampledInterpolation m_interpolation = MotionSampledInterpolation::Linear; ///< キーとキーの間の補い方
    };

    /// @brief 変わらないモーション（骨のキーのトラック、IK の on/off のトラック、モーフのキーのトラックの表。共有する資産。CPP-OWN-002）。
    ///        d3d12 を含まない（Scene の部品からも include できるように。FW12-ARC-002）。
    /// @note  VMD のクリップは VmdParser の TryParseVmd が作る。骨の表とモーフの表は知らない（トラックを骨に結びつけるのは MotionBinding、モーフに
    ///        結びつけるのは MotionMorphBinding）。
    ///        標本の関数は const で、覚える物（前のキーの番号など）を持たない（1 つのクリップを何体で使ってもぶつからない）。
    ///        クリップの形は 2 つ（MotionClipKind）。小数のフレームのキーのクリップ（9m1）は、キーの時刻を小数のフレームで持ち、キーの間を線形か段で補う。
    ///        どちらの形も、骨とモーフのトラックは同じ番号の口（GetBoneTrackCount、SampleTrack、GetMorphTrackCount、SampleMorphTrack）で読める。
    ///        標本のポーズは、どちらの形も休みの姿勢からの差（BoneLocalPose）なので、2 つの形のクリップを混ぜられる。
    class MotionClip final {
    public:
        /// @brief VMD のクリップを作る（MotionClipKind::Vmd）。
        /// @param sourcePath  読んだファイル（Assets からの相対パス。表示とログ用）
        /// @param modelName   ファイルに書かれたモデルの名前（UTF-8。表示用）
        /// @param tracks      骨のトラック（ファイルで最初に出た順）。どのトラックもキーが 1 つ以上で、frame の小さい順で重なりが無い（アサートで確かめる）
        /// @param ikTracks    IK の on/off のトラック（ファイルで最初に出た順。既定は無し）。キーの決まりは tracks と同じ（アサートで確かめる）
        /// @param morphTracks モーフのキーのトラック（ファイルで最初に出た順。既定は無し）。キーの決まりは tracks と同じで、重みは有限の値
        ///                    （アサートで確かめる）
        MotionClip(std::filesystem::path sourcePath, std::string modelName, std::vector<MotionBoneTrack> tracks, std::vector<MotionIkTrack> ikTracks = {},
            std::vector<MotionMorphTrack> morphTracks = {});

        /// @brief 小数のフレームのキーのクリップを作る（MotionClipKind::Sampled。9m1）。
        /// @param sourcePath  読んだファイル（Assets からの相対パス。表示とログ用）
        /// @param modelName   クリップの名前（UTF-8。glTF の animations の name、FBX の AnimationStack の名前など。表示用）
        /// @param tracks      骨のトラック（読み手の順）。どのトラックもキーが 1 つ以上で、m_frame が 0 以上の有限の値で狭義に増え、移動と回転が有限で、
        ///                    回転の長さが 0 でない（アサートで確かめる）
        /// @param morphTracks モーフのトラック（読み手の順。既定は無し）。キーの時刻の決まりは tracks と同じで、重みは有限の値（アサートで確かめる）
        /// @param humanoidHipsHeight ファイルの骨の表の、休みの姿勢の hips の高さ（m。ModelSkeleton::GetHumanoidHipsHeight。人型の移しの腰の移動の
        ///                           縮めに使う。人型の印の無いクリップは 0。有限の値（アサートで確かめる）。9m6）
        /// @note  コンストラクターの重ね合わせにしないのは、トラックに {} を書いて VMD のクリップを作る呼び方が、あいまいにならないようにするため。
        [[nodiscard]] static MotionClip CreateSampled(std::filesystem::path sourcePath, std::string modelName, std::vector<MotionSampledBoneTrack> tracks,
            std::vector<MotionSampledMorphTrack> morphTracks = {}, float humanoidHipsHeight = 0.0f);

        /// @brief クリップの形。
        [[nodiscard]] MotionClipKind GetKind() const { return m_kind; }

        /// @brief 読んだファイル（Assets からの相対パス）。
        [[nodiscard]] const std::filesystem::path& GetSourcePath() const { return m_sourcePath; }

        /// @brief ファイルに書かれたモデルの名前（UTF-8。小数のフレームのクリップでは、クリップの名前）。
        [[nodiscard]] const std::string& GetModelName() const { return m_modelName; }

        /// @brief VMD の骨のトラックの表（ファイルで最初に出た順。小数のフレームのクリップでは空）。
        [[nodiscard]] std::span<const MotionBoneTrack> GetTracks() const { return m_tracks; }

        /// @brief IK の on/off のトラックの表（ファイルで最初に出た順。小数のフレームのクリップでは空）。
        [[nodiscard]] std::span<const MotionIkTrack> GetIkTracks() const { return m_ikTracks; }

        /// @brief VMD のモーフのキーのトラックの表（ファイルで最初に出た順。小数のフレームのクリップでは空）。
        [[nodiscard]] std::span<const MotionMorphTrack> GetMorphTracks() const { return m_morphTracks; }

        /// @brief 小数のフレームの骨のトラックの表（読み手の順。VMD のクリップでは空）。
        [[nodiscard]] std::span<const MotionSampledBoneTrack> GetSampledTracks() const { return m_sampledTracks; }

        /// @brief 小数のフレームのモーフのトラックの表（読み手の順。VMD のクリップでは空）。
        [[nodiscard]] std::span<const MotionSampledMorphTrack> GetSampledMorphTracks() const { return m_sampledMorphTracks; }

        /// @brief 骨のトラックの数（クリップの形によらない。SampleTrack の番号の範囲）。
        [[nodiscard]] std::size_t GetBoneTrackCount() const { return m_kind == MotionClipKind::Sampled ? m_sampledTracks.size() : m_tracks.size(); }

        /// @brief 骨のトラックの名前（VMD のクリップは cp932 のバイト、小数のフレームのクリップは UTF-8）。
        /// @param trackIndex トラックの番号（GetBoneTrackCount より小さい）
        [[nodiscard]] std::string_view GetBoneTrackName(std::size_t trackIndex) const;

        /// @brief 骨のトラックの人型の骨の印（VMD のクリップは、いつも None）。
        /// @param trackIndex トラックの番号（GetBoneTrackCount より小さい）
        [[nodiscard]] HumanoidBone GetBoneTrackHumanoidBone(std::size_t trackIndex) const;

        /// @brief 読んだファイルの骨の表の、休みの姿勢の hips の高さ（m。CreateSampled の humanoidHipsHeight。VMD のクリップは 0）。
        [[nodiscard]] float GetHumanoidHipsHeight() const { return m_humanoidHipsHeight; }

        /// @brief 読んだファイルの形式の名前（拡張子から。"VMD"、"FBX"、"glTF"、"VRMA"。知らない拡張子は空。資産の窓とインスペクターに出す。9m7。VRMA は 9m8d）。
        [[nodiscard]] std::string_view GetFileFormatName() const;

        /// @brief 元のキーの刻み（1 秒あたりのキーの数。資産の窓とインスペクターに出す。9m7）。
        /// @return VMD は 30。小数のフレームのクリップは、キーの最も多いトラックの、最初と最後のキーの間の平均。キーが 2 つ以上のトラックが無ければ 0
        [[nodiscard]] float ComputeSourceKeyRate() const;

        /// @brief 骨のトラックのキーの数。
        /// @param trackIndex トラックの番号（GetBoneTrackCount より小さい）
        [[nodiscard]] std::size_t GetBoneTrackKeyCount(std::size_t trackIndex) const;

        /// @brief 骨のトラックに、0 でない移動のキーがあるか（-0 は 0 と同じ。MotionBinding が、移動を置けない骨に当たったトラックを数えるのに使う）。
        /// @param trackIndex トラックの番号（GetBoneTrackCount より小さい）
        [[nodiscard]] bool HasBoneTrackTranslation(std::size_t trackIndex) const;

        /// @brief モーフのトラックの数（クリップの形によらない。SampleMorphTrack の番号の範囲）。
        [[nodiscard]] std::size_t GetMorphTrackCount() const { return m_kind == MotionClipKind::Sampled ? m_sampledMorphTracks.size() : m_morphTracks.size(); }

        /// @brief モーフのトラックの名前（VMD のクリップは cp932 のバイト、小数のフレームのクリップは UTF-8）。
        /// @param trackIndex モーフのトラックの番号（GetMorphTrackCount より小さい）
        [[nodiscard]] std::string_view GetMorphTrackName(std::size_t trackIndex) const;

        /// @brief モーフのトラックのキーの数。
        /// @param trackIndex モーフのトラックの番号（GetMorphTrackCount より小さい）
        [[nodiscard]] std::size_t GetMorphTrackKeyCount(std::size_t trackIndex) const;

        /// @brief 最後のフレーム（全部のキーの最大の frame。IK の on/off のキーとモーフのキーも含む。トラックが無ければ 0）。小数のフレームのクリップでは、
        ///        長さ（GetDurationFrames）を整数に切り上げた値（表示用。時刻の端には GetDurationFrames を使う）。
        [[nodiscard]] std::uint32_t GetLastFrame() const { return m_lastFrame; }

        /// @brief 長さ（フレーム。30 fps。全部のキーの最大の時刻）。VMD のクリップでは GetLastFrame と同じ値。小数のフレームのクリップでは小数もある。
        ///        Animator が、時刻を収める端とループの折り返しに使う。
        [[nodiscard]] float GetDurationFrames() const { return m_durationFrames; }

        /// @brief 骨のトラックの全部のキーの数（IK の on/off のキーとモーフのキーは含まない）。
        [[nodiscard]] std::size_t GetKeyCount() const { return m_keyCount; }

        /// @brief 1 本のトラックの、あるフレームのポーズ（キーは二分探索で探す）。
        /// @param trackIndex トラックの番号（GetBoneTrackCount より小さい）
        /// @param frame      フレーム（30 fps。小数可。有限の値）
        /// @return 最初のキーより前は最初のキー、最後のキーより後は最後のキー、キーの上はそのキーの値。VMD のクリップの区間 A → B は B の曲線を使い、
        ///         移動は軸ごとに、その軸の曲線の値で線形に混ぜる。回転は回転の曲線の値で Slerp する（短い方を回る。長さは直さないので、
        ///         直すのは置く側）。前と後のキーで値が同じ成分は、曲線を解かない。小数のフレームのクリップの区間は、線形のトラックなら移動を線形に、
        ///         回転を Slerp で混ぜ、段のトラックなら前のキーの値のまま
        [[nodiscard]] BoneLocalPose SampleTrack(std::size_t trackIndex, float frame) const;

        /// @brief 1 本の IK のトラックで、あるフレームに IK を解くか（キーは二分探索で探す）。
        /// @param trackIndex IK のトラックの番号（GetIkTracks の数より小さい）
        /// @param frame      フレーム（30 fps。小数可。有限の値）
        /// @return frame 以前の最後のキーの値（補間しない）。最初のキーより前は最初のキーの値
        [[nodiscard]] bool IsIkTrackEnabledAt(std::size_t trackIndex, float frame) const;

        /// @brief 1 本のモーフのトラックの、あるフレームの重み（キーは二分探索で探す）。
        /// @param trackIndex モーフのトラックの番号（GetMorphTrackCount より小さい）
        /// @param frame      フレーム（30 fps。小数可。有限の値）
        /// @return 最初のキーより前は最初のキー、最後のキーより後は最後のキー、キーの上はそのキーの値（SampleTrack と同じ境目）。
        ///         区間 A → B は線形に混ぜる（VMD のモーフのキーには補間の曲線が無い。小数のフレームのクリップの段のトラックは、前のキーの値のまま）
        [[nodiscard]] float SampleMorphTrack(std::size_t trackIndex, float frame) const;

    private:
        /// @brief CreateSampled が使うコンストラクターを選ぶ印。
        struct SampledTag final {};

        MotionClip(SampledTag, std::filesystem::path sourcePath, std::string modelName, std::vector<MotionSampledBoneTrack> tracks, std::vector<MotionSampledMorphTrack> morphTracks,
            float humanoidHipsHeight);

        std::filesystem::path m_sourcePath;
        std::string m_modelName;
        MotionClipKind m_kind = MotionClipKind::Vmd;
        std::vector<MotionBoneTrack> m_tracks;
        std::vector<MotionIkTrack> m_ikTracks;
        std::vector<MotionMorphTrack> m_morphTracks;
        std::vector<MotionSampledBoneTrack> m_sampledTracks;       ///< 小数のフレームの骨のトラック（MotionClipKind::Sampled だけ）
        std::vector<MotionSampledMorphTrack> m_sampledMorphTracks; ///< 小数のフレームのモーフのトラック（MotionClipKind::Sampled だけ）
        std::uint32_t m_lastFrame = 0;
        float m_durationFrames = 0.0f;     ///< 長さ（フレーム。VMD のクリップは m_lastFrame と同じ値）
        float m_humanoidHipsHeight = 0.0f; ///< 読んだファイルの骨の表の、休みの姿勢の hips の高さ（m。小数のフレームのクリップだけ）
        std::size_t m_keyCount = 0;
    };
} // namespace Engine
