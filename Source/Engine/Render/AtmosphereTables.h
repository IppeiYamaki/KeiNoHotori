#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>

#include <d3d12.h>
#include <wrl/client.h>

#include "Engine/Graphics/ComputeTexture.h"
#include "Engine/Render/AtmosphereParameters.h"
#include "Engine/Render/ShaderConstants.h"
#include "Engine/Utility/Math/Vector2.h"

namespace Engine {
    class GraphicsDevice;
    class ResourceStateTracker;
    struct LightData;
    struct RenderView;
    struct SkySettings;

    /// @brief 2D の雲の層の模様を引くずれ（km。x はワールドの x、y はワールドの z）。空・水の反射（ApplyToSkyConstants）と地面の影（ApplyCloudShadowToFrameConstants）が使う。
    /// @note  模様は「位置 + ずれ」で引くので、風で流れた量（SkySettings の m_cloudOffsetX / Z）の逆の符号にすると、雲が風の向き（0 度が +Z、90 度が +X）へ流れる。
    [[nodiscard]] Vector2 MakeCloudPatternOffset(const SkySettings& sky);

    /// @brief 前もって作る大気の表（9e2w の a③。Hillaire 2020 の考え方を自作）。透過・多重散乱・空の見え方・霞の 3D（散った光と、透過（RGB）の 2 枚。a⑤ の追加の問 11）を、
    ///        計算シェーダーで作る（RenderSystem が持つ。パスではない）。霞の表はメインの視点の錐台で作り、霞のパス（AtmospherePass）と透明の物が引く（a⑤）。
    /// @note  **空が off の間は、資源も PSO も作らず、GPU の仕事を 1 つも増やさない**。最初に空が on になったフレームの前（フレームの外）に EnsureCreated が作る（9e2w の a⑥ で、空はいつもこの表を読む）。
    ///        作り直す範囲: 大気の値（惑星の半径を含む）が変わったら全部、太陽の高さかカメラの高さが変わったら空の見え方と霞（月が on なら月の表も）、カメラの向きか投影が変わったら霞だけ
    ///        （空の見え方は太陽との方位の差で持つので、太陽の方位とカメラの向きでは変わらない）。高さはビットで比べ、変わったフレームだけ作り直す。前の束（環境の光より前）で流し、状態は前の束の ResourceStateTracker で移す（FW12-GPU-005・010）。
    ///        主のスレッドだけで扱う。
    class AtmosphereTables final {
    public:
        static constexpr std::uint32_t kTransmittanceWidth = 256;
        static constexpr std::uint32_t kTransmittanceHeight = 64;
        static constexpr std::uint32_t kMultiScatterSize = 32;
        static constexpr std::uint32_t kSkyViewWidth = 192;
        static constexpr std::uint32_t kSkyViewHeight = 108;
        static constexpr std::uint32_t kHazeSize = 32;
        static constexpr std::uint32_t kCloudNoiseSize = 256; ///< 雲の模様の絵（9e2w の b①。R8G8 の 256²。タイルする）

        AtmosphereTables() = default;
        ~AtmosphereTables(); ///< Finalize を呼ぶ（CPP-OWN-004）
        AtmosphereTables(const AtmosphereTables&) = delete;
        AtmosphereTables& operator=(const AtmosphereTables&) = delete;

        /// @brief デバイスとシェーダーのフォルダを覚える（資源も PSO もまだ作らない）。
        void Initialize(GraphicsDevice& device, const std::filesystem::path& shaderDirectory);
        /// @brief 作った物を遅延解放の列へ渡す（作っていなければ何もしない）。
        void Finalize();

        /// @brief 表が要る設定か（空が on。a⑥ で新しい空の on と off の欄を消した）。
        [[nodiscard]] static bool IsRequested(const SkySettings& sky) { return sky.m_isEnabled; }

        /// @brief 雲の模様の絵が要る設定か（空が on で、雲の量が 0 より大きい。9e2w の b①）。
        [[nodiscard]] static bool IsCloudRequested(const SkySettings& sky) { return IsRequested(sky) && sky.m_cloudCoverage > 0.0f; }
        /// @brief 雲の模様の絵を作ってあるか（作る前と、作れなかったときは false で、雲は描かない）。
        [[nodiscard]] bool IsCloudNoiseBuilt() const { return m_isCloudNoiseBuilt; }

        /// @brief 要るなら資源と PSO を作る（フレームの外で、主のスレッドから呼ぶ）。off のフレームは何もしない。作れなければ Error を 1 回出し、空を黒のまま動く。
        void EnsureCreated(const SkySettings& sky);
        /// @brief 変わった表だけを作り直す（前の束で、環境の光を作る前に呼ぶ）。off のフレームは何も記録しない。
        void Update(ID3D12GraphicsCommandList* commandList, ResourceStateTracker& tracker, const RenderView& view, const LightData& light);

        /// @brief 空の値に、表の番号と on の印、太陽・月・星の値を書く（空が off か、表がまだ無ければ何も書かない。欄は既定のままで、空は黒）。
        void ApplyToSkyConstants(const SkySettings& sky, const LightData& light, SkyCB& constants) const;

