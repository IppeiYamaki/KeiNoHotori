#pragma once

#if ENGINE_DEBUG_TOOLS

#include <span>

#include "Engine/Utility/DebugLanguage.h"
#include "Engine/Utility/Math/Vector2.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Engine/Utility/Math/Vector4.h"

namespace Engine {
    /// @brief Component の値をデバッグの窓に出して直す口（Component::OnDebugGui の引数）。ImGui を含まない。
    /// @note  ENGINE_DEBUG_TOOLS のときだけある（FW12-DBG-001）。ImGui の部品で出す実装は ImGuiDebugGui。
    ///        「コードとしてコピー」では、窓に出さない実装（CodeCommentDebugGui。欄の関数はいつも false を返す）で、
    ///        Component::OnDebugGui がもう一度呼ばれることがある（FW12-DBG-003）。
    ///        呼ばれている間だけ使える。参照やポインタを覚えておかない（FW12-ARC-005）。
    ///        欄の関数は、値を変えたら true を返し、そのときだけ渡した値を書き換える（ドラッグの間は毎フレーム、打った値は確定したとき）。
    ///        min < max のときだけ、その範囲に収める（それ以外は範囲なし）。範囲のある欄に打った inf は範囲の端になる。
    ///        それ以外の有限でない値は捨てる。
    ///        ラベルは ID を兼ねる。言語で変わるなら "<日本語>###<英語>" と書く（FW12-DBG-002）。同じ Component の中で ID を重ねない。
    ///        ImGui に null 終端のまま渡すので、std::string_view ではなく const char* で受ける（CPP-CON-007 から外れる理由）。
    ///        既定の引数はこの宣言にだけ書く（いつも IDebugGui& を通して呼ぶ）。
    class IDebugGui {
    public:
        virtual ~IDebugGui() = default;

        /// @brief 表示に使う言語（ラベルを SelectDebugText で選ぶのに使う）。
        /// @return 今の言語
        [[nodiscard]] virtual DebugLanguage GetLanguage() const = 0;

        /// @brief 数の欄（ドラッグか、ダブルクリックして打って直す）。
        /// @param label ラベル
        /// @param value 出す値（変えたときだけ書き換える）
        /// @param speed 1 ピクセルのドラッグで変わる量
        /// @param min   範囲の下（min < max のときだけ使う）
        /// @param max   範囲の上
        /// @return 値を変えたら true
        virtual bool Edit(const char* label, float& value, float speed = 0.01f, float min = 0.0f, float max = 0.0f) = 0;

        /// @brief チェックボックス。
        /// @param label     ラベル
        /// @param isChecked 出す値（変えたときだけ書き換える）
        /// @return 値を変えたら true
        virtual bool Edit(const char* label, bool& isChecked) = 0;

        /// @brief 2 つの数の欄（範囲は 2 つに同じものを使う）。
        /// @param label ラベル
        /// @param value 出す値（変えたときだけ書き換える）
        /// @param speed 1 ピクセルのドラッグで変わる量
        /// @param min   範囲の下（min < max のときだけ使う）
        /// @param max   範囲の上
        /// @return 値を変えたら true
        virtual bool Edit(const char* label, Vector2& value, float speed = 0.01f, float min = 0.0f, float max = 0.0f) = 0;

        /// @brief 3 つの数の欄（範囲は 3 つに同じものを使う）。
        /// @param label ラベル
        /// @param value 出す値（変えたときだけ書き換える）
        /// @param speed 1 ピクセルのドラッグで変わる量
        /// @param min   範囲の下（min < max のときだけ使う）
        /// @param max   範囲の上
        /// @return 値を変えたら true
        virtual bool Edit(const char* label, Vector3& value, float speed = 0.01f, float min = 0.0f, float max = 0.0f) = 0;

        /// @brief 色の欄（RGB。各成分を 0〜1 に収め、有限でない値（inf、nan）は捨てる）。
        /// @param label ラベル
        /// @param value 出す値（変えたときだけ書き換える）
        /// @return 値を変えたら true
        virtual bool EditColor(const char* label, Vector3& value) = 0;

        /// @brief 色の欄（RGB だけを出し、A は変えない。アルファは描くかどうか（0 以下なら描かない）、描くパス（1 未満なら透明のパス）、
        ///        切り抜き（AlphaMode::Cutout）の比べに使うので、MeshRenderer のアルファの欄のように、別の欄で直す）。
        /// @param label ラベル
        /// @param value 出す値（変えたときだけ RGB を書き換える）
        /// @return 値を変えたら true
        virtual bool EditColor(const char* label, Vector4& value) = 0;

        /// @brief 角度の欄。値はラジアンのまま、欄は度で出す（速さと範囲も度）。
        /// @param label        ラベル
        /// @param radians      出す値（ラジアン。変えたときだけ書き換える）
        /// @param speedDegrees 1 ピクセルのドラッグで変わる量（度）
        /// @param minDegrees   範囲の下（度。minDegrees < maxDegrees のときだけ使う）
        /// @param maxDegrees   範囲の上（度）
        /// @return 値を変えたら true
        virtual bool EditAngle(const char* label, float& radians, float speedDegrees = 0.5f, float minDegrees = 0.0f, float maxDegrees = 0.0f) = 0;

        /// @brief 選択肢の欄。
        /// @param label ラベル
        /// @param index 選んでいる番号（items の添字。別の項目を選んだときだけ書き換える）
        /// @param items 項目の文字（空にしない）
        /// @return 別の項目を選んだら true
        virtual bool EditChoice(const char* label, int& index, std::span<const char* const> items) = 0;

        /// @brief 読むだけの数を出す。
        /// @param label ラベル
        /// @param value 出す値
        virtual void ShowValue(const char* label, int value) = 0;

        /// @brief 読むだけの文を灰色で出す。
        /// @param text 出す文
        virtual void ShowText(const char* text) = 0;

        /// @brief ボタンを出す（既定は何も出さない。コードとしてコピーの記録などは押されない）。
        /// @param label ラベル
        /// @return 押されたフレームだけ true
        virtual bool Button([[maybe_unused]] const char* label) { return false; }
    };
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
