#pragma once

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <wrl/client.h>

#include "Engine/Utility/Math/Vector3.h"

// <d3d12.h> を含まない（Scene の MeshRenderer.cpp が include するため。FW12-ARC-002。Texture.h と同じ形）
struct ID3D12GraphicsCommandList;
struct ID3D12Resource;

namespace Engine {
    class GraphicsDevice;
    class MeshletResources;
    class MeshRaytracingResources;
    class ModelBodyColliders;
    class ModelMorphs;
    class ModelPhysics;
    class ModelSkeleton;
    class ModelSpringBones;
    struct MeshletData;
    struct PreparedMeshData;
    struct VertexOutlineNormal;
    struct VertexPositionNormalTexture;
    struct VertexSkinWeights;
    struct VertexVegetationWind;

    /// @brief インデックスの範囲（1 つの Material で描く所）。
    struct SubMesh {
        std::string m_name;             ///< 材質の名前（OBJ の usemtl（UTF-8 のバイトのまま）か、PMX の材質の日本語の名前（UTF-8）か、glTF の材質の name（UTF-8 のバイトのまま）か、FBX の Material の名前（UTF-8）。無ければ空）。LoadModel とインスペクターが使う
        std::uint32_t m_startIndex = 0; ///< 最初のインデックスの位置
        std::uint32_t m_indexCount = 0; ///< インデックスの数（3 の倍数。0 なら描かない）
    };

    /// @brief 形を読んだファイルの形式（資産の窓に出す。9m7）。
    enum class MeshFileFormat : std::uint8_t {
        Unknown, ///< ファイルから読んでいない Mesh（コードで作った物など）
        Obj,     ///< .obj
        Pmx,     ///< .pmx
        Gltf,    ///< .gltf、.glb（VRM の拡張なし）
        Fbx,     ///< .fbx
        Vrm0,    ///< VRM 0.x（extensions.VRM のあるファイル）
        Vrm1,    ///< VRM 1.0（extensions.VRMC_vrm のあるファイル。0.x の拡張もあれば 1.0 を読む。9m8a）
    };

    /// @brief 形を読んだファイルの情報（形式と、VRM の meta の題名・作者・ライセンス。文字はファイルの UTF-8 のバイトのまま。9m7）。
    struct MeshFileInfo final {
        MeshFileFormat m_format = MeshFileFormat::Unknown;
        std::string m_title;       ///< VRM の meta の title（無ければ空）
        std::string m_author;      ///< VRM の meta の author（無ければ空）
        std::string m_licenseName; ///< VRM の meta の licenseName（無ければ空）
    };

