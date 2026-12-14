#pragma once

#if ENGINE_DEBUG_TOOLS

#include "Engine/Graphics/Resources/AssetKind.h"

namespace Engine {
    /// @brief 階層の行を引っ張るときの ImGui の中身の種類（中身は物の ID の 16 進の文字。エンジン化の E2 ②）。
    inline constexpr const char* kEditorObjectPayload = "FW12Object";

    /// @brief プレハブ（Assets の .prefab.json）を引っ張るときの ImGui の中身の種類（中身は Assets からの相対パスの UTF-8。Scene の窓と階層に置く。エンジン化の E2 ⑥）。
    inline constexpr const char* kEditorPrefabPayload = "FW12AssetPrefab";

    /// @brief 資産を引っ張るときの ImGui の中身の種類（中身は Assets からの相対パスの UTF-8。種類ごとに分けて、合う欄にだけ置ける）。
    /// @return 引っ張って置ける資産でなければ nullptr
    [[nodiscard]] constexpr const char* FindEditorAssetPayload(AssetKind kind) {
        switch (kind) {
        case AssetKind::Texture: return "FW12AssetTexture";
        case AssetKind::Mesh: return "FW12AssetMesh";
        case AssetKind::Motion: return "FW12AssetMotion";
        case AssetKind::Sound: return "FW12AssetSound";
        default: return nullptr;
        }
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
