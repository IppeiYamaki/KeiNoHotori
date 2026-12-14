#pragma once

namespace Engine {
    class RenderQueue;

    /// @brief 描画の要求を積む Component のインターフェース。Component と一緒に継承する
    ///        （例: class MeshRenderer final : public Component, public IRenderable）。
    /// @note  積めるのは RenderQueue が受け取る RenderItem、ParticleItem、SpriteItem だけ。描画命令は出さない（CPP-VOC-006）。
    ///        新しい種類の描画が要るときは、先に Render/ にパスと Item を足す。
    class IRenderable {
    public:
        virtual ~IRenderable() = default;

        /// @brief このフレームの描画の要求を queue に積む。
        virtual void Submit(RenderQueue& queue) const = 0;

    protected:
        IRenderable() = default;
        IRenderable(const IRenderable&) = default;
        IRenderable& operator=(const IRenderable&) = default;
    };
} // namespace Engine
