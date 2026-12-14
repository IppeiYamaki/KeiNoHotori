#pragma once

#include <concepts>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <limits>
#include <memory>
#include <numbers>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "Engine/Scene/Reflection/FieldInfo.h"
#include "Engine/Scene/Reflection/FieldValue.h"
#include "Engine/Scene/Reflection/TypeBuilderFwd.h" // StructBuilder の別名

namespace Engine {
    /// @brief 列挙と、番号を選ぶ欄の項目を作る（FieldBuilder::Enum に並べる）。
    /// @param value        値（enum class か整数）
    /// @param name         ファイルに書く名前（コードの識別子。訳さない）
    /// @param label        日本語のラベル
    /// @param labelEnglish 英語のラベル
    template <class V>
        requires(std::is_enum_v<V> || std::integral<V>)
    [[nodiscard]] FieldEnumItem EnumItem(V value, std::string_view name, std::string_view label, std::string_view labelEnglish) {
        FieldEnumItem item;
        if constexpr (std::is_enum_v<V>) {
            item.m_value = static_cast<std::int64_t>(static_cast<std::underlying_type_t<V>>(value));
        }
        else {
            item.m_value = static_cast<std::int64_t>(value);
        }
        item.m_name = std::string(name);
        item.m_label = std::string(label) + "###" + std::string(labelEnglish);
        item.m_labelEnglish = std::string(labelEnglish);
        return item;
    }

    /// @brief 欄 1 つに印を付ける（TypeBuilder の Property と Field が返す）。鎖でつなぐ。次の欄を足す前に使い終える（欄の表の並びの中を指すため）。
    template <class Owner>
    class FieldBuilder final {
    public:
        explicit FieldBuilder(FieldInfo& field) : m_field(field) {}

        /// @brief インスペクターの名前（FW12-DBG-002 の "<日本語>###<英語>" の形にする）。
        FieldBuilder& Label(std::string_view label, std::string_view labelEnglish) {
            m_field.m_label = std::string(label) + "###" + std::string(labelEnglish);
            m_field.m_labelEnglish = std::string(labelEnglish);
            return *this;
        }

        /// @brief 説明（ツールチップ）。
        FieldBuilder& Tooltip(std::string_view tooltip, std::string_view tooltipEnglish) {
            m_field.m_tooltip = std::string(tooltip);
            m_field.m_tooltipEnglish = std::string(tooltipEnglish);
            return *this;
        }

        /// @brief 1 ピクセルのドラッグで変わる量。
        FieldBuilder& Speed(float speed) {
            m_field.m_speed = speed;
            return *this;
        }

        /// @brief 受け付ける範囲（持っている単位。min < max のときだけ使う）。セッターが受け付ける範囲と同じにする（読み込みと TrySetValue が、範囲の外を
        ///        セッターを呼ぶ前に断る）。インスペクターのドラッグも、DragRange が無ければこの範囲。
        FieldBuilder& Range(double min, double max) {
            m_field.m_min = min;
            m_field.m_max = max;
            m_field.m_hasRange = min < max;
            m_field.m_isMinExclusive = false;
            m_field.m_isMaxExclusive = false;
            return *this;
        }

        /// @brief 受け付ける範囲の下だけ（x ≥ min。上はそのまま。上を付けていなければ上は無し）。持っている単位。
        FieldBuilder& Min(double min) { return SetMin(min, false); }

        /// @brief 受け付ける範囲の下だけ、端を含まない形（x > min。セッターが 0 より大きい値だけを受けるとき）。
        FieldBuilder& MinExclusive(double min) { return SetMin(min, true); }

        /// @brief 受け付ける範囲の上だけ（x ≤ max。下はそのまま。下を付けていなければ下は無し）。
        FieldBuilder& Max(double max) { return SetMax(max, false); }

        /// @brief 受け付ける範囲の上だけ、端を含まない形（x < max）。
        FieldBuilder& MaxExclusive(double max) { return SetMax(max, true); }

        /// @brief インスペクターのドラッグの範囲（柔らかい範囲。持っている単位。min < max のときだけ使う）。読み込みと TrySetValue は見ないので、コードで
        ///        この外に置いた値も保存して読み直せる（光の強さ 0〜100 のドラッグで、コードでは 200 を置くなど。エンジン化の E2 ⓪）。
        FieldBuilder& DragRange(double min, double max) {
            m_field.m_dragMin = min;
            m_field.m_dragMax = max;
            m_field.m_hasDragRange = min < max;
            return *this;
        }

        /// @brief インスペクターのドラッグの範囲を度で渡す（Angle の欄。ラジアンで持つ）。
        FieldBuilder& DragRangeDegrees(double minDegrees, double maxDegrees) {
            constexpr double kRadiansPerDegree = std::numbers::pi / 180.0;
            return DragRange(minDegrees * kRadiansPerDegree, maxDegrees * kRadiansPerDegree);
        }

