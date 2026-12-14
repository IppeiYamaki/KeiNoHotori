#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "Engine/Graphics/Resources/AssetKind.h"
#include "Engine/Utility/Json.h"

namespace Engine {
    /// @brief 欄の値の種類（エンジン化の E1 ②）。
    enum class FieldKind : std::uint8_t {
        Bool,
        Int,        ///< 符号つきの整数（int32 など）
        UInt,       ///< 符号なしの整数（uint32、uint16、uint8）
        Float,
        Vector2,
        Vector3,
        Vector4,
        Quaternion,
        Enum,       ///< enum class（値の JSON は数、ファイルは名前の文字）
        String,     ///< std::string（UTF-8）
        WString,    ///< std::wstring（値の JSON とファイルは UTF-8）
        Struct,     ///< 自分の Describe(StructBuilder<S>&) を持つ構造体
        Optional,   ///< std::optional<中身>
        Array,      ///< std::vector<中身>
        Asset,      ///< 資産の std::shared_ptr（値の JSON は参照の文字かオブジェクト。種類は FieldInfo::m_assetKind。エンジン化の E2 ②）
        Object,     ///< 物の GameObjectHandle（値の JSON は物の ID の文字。エンジン化の E2 ②）
    };

    /// @brief 欄の見せ方。
    enum class FieldDisplay : std::uint8_t {
        Default,
        Angle, ///< ラジアンで持ち、度で出す
        Color,    ///< Vector3 と Vector4 を色で出す（見た目の色。FW12-COL-001。Vector4 はアルファも出す）
        ColorRgb, ///< Vector4 を色で出し、アルファは出さない（今の値のまま保つ）
    };

    /// @brief 列挙と、番号を選ぶ欄の項目（値、ファイルに書く名前、ラベル）。
    struct FieldEnumItem final {
        std::int64_t m_value = 0;
        std::string m_name;         ///< ファイルに書く名前（コードの識別子。訳さない）
        std::string m_label;        ///< 日本語のラベル（"<日本語>###<英語>" の形。FW12-DBG-002）
        std::string m_labelEnglish; ///< 英語のラベル
    };

    struct FieldList;
    class IFieldReferenceResolver;

    /// @brief 欄 1 つの情報（名前、種類、読み書きの関数、印）。TypeBuilder が作る。エンジン化の E1 ②。
    /// @note  値は「値の JSON」で受け渡す（列挙は数、構造体はオブジェクト、配列は配列）。ファイルに書くときは FieldJson が列挙を名前の文字にする。
    ///        読み書きの関数は、その型の物（Component なら派生の型、構造体ならその型）を指す void* を受ける。
    struct FieldInfo final {
        std::string m_name; ///< ファイルの鍵（変えるときは前の名前を m_formerNames に残す）
        FieldKind m_kind = FieldKind::Bool;
        FieldKind m_elementKind = FieldKind::Bool;  ///< Optional と Array の中身の種類
        std::shared_ptr<const FieldList> m_struct;  ///< Struct の欄の表（Optional と Array の中身が Struct なら、その表）
        std::int64_t m_integerMin = 0;              ///< 整数の型の下限（uint8 なら 0）
        std::uint64_t m_integerMax = 0;             ///< 整数の型の上限（uint8 なら 255）
        AssetKind m_assetKind = AssetKind::Texture; ///< Asset（と中身が Asset の Optional・Array）の資産の種類
        std::string m_typeName;                     ///< 列挙の C++ の型の名前（例: "Engine::LightType"。コードとしてコピーが "<型>::<項目の名前>" と書く）