        /// @brief 霞を掛けるフレームか（空が on で、霞の表を作ってあり、霞の距離の倍率が 0 より大きい。a⑤）。霞のパスと FrameCB の霞の値が同じ答えを使う。
        [[nodiscard]] bool IsHazeActive(const SkySettings& sky) const;
        /// @brief FrameCB の霞の欄（表の番号、距離の倍率、露出）を書く（IsHazeActive が false なら何も書かない。欄は 0 のままで、透明の物は霞を飛ばす。a⑤ の追加の問 14）。
        ///        メインの視点の FrameCB にだけ呼ぶ（編集用の視点には霞を掛けない。追加の問 12）。
        void ApplyHazeToFrameConstants(const SkySettings& sky, FrameCB& constants) const;
        /// @brief FrameCB の雲の影の欄を書く（9e2w の b③。模様の絵があり、雲の量と影の強さが 0 より大きく、太陽が地平線より上のときだけ。ほかは 0 のままで、影に何も掛けない）。
        ///        編集用の視点にも書く（雲の影は視点によらない）。
        void ApplyCloudShadowToFrameConstants(const SkySettings& sky, const LightData& light, FrameCB& constants) const;

    private:
        [[nodiscard]] bool Create();
        /// @brief 雲の模様の絵をまだ書いていなければ、1 回だけ書く（b①）。
        void BuildCloudNoise(ID3D12GraphicsCommandList* commandList, ResourceStateTracker& tracker);
        [[nodiscard]] bool CreateRootSignature();
        [[nodiscard]] bool CreatePipelineState(const char* fileName, const wchar_t* name, Microsoft::WRL::ComPtr<ID3D12PipelineState>& outState);

        GraphicsDevice* m_device = nullptr; ///< 借用（Initialize で受け取る）
        std::filesystem::path m_shaderDirectory;
        std::unique_ptr<ComputeTexture> m_transmittance;
        std::unique_ptr<ComputeTexture> m_multiScatter;
        std::unique_ptr<ComputeTexture> m_skyView;
        std::unique_ptr<ComputeTexture> m_haze;
        std::unique_ptr<ComputeTexture> m_hazeTransmittance; ///< 霞の透過（RGB）の 3D の表（a⑤ の追加の問 11。m_haze と同じ計算シェーダーで、同じときに書く）
        std::unique_ptr<ComputeTexture> m_cloudNoise;      ///< 雲の模様の絵（b①。雲の量が初めて 0 より大きくなったときに作り、1 回だけ書く）
        std::unique_ptr<ComputeTexture> m_moonSkyView;     ///< 月の向きの空の見え方の表（a④。月が on になって初めて作る。同じ計算シェーダーで、太陽の代わりに月の向きを渡す）
        Microsoft::WRL::ComPtr<ID3D12RootSignature> m_rootSignature;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_transmittanceState;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_multiScatterState;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_skyViewState;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_hazeState;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_cloudNoiseState;
        AtmosphereParameters m_builtParameters;            ///< 透過と多重散乱を作ったときの値
        float m_builtSunHeight = 0.0f;                     ///< 空の見え方を作ったときの太陽の高さ
        float m_builtMoonHeight = 0.0f;                    ///< 月の表を作ったときの月の高さ（表は方位の差で持つので、高さだけを比べる）
        float m_builtViewRadius = 0.0f;                    ///< 空の見え方を作ったときの視点の半径（km）
        float m_builtMoonViewRadius = 0.0f;                ///< 月の表を作ったときの視点の半径（km）
        Vector3 m_builtHazeSunDirection;                   ///< 霞を作ったときの太陽の向き（霞は方位の差で持たないので、向き全体を比べる）
        std::array<float, 16> m_builtInverseViewProjection{}; ///< 霞を作ったときの行列（alignas の詰め物の警告を避けて、値の並びで持つ）
        std::uint32_t m_revision = 0;                      ///< 空の見え方を作り直すたびに増やす（環境の光が作り直しを知る。SkyCB の g_skyAtmosphereRevision）
        bool m_isCreated = false;                          ///< 資源と PSO を作ったか
        bool m_hasCreateFailed = false;                    ///< 作れなかった（作り直しを試さず、空を黒のまま動く）
        bool m_isBuilt = false;                            ///< 透過・多重散乱・空の見え方を一度でも作ったか
        bool m_isHazeBuilt = false;                        ///< 霞を一度でも作ったか
        bool m_hasMoonCreateFailed = false;                ///< 月の表を作れなかった（作り直しを試さず、月の散乱なしで動く）
        bool m_isMoonBuilt = false;                        ///< 月の表が今の大気の値で作ってあるか
        bool m_hasCloudCreateFailed = false;               ///< 雲の模様の絵を作れなかった（作り直しを試さず、雲なしで動く）
        bool m_isCloudNoiseBuilt = false;                  ///< 雲の模様の絵を書いたか
    };
} // namespace Engine