        /// @brief ラジアンで持ち、度で出す（速さと範囲は度で渡す。範囲は minDegrees < maxDegrees のときだけ）。
        FieldBuilder& Angle(float speedDegrees = 0.5f, double minDegrees = 0.0, double maxDegrees = 0.0) {
            m_field.m_display = FieldDisplay::Angle;
            m_field.m_speed = speedDegrees;
            constexpr double kRadiansPerDegree = std::numbers::pi / 180.0;
            return Range(minDegrees * kRadiansPerDegree, maxDegrees * kRadiansPerDegree);
        }

        /// @brief 色で出す（Vector3 と Vector4。見た目の色。FW12-COL-001）。Vector4 はアルファも同じ欄に出す。
        FieldBuilder& Color() {
            m_field.m_display = FieldDisplay::Color;
            return *this;
        }

        /// @brief 色で出し、アルファは出さない（Vector4 でアルファを使わない色か、アルファをほかで決める色。アルファは今の値のまま保つ）。
        FieldBuilder& ColorRgb() {
            m_field.m_display = FieldDisplay::ColorRgb;
            return *this;
        }

        /// @brief 列挙の名前と、番号を選ぶ欄の項目（EnumItem で作る）。
        FieldBuilder& Enum(std::initializer_list<FieldEnumItem> items) {
            m_field.m_enumItems.assign(items.begin(), items.end());
            return *this;
        }

        /// @brief 列挙の名前と、番号を選ぶ欄の項目（数で並べるとき。例: 1〜16 の数を選ぶ欄）。
        FieldBuilder& Enum(std::vector<FieldEnumItem> items) {
            m_field.m_enumItems = std::move(items);
            return *this;
        }

        /// @brief 出すが直さない（保存もしない）。
        FieldBuilder& ReadOnly() {
            m_field.m_isReadOnly = true;
            m_field.m_isSaved = false;
            return *this;
        }

        /// @brief インスペクターでは直さない（出して、保存もする。コードとファイルの読み込みでは入れる）。動いている途中に変えると壊れる値に使う（例: 粒の最大の数）。
        FieldBuilder& InspectorReadOnly() {
            m_field.m_isInspectorReadOnly = true;
            return *this;
        }

        /// @brief 出して直せるが保存しない（その瞬間の値と、押したときの動き）。
        FieldBuilder& NotSaved() {
            m_field.m_isSaved = false;
            return *this;
        }

        /// @brief 前の名前（読むときに受ける）。
        FieldBuilder& FormerName(std::string_view name) {
            m_field.m_formerNames.emplace_back(name);
            return *this;
        }

        /// @brief コードとしてコピーの形（セッターの名前 "SetSpeed" か、{欄の名前} を値に置き換える文字）。
        FieldBuilder& Code(std::string_view code) {
            m_field.m_code = std::string(code);
            return *this;
        }

        /// @brief コードとしてコピーに、この欄の行もコメントも出さない（型の BuildDebugCode が代わりに書くとき。例: 形で呼ぶセッターが変わる Collider の寸法）。
        FieldBuilder& NoCode() {
            m_field.m_hasCodeLine = false;
            return *this;
        }

        /// @brief 出す条件（Owner を受けて bool を返す関数）。保存は条件によらず行う（コードとしてコピーは書かない）。
        template <class F>
            requires std::predicate<F, const Owner&>
        FieldBuilder& VisibleIf(F predicate) {
            m_field.m_isVisible = [predicate = std::move(predicate)](const void* object) { return std::invoke(predicate, *static_cast<const Owner*>(object)); };
            return *this;
        }

        /// @brief 入れた後に呼ぶ関数（Field で直に書いた後の手当て。Owner& を受ける関数かメンバ関数）。
        template <class F>
            requires std::invocable<F, Owner&>
        FieldBuilder& OnChanged(F function) {
            m_field.m_onChanged = [function = std::move(function)](void* object) { std::invoke(function, *static_cast<Owner*>(object)); };
            return *this;
        }

    private:
        /// @brief 範囲がまだ無ければ、上下の無い範囲（−無限大〜+無限大）にする（Min と Max で片側だけを付けるため）。
        void BeginOneSidedRange() {
            if (!m_field.m_hasRange) {
                m_field.m_min = -std::numeric_limits<double>::infinity();
                m_field.m_max = std::numeric_limits<double>::infinity();
                m_field.m_isMinExclusive = false;
                m_field.m_isMaxExclusive = false;
                m_field.m_hasRange = true;
            }
        }

        FieldBuilder& SetMin(double min, bool isExclusive) {
            BeginOneSidedRange();
            m_field.m_min = min;
            m_field.m_isMinExclusive = isExclusive;
            return *this;
        }

        FieldBuilder& SetMax(double max, bool isExclusive) {
            BeginOneSidedRange();
            m_field.m_max = max;
            m_field.m_isMaxExclusive = isExclusive;
            return *this;
        }

        FieldInfo& m_field;
    };

    /// @brief 欄の表を組む（Component の Describe と、構造体の Describe が受ける）。エンジン化の E1 ②。
    /// @note  並べた順が、読み込んで入れる順になる（セッターの順の縛りは並びで守る。E1 の問 7 の A）。
    ///        セッターのある値は Property（ENGINE_PROPERTY）で並べ、Field（メンバを直に書く）はセッターの無い値だけにする（E1 の問 2 の A）。
    template <class Owner>
    class TypeBuilder final {
    public:
        using OwnerType = Owner;

