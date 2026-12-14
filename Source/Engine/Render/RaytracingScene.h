#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

#include <d3d12.h>
#include <wrl/client.h>

#include "Engine/Graphics/GpuDescriptorHeap.h"
#include "Engine/Graphics/GraphicsDevice.h"
#if ENGINE_DEBUG_TOOLS
#include "Engine/Render/PathTraceConstants.h"
#endif
#include "Engine/Render/ShaderConstants.h"
#include "Engine/Utility/Math/Matrix.h"
#include "Engine/Utility/Math/Vector4.h"

namespace Engine {
    class Material;
    class Mesh;
    class MorphOffsetStream;
    class RenderQueue;
    class SkinnedRaytracingResources;

    /// @brief このフレームの場面の TLAS と幾何の表の、SRV の枡の番号（テクスチャの番号のルート定数の 7 と 8 に置く）。
    struct RaytracingSceneViews {
        std::uint32_t m_accelerationStructureIndex = 0;
        std::uint32_t m_geometryTableIndex = 0;
    };

    /// @brief レイの場面で 1 つのインスタンスにまとめる鍵（Mesh、スキンの物の BLAS の覚え、影を落とす印、ワールド行列）の、ハッシュの値（DOD-1 の ②）。
    /// @note  まとめる比べ（IsSameRaytracingInstance）は行列の要素ごとの == なので、-0 と +0 を同じ値にそろえてからハッシュにする（同じ物は同じ値）。
    /// @param mesh              描く要求の Mesh
    /// @param skinned           スキンの物の BLAS の覚え（動かない物は nullptr）
    /// @param shouldCastShadows 影を落とす印
    /// @param world             ワールド行列
    /// @return 64 ビットのハッシュ（下のビットまで混ぜてある）
    [[nodiscard]] std::uint64_t HashRaytracingInstance(const Mesh* mesh, const SkinnedRaytracingResources* skinned, bool shouldCastShadows, const Matrix& world);

    /// @brief 2 つの鍵が同じインスタンスにまとまるか（ポインターと印が同じで、ワールド行列が要素ごとに == で同じ。-0 と +0 は同じ、NaN の要素はどれとも違う）。
    /// @return まとまるなら true（引数は HashRaytracingInstance と同じ並びを 2 組）
    [[nodiscard]] bool IsSameRaytracingInstance(const Mesh* mesh, const SkinnedRaytracingResources* skinned, bool shouldCastShadows, const Matrix& world, const Mesh* otherMesh,
        const SkinnedRaytracingResources* otherSkinned, bool otherShouldCastShadows, const Matrix& otherWorld);

#if ENGINE_DEBUG_TOOLS
    /// @brief パストレースの場面の指紋に、TLAS のインスタンス 1 つを混ぜる（PT1。計画の問 T14）。BLAS の番地（AccelerationStructure）は入れない（スキンの BLAS は
    ///        組ごとに違う番地なので、毎フレーム変わってしまう）。形の変化は、スキンの骨の行とモーフの版で見る。
    /// @param hash         混ぜる前の値
    /// @param desc         インスタンスの記述（行列、InstanceID、マスク、旗）
    /// @param skinRows     スキンの物の骨の行（動かない物は空）
    /// @param morphVersion スキンの物の頂点モーフの版 + 1（差分の無い物は 0。MorphOffsetStream::GetVersion）
    /// @return 混ぜた後の値
    [[nodiscard]] inline std::uint64_t MixPathTraceInstanceFingerprint(std::uint64_t hash, const D3D12_RAYTRACING_INSTANCE_DESC& desc, std::span<const Vector4> skinRows,
        std::uint64_t morphVersion) {
        D3D12_RAYTRACING_INSTANCE_DESC withoutAddress = desc;
        withoutAddress.AccelerationStructure = 0;
        hash = MixPathTraceFingerprint(hash, &withoutAddress, sizeof(withoutAddress));
        hash = MixPathTraceFingerprint(hash, skinRows.data(), skinRows.size_bytes());
        return MixPathTraceFingerprint(hash, &morphVersion, sizeof(morphVersion));
    }
#endif

