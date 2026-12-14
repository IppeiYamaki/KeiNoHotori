#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "Engine/Graphics/Resources/FbxBinary.h"

namespace Engine {
    /// @brief FBX の 1 つの物（Objects の子。Model、Geometry、Material、Deformer、AnimationCurve など）。
    struct FbxObject final {
        std::int64_t m_id = 0;           ///< 物の番号（つながりが指す）
        std::string_view m_class;        ///< ノードの名前（"Model"、"Geometry"、"Material"、"Deformer"、"Pose"、"AnimationCurveNode" など）
        std::string_view m_name;         ///< 物の名前（2 つ目の値の「名前 0x00 0x01 種類」の、名前の部分。UTF-8 のバイトのまま）
        std::string_view m_subType;      ///< 3 つ目の値（Model の "LimbNode"・"Mesh"・"Null"、Deformer の "Skin"・"Cluster" など。無ければ空）
        const FbxNode* m_node = nullptr; ///< 物のノード
    };

    /// @brief FBX のつながり（Connections の C。子の物が、親の物か、親の物の欄につながる）。
    struct FbxConnection final {
        std::int64_t m_child = 0;    ///< 子の物の番号
        std::int64_t m_parent = 0;   ///< 親の物の番号（0 は場面の根）
        std::string_view m_property; ///< 親の側の欄の名前（"OP" のつながりだけ。"Lcl Rotation"、"DiffuseColor"、"d|X" など。"OO" なら空）
    };

    /// @brief FBX の 3 つの成分の値（位置、オイラー角（度）、大きさ、色）。
    struct FbxVector3 final {
        double x = 0.0;
        double y = 0.0;
        double z = 0.0;
    };

    /// @brief バイナリの FBX のノードの木から、物の表・つながり・設定の値を引く（9 の段の 9m5 の ③。FbxParser が使う）。
    /// @note  木（FbxDocument）は、この FbxScene より長く生き、作った後に動かさないこと（ノードと文字列を、ポインターと std::string_view で指す）。
    ///        CPU の仕事だけで、ログを出さない（どのスレッドから使ってもよい。FW12-THR-001）。
    ///        物の欄（Properties70 の P）は、物に書いてあればその値、無ければ Definitions の PropertyTemplate の既定の値を返す（ファイルの物は、既定と違う値だけを持つ）。
    class FbxScene final {
    public:
        explicit FbxScene(const FbxDocument& document);

        /// @brief 物の表（Objects の順。番号の重なる物は、最初の 1 つだけ）。
        [[nodiscard]] std::span<const FbxObject> GetObjects() const { return m_objects; }

        /// @brief 番号の物（無ければ nullptr）。
        [[nodiscard]] const FbxObject* FindObject(std::int64_t id) const;

        /// @brief 親の物（か、その欄）につながる子の物を、つながりの順に集める。
        /// @param parentId   親の物の番号（0 は場面の根）
        /// @param childClass 子の物のクラス（空なら、どのクラスも）
        /// @param property   親の側の欄の名前（空なら、物どうしのつながり（OO）だけ。名前を渡せば、その欄へのつながり（OP）だけ）
        [[nodiscard]] std::vector<const FbxObject*> GetChildren(std::int64_t parentId, std::string_view childClass, std::string_view property = {}) const;

        /// @brief 子の物がつながる親の物を、つながりの順に集める（物どうしのつながりと、欄へのつながりの両方）。
        /// @param childId     子の物の番号
        /// @param parentClass 親の物のクラス（空なら、どのクラスも）
        [[nodiscard]] std::vector<const FbxObject*> GetParents(std::int64_t childId, std::string_view parentClass) const;

        /// @brief 子の物の側から見たつながり（つながりの順）。親の側の欄の名前を知りたいときに使う（アニメの曲線の節 → Model の "Lcl Rotation" など）。
        [[nodiscard]] std::vector<FbxConnection> GetConnectionsOfChild(std::int64_t childId) const;

        /// @brief 物の欄（Properties70 の P のノード。値は 5 つ目から）。物に無ければ、クラスの既定の値。どちらにも無ければ nullptr。
        [[nodiscard]] const FbxNode* FindProperty(const FbxObject& object, std::string_view name) const;

        /// @brief 物の欄の 1 つの数（無いか、数でなければ fallback）。
        [[nodiscard]] double GetNumber(const FbxObject& object, std::string_view name, double fallback) const;
        /// @brief 物の欄の 1 つの整数（無いか、整数でなければ fallback。真偽と列挙も整数で入る）。
        [[nodiscard]] std::int64_t GetInteger(const FbxObject& object, std::string_view name, std::int64_t fallback) const;
        /// @brief 物の欄の 3 つの数（無いか、3 つの数でなければ fallback）。
        [[nodiscard]] FbxVector3 GetVector3(const FbxObject& object, std::string_view name, const FbxVector3& fallback) const;

        /// @brief GlobalSettings の 1 つの数（無いか、数でなければ fallback）。
        [[nodiscard]] double GetGlobalNumber(std::string_view name, double fallback) const;
        /// @brief GlobalSettings の 1 つの整数（無いか、整数でなければ fallback）。
        [[nodiscard]] std::int64_t GetGlobalInteger(std::string_view name, std::int64_t fallback) const;

        /// @brief Objects のノードがあるか（無ければ、物は 1 つも無い）。
        [[nodiscard]] bool HasObjectsNode() const { return m_hasObjectsNode; }

    private:
        /// @brief クラスの既定の値（Definitions の ObjectType の PropertyTemplate の Properties70）と、欄の名前の表（物ごと・欄ごとに引くので、作るときに
        ///        表にする。前は全部の欄をなめていて、欄やひな形を大量に並べた壊れた列で時間が伸びた。単位 ① のレビューの C3）。
        struct Template final {
            const FbxNode* m_properties = nullptr;
            std::unordered_map<std::string_view, const FbxNode*> m_propertyOfName; ///< 欄の名前 → P のノード（同じ名前は先の 1 つ。FindFbxProperty と同じ）
        };

        /// @brief クラスの既定の値（無ければ nullptr）。
        [[nodiscard]] const Template* FindTemplate(std::string_view objectClass) const;

        std::vector<FbxObject> m_objects;                           ///< Objects の順
        std::vector<std::uint32_t> m_objectsById;                   ///< m_objects の番号を、物の番号の小さい順に並べた表（FindObject の二分探索用）
        std::vector<FbxConnection> m_connections;                   ///< Connections の順
        std::vector<std::uint32_t> m_connectionsByParent;           ///< m_connections の番号を、親の番号の順（同じ親の中は、つながりの順）に並べた表
        std::vector<std::uint32_t> m_connectionsByChild;            ///< m_connections の番号を、子の番号の順（同じ子の中は、つながりの順）に並べた表
        std::unordered_map<std::string_view, Template> m_templates; ///< クラスの名前 → 既定の値（同じクラスは Definitions で先の 1 つ）
        const FbxNode* m_globalProperties = nullptr;                ///< GlobalSettings の Properties70（無ければ nullptr）
        bool m_hasObjectsNode = false;
    };

    /// @brief Properties70 の中から、名前の欄（P のノード）を探す（無ければ nullptr）。
    [[nodiscard]] const FbxNode* FindFbxProperty(const FbxNode* properties70, std::string_view name);
} // namespace Engine