        explicit TypeBuilder(FieldList& list) : m_list(list) {}

        /// @brief 読む関数と書く関数で欄を足す（メンバ関数のポインタか、Owner を受けるラムダ）。
        /// @param getter const Owner& から値を返す（値か const 参照）
        /// @param setter Owner& と値を受ける（戻り値は使わない）
        template <class Getter, class Setter>
        FieldBuilder<Owner> Property(std::string_view name, Getter getter, Setter setter) {
            using Value = std::remove_cvref_t<std::invoke_result_t<Getter, const Owner&>>;
            static_assert(FieldValue<Value>, "Property: the value type is not supported by the field table (engine E1).");
            static_assert(std::invocable<Setter, Owner&, Value>, "Property: the setter must accept the getter's value type.");
            FieldInfo& field = AddField<Value>(name);
            field.m_get = [getter, sub = field.m_struct](const void* object, IFieldReferenceResolver* resolver) {
                return FieldValueTraits<Value>::ToJson(std::invoke(getter, *static_cast<const Owner*>(object)), sub.get(), resolver);
            };
            field.m_set = [getter, setter, sub = field.m_struct](void* object, const JsonValue& json, IFieldReferenceResolver* resolver) {
                Owner& owner = *static_cast<Owner*>(object);
                Value value = std::invoke(getter, std::as_const(owner)); // 構造体と配列は、今の値に読んだ欄を重ねる
                if (!FieldValueTraits<Value>::FromJson(json, value, sub.get(), resolver)) {
                    return false;
                }
                std::invoke(setter, owner, std::move(value));
                return true;
            };
            return FieldBuilder<Owner>(field);
        }

        /// @brief メンバを直に読み書きする欄を足す（セッターの無い値だけ。後の手当ては OnChanged）。
        template <class Member>
        FieldBuilder<Owner> Field(std::string_view name, Member Owner::*member) {
            static_assert(FieldValue<Member>, "Field: the member type is not supported by the field table (engine E1).");
            FieldInfo& field = AddField<Member>(name);
            field.m_get = [member, sub = field.m_struct](const void* object, IFieldReferenceResolver* resolver) {
                return FieldValueTraits<Member>::ToJson(static_cast<const Owner*>(object)->*member, sub.get(), resolver);
            };
            field.m_set = [member, sub = field.m_struct](void* object, const JsonValue& json, IFieldReferenceResolver* resolver) {
                Owner& owner = *static_cast<Owner*>(object);
                Member value = owner.*member;
                if (!FieldValueTraits<Member>::FromJson(json, value, sub.get(), resolver)) {
                    return false;
                }
                owner.*member = std::move(value);
                return true;
            };
            return FieldBuilder<Owner>(field);
        }

        /// @brief この後に足す欄を、見出しで束ねる（EndGroup まで）。
        void BeginGroup(std::string_view label, std::string_view labelEnglish) {
            m_group = std::string(label) + "###" + std::string(labelEnglish);
            m_groupEnglish = std::string(labelEnglish);
        }

        /// @brief 見出しの束ねを終える。
        void EndGroup() {
            m_group.clear();
            m_groupEnglish.clear();
        }

    private:
        template <class Value>
        FieldInfo& AddField(std::string_view name) {
            FieldInfo& field = m_list.m_fields.emplace_back();
            field.m_name = std::string(name);
            field.m_group = m_group;
            field.m_groupEnglish = m_groupEnglish;
            Detail::FillFieldKind<Value>(field);
            field.m_struct = Detail::SubFieldListOf<Value>::Make();
            return field;
        }

        FieldList& m_list;
        std::string m_group;
        std::string m_groupEnglish;
    };

    template <DescribedStruct S>
    std::shared_ptr<const FieldList> MakeFieldList() {
        auto list = std::make_shared<FieldList>();
        TypeBuilder<S> builder(*list);
        S::Describe(builder);
        return list;
    }
} // namespace Engine

/// @brief ゲッターとセッターのメンバ関数で欄を足し、セッターの名前をコードとしてコピーの形に持たせる（エンジン化の E1 ②。E1 の問 3 の A）。
/// @param builder Describe が受けた TypeBuilder か StructBuilder
/// @param name    欄の名前（ファイルの鍵。文字の定数）
/// @param getter  ゲッターのメンバ関数の名前（例: GetSpeed）
/// @param setter  セッターのメンバ関数の名前（例: SetSpeed）
/// @note  多重定義のあるメンバ関数は、ポインタが 1 つに決まらないので使えない（ラムダの Property にする）。
#define ENGINE_PROPERTY(builder, name, getter, setter)                                                                                                      \
    (builder)                                                                                                                                              \
        .Property((name), &std::remove_reference_t<decltype(builder)>::OwnerType::getter, &std::remove_reference_t<decltype(builder)>::OwnerType::setter) \
        .Code(#setter)
