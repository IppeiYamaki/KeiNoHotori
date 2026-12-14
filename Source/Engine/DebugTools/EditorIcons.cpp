#include "Engine/DebugTools/EditorIcons.h"

#if ENGINE_DEBUG_TOOLS

#include <format>
#include <optional>
#include <string>
#include <system_error>

#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/ResourceUploader.h"
#include "Engine/Graphics/Resources/ImageLoader.h"
#include "Engine/Graphics/Texture.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"

namespace Engine {
    EditorIcons::EditorIcons() = default;

    EditorIcons::~EditorIcons() { Finalize(); }

    void EditorIcons::Initialize(GraphicsDevice& device, const std::filesystem::path& folder) {
        Finalize();
        // 画像は WIC で読む（Application が COM を始めた後）。AssetManager のキャッシュは使わない（資産の窓に出さず、終わりまで持つため）
        ImageLoader loader;
        if (!loader.Initialize()) {
            ENGINE_LOG_WARN("The editor icons are not loaded because WIC is not available. Text labels and shapes are used instead.");
            return;
        }
        std::string missingNames;      // 16 px が無い印（部品は文字か図形で出す）
        std::string missingLargeNames; // 32 px だけが無い印（16 px の絵を広げて出す。8d）
        // 1 枚読んでテクスチャにする（無いファイルと読めないファイルは、名前を missingNames に足して空を返す）
        const auto loadIcon = [&](std::string_view name, int pixelSize, const wchar_t* debugName, std::string& missing) -> std::unique_ptr<Texture> {
            const std::filesystem::path path = folder / std::format("{}_{}.png", name, pixelSize);
            std::error_code error;
            std::optional<ImageData> image;
            if (std::filesystem::is_regular_file(path, error)) {
                image = loader.TryLoad(path); // 読めなければ ImageLoader が Error を出す
            }
            auto texture = std::make_unique<Texture>();
            // ミップは作らない（いつも読んだ大きさのまま出す）
            if (!image.has_value() || !texture->Create(device, image->m_width, image->m_height, image->m_pixels, false, debugName)) {
                missing += missing.empty() ? "" : ", ";
                missing += std::format("{}_{}", name, pixelSize);
                return nullptr;
            }
            return texture;
        };
        // 写しは 1 回にまとめ、GPU を 1 回だけ待つ（Texture::Create は開いている ResourceUploader に乗る。1 枚ごとに待つと、32 px も読む 8d から、待ちが
        // 印 29 個の 16 px と 32 px の 58 回になる）。Begin が失敗したときは開かないままにし、Texture が 1 枚ずつ自分で開いて閉じる
        ResourceUploader& uploader = device.GetResourceUploader();
        const bool opensUploadHere = !uploader.IsOpen() && uploader.Begin();
        for (std::size_t index = 0; index < kEditorIconCount; ++index) {
            const std::string_view name = GetEditorIconName(static_cast<EditorIcon>(index));
            m_textures[index] = loadIcon(name, 16, L"EditorIcon", missingNames);
            // 32 px は、Debug の画面の倍率が 1.25 以上のときに描く（8d。16 px が無い印は出さないので、読まない）
            if (m_textures[index] != nullptr) {
                m_largeTextures[index] = loadIcon(name, 32, L"EditorIcon32", missingLargeNames);
            }
        }
        const bool isUploaded = !opensUploadHere || uploader.End(); // 積んだ写しを出して、GPU を 1 回だけ待つ
        loader.Finalize();
        if (!isUploaded) {
            // 出せなかった（Error は ResourceUploader が出す）。中身の写っていない絵を出さないよう、全部を手放して、文字と図形で出す
            Finalize();
            ENGINE_LOG_WARN("The editor icons are not used because their upload failed. Text labels and shapes are used instead.");
            return;
        }
        if (!missingNames.empty()) {
            ENGINE_LOG_WARN(std::format("Some editor icons are not loaded from {} ({}). Text labels and shapes are used for them.", PathToUtf8(folder), missingNames));
        }
        if (!missingLargeNames.empty()) {
            ENGINE_LOG_WARN(std::format("Some large editor icons are not loaded from {} ({}). The 16 px icons are scaled up for them.", PathToUtf8(folder), missingLargeNames));
        }
    }

    void EditorIcons::Finalize() {
        // 壊すと、資源と枡は遅延解放の列に入る（GPU が最後のフレームで読んでいても残る。FW12-GPU-003）
        for (std::unique_ptr<Texture>& texture : m_textures) {
            texture.reset();
        }
        for (std::unique_ptr<Texture>& texture : m_largeTextures) {
            texture.reset();
        }
    }

    bool EditorIcons::Has(EditorIcon icon) const {
        const std::size_t index = static_cast<std::size_t>(icon);
        return index < kEditorIconCount && m_textures[index] != nullptr && m_textures[index]->IsCreated();
    }

    std::uint64_t EditorIcons::GetTextureId(EditorIcon icon, float drawSize) const {
        if (!Has(icon)) {
            return 0;
        }
        // ImGui は見た目の値の SRV（9e1）。大きく描くときは、読めていれば 32 px の絵（縮めて描く方が、16 px を広げるよりぼけない。8d）
        const std::size_t index = static_cast<std::size_t>(icon);
        const std::unique_ptr<Texture>& large = m_largeTextures[index];
        const bool isLarge = drawSize >= kIconSize * 1.25f && large != nullptr && large->IsCreated();
        return isLarge ? large->GetDisplaySrvGpuPointer() : m_textures[index]->GetDisplaySrvGpuPointer();
    }

    std::size_t EditorIcons::GetLoadedCount() const {
        std::size_t count = 0;
        for (std::size_t index = 0; index < kEditorIconCount; ++index) {
            count += Has(static_cast<EditorIcon>(index)) ? 1u : 0u;
        }
        return count;
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