    /// @brief 頂点バッファとインデックスバッファの組と、インデックスを分けたサブメッシュの表。
    /// @note  頂点は VertexPositionNormalTexture、インデックスは 32 ビットだけ。ファイルからは AssetManager::LoadMesh で読む。
    ///        バッファは既定のヒープに置き、Create のときに GraphicsDevice の ResourceUploader でアップロードヒープから 1 回写す（D3D11 の IMMUTABLE の代わり）。
    ///        Destroy は、GPU がまだ読んでいるかもしれないので、バッファを GraphicsDevice::ReleaseLater（遅延解放の列）に渡す（Release は、そのフレームの
    ///        フェンスが進んでから）。
    ///        頂点バッファは 1 本で、全部のサブメッシュが使う（サブメッシュは頂点の開始を持たない）。
    ///        頂点ごとの輪郭線の倍率（PMX の頂点のエッジ倍率）は、無くてもよい 2 本目の頂点バッファに持つ（OutlinePass だけが
    ///        BindOutlineScales で置く。Bind はスロット 0 だけを置く）。
    ///        頂点のスキンの重み（PMX と FBX の骨の番号と重み）も、無くてもよい 3 本目の頂点バッファに持ち、その番号が指す骨の表
    ///        （ModelSkeleton。Animator と共有する）も一緒に持つ（スキンの要求を描くパスが、SkinnedDrawBindings::BindSkinWeights を通して置く。D3D12 では外さない）。
    ///        モーフの表（ModelMorphs。PMX の頂点、材質、グループのモーフ。共有する資産）は、骨の表を持つ Mesh だけが持つ（モーフは、スキンする物にだけ当てる）。
    ///        剛体とジョイントの表（ModelPhysics。PMX の剛体とジョイント。共有する資産）も、骨の表を持つ Mesh だけが持つ（剛体は骨に付いて動き、骨を動かす）。
    ///        Mesh は物理の表を持つだけで、物理を刻まない。
    ///        頂点モーフの差分は物ごとなので Mesh は持たない（Animator の MorphOffsetStream。スキンの要求を描くパスの SkinnedDrawBindings が、
    ///        スロット 3（MorphOffsetStream::kMorphOffsetSlot）に置く。スロット 0〜2 と 4 は Mesh が置く）。
    ///        輪郭線の殻を押し出す向きと太さの倍率（同じ位置の頂点の法線を平均した物。BuildOutlineNormals）は、どの Mesh も 4 本目の頂点バッファに持つ
    ///        （Create が頂点から作る。PreparedMeshData の版は、TryPrepareMeshData が作った物を受ける。OutlinePass だけが BindOutlineNormals でスロット 4 に置き、Material::IsOutlineAveragedNormalsEnabled の
    ///        Material の輪郭線だけが使う）。頂点ごとに 16 バイト。
    ///        ローカルの境界の箱（軸にそろった箱。休みの姿勢の頂点の位置の最小と最大）を、Create のときに 1 回だけ取って持つ（PreparedMeshData の版は受け取る）
    ///        （GetLocalBoundsMin / GetLocalBoundsMax。SceneViewCameraController::Frame が選んだ物へ寄るときと、RenderSystem の視錐台のカリング（DOD-2a の ①。スキンの物には使わない）が使う。描く順には使わない）。
    ///        メッシュシェーダーの物（MeshletResources。メッシュレットのバッファと、頂点などの生の SRV の枡。7b）は、メッシュシェーダーのある GPU でだけ Create が作る
    ///        （Material によらず全部の Mesh に。使うかは Material の輪郭線の技法で決まる）。無い GPU では持たない（FindMeshletResources が nullptr）。
    class Mesh final {
    public:
        /// @brief 輪郭線の倍率を置く頂点バッファのスロット（Outline の入力レイアウトの InputSlot。スロット 0 は頂点）。
        static constexpr std::uint32_t kOutlineScaleSlot = 1;

        /// @brief スキンの重みを置く頂点バッファのスロット（スキンの版のシェーダーの入力レイアウトの InputSlot。次のスロット 3 は、
        ///        物ごとの頂点モーフの差分（MorphOffsetStream::kMorphOffsetSlot））。
        static constexpr std::uint32_t kSkinWeightSlot = 2;

        /// @brief 輪郭線の平均した法線（VertexOutlineNormal）を置く頂点バッファのスロット（Outline の入力レイアウトの InputSlot。スロット 3 は
        ///        頂点モーフの差分なので、その次）。
        static constexpr std::uint32_t kOutlineNormalSlot = 4;

        /// @brief 草木の木の風の重み（VertexVegetationWind）を置く頂点バッファのスロット（標準の VegetationTree の入力レイアウト kVegetationTreeInputLayout の
        ///        InputSlot。9e2n の b③ の風）。
        static constexpr std::uint32_t kVegetationWindSlot = 5;

        Mesh();  // ComPtr を前方宣言の型のまま持つので、.cpp で定義する（= default だと、Mesh を作る .cpp で型の中身が要る）
        ~Mesh(); // 同じ理由で .cpp で定義する。Destroy を呼ぶ（CPP-OWN-004）
        Mesh(const Mesh&) = delete;
        Mesh& operator=(const Mesh&) = delete;

