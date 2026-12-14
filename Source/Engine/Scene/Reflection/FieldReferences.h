#pragma once

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>

#include "Engine/Graphics/Resources/AssetKind.h"
#include "Engine/Scene/GameObjectHandle.h"
#include "Engine/Utility/Json.h"

namespace Engine {
    class Font;
    class Material;
    class Mesh;
    class MotionClip;
    class Shader;
    class SoundClip;
    class Texture;

    /// @brief 欄に置ける資産の型と、その種類（特殊化の無い型は資産の欄にならない。エンジン化の E2 ②）。
    template <class T>
    struct AssetKindOf;
    template <>
    struct AssetKindOf<Texture> {
        static constexpr AssetKind kKind = AssetKind::Texture;
    };
    template <>
    struct AssetKindOf<Mesh> {
        static constexpr AssetKind kKind = AssetKind::Mesh;
    };
    template <>
    struct AssetKindOf<MotionClip> {
        static constexpr AssetKind kKind = AssetKind::Motion;
    };
    template <>
    struct AssetKindOf<SoundClip> {
        static constexpr AssetKind kKind = AssetKind::Sound;
    };
    template <>
    struct AssetKindOf<Shader> {
        static constexpr AssetKind kKind = AssetKind::Shader;
    };
    template <>
    struct AssetKindOf<Material> {
        static constexpr AssetKind kKind = AssetKind::Material;
    };
    template <>
    struct AssetKindOf<Font> {
        static constexpr AssetKind kKind = AssetKind::Font;
    };

    /// @brief T（const を外した型）が、欄に置ける資産の型か。
    template <class T>
    concept FieldAsset = requires { AssetKindOf<std::remove_const_t<T>>::kKind; };

    /// @brief 欄の資産と物の参照を、参照の JSON と行き来させる口（エンジン化の E2 ②）。
    /// @note  参照の JSON は、資産なら Assets からの相対パスか "builtin:cube" の文字（フォントとシェーダーはオブジェクト）、物なら ID の 16 進の文字。
    ///        欄の読み書き（FieldInfo::GetValue・TrySetValue、FieldJson の Write・Read）の引数で渡す（構造体・Optional・配列の中へも渡る）。
    ///        渡さないと、資産と物の欄は書くと null、読むと null だけを入れられる。口を static に置かない（FW12-ARC-006）。
    class IFieldReferenceResolver {
    public:
        virtual ~IFieldReferenceResolver() = default;

        /// @brief 資産を参照の JSON にする。
        /// @return 引けない資産（コードで作った物など）は null（口が、何を書けなかったかを覚える）
        [[nodiscard]] virtual JsonValue WriteAssetReference(AssetKind kind, const std::shared_ptr<const void>& asset) = 0;

        /// @brief 参照の JSON から資産を読む（null の JSON は呼ばない）。
        /// @return 読めなければ nullptr（口が Warn を出す）。返す物は kind の型（読む側が戻す）
        [[nodiscard]] virtual std::shared_ptr<const void> ReadAssetReference(AssetKind kind, const JsonValue& reference) = 0;

        /// @brief 物の Handle を参照の JSON（ID の文字）にする。
        /// @return 指す物が無いか、この口の Scene の物でなければ null
        [[nodiscard]] virtual JsonValue WriteObjectReference(GameObjectHandle handle) = 0;

        /// @brief 参照の JSON（ID の文字）から物の Handle を引く（null の JSON は呼ばない）。
        /// @return 形が違えば std::nullopt。形は合うが物が無ければ、空の Handle（口が Warn を出す）
        [[nodiscard]] virtual std::optional<GameObjectHandle> ReadObjectReference(const JsonValue& reference) = 0;

        /// @brief 今から書く欄の名前を知らせる（書けなかった資産の文に使う。既定は何もしない）。
        virtual void SetCurrentField([[maybe_unused]] std::string_view fieldName) {}

        /// @brief 物の参照を、インスペクターに出す文字にする（既定は参照の文字のまま。Scene の口は物の名前）。
        [[nodiscard]] virtual std::string DescribeObjectReference(const JsonValue& reference) const { return std::string(reference.GetString()); }

    protected:
        IFieldReferenceResolver() = default;
        IFieldReferenceResolver(const IFieldReferenceResolver&) = default;
        IFieldReferenceResolver& operator=(const IFieldReferenceResolver&) = default;
    };
} // namespace Engine
