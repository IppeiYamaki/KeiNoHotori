#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

namespace Engine {
    struct RenderItem;

    /// @brief DispatchMesh の 1 つの向きのグループの数の上限（D3D12 の決まり。x・y・z の積は kMaxDispatchMeshTotalGroups まで）。
    inline constexpr std::uint32_t kMaxDispatchMeshGroups = 65535;
    inline constexpr std::uint32_t kMaxDispatchMeshTotalGroups = 1u << 22;

    /// @brief 増幅シェーダーのグループの数（x = 塊の組の数、y = インスタンスの数）が DispatchMesh の上限に収まるか。
    [[nodiscard]] constexpr bool FitsDispatchMeshLimits(std::uint32_t groupCount, std::uint32_t instanceCount) {
        return groupCount <= kMaxDispatchMeshGroups && instanceCount <= kMaxDispatchMeshGroups &&
               static_cast<std::uint64_t>(groupCount) * instanceCount <= kMaxDispatchMeshTotalGroups;
    }

    /// @brief 不透明の物を、メッシュシェーダーの道（増幅シェーダーで塊を選んでから描く。DOD-2 の ⑩）で描くかの選び（settings.json の graphics.meshShaderPath）。
    /// @note  メッシュシェーダーの無い GPU では、どれを選んでも頂点シェーダーの道で描く。Auto は、⑪（メッシュシェーダーの道の 2 段の遮蔽）が済むまで Off と同じ
    ///        （計画 plan_dod10 の Q10a。済んだら、メッシュシェーダーのある GPU で On にする）。
    enum class MeshShaderPathMode : std::uint8_t {
        Auto, ///< 既定（今は Off と同じ）
        On,   ///< メッシュシェーダーのある GPU で、載せられる物をメッシュシェーダーの道で描く
        Off,  ///< いつも頂点シェーダーの道で描く
    };

    /// @brief 設定の文字（"auto"・"on"・"off"）。
    [[nodiscard]] constexpr std::string_view ToSettingName(MeshShaderPathMode mode) {
        switch (mode) {
        case MeshShaderPathMode::On:   return "on";
        case MeshShaderPathMode::Off:  return "off";
        case MeshShaderPathMode::Auto: break;
        }
        return "auto";
    }

    /// @brief 設定の文字から読む（大文字と小文字を区別する。知らない文字は空）。
    [[nodiscard]] constexpr std::optional<MeshShaderPathMode> ParseMeshShaderPathMode(std::string_view text) {
        if (text == "auto") {
            return MeshShaderPathMode::Auto;
        }
        if (text == "on") {
            return MeshShaderPathMode::On;
        }
        if (text == "off") {
            return MeshShaderPathMode::Off;
        }
        return std::nullopt;
    }

    /// @brief 選びと GPU から、メッシュシェーダーの道で描くか（Auto は今は Off と同じ）。
    [[nodiscard]] constexpr bool IsMeshShaderPathActive(MeshShaderPathMode mode, bool isMeshShaderSupported) { return isMeshShaderSupported && mode == MeshShaderPathMode::On; }

    /// @brief 要求をメッシュシェーダーの道（ModelAS と ModelMS、影の ShadowAS と ShadowMS）に載せられるか。スキン・頂点モーフ（MS は読まない）は、
    ///        頂点シェーダーの道のまま。LOD の替わり目の帯の中の物も載せる（⑩c。ディザは PS の入口が物の表の値で行うので、道によらない）。Mesh の塊とシェーダーの版は呼ぶ側が見る（RenderItemDrawer.cpp）。
    [[nodiscard]] bool IsMeshShaderPathItem(const RenderItem& item);
} // namespace Engine