        /// @brief 頂点とインデックスからバッファを作る。全体を 1 つのサブメッシュ（名前は空）にする。作成済みなら作り直す。
        ///        頂点の位置から、ローカルの境界の箱も取り、輪郭線の平均した法線の頂点バッファも作る（BuildOutlineNormals。どの Create も、
        ///        バッファは CreateBuffers で作る）。
        /// @param device デバイス（借用。Destroy で遅延解放に渡すために覚える。device より先に Destroy する）
        /// @return 成功したら true（頂点かインデックスが空か、インデックスの数が 3 の倍数でなければ Error を出して false。サブメッシュの表を渡す Create と同じ）
        [[nodiscard]] bool Create(GraphicsDevice& device, std::span<const VertexPositionNormalTexture> vertices, std::span<const std::uint32_t> indices);

        /// @brief サブメッシュの表も渡して作る（輪郭線の倍率は持たない）。作成済みなら作り直す。
        /// @param subMeshes サブメッシュの表（番号の順。数が 0 のものも入れてよい）
        /// @return 表が空か、範囲がインデックスの外か、数が 3 の倍数でなければ Error を出して false
        [[nodiscard]] bool Create(GraphicsDevice& device, std::span<const VertexPositionNormalTexture> vertices, std::span<const std::uint32_t> indices, std::span<const SubMesh> subMeshes);

        /// @brief 形と、頂点ごとの輪郭線の倍率を作る（倍率が空なら、4 引数の Create と同じ）。作成済みなら作り直す。
        /// @param outlineScales 頂点ごとの輪郭線の倍率（頂点と同じ数と順。0 以上の有限の値にする（Mesh は値を確かめない。PmxParser の値は、
        ///                      有限でない値と負の値を 0 にしてある）。OutlineVS が太さに掛ける。0 の頂点は押し出さない）
        /// @return 4 引数の Create の誤りに加えて、倍率の数が頂点の数と違えば Error を出して false
        [[nodiscard]] bool Create(GraphicsDevice& device, std::span<const VertexPositionNormalTexture> vertices, std::span<const std::uint32_t> indices, std::span<const SubMesh> subMeshes, std::span<const float> outlineScales);

        /// @brief 形、輪郭線の倍率、スキンの重みと骨の表を作る（重みが空で骨の表が nullptr なら、5 引数の Create と同じ）。作成済みなら作り直す。
        /// @param skinWeights 頂点のスキンの重み（頂点と同じ数と順。骨の番号は skeleton の番号）
        /// @param skeleton    重みの番号が指す骨の表（共有する資産。FindSkeleton で返す）
        /// @return 5 引数の Create の誤りに加えて、重みと骨の表の片方だけがあるか、重みの数が頂点の数と違うか、骨の番号が骨の数以上なら
        ///         Error を出して false
        [[nodiscard]] bool Create(GraphicsDevice& device, std::span<const VertexPositionNormalTexture> vertices, std::span<const std::uint32_t> indices, std::span<const SubMesh> subMeshes,
            std::span<const float> outlineScales, std::span<const VertexSkinWeights> skinWeights, std::shared_ptr<const ModelSkeleton> skeleton);

        /// @brief 形、輪郭線の倍率、スキンの重みと骨の表、モーフの表を作る（モーフの表が nullptr なら、7 引数の Create と同じ）。作成済みなら作り直す。
        /// @param morphs モーフの表（共有する資産。FindMorphs で返す。頂点モーフの番号は頂点の番号、材質モーフの番号はサブメッシュの番号）
        /// @return 7 引数の Create の誤りに加えて、モーフの表があって骨の表が無いか、表を読んだモデルの頂点の数か材質の数が、
        ///         頂点の数かサブメッシュの数と違えば Error を出して false
        [[nodiscard]] bool Create(GraphicsDevice& device, std::span<const VertexPositionNormalTexture> vertices, std::span<const std::uint32_t> indices, std::span<const SubMesh> subMeshes,
            std::span<const float> outlineScales, std::span<const VertexSkinWeights> skinWeights, std::shared_ptr<const ModelSkeleton> skeleton,
            std::shared_ptr<const ModelMorphs> morphs);

