#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

#include <d3d12.h>

namespace Engine {
    /// @brief 頂点シェーダーとピクセルシェーダーの対（DXC の .cso の DXIL）と、頂点の入力レイアウト。
    /// @note  D3D12 ではシェーダーは PSO に焼く材料なので、Shader はバイトコードと入力レイアウトを持つだけで、デバイスも Bind も無い
    ///        （PipelineStateCache が、Shader と描画の状態の組ごとに PSO を作る）。入力レイアウトの要素の SemanticName は VertexTypes.h の
    ///        リテラルを指すので、要素の配列を写して持ってよい。読み込みのたびに版（GetVersion）が進み、PSO の鍵が古い PSO と区別する。
    ///        無くてもよい「スキンの版」（スキンする頂点シェーダーと、その入力レイアウトの組。ピクセルシェーダーは同じ）を持てる。スキンの要求を描く部品とパスは、
    ///        版があれば PSO の鍵の m_isSkinned を立てる（PipelineStateCache がスキンの版の VS と入力レイアウトで PSO を作る。1 つの Material を、静的にも
    ///        スキンでも描ける。FW11 の BindSkinned の代わり）。シェーダーの読み直し（RenderSystem::ReloadShaders）は、LoadFromBytecode と
    ///        LoadSkinnedVariantFromBytecode で中身を差し替えて版を進める（FW11 の Swap は使わない。版まで入れ替わると、起動時の版の古い PSO の鍵と重なるため）。
    ///        無くてもよい「レイの影の版」（影だけを RayQuery で問い合わせるピクセルシェーダー。頂点シェーダーと入力レイアウトは同じ。7c）も持てる。
    ///        レイの影で描くパスは、版があり、GPU が RayQuery を使えるときだけ、PSO の鍵の m_isRayTracedShadow を立てる。
    ///        無くてもよい「メッシュシェーダーの版」（入力アセンブラーを使わず、メッシュレットを Bindless で読んで頂点シェーダーと同じ出力を作るメッシュシェーダー。
    ///        ピクセルシェーダーは同じ。入力レイアウトは無い。スキンの版（スキンの重みと差分と骨の行でスキンする物）も別に持てる。7b）も持てる。
    ///        メッシュシェーダーで描くパスは、版があり、GPU がメッシュシェーダーを使えるときだけ、PSO の鍵の m_isMeshShader を立てる。
    class Shader final {
    public:
        Shader() = default;
        ~Shader() = default;
        Shader(const Shader&) = delete;
        Shader& operator=(const Shader&) = delete;

        /// @brief .cso を読んでバイトコードと入力レイアウトを持つ。読み込み済みなら作り直す（版が進む。スキンの版も手放す）。
        /// @param vertexShaderPath 頂点シェーダーの .cso
        /// @param pixelShaderPath  ピクセルシェーダーの .cso
        /// @param inputLayout      頂点の入力レイアウト（空なら入力レイアウトを持たない。SV_VertexID だけを読む全画面の三角形の頂点シェーダー用）
        /// @return 成功したら true（失敗したら Error を出し、Unload した空のシェーダーにして false）
        [[nodiscard]] bool Load(const std::filesystem::path& vertexShaderPath, const std::filesystem::path& pixelShaderPath, std::span<const D3D12_INPUT_ELEMENT_DESC> inputLayout);

        /// @brief コンパイル済みのバイトコードから持つ（Load の .cso を読んだ後の所。決まりは Load と同じ）。
        /// @param name 名前（PSO の名前とログに出す。Load では 2 つの .cso の名前（拡張子なし）を + でつないだ物）
        [[nodiscard]] bool LoadFromBytecode(std::span<const std::byte> vertexShaderCode, std::span<const std::byte> pixelShaderCode, std::span<const D3D12_INPUT_ELEMENT_DESC> inputLayout, std::wstring name);

        /// @brief スキンの版（スキンする頂点シェーダーと入力レイアウト。ピクセルシェーダーは Load のもの）を足す。Load の後に呼ぶ。
        ///        足してあれば作り直す。成功したら版が 1 進む（PSO の鍵の版が、スキンの版の中身の違いも区別する）。
        /// @param vertexShaderPath スキンする頂点シェーダーの .cso
        /// @param inputLayout      スキンの重み（Mesh::kSkinWeightSlot）を含む入力レイアウト（空はアサート）。頂点モーフを描くなら、スロット 3
        ///                         （MorphOffsetStream::kMorphOffsetSlot）の MORPHOFFSET（R32G32B32_FLOAT）も読む（読まない版では、頂点モーフは効かない。
        ///                         スキンの要求では、SkinnedDrawBindings がどの版にもスロット 3 を置く）
        /// @return 成功したら true（失敗したら Error を出し、版を持たないまま false。Load の分はそのまま）
        [[nodiscard]] bool LoadSkinnedVariant(const std::filesystem::path& vertexShaderPath, std::span<const D3D12_INPUT_ELEMENT_DESC> inputLayout);

