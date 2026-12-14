#include "Engine/Graphics/Resources/FontLoader.h"

#include <format>
#include <string>
#include <string_view>

#include <dwrite.h>

#include "Engine/Graphics/Resources/FontFace.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"

#pragma comment(lib, "dwrite.lib")

namespace Engine {
    namespace {
        /// @brief DirectWrite の呼び出しが失敗したときのログの文（API の名前と HRESULT。DX11-RES-008）。
        [[nodiscard]] std::string FormatDirectWriteFailure(std::string_view api, HRESULT result, std::wstring_view familyName) {
            if (familyName.empty()) {
                return std::format("failed: {} (hr=0x{:08X}).", api, static_cast<unsigned int>(result));
            }
            return std::format("failed: {} (hr=0x{:08X}, font '{}').", api, static_cast<unsigned int>(result), WideToUtf8(familyName));
        }
    } // namespace

    FontLoader::FontLoader() = default;

    FontLoader::~FontLoader() { Finalize(); }

    bool FontLoader::Initialize() {
        if (m_factory) {
            return true;
        }
        HRESULT result = ::DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(m_factory.GetAddressOf()));
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(FormatDirectWriteFailure("DWriteCreateFactory", result, {}));
            Finalize();
            return false;
        }
        result = m_factory->GetSystemFontCollection(m_systemFonts.GetAddressOf(), FALSE);
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(FormatDirectWriteFailure("IDWriteFactory::GetSystemFontCollection", result, {}));
            Finalize();
            return false;
        }
        return true;
    }

    void FontLoader::Finalize() {
        m_systemFonts.Reset();
        m_factory.Reset();
    }

    std::unique_ptr<FontFace> FontLoader::LoadFace(std::wstring_view familyName, FontWeight weight) const {
        if (!m_factory) {
            ENGINE_LOG_ERROR("failed: FontLoader is not initialized.");
            return nullptr;
        }
        // FindFamilyName は null 終端の文字列を受ける
        const std::wstring familyNameText(familyName);
        UINT32 familyIndex = 0;
        BOOL exists = FALSE;
        HRESULT result = m_systemFonts->FindFamilyName(familyNameText.c_str(), &familyIndex, &exists);
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(FormatDirectWriteFailure("IDWriteFontCollection::FindFamilyName", result, familyName));
            return nullptr;
        }
        if (!exists) {
            ENGINE_LOG_ERROR(std::format("failed: font family '{}' is not installed on this PC.", WideToUtf8(familyName)));
            return nullptr;
        }
        Microsoft::WRL::ComPtr<IDWriteFontFamily> family;
        result = m_systemFonts->GetFontFamily(familyIndex, family.GetAddressOf());
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(FormatDirectWriteFailure("IDWriteFontCollection::GetFontFamily", result, familyName));
            return nullptr;
        }
        const DWRITE_FONT_WEIGHT fontWeight = weight == FontWeight::Bold ? DWRITE_FONT_WEIGHT_BOLD : DWRITE_FONT_WEIGHT_NORMAL;
        Microsoft::WRL::ComPtr<IDWriteFont> font;
        result = family->GetFirstMatchingFont(fontWeight, DWRITE_FONT_STRETCH_NORMAL, DWRITE_FONT_STYLE_NORMAL, font.GetAddressOf());
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(FormatDirectWriteFailure("IDWriteFontFamily::GetFirstMatchingFont", result, familyName));
            return nullptr;
        }
        Microsoft::WRL::ComPtr<IDWriteFontFace> face;
        result = font->CreateFontFace(face.GetAddressOf());
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(FormatDirectWriteFailure("IDWriteFont::CreateFontFace", result, familyName));
            return nullptr;
        }
        return std::make_unique<FontFace>(m_factory, face, familyNameText, weight);
    }
} // namespace Engine