        /// @brief 形、輪郭線の倍率、スキンの重みと骨の表、モーフの表、物理の表を作る（物理の表が nullptr なら、8 引数の Create と同じ）。作成済みなら作り直す。
        /// @param physics 剛体とジョイントの表（共有する資産。FindPhysics で返す。剛体の骨の番号は skeleton の番号）
        /// @return 8 引数の Create の誤りに加えて、物理の表があって骨の表が無いか、表を作ったときの骨の数が骨の表の骨の数と違えば Error を出して false
        [[nodiscard]] bool Create(GraphicsDevice& device, std::span<const VertexPositionNormalTexture> vertices, std::span<const std::uint32_t> indices, std::span<const SubMesh> subMeshes,
            std::span<const float> outlineScales, std::span<const VertexSkinWeights> skinWeights, std::shared_ptr<const ModelSkeleton> skeleton,
            std::shared_ptr<const ModelMorphs> morphs, std::shared_ptr<const ModelPhysics> physics);

        /// @brief CPU で作り終えた中身（TryPrepareMeshData の PreparedMeshData。確かめた材料、輪郭線の平均した法線、メッシュレット、境界の箱）から作る（GPU の段。8e の ①）。
        ///        作成済みなら作り直す。
        /// @param device デバイス（借用。上の Create と同じ）
        /// @param data   中身（受け取る。サブメッシュの表と、骨・モーフ・物理・揺れものの表と、ファイルの情報は Mesh に移す。頂点などは写した後に手放してよい。大きな値なので && で受け、
        ///               写しを型で防ぐ。8e のレビュー C7）
        /// @return 成功したら true（頂点かインデックスが空、サブメッシュの表が空、サブメッシュの範囲がインデックスの外か 3 の倍数でない、輪郭線の法線・倍率・重みの数が
        ///         頂点の数と違う、重みと骨の表の片方だけ、メッシュレットの範囲の数がサブメッシュの数と違うか範囲がメッシュレットの外なら、Error を出して false。
        ///         作れないときは上の Create と同じ）
        /// @note  確かめ（上の数と範囲だけ。骨の番号の全頂点は TryPrepareMeshData が見る）のほかの、法線・メッシュレット・境界の計算はしない（data の物を使う）。
        ///        メッシュシェーダーのある GPU で、data にメッシュレットが無ければ、
        ///        ここで作る（頼んだときの能力と違うときのため）。無い GPU では data のメッシュレットを使わない。
        [[nodiscard]] bool Create(GraphicsDevice& device, PreparedMeshData&& data);

        /// @brief バッファ（輪郭線の平均した法線のバッファも）を遅延解放の列に渡して手放す（頂点とインデックスの数も 0 に戻し、サブメッシュの表も空にし、
        ///        骨の表、モーフの表、物理の表も手放し、境界の箱も 0 に戻す）。何度呼んでもよい。
        void Destroy();

        /// @brief コマンドリストに頂点バッファ（スロット 0）、インデックスバッファ、トポロジーを設定する。
        void Bind(ID3D12GraphicsCommandList* commandList) const;

        /// @brief スロット 1（kOutlineScaleSlot）に輪郭線の倍率を置く（OutlinePass が使う）。
        /// @param fallbackOnesGpuAddress 倍率を持たない Mesh で代わりに置く、1.0 の float 1 つのバッファの GPU の番地（借用。ストライド 0 で置き、全部の頂点が同じ 1.0 を読む）
        /// @note  倍率を持つ Mesh は、自分のバッファをストライド 4 で置く。
        void BindOutlineScales(ID3D12GraphicsCommandList* commandList, std::uint64_t fallbackOnesGpuAddress) const;

        /// @brief スロット 4（kOutlineNormalSlot）に輪郭線の平均した法線を、ストライド 16 で置く（OutlinePass が使う。どの Mesh も持つ）。
        void BindOutlineNormals(ID3D12GraphicsCommandList* commandList) const;

        /// @brief スロット 2（kSkinWeightSlot）にスキンの重みを、ストライド 24 で置く（スキンの要求を描くパスが、SkinnedDrawBindings::BindSkinWeights を通して使う）。
        ///        重みを持たない Mesh では何もしない。
        void BindSkinWeights(ID3D12GraphicsCommandList* commandList) const;

