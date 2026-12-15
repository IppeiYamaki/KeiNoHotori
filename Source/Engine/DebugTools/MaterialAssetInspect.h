#pragma once

#if ENGINE_DEBUG_TOOLS

#include <cstddef>
#include <filesystem>

namespace Engine {
    class Material;
    class Scene;

    /// @brief Material の資産のファイル（<名前>.material.json）の、名前の後ろの形。
    inline constexpr const wchar_t* kMaterialAssetFileSuffix = L".material.json";

    /// @brief path が Material の資産のファイル（<名前>.material.json。大文字小文字は見ない）か。名前の部分が空（".material.json" だけ）の物は違う。
    /// @note  プロジェクトの窓で選んだ物を、インスペクターに出すかを決める（Material の資産をインスペクターで直す M1）。
    [[nodiscard]] bool IsMaterialAssetFile(const std::filesystem::path& path);

    /// @brief 場面の中で、material を Material の欄で指している GameObject の数（インスペクターの「使っている物 N」。M1）。
    /// @note  Component の欄の表（TypeRegistry）で、Material の資産の欄（Asset と、中身が Asset の Optional・Array）だけを読む。1 つの物に
    ///        何か所あっても 1 と数える。構造体の欄の中は見ない（今は Material を持つ構造体の欄が無い）。生成待ちの物と、破棄を予約した物は数えない。
    ///        欄の値を読むので、毎フレームは呼ばない（インスペクターは選んだ時と 0.5 秒ごと）。
    [[nodiscard]] std::size_t CountMaterialAssetUsers(const Scene& scene, const Material& material);
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
