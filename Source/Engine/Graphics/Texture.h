#pragma once

#include <cstdint>
#include <optional>
#include <span>

#include <wrl/client.h>

#include "Engine/Graphics/TextureData.h" // TextureColorSpace（D3D12 の型を含まない）

// <d3d12.h> を含まない（Scene の MeshRenderer.cpp と UiImage.cpp、Resources の AssetManager.cpp と Font.cpp が include するため。FW12-ARC-002。Mesh.h と同じ形）
struct ID3D12Resource;

namespace Engine {
    class GraphicsDevice;
    struct GpuDescriptor;

    /// @brief テクスチャの画素の形式（Texture::GetFormat）。
    enum class TextureFormat : std::uint8_t {
        Rgba8, ///< R8G8B8A8（Create で作る絵と、CreateWritableRgba8 で作る、後から範囲を書くテクスチャ（地形の層の重みと重ね表示。9e2n）。色の空間が Data なら
               ///< UNORM、Color なら資源は TYPELESS で、SRV は UNORM_SRGB と UNORM。9e1）
        R8,    ///< R8_UNORM（CreateWritableR8 で作る、後から範囲を書くテクスチャ。字のアトラス。シェーダーで読むと (r, 0, 0, 1)）
    };

    /// @brief シェーダーから読む 2D のテクスチャ（R8G8B8A8_UNORM の絵か、字のアトラスの R8_UNORM）。既定のヒープの資源と、シェーダーから見えるヒープの枡（SRV）1 つを持つ。
    /// @note  D3D11 では資源と SRV（COM オブジェクト）を持ち、描くときに SRV をスロットに置いた。D3D12 では、SRV は GraphicsDevice の GpuDescriptorHeap の固定の枡 1 つで、
    ///        描く側（RenderItemDrawer）は枡の番号（GetSrvIndex）を b9 のテクスチャの番号のルート定数に置く。画素は、アップロードヒープのステージングに行の間隔をそろえて書き、
    ///        既定のヒープへ写しのキューの CopyTextureRegion で写し（COMMON で作り、写しのリストで COPY_DEST → COMMON へ戻す）、直接のリストの COMMON → 読める状態（PIXEL_SHADER_RESOURCE |
    ///        NON_PIXEL_SHADER_RESOURCE。画素シェーダーと計算シェーダーの両方）のバリアで読める状態にする（ResourceUploader。読み込み時に 1 回待つ。7d の ④）。
    ///        ミップは CPU で作る（箱フィルタ）。手放すときは、資源を遅延解放の列に、枡を FreeDescriptorLater に渡す（GPU が使い終わってから）。
    ///        中身の無い Texture（Create の前か失敗）は、描く側が無いときと同じに扱う（IsCreated が false、GetSrvGpuPointer が 0。描く側は 1×1 の白の番号を置く）。
    ///        ファイルからは AssetManager::LoadTexture で読む（読む部分は ImageLoader）。R8 のテクスチャを UiImage に付けると、赤く出る（G と B が 0 で読まれる）。
    ///        色の空間（9e1）: Color の RGBA8 の絵は、資源を R8G8B8A8_TYPELESS で作り、枡を 2 つ持つ。GetSrvIndex は場面の物が読む SRV（UNORM_SRGB。読むと線形の値。
    ///        補間とミップも光の量で行われる）、GetDisplaySrvIndex は見た目の値のまま読む SRV（UNORM。見た目の色で計算するシェーダー（Toon）、UI、ImGui）。
    ///        Data の絵と R8 は、UNORM の枡 1 つで、2 つの口は同じ枡を返す。
    class Texture final {
    public:
        Texture();  // ComPtr を前方宣言の型のまま持つので、.cpp で定義する（= default だと、Texture を作る .cpp で型の中身が要る。Mesh と同じ）
        ~Texture(); // 同じ理由で .cpp で定義する。Destroy を呼ぶ（CPP-OWN-004）
        Texture(const Texture&) = delete;
        Texture& operator=(const Texture&) = delete;