        /// @brief 作った Mesh に、草木の木の風の重みの流れを足す（作り直す。9e2n の b③ の風。CreateVegetationTreeMesh が呼ぶ）。
        /// @param device デバイス（借用。Create と同じ物）
        /// @param wind   頂点と同じ数と順の重み（借用。写し終わるまで読む）
        /// @return 成功したら true（Create の前か、数が頂点の数と違えば Error を出して false。前の流れは手放す）
        /// @note  読み込み時に使う（ResourceUploader が写し終わるまで 1 回待つ。呼ぶ側が束を開いていれば、それに乗る）。
        [[nodiscard]] bool CreateVegetationWind(GraphicsDevice& device, std::span<const VertexVegetationWind> wind);

        /// @brief 草木の木の風の重みの流れを持つか（持つ Mesh だけを、草木は標準の VegetationTree で描く）。
        [[nodiscard]] bool HasVegetationWind() const { return m_vegetationWindBuffer != nullptr; }

        /// @brief スロット 5（kVegetationWindSlot）に草木の木の風の重みを、ストライド 24 で置く（VegetationPass が使う）。持たない Mesh では何もしない。
        void BindVegetationWind(ID3D12GraphicsCommandList* commandList) const;

        [[nodiscard]] std::uint32_t GetVertexCount() const { return m_vertexCount; } ///< Create の前は 0
        [[nodiscard]] std::uint32_t GetIndexCount() const { return m_indexCount; }

        /// @brief サブメッシュの表（Create の前と Destroy の後は空）。
        [[nodiscard]] std::span<const SubMesh> GetSubMeshes() const { return m_subMeshes; }

        /// @brief 頂点バッファとインデックスバッファ（借用。保持し続けない。Create の前と Destroy の後は nullptr。BLAS の入力と生の SRV に使う。7c）。
        [[nodiscard]] ID3D12Resource* GetVertexBuffer() const { return m_vertexBuffer.Get(); }
        [[nodiscard]] ID3D12Resource* GetIndexBuffer() const { return m_indexBuffer.Get(); }

        /// @brief スキンの重みのバッファ（借用。重みを持たない Mesh は nullptr。スキンの物の位置を計算シェーダーで作るときに読む。7c）。
        [[nodiscard]] ID3D12Resource* GetSkinWeightBuffer() const { return m_skinWeightBuffer.Get(); }

        /// @brief 輪郭線の倍率のバッファ（借用。倍率を持たない Mesh は nullptr）と、輪郭線の平均した法線のバッファ（借用。どの Mesh も持つ。Create の前と Destroy の後は nullptr）。
        [[nodiscard]] ID3D12Resource* GetOutlineScaleBuffer() const { return m_outlineScaleBuffer.Get(); }
        [[nodiscard]] ID3D12Resource* GetOutlineNormalBuffer() const { return m_outlineNormalBuffer.Get(); }

        /// @brief メッシュシェーダーの物（メッシュレットのバッファと生の SRV の枡。7b。借用）。メッシュシェーダーの無い GPU と、三角形の無い Mesh と、Create の前と
        ///        Destroy の後は nullptr（CPP-VOC-015 の Find）。OutlinePass が、Material の技法が MeshShader の要求で使う。
        [[nodiscard]] const MeshletResources* FindMeshletResources() const { return m_meshletResources.get(); }

        /// @brief レイトレーシングの物（BLAS と生の SRV。7c）。初めて呼ばれたときに空の物を作って返す（中身は RaytracingScene が Build で作る）。
        ///        描く要求は const の Mesh を指すので、作った物の覚えとして持つ（mutable）。Destroy と Create で手放す。
        [[nodiscard]] MeshRaytracingResources& GetRaytracingResources() const;

        /// @brief スキンの重みの番号が指す骨の表（重みを持たない Mesh と、Create の前と Destroy の後は空の shared_ptr。CPP-VOC-015 の Find）。
        [[nodiscard]] const std::shared_ptr<const ModelSkeleton>& FindSkeleton() const { return m_skeleton; }