        /// @brief コンパイル済みのバイトコードからスキンの版を足す（LoadSkinnedVariant の .cso を読んだ後の所。決まりは LoadSkinnedVariant と同じ）。
        [[nodiscard]] bool LoadSkinnedVariantFromBytecode(std::span<const std::byte> vertexShaderCode, std::span<const D3D12_INPUT_ELEMENT_DESC> inputLayout);

        /// @brief レイの影の版（影だけを RayQuery で問い合わせるピクセルシェーダー。頂点シェーダーと入力レイアウトは Load のもの）を足す。Load の後に呼ぶ。
        ///        足してあれば作り直す。成功したら版が 1 進む。読むだけなので、RayQuery を使えない GPU でも足してよい（PSO は作らない）。
        /// @param pixelShaderPath レイの影の版のピクセルシェーダーの .cso
        /// @return 成功したら true（失敗したら Error を出し、版を持たないまま false。Load の分はそのまま）
        [[nodiscard]] bool LoadRayTracedShadowVariant(const std::filesystem::path& pixelShaderPath);

        /// @brief コンパイル済みのバイトコードからレイの影の版を足す（LoadRayTracedShadowVariant の .cso を読んだ後の所。決まりは同じ）。
        [[nodiscard]] bool LoadRayTracedShadowVariantFromBytecode(std::span<const std::byte> pixelShaderCode);

        /// @brief メッシュシェーダーの版（メッシュレットを Bindless で読んで、頂点シェーダーと同じ出力を作るメッシュシェーダー。ピクセルシェーダーは Load のもの。
        ///        入力レイアウトは無い。7b）を足す。Load の後に呼ぶ。足してあれば作り直す。成功したら版が 1 進む。読むだけなので、メッシュシェーダーを
        ///        使えない GPU でも足してよい（PSO は作らない）。
        /// @param meshShaderPath メッシュシェーダーの .cso
        /// @return 成功したら true（失敗したら Error を出し、版を持たないまま false。Load の分はそのまま）
        [[nodiscard]] bool LoadMeshShaderVariant(const std::filesystem::path& meshShaderPath);

        /// @brief コンパイル済みのバイトコードからメッシュシェーダーの版を足す（LoadMeshShaderVariant の .cso を読んだ後の所。決まりは同じ）。
        [[nodiscard]] bool LoadMeshShaderVariantFromBytecode(std::span<const std::byte> meshShaderCode);

        /// @brief スキンのメッシュシェーダーの版（スキンの重みと差分と骨の行でスキンしてから、メッシュシェーダーの版と同じ出力を作る物。7b）を足す。
        ///        決まりは LoadMeshShaderVariant と同じ（メッシュシェーダーの版が無くても足せる）。
        [[nodiscard]] bool LoadSkinnedMeshShaderVariant(const std::filesystem::path& meshShaderPath);

        /// @brief コンパイル済みのバイトコードからスキンのメッシュシェーダーの版を足す（決まりは同じ）。
        [[nodiscard]] bool LoadSkinnedMeshShaderVariantFromBytecode(std::span<const std::byte> meshShaderCode);

        /// @brief 増幅シェーダーの版（メッシュシェーダーの版の前に走り、塊を視錐台とコーンで選んでメッシュシェーダーを起こす物。DOD-2 の ⑩）を足す。
        ///        決まりは LoadMeshShaderVariant と同じ。メッシュシェーダーの版（スキンでない方）と組で使い、PSO の鍵の m_isMeshShader が立ち m_isSkinned が
        ///        立っていない PSO のストリームに入る（AS の有無は Shader が決めるので、鍵の欄は増やさない。入れ替えは版が進むので鍵の m_shaderVersion で分かれる）。
        [[nodiscard]] bool LoadAmplificationShaderVariant(const std::filesystem::path& amplificationShaderPath);

        /// @brief コンパイル済みのバイトコードから増幅シェーダーの版を足す（決まりは同じ）。
        [[nodiscard]] bool LoadAmplificationShaderVariantFromBytecode(std::span<const std::byte> amplificationShaderCode);