    /// @brief レイの影（7c-1）と遮蔽（AO。7c-2）のための、場面の加速構造を毎フレーム作る部品（RenderSystem が 1 つ持つ）。
    /// @note  Build は、不透明の列の全部の物（影を落とす印（RenderItem::m_shouldCastShadows。シャドウマップの ShadowPass と同じ物）は、インスタンスのマスクで
    ///        分ける: 影線（Shadow.hlsli）は影を落とす物だけに、遮蔽の光線（AmbientOcclusionLib.hlsl）は全部に当たる）から、
    ///        1. 同じ Mesh と同じワールド行列（と同じスキンの覚え）の要求を 1 つのインスタンスにまとめ（CollectInstances）、スキンの物
    ///           （RenderItem::m_skinnedRaytracing のある要求）は、物ごとに計算シェーダー（SkinPositionsCS）で骨の行と頂点モーフの差分を当てた位置を書き、
    ///           位置のバッファを NON_PIXEL_SHADER_RESOURCE へ遷移させてから、その位置で BLAS を作るか更新し（SkinnedRaytracingResources。幾何の表の UV は、
    ///           元の Mesh の頂点を読む）、まとめたインスタンスのうち、まだ BLAS の無い Mesh の BLAS を作り（MeshRaytracingResources::Build）、BLAS を
    ///           1 つでも作るか更新したら UAV のバリアを 1 回張る、
    ///        2. インスタンスの記述と幾何の表（RaytracingGeometryEntry）をアップロードのリングに書く（サブメッシュの Material が切り抜きか、不透明の列に
    ///           無いサブメッシュがあるインスタンスは FORCE_NON_OPAQUE にして、RayQuery の候補の loop で表を読ませる）、
    ///        3. このフレームの組の TLAS を作り直し（足りなければ大きくする。古い物は遅延解放）、TLAS に UAV のバリアを張り、
    ///        4. 組ごとの固定の枡に、TLAS と幾何の表の SRV を書き直す（その組の前の使用は、BeginFrame がフェンスで待った後）。
    ///        RayQuery を使えない GPU では呼ばない。
    class RaytracingScene final {
    public:
        RaytracingScene() = default;
        ~RaytracingScene();
        RaytracingScene(const RaytracingScene&) = delete;
        RaytracingScene& operator=(const RaytracingScene&) = delete;

        /// @brief 組ごとの枡を借り、スキンの計算シェーダー（shaderDirectory の SkinPositionsCS.cso）の計算のルートシグネチャと PSO を作る。作成済みなら何もせず true。
        /// @return 借りられないか作れなければ Error で false
        [[nodiscard]] bool Initialize(GraphicsDevice& device, const std::filesystem::path& shaderDirectory);

        /// @brief 持っている物を、GPU が使い終わってから手放す。何度呼んでもよい。
        void Finalize();

        /// @brief このフレームの場面の加速構造を作る命令を記録する（BeginFrame の後、パスの前に 1 回。リングを使う）。
        /// @param commandList 記録するリスト（直接の前の束のリスト（RenderSystem が渡す 4 の口）か、計算のキューのリスト（OpenComputeCommandList。7d の ②）。借用）
        /// @return TLAS と幾何の表の枡の番号。作れなければ（リングが溢れた、資源を作れない）Error を出して std::nullopt（このフレームはレイの影も AO も無し）
        /// @note  計算のリストに記録するときは、呼ぶ側が SubmitCompute で先に出し、直接のキューは EndFrame で GPU 側に待たせる。スキンの位置と BLAS は組ごと
        ///        （SkinnedRaytracingResources。直接のキューが前のフレームの物を読んでいる間に書かない）。
        [[nodiscard]] std::optional<RaytracingSceneViews> Build(const RenderQueue& queue, std::uint32_t whiteTextureIndex, ID3D12GraphicsCommandList4* commandList);

#if ENGINE_DEBUG_TOOLS
        /// @brief 次からの Build で、パストレースの場面の表（材質の表と場面の指紋）も作るか（RenderSystem が、パストレースの視点を描くフレームだけ立てる。PT1）。
        /// @note  立てたフレームだけ、幾何の表の m_pad に材質の表の番号を入れる（立てないフレームの表のバイト列は、PT1 の前と同じ。レイの影と AO は m_pad を読まない）。
        void SetPathTraceTablesRequested(bool isRequested) { m_isPathTraceTablesRequested = isRequested; }

        /// @brief 最後の Build で作ったパストレースの場面の表（頼まれていないフレームか、作れなかったフレームは std::nullopt）。
        [[nodiscard]] const std::optional<PathTraceSceneTables>& GetPathTraceTables() const { return m_pathTraceTables; }
#endif

    private:
        /// @brief まとめた 1 つのインスタンス（同じ Mesh と同じワールド行列）。
        struct Instance {
            const Mesh* m_mesh = nullptr;
            Matrix m_world;
            std::uint32_t m_firstSubMeshMaterial = 0;          ///< m_subMeshMaterials の中の、このインスタンスのサブメッシュの番号 0 の位置（サブメッシュの数だけ続く）
            SkinnedRaytracingResources* m_skinned = nullptr;   ///< スキンの物の BLAS の覚え（動かない物は nullptr）
            std::span<const Vector4> m_skinRows;               ///< スキンの物の骨の行
            const MorphOffsetStream* m_morphOffsets = nullptr; ///< スキンの物の頂点モーフの差分（無ければ nullptr）
            float m_wetness = 0.0f;                            ///< 物の濡れ（RenderItem::m_wetness。パストレースの幾何ごとの濡れの表に写す。濡れの仕組みの wt5）
            bool m_shouldCastShadows = true;                   ///< 影を落とす印（RenderItem::m_shouldCastShadows。インスタンスのマスクの影のビットを立てるか。遮蔽のビットは全部に立てる）
        };