        /// @brief モーフの表（モーフの無い Mesh と、Create の前と Destroy の後は空の shared_ptr。CPP-VOC-015 の Find）。
        [[nodiscard]] const std::shared_ptr<const ModelMorphs>& FindMorphs() const { return m_morphs; }

        /// @brief 剛体とジョイントの表（剛体の無い Mesh と、Create の前と Destroy の後は空の shared_ptr。CPP-VOC-015 の Find）。
        [[nodiscard]] const std::shared_ptr<const ModelPhysics>& FindPhysics() const { return m_physics; }

        /// @brief 揺れものの表（VRM の SpringBone。9m3。揺れものの無い Mesh と、Create の前と Destroy の後は空の shared_ptr。CPP-VOC-015 の Find）。
        [[nodiscard]] const std::shared_ptr<const ModelSpringBones>& FindSpringBones() const { return m_springBones; }

        /// @brief 体の当たりの表（腕を体から出す押し出し。読むときに頂点から作った物。人型の骨の無い Mesh と、作れなかった Mesh と、
        ///        Create の前と Destroy の後は空の shared_ptr。CPP-VOC-015 の Find）。
        [[nodiscard]] const std::shared_ptr<const ModelBodyColliders>& FindBodyColliders() const { return m_bodyColliders; }

        /// @brief 読んだファイルの情報（形式と VRM の meta。資産の窓に出す。Create の前、Destroy の後、ファイルから読んでいない Mesh は Unknown。9m7）。
        [[nodiscard]] const MeshFileInfo& GetFileInfo() const { return m_fileInfo; }

        /// @brief ローカルの境界の箱の最小の角（有限な位置の頂点の、成分ごとの最小）。
        /// @note  Create の前、Destroy の後、有限な位置の頂点が無いときは 0。休みの姿勢の値（スキンと頂点モーフを当てる前）なので、
        ///        骨とモーフで動く物は、描いた形から少し外れる。
        [[nodiscard]] const Vector3& GetLocalBoundsMin() const { return m_localBoundsMin; }

        /// @brief ローカルの境界の箱の最大の角（有限な位置の頂点の、成分ごとの最大。0 になるときと休みの姿勢の値なのは GetLocalBoundsMin と同じ）。
        [[nodiscard]] const Vector3& GetLocalBoundsMax() const { return m_localBoundsMax; }

        /// @brief 作った順の番号（1 から。Mesh を作るたびに 1 進み、どのスレッドで作っても重ならない。Create と Destroy では変わらない）。
        /// @note  RenderQueue が、不透明の列で同じ Material の中の同じ Mesh の要求を並べるキーに使う（続く同じ Mesh の要求を、RenderItemDrawer と ShadowPass が
        ///        1 回の描画にまとめる。自動のインスタンス化。DOD-2a の ②）。アドレスでなく番号なのは、起動ごとに並びを変えないため。
        [[nodiscard]] std::uint32_t GetId() const { return m_id; }

        /// @brief 読み込んだ粗い段の Mesh を持たせる（段 1 から順。AssetManager が glTF の名前の約束から入れる。DOD-2a の ⑤）。
        void SetLodMeshes(std::vector<std::shared_ptr<Mesh>> meshes) { m_lodMeshes = std::move(meshes); }

        /// @brief 読み込んだ粗い段の Mesh（段 1 から順。無ければ空。LodGroup::SetLevelsFromMesh が使う）。
        [[nodiscard]] std::span<const std::shared_ptr<Mesh>> GetLodMeshes() const { return m_lodMeshes; }

