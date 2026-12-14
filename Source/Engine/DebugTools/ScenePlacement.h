#pragma once

#if ENGINE_DEBUG_TOOLS

#include <cstdint>
#include <filesystem>

namespace Engine {
    class AssetManager;
    class GameObject;
    class RenderSystem;
    class Scene;

    /// @brief 「場面に置く」で材質を読むシェーダー（9 の段の 9m7。VRM を MToon・Toon・PBR・Lit で見比べるため）。
    enum class PlacementShader : std::uint8_t {
        Automatic, ///< 拡張子で決める（.pmx は Toon、.vrm は MToon、ほかは PBR）
        Toon,      ///< StandardShader::Toon
        Pbr,       ///< StandardShader::Pbr
        MToon,     ///< StandardShader::MToon（9m4。プロジェクトの窓では .vrm のときだけ選べる）
        Lit,       ///< StandardShader::Lit（9m7）
    };

    /// @brief パスが VRM のモデルか（MToon の値を持つ形式。プロジェクトの窓の選びに使う。9m4）。
    /// @param path ファイルのパス
    /// @return 拡張子が .vrm なら true（英字の大文字と小文字は区別しない）
    [[nodiscard]] bool IsVrmModelPath(const std::filesystem::path& path);

    /// @brief 形のファイルを読んで、場面に 1 つの物として置く（プロジェクトの窓の「場面に置く」。9 の段の 9m7）。
    /// @param scene        置く場面（読み込まれている物）
    /// @param assetManager 形と材質を読む（LoadModel）
    /// @param renderSystem 標準のシェーダーを借りる
    /// @param assetPath    Assets からの相対パス（LoadModel に書く形。.obj、.pmx、.gltf、.glb、.fbx、.vrm）
    /// @param shader       材質を読むシェーダー（Automatic は .pmx が Toon、.vrm が MToon、ほかは Pbr）
    /// @return 置いた物（読めなければ nullptr。Error は LoadModel が出してある）
    /// @note  物の名前はファイルの名前（拡張子なし）で、位置は原点。MeshRenderer に、形と、ファイルの材質から作った Material を付ける。骨の表のある形
    ///        （PMX、スキンのある FBX、スキン・モーフ・アニメのある glTF、VRM）には Animator も付けて、骨の表・モーフの表・物理の表・揺れものの表を渡す（MeshRenderer が Animator の骨の行でスキンして描く）。
    ///        確かめのための口で、置いた物は場面の配置として保存されない（停止（□）で場面を作り直すと消える）。主のスレッドから呼ぶ。
    [[nodiscard]] GameObject* PlaceModelInScene(Scene& scene, AssetManager& assetManager, const RenderSystem& renderSystem, const std::filesystem::path& assetPath,
        PlacementShader shader = PlacementShader::Automatic);

    /// @brief モーションのファイルを読んで、物の Animator に付け、ループで再生する（プロジェクトの窓の「選んだ物に付ける」。9 の段の 9m7）。
    /// @param object       付ける物（骨の表を渡してある Animator を持つ物）
    /// @param assetManager モーションを読む（LoadMotion）
    /// @param assetPath    Assets からの相対パス（LoadMotion に書く形。.vmd、.fbx、.gltf、.glb、.vrma）
    /// @return 付けたら true。Animator が無いか骨の表が無い（Warn を出す）、モーションが読めない（Error は LoadMotion が出してある）なら false
    /// @note  骨に当たらなかったトラックの数などの Warn は、Animator::SetMotion が出す。主のスレッドから呼ぶ。
    bool AttachMotionToObject(GameObject& object, AssetManager& assetManager, const std::filesystem::path& assetPath);
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