        /// @brief RGBA8 の画素から作る（既定のヒープ。ミップは CPU で作って全部の段を写す）。作成済みなら作り直す。
        /// @param device             デバイス（借用。Destroy で遅延解放に渡すために覚える）
        /// @param width              幅（1〜16384）
        /// @param height             高さ（1〜16384）
        /// @param rgba8Pixels        RGBA の順に 1 画素 4 バイト。上の行から、行の間に隙間なし（width × height × 4 バイト）
        /// @param shouldGenerateMips true なら 1×1 までのミップを CPU で作る（2×2 の箱フィルタ。辺が奇数なら端を詰める。BuildRgba8MipLevels）。false なら 1 段だけ
        /// @param name               資源の名前（SetName。RenderDoc で見分ける用。借用）
        /// @param colorSpace         色の空間（ミップの平均の仕方と、資源と SRV の形式。9e1）
        /// @return 成功したら true（失敗したら Error を出し、中身の無い状態で false。CPP-ERR-003）
        /// @note  成功したら、画素のアルファを 1 回だけ見て、HasTransparentPixels の答えを覚える（255 でない画素を見つけたら止める）。
        ///        読み込み時に使う（ResourceUploader が写し終わるまで 1 回待つ。呼ぶ側が束を開いていれば、それに乗る。AssetManager のファイルの読み込みは、
        ///        8e の ① から下の TextureData の版を使う）。
        ///        フレームの中で呼ぶと、そのフレームが止まる（GraphicsDevice が Warn を出す）。
        [[nodiscard]] bool Create(GraphicsDevice& device, std::uint32_t width, std::uint32_t height, std::span<const std::uint8_t> rgba8Pixels, bool shouldGenerateMips,
            const wchar_t* name = L"Texture", TextureColorSpace colorSpace = TextureColorSpace::Data);

        /// @brief CPU で作り終えた中身（TryPrepareTextureData の TextureData。ミップの全部の段と透ける画素の印）から作る（GPU の段。8e の ①）。作成済みなら作り直す。
        /// @param device デバイス（借用。上の Create と同じ）
        /// @param data   中身（借用。写し終わるまで読む。ResourceUploader の staging に書くのはこの中なので、呼ぶ側が束を開いていても、戻った後に手放してよい）
        /// @param name   資源の名前（SetName。借用）
        /// @return 成功したら true（大きさか段の並びが合わなければ Error を出し、中身の無い状態で false。作れないときは上の Create と同じ）
        /// @note  ミップと透ける画素の印は作らない（data の物を使う）。色の空間は data.m_colorSpace。読み込み時に使う（上の Create と同じく、写し終わるまで 1 回待つか、呼ぶ側の束に乗る）。
        [[nodiscard]] bool Create(GraphicsDevice& device, const TextureData& data, const wchar_t* name = L"Texture");

        /// @brief 後から範囲を書く R8_UNORM のテクスチャを作る（字のアトラス。初めの画素は全部 0。ミップなし）。作成済みなら作り直す。
        /// @param name 資源の名前（SetName。借用）
        /// @return 成功したら true（失敗したら Error を出し、中身の無い状態で false。CPP-ERR-003）
        [[nodiscard]] bool CreateWritableR8(GraphicsDevice& device, std::uint32_t width, std::uint32_t height, const wchar_t* name = L"WritableR8Texture");

        /// @brief CreateWritableR8 で作ったテクスチャの、四角の範囲の画素を書く（D3D11 の UpdateSubresource の代わり）。
        /// @param device デバイス（Create に渡した物と同じ）
        /// @param x      範囲の左（画素）
        /// @param y      範囲の上（画素）
        /// @param width  範囲の幅（1 以上）
        /// @param height 範囲の高さ（1 以上）
        /// @param pixels 1 画素 1 バイト。上の行から、行の間に隙間なし（width × height バイト）
        /// @return 書いたら true。作っていない、CreateWritableR8 で作っていない、範囲が空かテクスチャの外、画素の数が合わないときは、
        ///         アサートして false（何も書かない）。リングか staging を取れないときは Error（リングか ResourceUploader が出す）を出して false
        /// @note  フレームの中（GraphicsDevice::IsFrameOpen）なら、UploadRing の区画に行の間隔をそろえて書き、主の今の束のコマンドリストに
        ///        読める状態 → COPY_DEST、CopyTextureRegion、COPY_DEST → 読める状態を積む（待たない。1 フレームの区画に入る大きさまで）。
        ///        このテクスチャを読む Draw より前に書く（SpritePass の Draw の頭か、Update。コマンドリストの順で、写しとバリアが Draw の前に入る）。
        ///        フレームの外なら、ResourceUploader の staging に書いて同じ命令を積み、写し終わるまで待つ
        ///        （字のアトラスは字が増えたときだけなので、待ちは少ない）。
        bool WriteR8Region(GraphicsDevice& device, std::uint32_t x, std::uint32_t y, std::uint32_t width, std::uint32_t height, std::span<const std::uint8_t> pixels);

