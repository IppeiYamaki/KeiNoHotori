#pragma once

#include <memory>
#include <string_view>

#include <wrl/client.h>

#include "Engine/Graphics/Resources/FontTypes.h"

// <dwrite.h> を含まない（DirectWrite の型は前方宣言だけ）
struct IDWriteFactory;
struct IDWriteFontCollection;

namespace Engine {
    class FontFace;

    /// @brief Windows の DirectWrite で、システムのフォントの字体を開く（AssetManager の中で使う。字のアトラスの Font が字形を画素にする元）。
    /// @note  DirectWrite は COM の初期化が要らない（WIC と違う）。ファクトリは DirectWrite の共有の物。メインのスレッドからだけ使う。
    class FontLoader final {
    public:
        FontLoader();
        ~FontLoader(); // ComPtr を前方宣言の型のまま持つので、.cpp で定義する（LoadFace の戻り値の FontFace も、.cpp で中身を見る）
        FontLoader(const FontLoader&) = delete;
        FontLoader& operator=(const FontLoader&) = delete;

        /// @brief DirectWrite のファクトリとシステムのフォントの集まりを作る。作成済みなら何もせず true。
        /// @return 作れたら true。失敗したら API の名前と HRESULT を Error に出して false（呼ぶ側の AssetManager は失敗にせず、LoadFont が nullptr を返す）
        [[nodiscard]] bool Initialize();

        /// @brief ファクトリとフォントの集まりを手放す。何度呼んでもよい。開いた FontFace は、そのまま使える（ファクトリの参照を持つ）。
        void Finalize();

        /// @brief Initialize が済んでいるか。
        [[nodiscard]] bool IsInitialized() const { return m_factory != nullptr; }

        /// @brief システムのフォントの集まりから、ファミリーと太さに合う字体を開く。
        /// @param familyName ファミリーの名前（例: L"Yu Gothic UI"。DirectWrite の FindFamilyName で探す。英字の大文字小文字は区別しない）
        /// @param weight     太さ（その太さが無いファミリーは、いちばん近い太さになる）
        /// @return 開けなければ Error（ファミリーが無いときは、その名前。DirectWrite の失敗は API の名前と HRESULT）を出して nullptr
        [[nodiscard]] std::unique_ptr<FontFace> LoadFace(std::wstring_view familyName, FontWeight weight) const;

    private:
        Microsoft::WRL::ComPtr<IDWriteFactory> m_factory;
        Microsoft::WRL::ComPtr<IDWriteFontCollection> m_systemFonts;
    };
} // namespace Engine
