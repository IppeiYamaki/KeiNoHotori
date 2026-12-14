#include "Engine/Graphics/Procedural/TreeType.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <initializer_list>
#include <utility>

#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Json.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        constexpr std::array<std::string_view, 3> kMethodOptions = { "colonize", "whorl", "shrub" };
        constexpr std::array<std::string_view, 5> kCrownShapeOptions = { "ellipsoid", "sphere", "cone", "vase", "flat" };
        constexpr std::array<std::string_view, 3> kLeafTypeOptions = { "broad", "needle", "none" };

        /// @brief 数のつまみの決まり。
        constexpr TreeParamDef Number(std::string_view key, double value, double min, double max, double step) {
            return TreeParamDef{ key, TreeParamKind::Number, value, min, max, step, {} };
        }
        /// @brief 選ぶつまみの決まり（既定は番号）。
        constexpr TreeParamDef Choice(std::string_view key, double value, std::span<const std::string_view> options) {
            return TreeParamDef{ key, TreeParamKind::Enum, value, 0.0, 0.0, 0.0, options };
        }
        /// @brief true か false のつまみの決まり。
        constexpr TreeParamDef Flag(std::string_view key, bool value) { return TreeParamDef{ key, TreeParamKind::Bool, value ? 1.0 : 0.0, 0.0, 0.0, 0.0, {} }; }
        /// @brief 色のつまみの決まり（sRGB の 0xRRGGBB）。
        constexpr TreeParamDef Color(std::string_view key, std::uint32_t value) {
            return TreeParamDef{ key, TreeParamKind::Color, static_cast<double>(value), 0.0, 0.0, 0.0, {} };
        }

        // 試作の PARAM_DEFS と同じ並び、同じ値（TreeParam の順）。後ろの root は試作に無い根の 7 個（N5）
        constexpr std::array<TreeParamDef, kTreeParamCount> kParamDefs = { {
            Choice("method", 0, kMethodOptions),
            Number("trunk.height", 12, 0.5, 40, 0.1),
            Number("trunk.radius", 0.25, 0.01, 1.5, 0.005),
            Number("trunk.lean", 4, 0, 45, 0.5),
            Number("trunk.bend", 0.4, 0, 4, 0.05),
            Number("trunk.bendWaves", 1.2, 0.25, 5, 0.05),
            Number("trunk.flare", 0.5, 0, 2, 0.05),
            Number("trunk.flareHeight", 0.6, 0.05, 3, 0.05),
            Number("trunk.inCrown", 0.5, 0, 1, 0.01),
            Number("trunk.stems", 1, 1, 24, 1),
            Number("trunk.stemSpread", 25, 0, 80, 1),
            Choice("crown.shape", 0, kCrownShapeOptions),
            Number("crown.base", 0.35, 0.02, 0.95, 0.01),
            Number("crown.radius", 5, 0.2, 20, 0.1),
            Number("crown.lumps", 0.25, 0, 0.8, 0.01),
            Number("crown.hollow", 0.3, 0, 0.9, 0.01),
            Number("crown.points", 1800, 50, 8000, 10),
            Number("crown.influence", 2.6, 0.2, 10, 0.05),
            Number("crown.kill", 0.9, 0.05, 4, 0.05),
            Number("crown.step", 0.42, 0.05, 1.5, 0.01),
            Number("whorl.spacing", 0.6, 0.15, 3, 0.05),
            Number("whorl.count", 5, 1, 10, 1),
            Number("whorl.angle", 70, 10, 110, 1),
            Number("whorl.droop", 25, 0, 80, 1),
            Number("whorl.tipUp", 0.3, 0, 1.5, 0.01),
            Number("whorl.skip", 0.1, 0, 0.9, 0.01),
            Number("whorl.twist", 137.5, 0, 180, 0.5),
            Number("whorl.jitter", 8, 0, 40, 1),
            Number("whorl.subPerMeter", 3, 0, 14, 0.1),
            Number("whorl.subLength", 0.35, 0.05, 1, 0.01),
            Number("whorl.subAngle", 50, 10, 90, 1),
            Number("whorl.levels", 1, 0, 3, 1),
            Number("branch.gravity", 0.12, 0, 1.5, 0.01),
            Number("branch.light", 0.35, 0, 1.5, 0.01),
            Number("branch.leader", 0.3, 0, 1, 0.01),
            Number("branch.wobble", 0.15, 0, 0.8, 0.01),
            Number("branch.twigs", 2, 0, 5, 0.1),
            Number("branch.twigLength", 0.5, 0.05, 2, 0.01),
            Number("branch.juvenile", 0.6, 0, 1, 0.01),
            Number("branch.breakage", 0, 0, 0.9, 0.01),
            Number("branch.topBreak", 0, 0, 0.8, 0.01),
            Number("thick.pipeExp", 2.3, 2, 2.5, 0.01),
            Number("thick.maxSides", 14, 4, 24, 1),
            Number("thick.minSides", 4, 3, 8, 1),
            Number("thick.grow", 0.9, 0.3, 2, 0.01),
            Choice("leaf.type", 0, kLeafTypeOptions),
            Number("leaf.size", 0.5, 0.03, 2, 0.01),
            Number("leaf.perNode", 1.2, 0, 6, 0.1),
            Number("leaf.tipCluster", 3, 0, 10, 0.1),
            Number("leaf.zone", 1.6, 0.1, 6, 0.05),
            Number("leaf.spread", 0.25, 0, 1.5, 0.01),
            Number("leaf.upFacing", 0.35, 0, 1, 0.01),
            Number("leaf.colorVar", 0.12, 0, 0.5, 0.01),
            Color("leaf.spring", 0xa8c95e),
            Color("leaf.summer", 0x4c7a2c),
            Color("leaf.autumn", 0xc98f2e),
            Color("leaf.autumn2", 0xa8472b),
            Color("leaf.winter", 0x445c33),
            Flag("leaf.evergreen", false),
            Number("leaf.out", 0.08, 0, 1, 0.01),
            Number("leaf.turn", 2.15, 1.5, 3.5, 0.01),
            Number("leaf.fall", 2.55, 1.8, 3.8, 0.01),
            Number("flower.density", 0, 0, 6, 0.1),
            Number("flower.size", 0.3, 0.03, 1.5, 0.01),
            Color("flower.color", 0xf5dfe5),
            Number("flower.bloom", 0.1, 0, 3.5, 0.01),
            Number("flower.days", 0.3, 0.05, 1, 0.01),
            Color("bark.color", 0x5b4d40),
            Color("bark.colorTop", 0x6b5a49),
            Number("bark.topMix", 0.7, 0, 1, 0.01),
            Number("wind.trunk", 1, 0, 3, 0.01),
            Number("wind.branch", 1, 0, 3, 0.01),
            Number("wind.leaf", 1, 0, 3, 0.01),
            Number("lod.cut1", 0.05, 0, 0.5, 0.005),
            Number("lod.cut2", 0.16, 0, 0.8, 0.005),
            Number("lod.sides1", 0.6, 0.3, 1, 0.05),
            Number("lod.leafKeep1", 0.5, 0.1, 1, 0.05),
            Number("lod.clump", 2, 0.2, 6, 0.05),
            Number("root.count", 0, 0, 16, 1),
            Number("root.length", 4, 0.5, 12, 0.1),
            Number("root.thickness", 0.35, 0.05, 1, 0.01),
            Number("root.sink", 0.3, 0, 1, 0.01),
            Number("root.spread", 0.4, 0, 1, 0.01),
            Number("root.wander", 0.4, 0, 1, 0.01),
            Number("root.forks", 1, 0, 3, 1),
        } };

        constexpr std::string_view kDefaultId = "custom";
        constexpr std::string_view kDefaultName = "自作の型";
        constexpr std::size_t kMaxIdLength = 64;
        constexpr std::size_t kMaxNameCodePoints = 64;

        /// @brief id に使えるか（1〜64 文字の英数字と _）。
        [[nodiscard]] bool IsValidId(std::string_view id) {
            return !id.empty() && id.size() <= kMaxIdLength &&
                   std::all_of(id.begin(), id.end(), [](char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
        }

        /// @brief 名前に使えるか（1〜64 字。UTF-8 の続きのバイト 10xxxxxx を数えない）。
        [[nodiscard]] bool IsValidName(std::string_view name) {
            const auto codePoints = static_cast<std::size_t>(std::count_if(name.begin(), name.end(), [](char c) { return (static_cast<unsigned char>(c) & 0xC0u) != 0x80u; }));
            return codePoints >= 1 && codePoints <= kMaxNameCodePoints;
        }

        /// @brief "#rrggbb" を 0xRRGGBB にする（形が違えば std::nullopt）。
        [[nodiscard]] std::optional<std::uint32_t> TryParseColor(std::string_view text) {
            if (text.size() != 7 || text[0] != '#') {
                return std::nullopt;
            }
            std::uint32_t value = 0;
            for (std::size_t i = 1; i < text.size(); ++i) {
                const char c = text[i];
                std::uint32_t digit = 0;
                if (c >= '0' && c <= '9') {
                    digit = static_cast<std::uint32_t>(c - '0');
                }
                else if (c >= 'a' && c <= 'f') {
                    digit = static_cast<std::uint32_t>(c - 'a' + 10);
                }
                else if (c >= 'A' && c <= 'F') {
                    digit = static_cast<std::uint32_t>(c - 'A' + 10);
                }
                else {
                    return std::nullopt;
                }
                value = value * 16 + digit;
            }
            return value;
        }

        /// @brief 鍵を組と名前に分ける（"trunk.height" → ("trunk", "height")。組の無い鍵は組を空にする）。
        [[nodiscard]] std::pair<std::string_view, std::string_view> SplitKey(std::string_view key) {
            const std::size_t dot = key.find('.');
            if (dot == std::string_view::npos) {
                return { std::string_view{}, key };
            }
            return { key.substr(0, dot), key.substr(dot + 1) };
        }

        /// @brief 値を決まりに合わせる（数は範囲に収め、刻みが 1 以上なら丸める）。合わせられない値（有限でない、選べない番号、0 と 1 でない、色の範囲の外）は std::nullopt。
        [[nodiscard]] std::optional<double> NormalizeValue(const TreeParamDef& def, double value) {
            if (!std::isfinite(value)) {
                return std::nullopt;
            }
            switch (def.m_kind) {
            case TreeParamKind::Number: {
                const double rounded = def.m_step >= 1.0 ? std::round(value) : value;
                return std::clamp(rounded, def.m_min, def.m_max);
            }
            case TreeParamKind::Enum:
                if (value != std::floor(value) || value < 0.0 || value >= static_cast<double>(def.m_options.size())) {
                    return std::nullopt;
                }
                return value;
            case TreeParamKind::Bool:
                if (value != 0.0 && value != 1.0) {
                    return std::nullopt;
                }
                return value;
            case TreeParamKind::Color:
                if (value != std::floor(value) || value < 0.0 || value > static_cast<double>(0xFFFFFF)) {
                    return std::nullopt;
                }
                return value;
            }
            return std::nullopt;
        }

        /// @brief JSON の値を、決まりの値に読む（試作の checkValue と同じ。直したら warning に理由を書く）。
        [[nodiscard]] double ReadParamValue(const TreeParamDef& def, const JsonValue& raw, std::string& warning) {
            switch (def.m_kind) {
            case TreeParamKind::Number: {
                if (!raw.IsNumber()) {
                    warning = std::format("{}: not a number ({}); the default {} was used", def.m_key, WriteJson(raw, JsonWriteStyle::Compact), def.m_default);
                    return def.m_default;
                }
                double value = raw.GetNumber();
                if (def.m_step >= 1.0 && value != std::floor(value)) {
                    value = std::round(value);
                    warning = std::format("{}: not an integer; {} was used", def.m_key, value);
                }
                if (value < def.m_min || value > def.m_max) {
                    const double clamped = std::clamp(value, def.m_min, def.m_max);
                    warning = std::format("{}: {} is out of range ({} to {}); {} was used", def.m_key, raw.GetNumber(), def.m_min, def.m_max, clamped);
                    return clamped;
                }
                return value;
            }
            case TreeParamKind::Enum: {
                const std::string_view text = raw.IsString() ? raw.GetString() : std::string_view{};
                for (std::size_t index = 0; index < def.m_options.size(); ++index) {
                    if (raw.IsString() && def.m_options[index] == text) {
                        return static_cast<double>(index);
                    }
                }
                std::string options;
                for (const std::string_view option : def.m_options) {
                    options += options.empty() ? std::string(option) : std::format(", {}", option);
                }
                warning = std::format("{}: {} is not one of ({}); the default {} was used", def.m_key, WriteJson(raw, JsonWriteStyle::Compact), options,
                    def.m_options[static_cast<std::size_t>(def.m_default)]);
                return def.m_default;
            }
            case TreeParamKind::Bool:
                if (raw.IsBool()) {
                    return raw.GetBool() ? 1.0 : 0.0;
                }
                warning = std::format("{}: not true or false ({}); the default {} was used", def.m_key, WriteJson(raw, JsonWriteStyle::Compact), def.m_default != 0.0);
                return def.m_default;
            case TreeParamKind::Color:
                if (raw.IsString()) {
                    if (const std::optional<std::uint32_t> color = TryParseColor(raw.GetString())) {
                        return static_cast<double>(*color);
                    }
                }
                warning = std::format("{}: not a color (#rrggbb) ({}); the default #{:06x} was used", def.m_key, WriteJson(raw, JsonWriteStyle::Compact),
                    static_cast<std::uint32_t>(def.m_default));
                return def.m_default;
            }
            return def.m_default;
        }

        /// @brief つまみの値を JSON の値にする。
        [[nodiscard]] JsonValue MakeParamJson(const TreeParamDef& def, double value) {
            switch (def.m_kind) {
            case TreeParamKind::Number:
                return JsonValue(value);
            case TreeParamKind::Enum:
                return JsonValue(def.m_options[static_cast<std::size_t>(value)]);
            case TreeParamKind::Bool:
                return JsonValue(value != 0.0);
            case TreeParamKind::Color:
                return JsonValue(std::format("#{:06x}", static_cast<std::uint32_t>(value)));
            }
            return JsonValue();
        }

        /// @brief 用意した型の 1 つの値。
        struct PresetValue {
            TreeParam m_param;
            double m_value;
        };

        /// @brief 用意した型を、既定の型に値を置いて作る。
        [[nodiscard]] TreeType MakePreset(std::string_view id, std::string_view name, std::initializer_list<PresetValue> values) {
            TreeType type;
            type.SetId(std::string(id));
            type.SetName(std::string(name));
            for (const PresetValue& value : values) {
                type.Set(value.m_param, value.m_value);
            }
            return type;
        }

        constexpr double kColonize = 0;
        constexpr double kWhorl = 1;
        constexpr double kShrub = 2;
        constexpr double kEllipsoid = 0;
        constexpr double kSphere = 1;
        constexpr double kCone = 2;
        constexpr double kBroad = 0;
        constexpr double kNeedle = 1;
        constexpr double kNoLeaf = 2;
    } // namespace

    std::span<const TreeParamDef, kTreeParamCount> GetTreeParamDefs() { return kParamDefs; }

    const TreeParamDef& GetTreeParamDef(TreeParam param) {
        ENGINE_ASSERT(param < TreeParam::Count, "Tree parameter is out of range.");
        return kParamDefs[std::min(static_cast<std::size_t>(param), kTreeParamCount - 1)];
    }

    TreeType::TreeType() : m_id(kDefaultId), m_name(kDefaultName) {
        for (std::size_t index = 0; index < kTreeParamCount; ++index) {
            m_values[index] = kParamDefs[index].m_default;
        }
    }

    void TreeType::SetId(std::string id) {
        ENGINE_ASSERT(IsValidId(id), "Tree type id must be 1 to 64 characters of A-Z, a-z, 0-9, and _.");
        if (IsValidId(id)) {
            m_id = std::move(id);
        }
    }

    void TreeType::SetName(std::string name) {
        ENGINE_ASSERT(IsValidName(name), "Tree type name must be 1 to 64 characters.");
        if (IsValidName(name)) {
            m_name = std::move(name);
        }
    }

    void TreeType::Set(TreeParam param, double value) {
        const TreeParamDef& def = GetTreeParamDef(param);
        const std::optional<double> normalized = NormalizeValue(def, value);
        ENGINE_ASSERT(normalized.has_value(), "Tree parameter value is not valid for its kind.");
        if (normalized && param < TreeParam::Count) {
            m_values[static_cast<std::size_t>(param)] = *normalized;
        }
    }

    TreeType MakeTreeTypePreset(TreeTypePreset preset) {
        using P = TreeParam;
        switch (preset) {
        case TreeTypePreset::Konara:
            return MakePreset("konara", "コナラ",
                { { P::Method, kColonize }, { P::TrunkHeight, 14 }, { P::TrunkRadius, 0.24 }, { P::TrunkLean, 6 }, { P::TrunkBend, 0.7 }, { P::TrunkBendWaves, 1.4 },
                    { P::TrunkFlare, 0.45 }, { P::TrunkInCrown, 0.45 }, { P::CrownShape, kEllipsoid }, { P::CrownBase, 0.32 }, { P::CrownRadius, 5.2 },
                    { P::CrownLumps, 0.3 }, { P::CrownHollow, 0.3 }, { P::CrownPoints, 2600 }, { P::CrownInfluence, 2.4 }, { P::CrownKill, 0.75 },
                    { P::CrownStep, 0.38 }, { P::BranchGravity, 0.1 }, { P::BranchLight, 0.35 }, { P::BranchLeader, 0.25 }, { P::BranchWobble, 0.2 },
                    { P::BranchJuvenile, 0.6 }, { P::BranchTwigs, 2 }, { P::BranchTwigLength, 0.5 }, { P::LeafType, kBroad }, { P::LeafSize, 0.6 },
                    { P::LeafPerNode, 1.4 }, { P::LeafTipCluster, 2 }, { P::LeafZone, 2.0 }, { P::LeafSpread, 0.3 }, { P::LeafUpFacing, 0.35 },
                    { P::LeafSpringColor, 0xb8cf78 }, { P::LeafSummerColor, 0x4b7530 }, { P::LeafAutumnColor, 0xb8862f }, { P::LeafAutumnColor2, 0x8c5a2b },
                    { P::LeafOut, 0.1 }, { P::LeafTurn, 2.2 }, { P::LeafFall, 2.6 }, { P::BarkColor, 0x5d564c }, { P::BarkTopColor, 0x6b6358 },
                    { P::BarkTopMix, 0.7 } });
        case TreeTypePreset::Sugi:
            return MakePreset("sugi", "スギ",
                { { P::Method, kWhorl }, { P::TrunkHeight, 24 }, { P::TrunkRadius, 0.36 }, { P::TrunkLean, 1.5 }, { P::TrunkBend, 0.15 }, { P::TrunkBendWaves, 0.8 },
                    { P::TrunkFlare, 0.6 }, { P::TrunkFlareHeight, 0.8 }, { P::CrownShape, kCone }, { P::CrownBase, 0.32 }, { P::CrownRadius, 3.3 },
                    { P::CrownLumps, 0.12 }, { P::CrownStep, 0.32 }, { P::WhorlSpacing, 0.5 }, { P::WhorlCount, 5 }, { P::WhorlAngle, 72 }, { P::WhorlDroop, 30 },
                    { P::WhorlTipUp, 0.4 }, { P::WhorlSkip, 0.08 }, { P::WhorlTwist, 137.5 }, { P::WhorlJitter, 10 }, { P::WhorlSubPerMeter, 3.5 },
                    { P::WhorlSubLength, 0.4 }, { P::WhorlSubAngle, 48 }, { P::WhorlLevels, 1 }, { P::BranchGravity, 0.35 }, { P::BranchWobble, 0.1 },
                    { P::BranchJuvenile, 1 }, { P::LeafType, kNeedle }, { P::LeafSize, 0.75 }, { P::LeafPerNode, 2.2 }, { P::LeafTipCluster, 2 }, { P::LeafZone, 1.6 },
                    { P::LeafSpread, 0.12 }, { P::LeafUpFacing, 0.3 }, { P::LeafColorVariation, 0.1 }, { P::LeafSpringColor, 0x4c6b33 },
                    { P::LeafSummerColor, 0x2f4b28 }, { P::LeafAutumnColor, 0x33502a }, { P::LeafAutumnColor2, 0x33502a }, { P::LeafWinterColor, 0x4f4a2c },
                    { P::LeafEvergreen, 1 }, { P::BarkColor, 0x5e4030 }, { P::BarkTopColor, 0x5e4030 }, { P::BarkTopMix, 0.7 }, { P::LodCut1, 0.04 },
                    { P::LodCut2, 0.12 } });
        case TreeTypePreset::Tsutsuji:
            return MakePreset("tsutsuji", "ツツジ",
                { { P::Method, kShrub }, { P::TrunkHeight, 1.7 }, { P::TrunkRadius, 0.03 }, { P::TrunkLean, 0 }, { P::TrunkBend, 0.08 }, { P::TrunkFlare, 0.2 },
                    { P::TrunkFlareHeight, 0.08 }, { P::TrunkStems, 9 }, { P::TrunkStemSpread, 38 }, { P::CrownShape, kSphere }, { P::CrownBase, 0.1 },
                    { P::CrownRadius, 1.3 }, { P::CrownLumps, 0.3 }, { P::CrownHollow, 0.2 }, { P::CrownPoints, 900 }, { P::CrownInfluence, 0.55 },
                    { P::CrownKill, 0.14 }, { P::CrownStep, 0.09 }, { P::BranchGravity, 0.05 }, { P::BranchLight, 0.3 }, { P::BranchWobble, 0.25 },
                    { P::BranchJuvenile, 0 }, { P::BranchTwigs, 1 }, { P::BranchTwigLength, 0.12 }, { P::ThickMaxSides, 7 }, { P::ThickMinSides, 3 },
                    { P::LeafType, kBroad }, { P::LeafSize, 0.13 }, { P::LeafPerNode, 1.6 }, { P::LeafTipCluster, 3 }, { P::LeafZone, 0.45 }, { P::LeafSpread, 0.06 },
                    { P::LeafUpFacing, 0.5 }, { P::LeafSpringColor, 0x8fbf55 }, { P::LeafSummerColor, 0x45702c }, { P::LeafAutumnColor, 0x6a5a2a },
                    { P::LeafAutumnColor2, 0x8a3a24 }, { P::LeafWinterColor, 0x6b4a2c }, { P::LeafEvergreen, 1 }, { P::FlowerDensity, 1.6 }, { P::FlowerSize, 0.13 },
                    { P::FlowerColor, 0xe4573c }, { P::FlowerBloom, 0.42 }, { P::FlowerDays, 0.28 }, { P::BarkColor, 0x4d4038 }, { P::BarkTopColor, 0x5a4a3e },
                    { P::BarkTopMix, 0.6 }, { P::LodCut1, 0.15 }, { P::LodCut2, 0.4 }, { P::LodClump, 0.5 } });
        case TreeTypePreset::Kareki:
        case TreeTypePreset::Count:
            break;
        }
        ENGINE_ASSERT(preset == TreeTypePreset::Kareki, "Tree type preset is out of range.");
        return MakePreset("kareki", "枯れ木",
            { { P::Method, kColonize }, { P::TrunkHeight, 12 }, { P::TrunkRadius, 0.3 }, { P::TrunkLean, 6 }, { P::TrunkBend, 0.5 }, { P::TrunkBendWaves, 1.2 },
                { P::TrunkFlare, 0.5 }, { P::TrunkInCrown, 0.55 }, { P::CrownShape, kEllipsoid }, { P::CrownBase, 0.4 }, { P::CrownRadius, 4 }, { P::CrownLumps, 0.35 },
                { P::CrownHollow, 0.3 }, { P::CrownPoints, 650 }, { P::CrownInfluence, 3.2 }, { P::CrownKill, 1.2 }, { P::CrownStep, 0.5 }, { P::BranchGravity, 0.05 },
                { P::BranchLight, 0.3 }, { P::BranchLeader, 0.3 }, { P::BranchWobble, 0.25 }, { P::BranchJuvenile, 0 }, { P::BranchTwigs, 0 },
                { P::BranchBreakage, 0.45 }, { P::BranchTopBreak, 0.25 }, { P::LeafType, kNoLeaf }, { P::LeafPerNode, 0 }, { P::LeafTipCluster, 0 },
                { P::BarkColor, 0x615c56 }, { P::BarkTopColor, 0x6d6862 }, { P::BarkTopMix, 0.6 }, { P::LodCut1, 0.06 }, { P::LodCut2, 0.18 } });
    }

    std::optional<TreeTypeReadResult> TryReadTreeTypeJson(std::string_view text) {
        JsonParseError parseError;
        const std::optional<JsonValue> root = TryParseJson(text, &parseError);
        const JsonValue* version = nullptr;
        const JsonValue* data = nullptr;
        std::string failure; // 読めない理由（空なら読める）
        if (!root) {
            failure = DescribeJsonParseError(parseError);
        }
        else if (!root->IsObject()) {
            failure = "the root is not an object";
        }
        else if (const JsonValue* format = root->Find("format"); format == nullptr || !format->IsString() || format->GetString() != TreeType::kFormat) {
            failure = std::format("format is not \"{}\"", TreeType::kFormat);
        }
        else if (version = root->Find("version"); version == nullptr || !version->IsNumber() || version->GetNumber() != std::floor(version->GetNumber()) ||
                                                  version->GetNumber() < 1.0) {
            failure = "version is not an integer of 1 or more";
        }
        else if (data = root->Find("data"); data == nullptr || !data->IsObject()) {
            failure = "data is not an object";
        }
        if (!failure.empty()) {
            ENGINE_LOG_ERROR(std::format("failed: tree type JSON was not read ({}).", failure));
            return std::nullopt;
        }

        TreeTypeReadResult result;
        if (version->GetNumber() > static_cast<double>(TreeType::kVersion)) {
            result.m_warnings.push_back(std::format("version {} is newer than {}; only known keys were read", version->GetNumber(), TreeType::kVersion));
        }
        if (const JsonValue* id = data->Find("id")) {
            if (id->IsString() && IsValidId(id->GetString())) {
                result.m_type.SetId(std::string(id->GetString()));
            }
            else {
                result.m_warnings.push_back(std::format("id must be 1 to 64 characters of A-Z, a-z, 0-9, and _ ({}); \"{}\" was used", WriteJson(*id, JsonWriteStyle::Compact), kDefaultId));
            }
        }
        if (const JsonValue* name = data->Find("name")) {
            if (name->IsString() && IsValidName(name->GetString())) {
                result.m_type.SetName(std::string(name->GetString()));
            }
            else {
                result.m_warnings.push_back("name must be a string of 1 to 64 characters; the default name was used");
            }
        }
        for (std::size_t index = 0; index < kTreeParamCount; ++index) {
            const TreeParamDef& def = kParamDefs[index];
            const auto [group, key] = SplitKey(def.m_key);
            const JsonValue* raw = nullptr;
            if (group.empty()) {
                raw = data->Find(key);
            }
            else if (const JsonValue* groupValue = data->Find(group); groupValue != nullptr && groupValue->IsObject()) {
                raw = groupValue->Find(key);
            }
            if (raw == nullptr) {
                continue; // 無い項目は既定の値
            }
            std::string warning;
            const double value = ReadParamValue(def, *raw, warning);
            if (!warning.empty()) {
                result.m_warnings.push_back(std::move(warning));
            }
            result.m_type.Set(static_cast<TreeParam>(index), value);
        }
        // 知らない項目（読まない）と、オブジェクトでない組
        const auto isKnownGroup = [](std::string_view name) {
            return std::any_of(kParamDefs.begin(), kParamDefs.end(), [name](const TreeParamDef& def) { return SplitKey(def.m_key).first == name; });
        };
        const auto isKnownTopLevel = [](std::string_view name) {
            return name == "id" || name == "name" ||
                   std::any_of(kParamDefs.begin(), kParamDefs.end(), [name](const TreeParamDef& def) { return SplitKey(def.m_key).first.empty() && def.m_key == name; });
        };
        for (const JsonMember& member : *data->FindObject()) {
            if (isKnownTopLevel(member.m_key)) {
                continue;
            }
            if (!isKnownGroup(member.m_key)) {
                result.m_warnings.push_back(std::format("unknown key {} was not read", member.m_key));
                continue;
            }
            if (!member.m_value.IsObject()) {
                result.m_warnings.push_back(std::format("{} is not an object; its values were left at the defaults", member.m_key));
                continue;
            }
            for (const JsonMember& child : *member.m_value.FindObject()) {
                const std::string key = std::format("{}.{}", member.m_key, child.m_key);
                const bool isKnown = std::any_of(kParamDefs.begin(), kParamDefs.end(), [&key](const TreeParamDef& def) { return def.m_key == key; });
                if (!isKnown) {
                    result.m_warnings.push_back(std::format("unknown key {} was not read", key));
                }
            }
        }
        for (const std::string& warning : result.m_warnings) {
            ENGINE_LOG_WARN(std::format("tree type {}: {}", result.m_type.GetId(), warning));
        }
        return result;
    }

    std::string WriteTreeTypeJson(const TreeType& type) {
        JsonValue data = JsonValue::MakeObject();
        data.Set("id", JsonValue(type.GetId()));
        data.Set("name", JsonValue(type.GetName()));
        for (std::size_t index = 0; index < kTreeParamCount; ++index) {
            const TreeParamDef& def = kParamDefs[index];
            const auto [group, key] = SplitKey(def.m_key);
            JsonValue value = MakeParamJson(def, type.Get(static_cast<TreeParam>(index)));
            if (group.empty()) {
                data.Set(key, std::move(value));
                continue;
            }
            if (data.Find(group) == nullptr) {
                data.Set(group, JsonValue::MakeObject());
            }
            data.Find(group)->Set(key, std::move(value));
        }
        JsonValue root = JsonValue::MakeObject();
        root.Set("format", JsonValue(TreeType::kFormat));
        root.Set("version", JsonValue(TreeType::kVersion));
        root.Set("data", std::move(data));
        std::string text = WriteJson(root, JsonWriteStyle::Pretty);
        if (text.empty() || text.back() != '\n') {
            text += '\n';
        }
        return text;
    }
} // namespace Engine