        /// @brief 持っている物を手放す（スキンの版、レイの影の版、メッシュシェーダーの版、増幅シェーダーの版も）。何度呼んでもよい（版は戻さない）。
        void Unload();

        /// @brief 読み込み済みか。
        [[nodiscard]] bool IsLoaded() const { return !m_vertexShaderCode.empty(); }

        /// @brief スキンの版を持つか（LoadSkinnedVariant に成功したか）。
        [[nodiscard]] bool HasSkinnedVariant() const { return !m_skinnedVertexShaderCode.empty(); }

        /// @brief レイの影の版を持つか（LoadRayTracedShadowVariant に成功したか）。
        [[nodiscard]] bool HasRayTracedShadowVariant() const { return !m_rayTracedShadowPixelShaderCode.empty(); }

        /// @brief メッシュシェーダーの版を持つか（LoadMeshShaderVariant に成功したか）。
        [[nodiscard]] bool HasMeshShaderVariant() const { return !m_meshShaderCode.empty(); }

        /// @brief スキンのメッシュシェーダーの版を持つか（LoadSkinnedMeshShaderVariant に成功したか）。
        [[nodiscard]] bool HasSkinnedMeshShaderVariant() const { return !m_skinnedMeshShaderCode.empty(); }

        /// @brief 増幅シェーダーの版を持つか（LoadAmplificationShaderVariant に成功したか。DOD-2 の ⑩）。
        [[nodiscard]] bool HasAmplificationShaderVariant() const { return !m_amplificationShaderCode.empty(); }

        /// @brief 頂点シェーダーのバイトコード（PSO の記述に渡す。この Shader より長く持たない）。
        [[nodiscard]] D3D12_SHADER_BYTECODE GetVertexShaderBytecode() const { return { m_vertexShaderCode.data(), m_vertexShaderCode.size() }; }

        /// @brief ピクセルシェーダーのバイトコード（同じ）。
        [[nodiscard]] D3D12_SHADER_BYTECODE GetPixelShaderBytecode() const { return { m_pixelShaderCode.data(), m_pixelShaderCode.size() }; }

        /// @brief 入力レイアウト（PSO の記述に渡す。要素が無ければ NumElements が 0）。
        [[nodiscard]] D3D12_INPUT_LAYOUT_DESC GetInputLayout() const { return { m_inputLayout.empty() ? nullptr : m_inputLayout.data(), static_cast<UINT>(m_inputLayout.size()) }; }

        /// @brief スキンの版の頂点シェーダーのバイトコード（PipelineStateKey::m_isSkinned の PSO の記述に渡す。版が無ければ空）。
        [[nodiscard]] D3D12_SHADER_BYTECODE GetSkinnedVertexShaderBytecode() const { return { m_skinnedVertexShaderCode.data(), m_skinnedVertexShaderCode.size() }; }

        /// @brief スキンの版の入力レイアウト（同じ。版が無ければ NumElements が 0）。
        [[nodiscard]] D3D12_INPUT_LAYOUT_DESC GetSkinnedInputLayout() const {
            return { m_skinnedInputLayout.empty() ? nullptr : m_skinnedInputLayout.data(), static_cast<UINT>(m_skinnedInputLayout.size()) };
        }

        /// @brief レイの影の版のピクセルシェーダーのバイトコード（PipelineStateKey::m_isRayTracedShadow の PSO の記述に渡す。版が無ければ空）。
        [[nodiscard]] D3D12_SHADER_BYTECODE GetRayTracedShadowPixelShaderBytecode() const { return { m_rayTracedShadowPixelShaderCode.data(), m_rayTracedShadowPixelShaderCode.size() }; }

        /// @brief メッシュシェーダーの版のバイトコード（PipelineStateKey::m_isMeshShader の PSO のストリームに渡す。版が無ければ空）。
        [[nodiscard]] D3D12_SHADER_BYTECODE GetMeshShaderBytecode() const { return { m_meshShaderCode.data(), m_meshShaderCode.size() }; }

        /// @brief スキンのメッシュシェーダーの版のバイトコード（PipelineStateKey::m_isMeshShader と m_isSkinned の PSO のストリームに渡す。版が無ければ空）。
        [[nodiscard]] D3D12_SHADER_BYTECODE GetSkinnedMeshShaderBytecode() const { return { m_skinnedMeshShaderCode.data(), m_skinnedMeshShaderCode.size() }; }

