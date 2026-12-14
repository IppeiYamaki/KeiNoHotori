#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "Engine/Graphics/Animation/ModelMorphs.h"
#include "Engine/Graphics/Animation/ModelPhysics.h"
#include "Engine/Graphics/Animation/ModelSkeleton.h"
#include "Engine/Graphics/Material.h"
#include "Engine/Graphics/Mesh.h"
#include "Engine/Graphics/VertexTypes.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Engine/Utility/Math/Vector4.h"

namespace Engine {
    /// @brief PMX の 1 つの材質のうち、Material の setter に写す値（AssetManager が使う）。値は TryParsePmx が直してある。
    struct PmxMaterialData {
        Vector4 m_baseColor{ 1.0f, 1.0f, 1.0f, 1.0f };    ///< 拡散色（0〜1。A が 0.98 以上 1 未満なら 1）
        bool m_isDoubleSided = false;                     ///< フラグの bit0
        bool m_isOutlineEnabled = false;                  ///< フラグの bit4（エッジ）
        Vector4 m_outlineColor{ 0.0f, 0.0f, 0.0f, 1.0f }; ///< エッジの色（0〜1）
        float m_outlineSize = 0.0f;                       ///< エッジサイズ（0 以上の有限の値）
        Vector3 m_specularColor;                          ///< 反射色（0〜1。有限でない成分は 0）
        float m_specularPower = 0.0f;                     ///< 反射の強さ（0 以上の有限の値。有限でないか負なら 0）
        std::int32_t m_baseColorTextureIndex = -1;        ///< テクスチャの表の番号（-1 は無し。範囲の外も -1）
        std::int32_t m_sphereTextureIndex = -1;           ///< スフィアのテクスチャの表の番号（-1 は無し。範囲の外も -1）
        SphereMode m_sphereMode = SphereMode::None;       ///< PMX のモード 0〜2（3 以上は None）
        std::int32_t m_toonTextureIndex = -1;             ///< 自前のトゥーン（テクスチャの表の番号。-1 は無し。範囲の外も -1）
        std::int32_t m_sharedToonIndex = -1;              ///< 共有トゥーンの番号 0〜9（toon01〜toon10。-1 は使わない）
    };

    /// @brief PMX の形、材質、重み、骨、モーフ、剛体とジョイントを、このフレームワークの座標に直したもの（左手系、Y が上、前は +Z、1 は 1 m）。
    struct PmxModelData {
        std::vector<VertexPositionNormalTexture> m_vertices; ///< (-x, y, -z) × 0.08。UV はそのまま。PMX の番号と順のまま
        std::vector<float> m_outlineScales;                  ///< 頂点のエッジ倍率（m_vertices と同じ数。0 以上の有限の値）
        std::vector<std::uint32_t> m_indices;                ///< PMX の三角形の順のまま
        std::vector<SubMesh> m_subMeshes;                    ///< 材質ごと（名前は日本語の名前の欄の UTF-8）
        std::vector<std::filesystem::path> m_texturePaths;   ///< テクスチャの表（.pmx のフォルダからの相対。書いたまま。空なら無し）
        std::vector<PmxMaterialData> m_materials;            ///< m_subMeshes と同じ数と順
        std::vector<VertexSkinWeights> m_skinWeights;        ///< 頂点のスキンの重み（m_vertices と同じ数と順。骨の番号は m_skeleton の番号。m_skeleton が nullptr なら空）
        std::shared_ptr<const ModelSkeleton> m_skeleton;     ///< 骨の表（PMX の番号の順。骨の節が無いか壊れていれば nullptr）
        std::shared_ptr<const ModelMorphs> m_morphs;         ///< モーフの表（PMX の番号の順。頂点の番号は m_vertices、材質の番号は m_materials の番号。
                                                             ///< モーフが 0 個か、骨かモーフの節が無いか壊れていれば nullptr）
        std::shared_ptr<const ModelPhysics> m_physics;       ///< 剛体とジョイントの表（剛体は PMX の番号の順。骨の番号は m_skeleton の番号。剛体が 0 個か、
                                                             ///< 骨、モーフ、表示枠、剛体、ジョイントの節のどれかが無いか壊れていれば nullptr）
    };