        /// @brief 後から範囲を書く R8G8B8A8 のテクスチャを作る（地形の層の重みと重ね表示。ミップなし。9e2n）。作成済みなら作り直す。
        /// @param rgba8Pixels 初めの画素（RGBA の順に 1 画素 4 バイト。上の行から、行の間に隙間なし。width × height × 4 バイト。空なら全部 0）
        /// @param colorSpace  色の空間（Color なら、場面の物が読む SRV は sRGB の形式で、読むと線形の値。Data なら UNORM のまま。Create と同じ）
        /// @param name        資源の名前（SetName。借用）
        /// @return 成功したら true（失敗したら Error を出し、中身の無い状態で false。CPP-ERR-003）
        /// @note  読み込み時に使う（Create と同じく、写し終わるまで 1 回待つか、呼ぶ側の束に乗る）。
        [[nodiscard]] bool CreateWritableRgba8(GraphicsDevice& device, std::uint32_t width, std::uint32_t height, std::span<const std::uint8_t> rgba8Pixels, TextureColorSpace colorSpace,
            const wchar_t* name = L"WritableRgba8Texture");

        /// @brief CreateWritableRgba8 で作ったテクスチャの、四角の範囲の画素を書く（範囲と、フレームの中と外の決まりは WriteR8Region と同じ）。
        /// @param rgba8Pixels RGBA の順に 1 画素 4 バイト。上の行から、行の間に隙間なし（width × height × 4 バイト）
        /// @return 書いたら true（WriteR8Region と同じ。CreateWritableRgba8 で作っていないテクスチャは、アサートして false）
        bool WriteRgba8Region(GraphicsDevice& device, std::uint32_t x, std::uint32_t y, std::uint32_t width, std::uint32_t height, std::span<const std::uint8_t> rgba8Pixels);

        /// @brief 手放す（資源は遅延解放の列へ、枡は FreeDescriptorLater へ）。何度呼んでもよい。
        void Destroy();

        /// @brief 中身があるか（Create か CreateWritableR8 に成功した後）。
        [[nodiscard]] bool IsCreated() const { return m_srvGpuPointer != 0; }

        /// @brief 場面の物が読む SRV の枡の GPU のハンドルの値（D3D12_GPU_DESCRIPTOR_HANDLE::ptr）。中身が無ければ 0。
        /// @note  D3D12 の型をこのヘッダーに出さないために、値（std::uint64_t）で返す。ImGui に絵を出すときは、見た目の値の GetDisplaySrvGpuPointer を渡す
        ///        （Color の絵は、こちらを渡すと線形の値が 8 ビットの出力に入って暗く出る。9e1）。
        [[nodiscard]] std::uint64_t GetSrvGpuPointer() const { return m_srvGpuPointer; }

        /// @brief 場面の物が読む SRV の枡の番号（GpuDescriptorHeap の中の番号。描く側が b9 のテクスチャの番号のルート定数に置き、シェーダーが ResourceDescriptorHeap[番号] で引く）。
        ///        Color の絵は sRGB の形式（読むと線形の値）。中身が無いときの値に意味は無い（IsCreated を確かめてから使う）。
        [[nodiscard]] std::uint32_t GetSrvIndex() const { return m_srvIndex; }