        /// @brief 増幅シェーダーの版のバイトコード（PipelineStateKey::m_isMeshShader で m_isSkinned でない PSO のストリームに渡す。版が無ければ空。DOD-2 の ⑩）。
        [[nodiscard]] D3D12_SHADER_BYTECODE GetAmplificationShaderBytecode() const { return { m_amplificationShaderCode.data(), m_amplificationShaderCode.size() }; }

        /// @brief 見た目の色（sRGB の値）で計算するシェーダーか（9e1。標準の Toon と、ShaderDesc::m_isDisplayColorShading の Game のシェーダー）。立っていると、描く部品
        ///        （RenderItemDrawer）が Material のテクスチャ（基本色、トゥーン、スフィアと、9e1b からの PBR の 4 枚）に「見た目の値のまま読む SRV」（Texture::GetDisplaySrvIndex）を置く。
        ///        シェーダーは、cbuffer の線形の色を入口で見た目の色に戻し、出口で線形の値にして書く（ToonPixel.hlsli）。読み直しでは変わらない。
        void SetDisplayColorShading(bool isDisplayColorShading) { m_isDisplayColorShading = isDisplayColorShading; }
        [[nodiscard]] bool IsDisplayColorShading() const { return m_isDisplayColorShading; }

        /// @brief Material の PBR の欄（金属、粗さ、法線マップ、遮蔽、発光の色）を読むシェーダーか（9e1。標準の Pbr と、ShaderDesc::m_isPbrShading の Game のシェーダー）。
        ///        インスペクターは、立っている Material にだけ PBR の欄を出し、LoadModel は、glTF の PBR のテクスチャ（金属と粗さ、法線マップ、遮蔽、発光）を読むかと、発光の写し方をこれで分ける（Game のシェーダーで立て忘れると、glTF の法線マップなどは読まれない）。読み直しでは変わらない。
        void SetPbrShading(bool isPbrShading) { m_isPbrShading = isPbrShading; }
        [[nodiscard]] bool IsPbrShading() const { return m_isPbrShading; }

        /// @brief Material の MToon の欄（陰の色、境目、環境の光の向き）を読むシェーダーか（標準の MToon。LoadModel が、VRM の MToon の値の写し方を分ける。9m4）。
        void SetMToonShading(bool isMToonShading) { m_isMToonShading = isMToonShading; }
        [[nodiscard]] bool IsMToonShading() const { return m_isMToonShading; }

        /// @brief 版（読み込みと、スキンの版・レイの影の版・メッシュシェーダーの版の読み込みに成功するたびに 1 進む。最初は 0。PipelineStateKey::m_shaderVersion に入れる）。
        [[nodiscard]] std::uint32_t GetVersion() const { return m_version; }

        /// @brief 名前（UTF-8。ログ用）。
        [[nodiscard]] const std::string& GetName() const { return m_name; }

        /// @brief 名前（ワイド。PSO の SetName 用）。
        [[nodiscard]] const std::wstring& GetWideName() const { return m_wideName; }

    private:
        std::vector<std::byte> m_vertexShaderCode;
        std::vector<std::byte> m_pixelShaderCode;
        std::vector<D3D12_INPUT_ELEMENT_DESC> m_inputLayout;
        std::vector<std::byte> m_skinnedVertexShaderCode;           ///< スキンの版の頂点シェーダー（空なら版は無い）
        std::vector<D3D12_INPUT_ELEMENT_DESC> m_skinnedInputLayout; ///< スキンの版の入力レイアウト
        std::vector<std::byte> m_rayTracedShadowPixelShaderCode;    ///< レイの影の版のピクセルシェーダー（空なら版は無い）
        bool m_isDisplayColorShading = false;                       ///< 見た目の色で計算するシェーダーか（9e1。読み込みでは変えない）
        bool m_isPbrShading = false;                                ///< Material の PBR の欄を読むシェーダーか（9e1。読み込みでは変えない）
        bool m_isMToonShading = false;                              ///< Material の MToon の欄を読むシェーダーか（9m4）
        std::vector<std::byte> m_meshShaderCode;                    ///< メッシュシェーダーの版（空なら版は無い。7b）
        std::vector<std::byte> m_skinnedMeshShaderCode;             ///< スキンのメッシュシェーダーの版（同じ）
        std::vector<std::byte> m_amplificationShaderCode;           ///< 増幅シェーダーの版（空なら版は無い。DOD-2 の ⑩）
        std::uint32_t m_version = 0;
        std::string m_name;
        std::wstring m_wideName;
    };
} // namespace Engine