    /// @brief PMX 2.0 / 2.1 のヘッダ、頂点、面、テクスチャ、材質、骨、モーフ、表示枠、剛体、ジョイントを読む（ジョイントの後ろの、2.1 の柔らかい体は読まない）。
    ///        ファイルは開かない。
    /// @param bytes      ファイルの中身
    /// @param sourcePath ログに出すパス（Assets からの相対パス）
    /// @return 材質の節までの形の誤りなら std::nullopt（Error を 1 回出す）。データの癖は原因ごとに Warn を 1 回出して直す
    /// @note  位置と骨の休みの位置は (-x, y, -z) × 0.08、法線は (-x, y, -z) にする（Y の周りの 180 度。鏡にしないので、三角形の順と UV はそのまま）。
    ///        材質の節までの形の誤り（ファイルの終わりより先を読む、数が負か残りのバイトで足りない、頂点・面・材質の数が 0、知らない重みの種類、
    ///        番号が範囲の外、材質の面の数が合わないなど）は、パス、理由、バイトの位置を Error に出す。
    ///        骨の節の誤り（骨の節が読めない、骨の数が 0 か 65535 を超える、骨の番号（親、付与の元、骨の先、IK のターゲットとリンク、重みの骨）が
    ///        範囲の外（-1 より小さいか、骨の数以上）、IK のリンクの制限の有無が 0 と 1 以外）は、パス、理由、バイトの位置を Error に 1 回出し、
    ///        形と材質は返して、重みと骨を持たない（m_skinWeights は空、m_skeleton は nullptr）。
    ///        頂点の番号は 1 / 2 バイトなら符号なし、4 バイトなら符号付きで読む。ほかの番号は符号付きで、-1 が無し。
    ///        重みは BDEF1、BDEF2、BDEF4 を持ち、SDEF は BDEF2（C、R0、R1 は読み飛ばす）、QDEF は BDEF4 として持つ（Warn）。追加 UV は読み飛ばす。
    ///        骨は名前、位置、親、変形階層、フラグ、付与（元と比）、IK（ターゲット、回数、単位角、リンク、角度の制限）を持ち、
    ///        骨の先、固定軸、ローカル軸、外部親は読み飛ばす。IK の角度の制限は、X と Z の周りの符号を変えて下限と上限を入れ替える（Y はそのまま）。
    ///        IK の値の癖（回数か単位角が負か、単位角か制限が有限でない IK は解かない。-1、IK の骨自身、重なる、ターゲットの先祖でないリンクは
    ///        使わない。2 つ以上の軸の制限は制限なしとして解く。下限が上限より大きい軸は入れ替える）は直して Warn を出し、
    ///        解ける形の IK だけを ModelBone::m_ik に持つ（ターゲットが -1 か IK の骨自身の IK、使えるリンクが 0 本の IK、ターゲット自身のリンクは、ログを出さない）。
    ///        モーフと表示枠は、骨の節が読めたときだけ読む（骨の節の誤りでは、モーフも持たない）。モーフは、グループ、頂点、材質の種類の
    ///        要素を ModelMorphs に持ち（頂点の差分は位置と同じく (-x, y, -z) × 0.08 にする。材質モーフは拡散色、エッジの色、エッジサイズだけを
    ///        持ち、反射色、反射の強さ、環境色は読み飛ばす）、ほかの種類（骨、UV、追加 UV 1〜4、フリップ、インパルス）は名前と種類だけを持って、
    ///        要素を読み飛ばす（種類 0〜10 を版によらず読む）。モーフの節の誤り（節が切れている、11 以上の知らない種類、頂点・材質・グループの子の
    ///        番号が範囲の外（材質の -1 は全部の材質）、材質モーフの演算が 0 と 1 以外）は、パス、理由、バイトの位置を Error に 1 回出し、
    ///        形、材質、骨は返して、モーフを持たない（m_morphs は nullptr）。モーフの癖（当てない種類のモーフ、4 より大きいパネルの番号（その他にする）、
    ///        頂点の差分の有限でない成分（0 にする）、材質モーフの拡散色・エッジの色・エッジサイズの有限でない成分（演算の単位元にする。乗算は 1、
    ///        加算は 0）、単位元でないテクスチャ・スフィア・トゥーンの係数（使わない）、グループの子の有限でない重み（0 にする）、グループのモーフを
    ///        指すグループの子（入れ子と自分自身。使わない））は直して、モーフを持つときだけ、原因ごとにファイルごとに Warn を 1 回出す。
    ///        表示枠からは、特殊の枠（Root と「表情」）に並ぶモーフの番号の列（表情の並び。ModelMorphs::GetExpressionOrder）だけを持つ。
    ///        表示枠の節の誤り（節が切れている、モーフの節の直後で終わる、要素の種類が 0 と 1 以外、骨かモーフの番号が範囲の外）は、
    ///        パス、理由、バイトの位置を Warn に 1 回出し、モーフは持って、表情の並びを、当てる種類の全部の番号の順にする（剛体とジョイントは読まない）。
    ///        剛体とジョイントは、表示枠の節が読めたときだけ読み、ModelPhysics に持つ（剛体が 0 個なら持たない）。剛体とジョイントの節の誤り
    ///        （節が切れている、表示枠の節の直後で終わる、剛体の骨の番号が範囲の外（-1 より小さいか、骨の数以上）、ジョイントの剛体 A か B の番号が
    ///        範囲の外（-1 より小さいか、剛体の数以上））は、パス、理由、バイトの位置を Error に 1 回出し、形、材質、骨、モーフは返して、
    ///        物理を持たない（m_physics は nullptr）。剛体とジョイントの位置は (-x, y, -z) × 0.08、向き（オイラー角）は ConvertMmdFrameRotation
    ///        （Z → X → Y の順に回し、Y の周りの 180 度を後に掛ける）、剛体の大きさとジョイントの移動の制限は × 0.08（符号はそのまま）にし、
    ///        ジョイントの回転の制限、ばね、質量、減衰、反発、摩擦は PMX の値のまま持つ。剛体とジョイントの癖（3 以上の形（球にする）、3 以上の演算
    ///        （骨に付いて動く物にする）、15 より大きいグループ（どの剛体とも当たらない物にする）、剛体の有限でない値（位置と向きは 0、形が使う大きさの
    ///        成分は下限、質量は 1、ほかは 0 にする）、形が使う大きさの成分（球とカプセルは x、箱は x、y、z）が kMinRigidBodySize より小さい
    ///        （下限にする）、物理で動く剛体の 0 以下の質量（骨に付いて動く物にする）、物理で動く剛体が前の剛体と同じ骨に付く（骨を動かさない）、
    ///        剛体が -1 か A と B が同じジョイント（使わない）、種類が 0（6DOF ばね）でないジョイント（6DOF ばねとして読む）、ジョイントの
    ///        有限でない値（0 にする））は直して、剛体とジョイントの節が読めたときだけ、原因ごとにファイルごとに Warn を 1 回出す。
    ///        骨が -1 の剛体と、高さ（y）が 0 以下のカプセル（球にする）と、形が使わない大きさの成分は、ログを出さない。
    ///        名前は日本語の名前の欄だけを読む（UTF-16 は UTF-8 にする）。
    ///        UTF-8 のファイルのテクスチャのパスが正しい UTF-8 でなければ、Error を出してそのパスだけを空にする。
    [[nodiscard]] std::optional<PmxModelData> TryParsePmx(std::span<const std::byte> bytes, const std::filesystem::path& sourcePath);
} // namespace Engine
