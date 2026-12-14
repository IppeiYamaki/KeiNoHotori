#pragma once

#include "Engine/Scene/Reflection/FieldInfo.h"

namespace Engine {
    /// @brief Material の欄の表（シェーダー、基本色、テクスチャ 7 つ、描き方、トゥーンとスフィア、輪郭線、発光、反射、リム、PBR、光を当てない印、Game のシェーダーの値）。エンジン化の E2 ③。
    /// @note  読み書きの関数は Material* を受ける。Material は Graphics の層の型なので、表は Scene の層のここに置く（Graphics は Scene を知らない。FW12-ARC-001）。
    ///        範囲はセッターが受け付ける範囲と同じにする（読み込みと TrySetValue が、範囲の外を Warn で断り、セッターのアサートに届かせない）。
    ///        シェーダーの欄の null は入れない（Material はいつもシェーダーを持つ）。
    [[nodiscard]] FieldList MakeMaterialFields();

    /// @brief Material の欄の表（MakeMaterialFields で 1 回だけ作った物）。
    [[nodiscard]] const FieldList& GetMaterialFields();
} // namespace Engine
