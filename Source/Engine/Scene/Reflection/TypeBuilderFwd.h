#pragma once

namespace Engine {
    /// @brief 欄の表の組み手（定義は TypeBuilder.h）。Component の Describe が受ける。Component のヘッダーは、これだけを読んで Describe を宣言する（重いヘッダーを広げないため）。
    template <class Owner>
    class TypeBuilder;

    /// @brief 構造体の Describe が受ける欄の表の組み手（TypeBuilder と同じ物）。
    template <class S>
    using StructBuilder = TypeBuilder<S>;
} // namespace Engine
