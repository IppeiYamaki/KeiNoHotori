#pragma once

#if ENGINE_DEBUG_TOOLS

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "Engine/Scene/Reflection/FieldInfo.h"
#include "Engine/Utility/DebugLanguage.h"
#include "Engine/Utility/Json.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    class Material;

    /// @brief 欄の表（FieldList）をインスペクターに並べ、変えた値を欄の書き込み（セッター）で入れる（エンジン化の E1 ③）。
    /// @note  ENGINE_DEBUG_TOOLS のときだけある（FW12-DBG-001）。値は欄の「値の JSON」で受け渡す（FieldInfo）。
    ///        出す条件（VisibleIf）を満たさない欄は出さない。見出し（BeginGroup）が変わる所で区切りの文字を出す。読むだけの欄は灰色で出し、直せない。
    ///        Quaternion は度の Euler で出し、回している間は出していた度を保つ（SceneDebugPanel の Transform の回転の欄と同じ考え方）。
    ///        文字の欄は、打ち終えたとき（欄を離れたとき）だけ入れる（UiText の SetText のような重いセッターを、1 字ごとに呼ばない）。
    class FieldInspector final {
    public:
        /// @brief 欄の表を並べ、変えた欄を入れる。
        /// @param object   欄の読み書きの関数が受ける物（登録の m_toObject の値）
        /// @param resolver 資産と物の参照の口（エンジン化の E2 ②。無ければ、資産と物の欄は「無し」に見える）
        /// @return どれかの欄を入れたら true
        bool Show(const FieldList& fields, void* object, DebugLanguage language, IFieldReferenceResolver* resolver = nullptr);

        /// @brief このフレームの Show で、資産か物を欄に引っ張って置いたか（値はまだ入っていない）。
        [[nodiscard]] bool HasPendingReference() const { return m_pendingReference.has_value(); }

        /// @brief 置いた値を入れる（フレームの頭で呼ぶ。積んだ描画の要求が借りている資産を、フレームの途中で手放さないため）。
        /// @return 入れたら true
        bool ApplyPendingReference(IFieldReferenceResolver& resolver);

        /// @brief 置いた値を捨てる（持ち主が消えたとき）。
        void DiscardPendingReference() { m_pendingReference.reset(); }

        /// @brief 次の Show 1 回で、プレハブの値と違う欄（名前の色を変え、右クリック「プレハブの値に戻す」で revert を呼ぶ）を置く（エンジン化の E2 ⑥）。
        void SetOverriddenFields(std::vector<std::string> fieldNames, std::function<void(const std::string&)> revert) {
            m_overriddenFields = std::move(fieldNames);
            m_revertOverride = std::move(revert);
        }

        /// @brief Scene の中の Material の欄の右クリック「Material を資産として保存」で呼ぶ口を置く（エンジン化の E2 ⑤。無ければ項目を出さない）。
        void SetSaveMaterialAsAsset(std::function<void(std::shared_ptr<Material>)> saveMaterialAsAsset) { m_saveMaterialAsAsset = std::move(saveMaterialAsAsset); }

        /// @brief Material の欄の下の「Material の値」の木を開いて、欄を出す前に呼ぶ口を置く（直す前の値を覚え、元に戻す命令にする。M3。無ければ呼ばない）。
        void SetMaterialShown(std::function<void(const std::shared_ptr<Material>&)> materialShown) { m_materialShown = std::move(materialShown); }

    private:
        /// @brief 1 つの値（種類は kind。Optional と Array の中身なら中身の種類）を出し、変えたら value を書き換えて true。
        bool DrawValue(const FieldInfo& field, FieldKind kind, const char* label, JsonValue& value, DebugLanguage language);

        bool DrawQuaternion(const FieldInfo& field, const char* label, JsonValue& value);
        bool DrawText(const char* label, JsonValue& value);
        bool DrawStruct(const FieldInfo& field, const char* label, JsonValue& value, DebugLanguage language);
        bool DrawOptional(const FieldInfo& field, const char* label, JsonValue& value, DebugLanguage language);
        bool DrawArray(const FieldInfo& field, const char* label, JsonValue& value, DebugLanguage language);

        /// @brief 資産と物の参照の欄（資産は参照の文字、物は物の名前を出し、プロジェクトの窓と階層から引っ張って置ける。エンジン化の E2 ②）。
        /// @return 置いたら true（value を書き換える）
        bool DrawReference(const FieldInfo& field, FieldKind kind, const char* label, JsonValue& value, DebugLanguage language);

        /// @brief Material の欄の下に、指している Material の欄の表を畳んだ木で出す（直すと Material を直に書き換える。エンジン化の E2 ③）。
        void DrawMaterialFields(const JsonValue& reference, DebugLanguage language);

        /// @brief 引っ張って置いた値（次のフレームの頭で入れる）。
        struct PendingReference final {
            const FieldInfo* m_field = nullptr;
            void* m_object = nullptr;
            JsonValue m_value;
        };

        std::unordered_map<std::uint32_t, Vector3> m_rotationDegrees; ///< Quaternion の欄ごと（ImGui の ID）の、出していた度
        std::uint32_t m_activeRotationId = 0;                          ///< 回している Quaternion の欄（ImGui の ID。0 は無し）
        std::unordered_map<std::uint32_t, std::string> m_textBuffers; ///< 打っている文字の欄ごと（ImGui の ID）の、打ちかけの文字
        std::optional<PendingReference> m_pendingReference;            ///< 引っ張って置いた値
        IFieldReferenceResolver* m_resolver = nullptr;                 ///< Show の間だけの口（物の名前を出す）
        bool m_canDropReference = false;                               ///< 今の欄に置けるか（読むだけの欄は置けない）
        bool m_didDropReference = false;                               ///< 今の欄に、このフレームに置いたか
        std::function<void(std::shared_ptr<Material>)> m_saveMaterialAsAsset; ///< 「Material を資産として保存」の口（エンジン化の E2 ⑤）
        std::function<void(const std::shared_ptr<Material>&)> m_materialShown; ///< 「Material の値」の欄を出す前の口（SetMaterialShown。M3）
        std::vector<std::string> m_overriddenFields;               ///< 次の Show のプレハブの値と違う欄（SetOverriddenFields。Show の終わりに空にする）
        std::function<void(const std::string&)> m_revertOverride; ///< その欄をプレハブの値に戻す口
        int m_materialDepth = 0;                                       ///< Material の欄の表の中を出している深さ（Material の中の Material は出さない）
    };
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
