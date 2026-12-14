#include "Engine/Utility/FileRead.h"

#include <cstddef>
#include <fstream>

namespace Engine {
    std::optional<std::string> TryReadFile(const std::filesystem::path& path) {
        std::ifstream file(path, std::ios::binary | std::ios::ate);
        if (!file) {
            return std::nullopt;
        }
        const std::streamsize size = file.tellg();
        if (size < 0) {
            // tellg が失敗すると -1 になる。-1 を大きさとみなして確保しないように、読めなかったことにする
            return std::nullopt;
        }
        std::string text(static_cast<std::size_t>(size), '\0');
        file.seekg(0);
        if (!file.read(text.data(), size)) {
            return std::nullopt;
        }
        return text;
    }
} // namespace Engine
