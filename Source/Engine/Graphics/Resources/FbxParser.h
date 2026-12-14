#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <span>
#include <vector>

#include "Engine/Graphics/Animation/MotionClip.h"
#include "Engine/Graphics/MeshData.h"
#include "Engine/Graphics/Resources/GltfParser.h"

namespace Engine {
    /// @brief FBX のファイルから読んだ物（このフレームワークの座標に直した形・重み・骨と、材質と、材質が使う埋め込みの画像）。
    /// @note  材質と埋め込みの画像は、glTF と同じ表の形（GltfMaterialData、GltfImageData）に写す（AssetManager は、glTF と同じ道で Material とテクスチャを作る）。
    struct FbxModelData final {
        MeshSourceData m_mesh;                     ///< 形（材質ごとに 1 つのサブメッシュ。最初に出た順）。スキンのあるファイルは、頂点の重み（m_skinWeights）と
                                                   ///< 一般の骨の表（m_skeleton。ModelSkeletonKind::General）を持つ。モーフと物理の表は持たない
        std::vector<GltfMaterialData> m_materials; ///< サブメッシュと同じ数と順（材質の無い形は、白の不透明の材質）
        std::vector<GltfImageData> m_images;       ///< 材質が使う埋め込みの画像（Video の Content。PNG か JPEG だけ。初めて出た順）
    };

    /// @brief バイナリの FBX（7.x）のバイトから、形・重み・骨・材質を読む（AssetManager の中で使う。CPU の段。どのスレッドで呼んでもよい。9 の段の 9m5）。
    /// @param bytes      ファイルの中身
    /// @param sourcePath ファイルの Assets からの相対パス（ログに出す）
    /// @return 読めなければ std::nullopt（Error に、パス、理由、バイトの位置か物の名前を出す）
    /// @note  座標: GlobalSettings の軸（UpAxis・FrontAxis・CoordAxis）で右手系の Y が上の形にしてから、X の符号を変えて左手系にし、三角形の順を逆にする。
    ///        単位は UnitScaleFactor（cm なら 0.01 倍）で m にする。軸と単位は、頂点・骨の休みの姿勢に焼く（骨の表は大きさを持たない）。
    ///        形: Mesh の Geometry の全部を 1 つの形にまとめる。多角形は三角形に分け（耳を切る形）、法線（無ければ面の法線）と UV（1 組目。V は 1 − V）の
    ///        組が違う所で頂点を分ける。スキンの無い Geometry は、ノードの行列を頂点に焼く（スキンのあるファイルでは、そのノードを骨にして、重み 1 で付ける）。
    ///        骨: クラスターが指す Model、LimbNode と Root の Model、スキンのあるファイルのスキンの無い形の Model と、その先祖。休みの姿勢は、クラスターの TransformLink、無ければ BindPose、無ければ Lcl の値。
    ///        重みは 1 頂点 4 本まで（超える分は重い 4 本にして、和を 1 に直す）。
    ///        材質: Lambert・Phong の色（DiffuseColor × DiffuseFactor、不透明度、EmissiveColor × EmissiveFactor、Shininess から粗さ）と、DiffuseColor に付く
    ///        テクスチャと、法線マップ（NormalMap）のテクスチャ（外のファイルのパスか、埋め込みの Video）。Model の Culling が CullingOff なら両面。
    ///        色は、見た目の色としてそのまま持つ（推測: FBX の色の空間は書き手で違い、Blender は線形の値を書く見込み）。
    ///        読まない物（Warn を 1 回）: ブレンドシェイプ、2 組目からの UV、頂点の色、NURBS などの Mesh でない形、カメラと光。
    ///        壊れた入力の上限: 形の多角形の角の数の合計（形を指す Model ごとに数える）が 2^24 を超えれば Error で読まない。耳を切る作業にもファイルごとの
    ///        予算を置き、使い切ったら残りの多角形は扇の形に分ける（Warn）。
    [[nodiscard]] std::optional<FbxModelData> TryParseFbxModel(std::span<const std::byte> bytes, const std::filesystem::path& sourcePath);

    /// @brief バイナリの FBX（7.x）のバイトから、モーション（小数のフレームのキーのクリップ）を読む（AssetManager の中で使う。CPU の段。9 の段の 9m5）。
    /// @param bytes      ファイルの中身
    /// @param sourcePath ファイルの Assets からの相対パス（ログに出す）
    /// @return 読めないか、アニメが 1 つも無ければ std::nullopt（Error を出す）
    /// @note  最初の AnimationStack の、最初の AnimationLayer を読む（2 つ以上あれば Warn）。クリップの名前は Stack の名前。
    ///        曲線（Lcl Translation と Lcl Rotation の X・Y・Z）のキーの値を、キーの時刻ごとに標本にする（曲線の接線は読まない。キーの間は線形と Slerp で補う。
    ///        毎フレームのキーでないまばらな 3 次の曲線は、Warn を 1 回出す）。骨ごとに、その骨の曲線のキーの時刻を合わせた時刻で、ローカルの行列
    ///        （PreRotation、ピボットなどを含む）を作り、そのファイルの骨の休みの姿勢からの差（MakeBoneLocalPose）にする。
    ///        時刻は、最初のキーを 0 にした 30 fps のフレーム（1 秒 = 46,186,158,000）。大きさの曲線は読まずに Warn を 1 回出す。
    ///        腰の移動は、そのまま骨の移動に置く。トラックの名前は、Model の名前（"mixamorig:Hips" など。UTF-8）。
    [[nodiscard]] std::optional<MotionClip> TryParseFbxMotion(std::span<const std::byte> bytes, const std::filesystem::path& sourcePath);
} // namespace Engine