        /// @brief 見た目の値のまま読む SRV の枡の番号（Color の絵は UNORM の 2 つ目の枡。Data の絵と R8 は GetSrvIndex と同じ。9e1）。
        ///        見た目の色で計算するシェーダー（Toon）と UI が読む。
        [[nodiscard]] std::uint32_t GetDisplaySrvIndex() const { return m_displaySrvIndex; }

        /// @brief 見た目の値のまま読む SRV の枡の GPU のハンドルの値（ImGui の ImTextureID に渡す。中身が無ければ 0。9e1）。
        [[nodiscard]] std::uint64_t GetDisplaySrvGpuPointer() const { return m_displaySrvGpuPointer; }

        /// @brief 色の空間（Create で決めた物。Create の前と R8 は Data。9e1）。
        [[nodiscard]] TextureColorSpace GetColorSpace() const { return m_colorSpace; }

        [[nodiscard]] std::uint32_t GetWidth() const { return m_width; }   ///< Create の前は 0
        [[nodiscard]] std::uint32_t GetHeight() const { return m_height; } ///< Create の前は 0
        [[nodiscard]] std::uint32_t GetMipLevels() const { return m_mipLevels; }
        [[nodiscard]] TextureFormat GetFormat() const { return m_format; }

        /// @brief A が 255 でない画素が 1 つでもあったか（Create が画素を 1 回見て覚える。LoadModel が AlphaMode を選ぶのに使う）。Create の前と失敗の後は false。
        [[nodiscard]] bool HasTransparentPixels() const { return m_hasTransparentPixels; }

    private:
        /// @brief Create の終わりに、見た目の値の SRV の枡を覚える（色の絵は 2 つ目の枡、ほかは 1 つ目の枡と同じ値。1 つ目の枡を覚えた後に呼ぶ。9e1）。
        void AdoptDisplayDescriptor(const std::optional<GpuDescriptor>& displayDescriptor);

        /// @brief 書けるテクスチャの 0 段の四角の範囲に、画素を書く（WriteR8Region と WriteRgba8Region の本体。形式と 1 画素のバイト数は m_format から決める。
        ///        呼ぶ側が、書けるテクスチャであることを確かめてから呼ぶ）。
        bool WriteRegion(GraphicsDevice& device, std::uint32_t x, std::uint32_t y, std::uint32_t width, std::uint32_t height, std::span<const std::uint8_t> pixels);

        GraphicsDevice* m_device = nullptr;               ///< 借用（Destroy で遅延解放に渡す。Create で覚え、Destroy で忘れる）
        Microsoft::WRL::ComPtr<ID3D12Resource> m_resource; ///< 既定のヒープのテクスチャ
        std::uint64_t m_srvCpuPointer = 0;                 ///< SRV の枡の CPU のハンドルの値（FreeDescriptorLater に渡すために覚える）
        std::uint64_t m_srvGpuPointer = 0;                 ///< SRV の枡の GPU のハンドルの値（0 なら枡を持たない = 中身が無い）
        std::uint32_t m_srvIndex = 0;                      ///< SRV の枡の番号
        std::uint64_t m_displaySrvCpuPointer = 0;          ///< 見た目の値の SRV の枡の CPU のハンドルの値（Color の絵だけ。ほかは 0 で、手放すのは 1 つ目の枡だけ。9e1）
        std::uint64_t m_displaySrvGpuPointer = 0;          ///< 見た目の値の SRV の枡の GPU のハンドルの値（Color でない絵は m_srvGpuPointer と同じ）
        std::uint32_t m_displaySrvIndex = 0;               ///< 見た目の値の SRV の枡の番号（Color でない絵は m_srvIndex と同じ）
        std::uint32_t m_width = 0;
        std::uint32_t m_height = 0;
        std::uint32_t m_mipLevels = 0;
        bool m_hasTransparentPixels = false;                      ///< Destroy で false に戻す
        TextureFormat m_format = TextureFormat::Rgba8;            ///< Destroy で Rgba8 に戻す
        bool m_isWritable = false;                                ///< CreateWritableR8 か CreateWritableRgba8 で作ったか（範囲を書けるか）。Destroy で false に戻す
        TextureColorSpace m_colorSpace = TextureColorSpace::Data; ///< Destroy で Data に戻す（9e1）
    };
} // namespace Engine
