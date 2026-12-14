#pragma once

#include <cstdint>
#include <filesystem>

#include "Engine/Graphics/TextureData.h" // TextureColorSpace（D3D12 の型を含まない）
#include <memory>
#include <utility>

namespace Engine {
    /// @brief 裏読みの 1 件の種類（AssetManager::RequestPreload。8e の ②）。
    enum class AssetRequestKind : std::uint8_t {
        Texture, ///< LoadTexture と同じ物
        Mesh,    ///< LoadMesh と同じ物（形だけ）
        Model,   ///< LoadModel と同じ物の形と、材質が使うテクスチャ（OBJ は .mtl も、glTF は埋め込みの画像も）。Material は作らない（後の LoadModel が主のスレッドで作る）
        Motion,  ///< LoadMotion と同じ物
        Sound,   ///< LoadSound と同じ物
    };

    /// @brief 裏読みの 1 件の頼み。
    struct AssetRequest final {
        AssetRequestKind m_kind = AssetRequestKind::Texture;
        std::filesystem::path m_path;                                      ///< Assets からの相対パス（Load* と同じ決まり）
        TextureColorSpace m_textureColorSpace = kDefaultTextureColorSpace; ///< Texture のときだけ: 色の空間（LoadTexture の 2 つ目の引数と同じ。9e1）
    };

    /// @brief 裏読みの進み具合（PreloadHandle::GetProgress）。
    struct PreloadProgress final {
        std::uint32_t m_completedCount = 0; ///< 済んだ数（失敗した物も、取り消した物も済んだに数える）
        std::uint32_t m_totalCount = 0;     ///< 頼んだ数（1 回の RequestPreload の中で重なった頼みは 1 つ。パスか拡張子が誤った頼みと、初期化の前の頼みは 1 つずつ）

        /// @brief 済んだ割合（0〜1。頼みが 0 なら 1）。
        [[nodiscard]] float GetRatio() const { return m_totalCount == 0 ? 1.0f : static_cast<float>(m_completedCount) / static_cast<float>(m_totalCount); }
    };

    struct PreloadState; // 中身は AssetPreloadTracker.h（帳簿と一緒に Tests12 で試す。主のスレッドだけが触る）

    /// @brief 裏読みの持ち手（AssetManager::RequestPreload が返す。写せる。8e の ②）。
    /// @note  中身は全部の写しが共有する状態で、読み終えた資産（Texture、Mesh、MotionClip、SoundClip）を強く持つ（持ち手がある間は解放されないので、
    ///        後の Load* はキャッシュに当たり、ファイルを読まない）。全部の写しを手放すと、まだ始めていない仕事は次の AssetManager::Update で取り消され、
    ///        読んだ資産で、ほかに使われていない物はそのとき解放される。資産を持つので、Game が持ち手を持つなら、直に持つ Texture と同じく
    ///        IGame::OnFinalize までに手放す（GraphicsDevice の Finalize の後に壊すと、Texture と Mesh の Destroy が壊れたデバイスを触る）。
    ///        主のスレッドからだけ使う（写す、手放すも。口はアサートで確かめる）。空の持ち手（既定で作った物）は、IsValid が false で、IsComplete が true。
    class PreloadHandle final {
    public:
        PreloadHandle() = default;

        /// @brief RequestPreload が作った持ち手か（空でないか）。
        [[nodiscard]] bool IsValid() const { return m_state != nullptr; }

        /// @brief 進み具合（空の持ち手は 0 / 0）。
        [[nodiscard]] PreloadProgress GetProgress() const;

        /// @brief 全部済んだか（失敗した物があっても、済んだら true。空の持ち手は true。取り消した持ち手は true）。
        [[nodiscard]] bool IsComplete() const;

        /// @brief Cancel を呼んだか。
        [[nodiscard]] bool IsCancelled() const;

        /// @brief 失敗として済んだ項目の数（Error は出してある。ファイルが無い・形の誤りは働き手が、パスと拡張子の誤りと初期化の前は RequestPreload が、
        ///        資源にできなかった物は Update の中の Texture::Create / Mesh::Create が出す。Model の材質のテクスチャと、.mtl と glTF の埋め込みの画像の失敗は数えない）。
        [[nodiscard]] std::uint32_t GetFailedCount() const;

        /// @brief 取り消す（全部の写しで同じ状態になる）。まだ始めていない仕事は次の Update で取り消され、持っている資産を手放す。済んだ数は頼んだ数になる
        ///        （待っている側が止まらないように）。何度呼んでもよい。
        /// @note  SceneManager::Request に渡した持ち手を取り消しても、切り替えは止まらない（済んだに数えるので次のフレームで切り替わり、次の Scene の OnLoad が
        ///        同期で読む）。切り替えをやめるには、別の RequestScene で置き換える。
        void Cancel();

    private:
        friend class AssetManager;
        explicit PreloadHandle(std::shared_ptr<PreloadState> state) : m_state(std::move(state)) {}

        std::shared_ptr<PreloadState> m_state;
    };
} // namespace Engine
