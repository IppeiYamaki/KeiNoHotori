#include "Engine/Scene/Components/MissingComponent.h"

#include <utility>

#if ENGINE_DEBUG_TOOLS
#include <format>

#include "Engine/Scene/DebugCode.h"
#include "Engine/Scene/IDebugGui.h"
#include "Engine/Utility/DebugLanguage.h"
#endif

namespace Engine {
    MissingComponent::MissingComponent(std::string typeName, JsonValue json) : m_typeName(std::move(typeName)), m_json(std::move(json)) {}

    MissingComponent::~MissingComponent() = default;

#if ENGINE_DEBUG_TOOLS
    void MissingComponent::OnDebugGui(IDebugGui& gui) {
        const DebugLanguage language = gui.GetLanguage();
        const std::string text = language == DebugLanguage::Japanese
            ? std::format("型 {} が見つからない（登録の無い型。ファイルの値は保存し直しても残る）", m_typeName)
            : std::format("Type {} is missing (not registered; the file values are kept when the scene is saved again)", m_typeName);
        gui.ShowText(text.c_str());
    }

    DebugCode MissingComponent::BuildDebugCode() const {
        DebugCode code;
        code.m_comments.push_back(std::format("missing component type {} (not registered)", m_typeName));
        return code;
    }
#endif
} // namespace Engine