        /// @brief フレームの組ごとの物。
        struct FrameResources {
            Microsoft::WRL::ComPtr<ID3D12Resource> m_accelerationStructure; ///< TLAS
            Microsoft::WRL::ComPtr<ID3D12Resource> m_scratch;               ///< TLAS を作る作業用の領域
            std::uint64_t m_accelerationStructureSize = 0;
            std::uint64_t m_scratchSize = 0;
            GpuDescriptor m_accelerationStructureSrv; ///< TLAS の SRV（毎フレーム書き直す）
            GpuDescriptor m_geometryTableSrv;         ///< 幾何の表の生の SRV（リングの区画を指す。毎フレーム書き直す）
        };

        /// @brief 不透明の列の全部の物（Mesh と材質のある物。スキンの物は BLAS の覚えのある物だけ）をインスタンスにまとめる（m_instances。影を落とす印は
        ///        インスタンスごとに覚え、Build がインスタンスのマスクの影のビットにする。遮蔽のビットは全部に立てる。7c-2）。
        /// @note  同じインスタンスは、鍵のハッシュで引く開いた番地の表（m_instanceSlots）で探す（要求の数に比例。前は全部のインスタンスと比べる 2 乗だった。DOD-1 の ②）。
        ///        行列に NaN のある要求は、どれともまとまらないので、表を引かずに新しいインスタンスにする（前と同じ決まり）。
        void CollectInstances(const RenderQueue& queue);

        /// @brief スキンの物の位置を計算シェーダーで書き、BLAS を作るか更新する命令を記録する（作れない物は m_instances から外す）。
        /// @param frameIndex 今の組の番号（スキンの位置と BLAS は組ごと。7d の ②）
        /// @return BLAS を 1 つでも作るか更新したら true（呼ぶ側が UAV のバリアを張る）
        [[nodiscard]] bool SkinAndBuildSkinnedInstances(ID3D12GraphicsCommandList4* commandList, std::uint32_t frameIndex);

        /// @brief スキンの計算シェーダーの計算のルートシグネチャと PSO を作る。
        [[nodiscard]] bool CreateSkinningPipeline(const std::filesystem::path& shaderDirectory);

        /// @brief 組の TLAS と作業用の領域が、要る大きさに足りなければ作り直す（古い物は遅延解放）。
        [[nodiscard]] bool EnsureFrameBuffers(FrameResources& frame, std::uint64_t accelerationStructureSize, std::uint64_t scratchSize);

        GraphicsDevice* m_device = nullptr; ///< 借用
        std::array<FrameResources, GraphicsDevice::kFrameCount> m_frames;
        std::vector<Instance> m_instances;                                   ///< まとめたインスタンス（毎フレーム使い回す）
        std::vector<const Material*> m_subMeshMaterials;                     ///< インスタンスのサブメッシュの番号ごとの、不透明の列で描く Material（無ければ nullptr = 影を落とさない）。
                                                                             ///< インスタンスごとに m_firstSubMeshMaterial から並ぶ（毎フレーム使い回す）
        std::vector<std::uint32_t> m_instanceSlots;                          ///< 同じインスタンスを引く開いた番地の表（m_instances の番号 + 1。0 は空き。毎フレーム空にする）
        Microsoft::WRL::ComPtr<ID3D12RootSignature> m_skinningRootSignature; ///< スキンの計算シェーダーの計算のルートシグネチャ
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_skinningPipelineState; ///< スキンの計算シェーダーの PSO
#if ENGINE_DEBUG_TOOLS
        /// @brief material の材質の表の行の番号（無ければ行を足す。PT1）。
        [[nodiscard]] std::uint32_t FindOrAddPathTraceMaterial(const Material& material, std::uint32_t whiteTextureIndex);

        bool m_isPathTraceTablesRequested = false;                                    ///< パストレースの場面の表も作るか（SetPathTraceTablesRequested）
        std::optional<PathTraceSceneTables> m_pathTraceTables;                         ///< 最後の Build で作った表
        std::vector<PathTraceMaterial> m_pathTraceMaterials;                           ///< 材質の表の行（毎フレーム使い回す）
        std::vector<PathTraceWetness> m_pathTraceWetness;                              ///< 幾何ごとの濡れの表の行（幾何の表と同じ番号。毎フレーム使い回す。濡れの仕組みの wt5）
        std::unordered_map<const Material*, std::uint32_t> m_pathTraceMaterialIndices; ///< Material ごとの行の番号（毎フレーム空にする）
#endif
    };
} // namespace Engine