        // 見せ方（全部の構成にある。E1 の問 5 の A）
        std::string m_label;            ///< 日本語のラベル（"<日本語>###<英語>"。空なら m_name を出す）
        std::string m_labelEnglish;     ///< 英語のラベル
        std::string m_tooltip;          ///< 日本語の説明（空なら出さない）
        std::string m_tooltipEnglish;
        std::string m_group;            ///< 見出しで束ねるときの日本語の名前（"<日本語>###<英語>"。空なら束ねない）
        std::string m_groupEnglish;
        FieldDisplay m_display = FieldDisplay::Default;
        float m_speed = 0.01f;          ///< ドラッグの量（角度は度。m_display が Angle なら度で持つ）
        double m_min = 0.0;             ///< 受け付ける範囲の下（持っている単位。角度はラジアン。下の無い範囲は −無限大。読み込みと TrySetValue が見る。DragRange が無ければドラッグの範囲も）
        double m_max = 0.0;             ///< 受け付ける範囲の上（上の無い範囲は +無限大）
        bool m_hasRange = false;        ///< m_min と m_max を使うか
        bool m_isMinExclusive = false;  ///< 下の端を含まないか（x > m_min。セッターが 0 より大きい値だけを受けるとき）
        bool m_isMaxExclusive = false;  ///< 上の端を含まないか（x < m_max）
        double m_dragMin = 0.0;         ///< インスペクターのドラッグの範囲の下（持っている単位。DragRange。読み込みと TrySetValue は見ない。エンジン化の E2 ⓪）
        double m_dragMax = 0.0;         ///< ドラッグの範囲の上
        bool m_hasDragRange = false;    ///< m_dragMin と m_dragMax を使うか（無ければ、ドラッグは受け付ける範囲を使う）
        std::vector<FieldEnumItem> m_enumItems; ///< 列挙と、番号を選ぶ欄の項目（空なら数の欄）
        bool m_isReadOnly = false;      ///< 出すが直さない（保存もしない）
        bool m_isInspectorReadOnly = false; ///< インスペクターでは直さない（保存はする。コードとファイルの読み込みでは入れる）
        bool m_isSaved = true;          ///< ファイルに書くか（その瞬間の値と押したときの動きは false）
        std::vector<std::string> m_formerNames; ///< 前の名前（読むときに受ける）
        std::string m_code;             ///< コードとしてコピーの形（セッターの名前 "SetSpeed" か、{欄の名前} を値に置き換える文字）
        bool m_hasCodeLine = true;      ///< コードとしてコピーに、行かコメントを出すか（型の BuildDebugCode が代わりに書く欄は false）

        std::function<bool(const void* object)> m_isVisible;              ///< 出す条件（無ければいつも出す。保存は条件によらない）
        std::function<JsonValue(const void* object, IFieldReferenceResolver* resolver)> m_get;              ///< 値の JSON を返す（resolver は資産と物の参照の口。無ければ null）
        std::function<bool(void* object, const JsonValue& value, IFieldReferenceResolver* resolver)> m_set; ///< 値の JSON を入れる（型が合わなければ false。範囲は TrySetValue が見る）
        std::function<void(void* object)> m_onChanged;                    ///< 入れた後に呼ぶ（Field の後の手当て）

        /// @brief 値の JSON を返す。
        /// @param resolver 資産と物の参照の口（エンジン化の E2 ②。無ければ、資産と物の欄は null）
        [[nodiscard]] JsonValue GetValue(const void* object, IFieldReferenceResolver* resolver = nullptr) const;

        /// @brief 値の JSON を確かめてから入れる（読むだけの欄、型の違い、範囲の外は入れない）。入れたら m_onChanged を呼ぶ。
        /// @param outError 入れなかった訳（英語。null なら書かない）
        /// @param resolver 資産と物の参照の口（エンジン化の E2 ②。無ければ、資産と物の欄は null だけを入れられる）
        /// @return 入れたら true
        bool TrySetValue(void* object, const JsonValue& value, std::string* outError = nullptr, IFieldReferenceResolver* resolver = nullptr) const;

        /// @brief 出す条件を満たすか（条件が無ければ true）。
        [[nodiscard]] bool IsVisible(const void* object) const;

        /// @brief 名前か前の名前に name を持つか。
        [[nodiscard]] bool HasName(std::string_view name) const;

        /// @brief 列挙の値の名前（無ければ nullptr）。
        [[nodiscard]] const FieldEnumItem* FindEnumItem(std::int64_t value) const;

        /// @brief 列挙の名前の値（無ければ nullptr）。
        [[nodiscard]] const FieldEnumItem* FindEnumItem(std::string_view name) const;
    };

    /// @brief 欄の表（並びは、読み込んで入れる順。E1 の問 7 の A）。
    struct FieldList final {
        std::vector<FieldInfo> m_fields;

        /// @brief 名前か前の名前で欄を引く（無ければ nullptr）。
        [[nodiscard]] const FieldInfo* Find(std::string_view name) const;
    };
} // namespace Engine
