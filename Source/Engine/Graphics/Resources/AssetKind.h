#pragma once

#include <cstdint>

namespace Engine {
    /// @brief 資産の種類（資産の窓のキャッシュの一覧と、読んだ回数の数え方に使う。CollectCacheEntries は Texture〜Shader の順に並べる）。
    /// @note  Material と Font は、Component の欄の資産の参照の種類（エンジン化の E2 ②。Scene のファイルに書く）だけに使い、キャッシュの一覧には出ない。
    enum class AssetKind : std::uint8_t {
        Texture,
        Mesh,
        Motion,
        Sound,
        Shader,   ///< Game のシェーダー（LoadShader。8h）と標準のシェーダー
        Material, ///< 欄の参照だけ（エンジン化の E2 ②③）
        Font,     ///< 欄の参照だけ（エンジン化の E2 ②。ファイルでなく、ファミリーの名前と太さ）
    };
} // namespace Engine
