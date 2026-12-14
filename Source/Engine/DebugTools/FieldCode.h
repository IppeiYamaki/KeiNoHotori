#pragma once

#if ENGINE_DEBUG_TOOLS

#include <string>

#include "Engine/Scene/DebugCode.h"
#include "Engine/Scene/Reflection/FieldInfo.h"
#include "Engine/Utility/Json.h"

namespace Engine {
    class Component;

    /// @brief 欄の値を C++ のリテラルか式にする（コードとしてコピー。エンジン化の E1 ④）。
    /// @param kind 値の種類（Optional と Array の中身を書くときは中身の種類）
    /// @return 式の文字（Optional は std::nullopt か中身の式）。構造体と配列のように 1 つの式にしない値は空
    [[nodiscard]] std::string ToFieldCodeLiteral(const FieldInfo& field, FieldKind kind, const JsonValue& value);

    /// @brief 欄の表から、コードとしてコピーの行を足す（ENGINE_DEBUG_TOOLS のときだけ。FW12-DBG-001）。
    /// @note  コードの形（m_code）のある欄は、セッターの呼び出し（"SetSpeed(12.5f)"）か、{欄の名前} を値に置き換えた形にする。保存する欄は
    ///        outCode.m_calls、保存しない欄（その瞬間の値）は m_snapshotCalls に足す（同じ行は 1 つにまとめる）。コードの形の無い保存する欄と、
    ///        式にできない値は、"<名前> = <ファイルの形の JSON>" の文を m_comments に足す。読むだけの欄と、出ない欄（VisibleIf を満たさない欄）は書かない。
    ///        資産と物の欄（エンジン化の E2 ②）は式にしないので、resolver が作る参照の文字のコメントになる（resolver が無ければ null）。
    void AppendFieldDebugCode(const FieldList& fields, const void* object, DebugCode& outCode, IFieldReferenceResolver* resolver = nullptr);

    /// @brief Component 1 つの、コードとしてコピーの束を作る（欄の表のある型は表から作った行を先に、型の BuildDebugCode の残り（表で書けない物）を後に。
    ///        SceneDebugPanel のコピーと同じ束。エンジン化の E1 ④）。
    /// @note  表の無い型で束が空のときに OnDebugGui の欄の値をコメントにするのは、SceneDebugPanel が行う（この関数は行わない）。
    /// @return OnStart の前（BuildDebugCode が束を返さない）なら false（outCode は変えない）
    bool TryBuildComponentDebugCode(Component& component, DebugCode& outCode);
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
