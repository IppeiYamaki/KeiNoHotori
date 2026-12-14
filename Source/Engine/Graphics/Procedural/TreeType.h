#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Engine {
    /// @brief 木の型のつまみ（9 の段の 9e2n。木の試作 tree_proto.html の PARAM_DEFS と同じ 78 個、同じ並びの後ろに、根の 7 個（N5）。全部で 85 個。鍵と範囲は GetTreeParamDefs）。
    enum class TreeParam : std::uint8_t {
        Method,
        TrunkHeight,
        TrunkRadius,
        TrunkLean,
        TrunkBend,
        TrunkBendWaves,
        TrunkFlare,
        TrunkFlareHeight,
        TrunkInCrown,
        TrunkStems,
        TrunkStemSpread,
        CrownShape,
        CrownBase,
        CrownRadius,
        CrownLumps,
        CrownHollow,
        CrownPoints,
        CrownInfluence,
        CrownKill,
        CrownStep,
        WhorlSpacing,
        WhorlCount,
        WhorlAngle,
        WhorlDroop,
        WhorlTipUp,
        WhorlSkip,
        WhorlTwist,
        WhorlJitter,
        WhorlSubPerMeter,
        WhorlSubLength,
        WhorlSubAngle,
        WhorlLevels,
        BranchGravity,
        BranchLight,
        BranchLeader,
        BranchWobble,
        BranchTwigs,
        BranchTwigLength,
        BranchJuvenile,
        BranchBreakage,
        BranchTopBreak,
        ThickPipeExponent,
        ThickMaxSides,
        ThickMinSides,
        ThickGrow,
        LeafType,
        LeafSize,
        LeafPerNode,
        LeafTipCluster,
        LeafZone,
        LeafSpread,
        LeafUpFacing,
        LeafColorVariation,
        LeafSpringColor,
        LeafSummerColor,
        LeafAutumnColor,
        LeafAutumnColor2,
        LeafWinterColor,
        LeafEvergreen,
        LeafOut,
        LeafTurn,
        LeafFall,
        FlowerDensity,
        FlowerSize,
        FlowerColor,
        FlowerBloom,
        FlowerDays,
        BarkColor,
        BarkTopColor,
        BarkTopMix,
        WindTrunk,
        WindBranch,
        WindLeaf,
        LodCut1,
        LodCut2,
        LodSides1,
        LodLeafKeep1,
        LodClump,
        // 根（N5。試作に無い。幹の根元から地面を這う太い根。本数 0 なら作らない）
        RootCount,     ///< 本数（0 = 根なし）
        RootLength,    ///< 長さ（幹の半径の倍数。本ごとに 0.7〜1.3 倍）
        RootThickness, ///< 根元の太さ（幹の半径に対する割合。本ごとに 0.65〜1.35 倍）
        RootSink,      ///< 地面への沈み（根の太さに対する割合。0 = 地面に載る、0.5 = 半分埋まる、1 = 埋まる）
        RootSpread,    ///< 向きのばらつき（0 = 等しい間、1 = 間の半分までずらす）
        RootWander,    ///< うねり（0 = まっすぐ）
        RootForks,     ///< 1 本の根の途中の枝分かれの数（1 段だけ）
        Count,
    };

    /// @brief つまみの数（85）。
    inline constexpr std::size_t kTreeParamCount = static_cast<std::size_t>(TreeParam::Count);

    /// @brief つまみの値の種類。
    enum class TreeParamKind : std::uint8_t {
        Number, ///< 数（範囲と刻み。刻みが 1 以上なら整数）
        Enum,   ///< 選ぶ値（値は選べる値の番号。JSON では名前の文字列）
        Bool,   ///< true か false（値は 0 か 1）
        Color,  ///< 色（sRGB。値は 0xRRGGBB。JSON では "#rrggbb"）
    };

    /// @brief つまみの決まり（鍵、種類、既定、範囲、刻み、選べる値）。
    struct TreeParamDef final {
        std::string_view m_key;                     ///< JSON の data の中の位置（"組.名前"。method だけは組が無い）
        TreeParamKind m_kind = TreeParamKind::Number;
        double m_default = 0.0;                     ///< 既定（Enum は番号、Bool は 0 か 1、Color は 0xRRGGBB）
        double m_min = 0.0;                         ///< 範囲の下（Number だけ）
        double m_max = 0.0;                         ///< 範囲の上（Number だけ）
        double m_step = 0.0;                        ///< 刻み（Number だけ。1 以上なら整数のつまみ）
        std::span<const std::string_view> m_options; ///< 選べる値の名前（Enum だけ。番号の順）
    };

    /// @brief 全部のつまみの決まり（TreeParam の順。kTreeParamCount 個）。
    [[nodiscard]] std::span<const TreeParamDef, kTreeParamCount> GetTreeParamDefs();

    /// @brief 1 つのつまみの決まり。
    [[nodiscard]] const TreeParamDef& GetTreeParamDef(TreeParam param);

    /// @brief 骨組みの作り方（つまみ Method）。
    enum class TreeMethod : std::uint8_t {
        Colonize, ///< 空間の植民（広葉樹）
        Whorl,    ///< 段の決まり（針葉樹）
        Shrub,    ///< 根元から何本も（低木）
    };

    /// @brief 冠の外形（つまみ CrownShape）。
    enum class TreeCrownShape : std::uint8_t {
        Ellipsoid, ///< 卵形（下寄りが太い）
        Sphere,    ///< 球
        Cone,      ///< 円錐
        Vase,      ///< 杯形（上が広い）
        Flat,      ///< 平たい形（上と下が平ら）
    };

    /// @brief 葉の板の形（つまみ LeafType）。
    enum class TreeLeafType : std::uint8_t {
        Broad,  ///< 広葉の塊
        Needle, ///< 針の束
        None,   ///< 無し（枯れ木）
    };

    /// @brief 木の型（85 のつまみの値と、id と名前）。値は TreeParamDef の範囲の中にそろえて持つ（Set が収める）。
    /// @note  型と種（と年齢）から、いつも同じ形を作る（TreeGenerator。FW12-PRC-001 の候補）。セーブには型と種と年齢を書き、形は書かない。
    ///        型は JSON（{ "format": "tree_type", "version": 1, "data": {...} }。8b の SaveStore と同じ包み）で読み書きする（試作の書き出しと同じ形）。
    class TreeType final {
    public:
        /// @brief JSON の format の値。
        static constexpr std::string_view kFormat = "tree_type";
        /// @brief JSON の version の値（今の版）。
        static constexpr int kVersion = 1;

        /// @brief 全部のつまみが既定の型（id は "custom"）。
        TreeType();

        [[nodiscard]] const std::string& GetId() const { return m_id; }
        [[nodiscard]] const std::string& GetName() const { return m_name; }
        /// @brief id を置く（1〜64 文字の英数字と _ でなければアサートして置かない）。
        void SetId(std::string id);
        /// @brief 名前を置く（UTF-8。1〜64 字（UTF-8 の字の数）でなければアサートして置かない）。
        void SetName(std::string name);

        /// @brief つまみの値（Enum は番号、Bool は 0 か 1、Color は 0xRRGGBB）。
        [[nodiscard]] double Get(TreeParam param) const { return m_values[static_cast<std::size_t>(param)]; }
        /// @brief つまみの値を置く。Number は範囲に収め（刻みが 1 以上なら丸め）、Enum は選べる番号、Bool は 0 か 1、Color は 0〜0xFFFFFF の整数でなければ
        ///        アサートして置かない（有限でない値も同じ）。
        void Set(TreeParam param, double value);

        [[nodiscard]] TreeMethod GetMethod() const { return static_cast<TreeMethod>(static_cast<int>(Get(TreeParam::Method))); }
        [[nodiscard]] TreeCrownShape GetCrownShape() const { return static_cast<TreeCrownShape>(static_cast<int>(Get(TreeParam::CrownShape))); }
        [[nodiscard]] TreeLeafType GetLeafType() const { return static_cast<TreeLeafType>(static_cast<int>(Get(TreeParam::LeafType))); }
        [[nodiscard]] bool IsEvergreen() const { return Get(TreeParam::LeafEvergreen) != 0.0; }
        /// @brief 色のつまみの値（sRGB の 0xRRGGBB）。
        [[nodiscard]] std::uint32_t GetColor(TreeParam param) const { return static_cast<std::uint32_t>(Get(param)); }

        [[nodiscard]] bool operator==(const TreeType& other) const = default;

    private:
        std::string m_id;
        std::string m_name;
        std::array<double, kTreeParamCount> m_values{};
    };

    /// @brief 用意した型（9e2n の問 13 の S1 で 4 つ。値は木の試作の型のまま。ヤマザクラ・イロハモミジ・アカマツは 9g4 か後で足す）。
    enum class TreeTypePreset : std::uint8_t {
        Konara,   ///< コナラ（空間の植民。卵形の冠）
        Sugi,     ///< スギ（段の決まり。細い円錐の冠）
        Tsutsuji, ///< ツツジ（根元から何本も。低木）
        Kareki,   ///< 枯れ木（空間の植民 + 折れ。葉なし）
        Count,
    };

    /// @brief 用意した型を作る。
    [[nodiscard]] TreeType MakeTreeTypePreset(TreeTypePreset preset);

    /// @brief 型の JSON を読んだ結果。
    struct TreeTypeReadResult final {
        TreeType m_type;                     ///< 読んだ型（無い項目は既定、範囲の外は収めた値）
        std::vector<std::string> m_warnings; ///< 直した所の注意（英語。Warn のログにも 1 行ずつ出してある）
    };

    /// @brief 型の JSON を読む（試作の importText と同じ決まり）。
    /// @param text 型の JSON の文（UTF-8）
    /// @return 読めない（JSON でない、いちばん外がオブジェクトでない、format が "tree_type" でない、version が 1 以上の整数でない、data がオブジェクトで
    ///         ない）なら、Error を 1 行出して std::nullopt。読めたら、直した所（数でない・範囲の外・整数でない・選べない値・知らない項目・新しい版）を
    ///         Warn で 1 行ずつ出し、m_warnings にも入れる
    [[nodiscard]] std::optional<TreeTypeReadResult> TryReadTreeTypeJson(std::string_view text);

    /// @brief 型を JSON の文にする（読めば同じ型に戻る。字下げあり、最後に改行）。
    [[nodiscard]] std::string WriteTreeTypeJson(const TreeType& type);
} // namespace Engine