    private:
        /// @brief 全部のバッファ（メッシュシェーダーのある GPU では、メッシュレットの物も）を、ResourceUploader の 1 回の Begin / End で既定のヒープに作る
        ///        （呼ぶ側が Begin していれば、それに乗る）。
        /// @param subMeshes      サブメッシュの表（メッシュレットをサブメッシュごとに分ける。範囲は呼ぶ側が確かめてある）
        /// @param outlineNormals 輪郭線の平均した法線（BuildOutlineNormals。頂点と同じ数）
        /// @param meshlets       作ってあるメッシュレット（受け取る。nullptr なら、メッシュシェーダーのある GPU でここで作り、インデックスの三角形を塊の順に並べ替えた写しを
        ///                       インデックスのバッファにする（DOD-2 の ⑨）。無い GPU では使わない）
        [[nodiscard]] bool CreateBuffers(GraphicsDevice& device, std::span<const VertexPositionNormalTexture> vertices, std::span<const std::uint32_t> indices,
            std::span<const SubMesh> subMeshes, std::span<const float> outlineScales, std::span<const VertexSkinWeights> skinWeights,
            std::span<const VertexOutlineNormal> outlineNormals, MeshletData* meshlets);

        std::vector<std::shared_ptr<Mesh>> m_lodMeshes;                         ///< 読み込んだ粗い段（段 1 から順。DOD-2a の ⑤）
        std::uint32_t m_id = 0;                                                 ///< 作った順の番号（GetId。コンストラクターが決める）
        GraphicsDevice* m_device = nullptr;                                     ///< 借用（Destroy で遅延解放に渡す。Create で覚え、Destroy で忘れる）
        mutable std::unique_ptr<MeshRaytracingResources> m_raytracingResources; ///< レイトレーシングの物（使うまで空。7c）
        std::unique_ptr<MeshletResources> m_meshletResources;                   ///< メッシュシェーダーの物（メッシュシェーダーのある GPU でだけ Create が作る。7b）
        Microsoft::WRL::ComPtr<ID3D12Resource> m_vertexBuffer;                  ///< 既定のヒープ（VertexPositionNormalTexture）
        Microsoft::WRL::ComPtr<ID3D12Resource> m_indexBuffer;                   ///< 既定のヒープ（R32_UINT）
        Microsoft::WRL::ComPtr<ID3D12Resource> m_outlineScaleBuffer;            ///< 頂点ごとの輪郭線の倍率（R32_FLOAT。無い Mesh は空）
        Microsoft::WRL::ComPtr<ID3D12Resource> m_outlineNormalBuffer;           ///< 輪郭線の平均した法線（VertexOutlineNormal。Create が作り、どの Mesh も持つ）
        Microsoft::WRL::ComPtr<ID3D12Resource> m_skinWeightBuffer;              ///< 頂点のスキンの重み（VertexSkinWeights。無い Mesh は空）
        Microsoft::WRL::ComPtr<ID3D12Resource> m_vegetationWindBuffer;          ///< 草木の木の風の重み（VertexVegetationWind。CreateVegetationWind が作る。無い Mesh は空）
        std::shared_ptr<const ModelSkeleton> m_skeleton;                        ///< 重みの番号が指す骨の表（重みの無い Mesh は空）
        std::shared_ptr<const ModelMorphs> m_morphs;                            ///< モーフの表（モーフの無い Mesh は空。あれば m_skeleton もある）
        std::shared_ptr<const ModelPhysics> m_physics;                          ///< 剛体とジョイントの表（剛体の無い Mesh は空。あれば m_skeleton もある）
        std::shared_ptr<const ModelSpringBones> m_springBones;                  ///< 揺れものの表（揺れものの無い Mesh は空。あれば m_skeleton もある。9m3）
        std::shared_ptr<const ModelBodyColliders> m_bodyColliders;              ///< 体の当たりの表（作れなかった Mesh は空。あれば m_skeleton もある）
        MeshFileInfo m_fileInfo;                                                ///< 読んだファイルの情報（9m7）
        std::uint32_t m_vertexCount = 0;
        std::uint32_t m_indexCount = 0;
        std::vector<SubMesh> m_subMeshes;
        Vector3 m_localBoundsMin; ///< ローカルの境界の箱の最小の角（Create の前と、有限な位置の頂点が無いときは 0）
        Vector3 m_localBoundsMax; ///< ローカルの境界の箱の最大の角（同じ）
    };
} // namespace Engine
