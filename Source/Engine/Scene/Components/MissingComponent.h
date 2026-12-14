#pragma once

#include <string>

#include "Engine/Scene/Component.h"
#include "Engine/Utility/Json.h"

namespace Engine {
    /// @brief Scene のファイルの中の、登録の無い型の Component の置き場（Unity の Missing Script の形。エンジン化の E2 ①）。
    /// @note  何もしない。ファイルの Component の JSON（型の名前、有効、欄）をそのまま持ち、保存し直すときに書き戻す（Game の型の名前を変えたときに、
    ///        データが消えないように）。読み手（ReadSceneJson）が足し、Warn を出す。名前から足す登録の表には入れない。
    ///        インスペクターには「型 <名前> が見つからない」と出す。
    class MissingComponent final : public Component {
    public:
        /// @param typeName ファイルにあった型の名前
        /// @param json     ファイルの Component の JSON（"type"、"enabled"、"fields" を含むオブジェクト）
        MissingComponent(std::string typeName, JsonValue json);
        ~MissingComponent() override;

        /// @brief ファイルにあった型の名前。
        [[nodiscard]] const std::string& GetMissingTypeName() const { return m_typeName; }

        /// @brief ファイルの Component の JSON（書き戻す物）。
        [[nodiscard]] const JsonValue& GetOriginalJson() const { return m_json; }

    private:
#if ENGINE_DEBUG_TOOLS
        /// @brief 型が見つからないことを出す。
        void OnDebugGui(IDebugGui& gui) override;

        /// @brief 型が見つからないことをコメントにする（コードの形が無い）。
        [[nodiscard]] DebugCode BuildDebugCode() const override;
#endif

        std::string m_typeName;
        JsonValue m_json;
    };
} // namespace Engine
