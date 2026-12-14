#pragma once

#include "Engine/Scene/Reflection/FieldInfo.h"

namespace Engine {
    /// @brief Transform の欄の表（位置、回転、大きさ。親は E2 のファイルの中の ID で書くので入れない）。エンジン化の E1 ②。
    /// @note  読み書きの関数は Transform* を受ける。インスペクターの Transform の欄は、回転を覚えた度で出す専用の形のまま（この表は保存と元に戻す用）。
    [[nodiscard]] FieldList MakeTransformFields();

    /// @brief GameObject の欄の表（名前、有効）。タグは E2 で決める。エンジン化の E1 ②。
    /// @note  読み書きの関数は GameObject* を受ける。
    [[nodiscard]] FieldList MakeGameObjectFields();
} // namespace Engine
