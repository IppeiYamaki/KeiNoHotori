#include "Engine/Graphics/Resources/FbxParser.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <format>
#include <memory>
#include <numeric>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

#include "Engine/Graphics/Animation/HumanoidBones.h"
#include "Engine/Graphics/Animation/ModelPose.h"
#include "Engine/Graphics/Animation/ModelSkeleton.h"
#include "Engine/Graphics/Resources/FbxBinary.h"
#include "Engine/Graphics/Resources/FbxScene.h"
#include "Engine/Graphics/Resources/FbxTransform.h"
#include "Engine/Graphics/VertexTypes.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/Math/FiniteChecks.h"
#include "Engine/Utility/StringConvert.h"

namespace Engine {
    namespace {
        /// @brief FBX の時刻の刻み（1 秒 = 46,186,158,000）。
        constexpr std::int64_t kTicksPerSecond = 46'186'158'000;

        /// @brief 骨の曲線のキーの時刻を合わせるときに、これより近い時刻は 1 つにまとめる（1 フレームの 1/1000。成分ごとに数百の刻みだけずれたキーを、別の標本にしない）。
        constexpr std::int64_t kMergeKeyTicks = kTicksPerSecond / 30000;

        /// @brief 耳を切る形で三角形に分ける多角形の角の数の上限（超える多角形は、扇の形に分ける。壊れた列で時間を使い切らないため）。
        constexpr std::size_t kMaxEarClippingCorners = 256;

        /// @brief 1 つのファイルで耳を切る作業の予算（点が三角形の中かを調べる回数の、見積もりの合計。角の多い多角形を並べた壊れた列で、時間を
        ///        延ばさせない。使い切ったら、残りの多角形は扇の形に分ける。単位 ① のレビューの C3）。
        constexpr std::uint64_t kEarClippingBudget = std::uint64_t{ 1 } << 26;

        /// @brief 1 つのファイルの形の、多角形の角の数の合計の上限（形を指す Model ごとに数える。1 つの形を多くの Model が指す壊れた列で、大きく確保しない。
        ///        単位 ① のレビューの C2）。超えれば Error で読まない。
        constexpr std::uint64_t kMaxMeshCorners = std::uint64_t{ 1 } << 24;

        /// @brief 1 つのファイルのモーションの、曲線のキーの数の合計の上限（曲線をつなぐ Model ごとに数える。C2）。超えれば Error で読まない。
        constexpr std::uint64_t kMaxMotionCurveKeys = std::uint64_t{ 1 } << 24;

        /// @brief 曲線のキーの時刻の絶対値の上限（この値以上のキーは捨てる。時刻の差を取る式があふれないように。C5）。
        constexpr std::int64_t kMaxKeyTimeMagnitude = std::int64_t{ 1 } << 62;

        /// @brief 1 頂点の重みの数の上限。
        constexpr std::size_t kMaxInfluences = 4;

        /// @brief 曲線の無い骨の既定の値が、休みの姿勢と同じと見る幅（回転の行列の要素の差と、位置の差（m））。
        constexpr double kRestRotationTolerance = 1.0e-4;
        constexpr double kRestTranslationTolerance = 1.0e-5;

        /// @brief 骨の親の大きさが一様と見る幅（3 つの行の長さの比と、行どうしの直交のずれ）。
        constexpr double kUniformScaleTolerance = 1.0e-3;

        constexpr std::int32_t kNoIndex = -1;

        /// @brief 読みながら数える、データの癖（原因ごとに、最後に Warn を 1 回出す）。
        enum class Notice : std::uint8_t {
            InvalidAxes,
            ModelCycle,
            UnknownRotationOrder,
            NonUniformBoneScale,
            GeometryWithoutArrays,
            SmallPolygon,
            UnfinishedPolygon,
            SingularMeshMatrix,
            ClusterLengthMismatch,
            WeightOutOfRange,
            DroppedInfluences,
            UnweightedVertices,
            ExtraSkins,
            BlendShapes,
            InvalidName,
            UnsupportedEmbeddedImage,
            ExtraStacks,
            ExtraLayers,
            ScalingCurves,
            SparseCubicCurves,
            NonFiniteKeys,
            // 単位 ① のレビューの直しで足した物（C3、C5、C8、C9）
            EarClippingBudget,
            UnorderedKeys,
            OutOfRangeKeyTimes,
            ExtraUvSets,
            VertexColors,
            NonMeshGeometry,
            CamerasAndLights,
            Count,
        };

        constexpr std::array<std::string_view, static_cast<std::size_t>(Notice::Count)> kNoticeTexts = {
            "has axes that are not a permutation of X, Y and Z; the default axes (Y up, Z front, right-handed) are used",
            "has models whose parents form a loop; they are read as roots",
            "has models with an unknown rotation order; they are read as XYZ",
            "has bones under a parent whose scale is not uniform or is mirrored; their positions may be off",
            "has geometries without Vertices or PolygonVertexIndex; they are skipped",
            "has polygons with less than three corners; they are skipped",
            "has a geometry whose last polygon has no end mark; the rest is skipped",
            "has meshes whose matrix cannot be inverted; they are skipped",
            "has clusters whose Indexes and Weights have different lengths; the extra values are ignored",
            "has skin weights for control points out of range; they are ignored",
            "has control points with more than four skin weights; the smallest are dropped and the rest are normalized",
            "has skinned vertices without weights; they are attached to the first bone",
            "has geometries with more than one skin; only the first is read",
            "has blend shapes; they are not read",
            "has names that are not valid UTF-8; their bytes outside ASCII are replaced with '?'",
            "has embedded textures that are neither PNG nor JPEG; they are not read",
            "has more than one animation stack; only the first is read",
            "has more than one animation layer; only the first is read",
            "has scaling curves; they are not read",
            "has cubic curves whose keys are more than a frame apart; they are read as linear",
            "has animation keys that are not finite; they are skipped",
            "has too many corners in polygons with many corners to split them carefully; the rest are split as fans",
            "has animation keys whose times do not increase; they are skipped",
            "has animation keys at times too far from zero; they are skipped",
            "has geometries with more than one UV set; only the first is read",
            "has vertex colors; they are not read",
            "has geometries that are not meshes (such as NURBS, patches or lines); they are not read",
            "has cameras or lights; they are not read",
        };

        class Notices final {
        public:
            void Add(Notice notice, std::uint64_t count = 1) { m_counts[static_cast<std::size_t>(notice)] += count; }

            /// @brief 数えた癖を、原因ごとに Warn に出す。
            void Log(const std::string& pathText) const {
                for (std::size_t i = 0; i < m_counts.size(); ++i) {
                    if (m_counts[i] != 0) {
                        ENGINE_LOG_WARN(std::format("the FBX file {} ({}: {}).", kNoticeTexts[i], pathText, m_counts[i]));
                    }
                }
            }

        private:
            std::array<std::uint64_t, static_cast<std::size_t>(Notice::Count)> m_counts{};
        };

        [[nodiscard]] double Dot(const FbxVector3& a, const FbxVector3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

        /// @brief 物の名前を、表示とログに使える UTF-8 にする（正しい UTF-8 でなければ、ASCII の外のバイトを '?' にする）。
        [[nodiscard]] std::string MakeName(std::string_view name, Notices& notices) {
            if (TryUtf8ToPath(name).has_value()) {
                return std::string(name);
            }
            notices.Add(Notice::InvalidName);
            std::string result(name);
            for (char& c : result) {
                if (static_cast<unsigned char>(c) >= 0x80) {
                    c = '?';
                }
            }
            return result;
        }

        /// @brief 行列の左上の 3×3 を直交に直す（大きさを外す。平行移動はそのまま）。つぶれているか有限でなければ、回転なし。
        [[nodiscard]] FbxMatrix MakeRigidMatrix(const FbxMatrix& matrix) {
            FbxMatrix result;
            result.Set(3, 0, matrix.Get(3, 0));
            result.Set(3, 1, matrix.Get(3, 1));
            result.Set(3, 2, matrix.Get(3, 2));
            FbxVector3 row0{ matrix.Get(0, 0), matrix.Get(0, 1), matrix.Get(0, 2) };
            FbxVector3 row1{ matrix.Get(1, 0), matrix.Get(1, 1), matrix.Get(1, 2) };
            const double length0 = std::sqrt(Dot(row0, row0));
            if (!(length0 > 0.0) || !std::isfinite(length0)) {
                return result;
            }
            row0 = { row0.x / length0, row0.y / length0, row0.z / length0 };
            const double along = Dot(row1, row0);
            row1 = { row1.x - along * row0.x, row1.y - along * row0.y, row1.z - along * row0.z };
            const double length1 = std::sqrt(Dot(row1, row1));
            if (!(length1 > 0.0) || !std::isfinite(length1)) {
                return result;
            }
            row1 = { row1.x / length1, row1.y / length1, row1.z / length1 };
            const FbxVector3 row2{ row0.y * row1.z - row0.z * row1.y, row0.z * row1.x - row0.x * row1.z, row0.x * row1.y - row0.y * row1.x };
            const std::array<FbxVector3, 3> rows = { row0, row1, row2 };
            for (std::size_t row = 0; row < 3; ++row) {
                result.Set(row, 0, rows[row].x);
                result.Set(row, 1, rows[row].y);
                result.Set(row, 2, rows[row].z);
            }
            return result;
        }

        /// @brief Model の木の 1 つの節。
        struct ModelNode final {
            const FbxObject* m_object = nullptr;
            std::int32_t m_parent = kNoIndex; ///< 親の節の番号（根は kNoIndex）
            FbxNodeTransform m_transform;
            FbxMatrix m_local;              ///< 既定の値でのローカルの行列
            FbxMatrix m_world;              ///< 既定の値でのワールド
            FbxMatrix m_rest;               ///< 休みの姿勢のワールド（バインドのときのワールドがあればそれ、無ければ 親の休み × ローカル）
            bool m_hasBind = false;         ///< バインドのときのワールド（クラスターの TransformLink か、BindPose の行列）を m_rest に入れたか
            bool m_isClusterBone = false;   ///< クラスターが指す Model か
            bool m_isBone = false;          ///< 骨の表に入れるか
            std::int32_t m_bone = kNoIndex; ///< 骨の表の番号（骨でなければ kNoIndex）
        };

        /// @brief Model の木（親が先の順）と、既定の値でのワールド、休みの姿勢のワールド。
        class ModelTree final {
        public:
            ModelTree(const FbxScene& scene, Notices& notices) {
                std::vector<const FbxObject*> models;
                for (const FbxObject& object : scene.GetObjects()) {
                    if (object.m_class == "Model") {
                        models.push_back(&object);
                    }
                }
                const std::size_t count = models.size();
                std::vector<std::pair<std::int64_t, std::int32_t>> indexOfId;
                indexOfId.reserve(count);
                for (std::size_t i = 0; i < count; ++i) {
                    indexOfId.emplace_back(models[i]->m_id, static_cast<std::int32_t>(i));
                }
                std::sort(indexOfId.begin(), indexOfId.end());
                const auto findIndex = [&indexOfId](std::int64_t id) {
                    const auto found = std::lower_bound(indexOfId.begin(), indexOfId.end(), std::pair<std::int64_t, std::int32_t>(id, kNoIndex));
                    return found != indexOfId.end() && found->first == id ? found->second : kNoIndex;
                };
                std::vector<std::int32_t> parents(count, kNoIndex);
                for (std::size_t i = 0; i < count; ++i) {
                    const std::vector<const FbxObject*> found = scene.GetParents(models[i]->m_id, "Model");
                    if (!found.empty()) {
                        parents[i] = findIndex(found.front()->m_id);
                    }
                }
                // 輪を切る: 番号の順に、まだ見ていない Model から親をたどり、たどっている途中の Model に戻ったら、その Model の親を切って根にする
                // （輪の頭から始めたなら、前と同じく、輪の中の番号のいちばん小さい Model が根になる）。どの Model も 1 回しかたどらない（前は Model ごとに
                // 根までたどり、長い鎖で 2 乗の時間がかかった。単位 ① のレビューの C3）
                {
                    std::vector<std::uint8_t> state(count, 0); // 0 = まだ、1 = たどっている途中、2 = 済み
                    std::vector<std::size_t> path;
                    for (std::size_t i = 0; i < count; ++i) {
                        path.clear();
                        std::size_t current = i;
                        while (state[current] == 0) {
                            state[current] = 1;
                            path.push_back(current);
                            const std::int32_t next = parents[current];
                            if (next == kNoIndex) {
                                break;
                            }
                            if (state[static_cast<std::size_t>(next)] == 1) {
                                parents[static_cast<std::size_t>(next)] = kNoIndex;
                                notices.Add(Notice::ModelCycle);
                                break;
                            }
                            current = static_cast<std::size_t>(next);
                        }
                        for (const std::size_t node : path) {
                            state[node] = 2;
                        }
                    }
                }
                // 深さ（輪を切った後なので、親をたどれば根に着く。求めた深さを使い回し、どの Model も 1 回だけ数える）
                std::vector<std::uint32_t> depths(count, 0);
                {
                    std::vector<std::uint8_t> isKnown(count, 0);
                    std::vector<std::size_t> path;
                    for (std::size_t i = 0; i < count; ++i) {
                        path.clear();
                        std::size_t current = i;
                        while (isKnown[current] == 0) {
                            path.push_back(current);
                            const std::int32_t next = parents[current];
                            if (next == kNoIndex) {
                                break;
                            }
                            current = static_cast<std::size_t>(next);
                        }
                        // 根の側から深さを入れる
                        for (auto it = path.rbegin(); it != path.rend(); ++it) {
                            const std::int32_t parent = parents[*it];
                            depths[*it] = parent == kNoIndex ? 0 : depths[static_cast<std::size_t>(parent)] + 1;
                            isKnown[*it] = 1;
                        }
                    }
                }
                // 浅い順に並べる（同じ深さは Objects の順）。親が必ず先に来る
                std::vector<std::uint32_t> order(count);
                std::iota(order.begin(), order.end(), 0u);
                std::stable_sort(order.begin(), order.end(), [&depths](std::uint32_t a, std::uint32_t b) { return depths[a] < depths[b]; });
                std::vector<std::int32_t> newIndex(count, kNoIndex);
                for (std::size_t i = 0; i < count; ++i) {
                    newIndex[order[i]] = static_cast<std::int32_t>(i);
                }
                m_nodes.resize(count);
                m_nodeOfId.reserve(count);
                for (std::size_t i = 0; i < count; ++i) {
                    const std::uint32_t old = order[i];
                    ModelNode& node = m_nodes[i];
                    node.m_object = models[old];
                    node.m_parent = parents[old] != kNoIndex ? newIndex[static_cast<std::size_t>(parents[old])] : kNoIndex;
                    node.m_transform = ReadFbxNodeTransform(scene, *node.m_object);
                    if (node.m_transform.m_hasUnknownRotationOrder) {
                        notices.Add(Notice::UnknownRotationOrder);
                    }
                    node.m_local = node.m_transform.ComputeLocalMatrix();
                    node.m_world = node.m_parent == kNoIndex ? node.m_local : node.m_local * m_nodes[static_cast<std::size_t>(node.m_parent)].m_world;
                    m_nodeOfId.emplace_back(node.m_object->m_id, static_cast<std::int32_t>(i));
                }
                std::sort(m_nodeOfId.begin(), m_nodeOfId.end());
                // バインドのときのワールド: クラスターの TransformLink、無ければ BindPose の行列
                for (const FbxObject& object : scene.GetObjects()) {
                    if (object.m_class != "Deformer" || object.m_subType != "Cluster") {
                        continue;
                    }
                    const std::vector<const FbxObject*> bones = scene.GetChildren(object.m_id, "Model");
                    const std::int32_t index = bones.empty() ? kNoIndex : FindNode(bones.front()->m_id);
                    if (index == kNoIndex) {
                        continue;
                    }
                    ModelNode& node = m_nodes[static_cast<std::size_t>(index)];
                    node.m_isClusterBone = true;
                    const std::vector<double>* link = object.m_node->FindChildReals("TransformLink");
                    if (!node.m_hasBind && link != nullptr && link->size() == 16) {
                        node.m_rest = FbxMatrix::FromFile(*link);
                        node.m_hasBind = true;
                    }
                }
                for (const FbxObject& object : scene.GetObjects()) {
                    if (object.m_class != "Pose" || object.m_subType != "BindPose") {
                        continue;
                    }
                    for (const FbxNode& poseNode : object.m_node->m_children) {
                        if (poseNode.m_name != "PoseNode") {
                            continue;
                        }
                        const FbxNode* idNode = poseNode.FindChild("Node");
                        const std::optional<std::int64_t> id = idNode != nullptr ? idNode->TryGetInteger(0) : std::nullopt;
                        const std::vector<double>* matrix = poseNode.FindChildReals("Matrix");
                        const std::int32_t index = id.has_value() ? FindNode(*id) : kNoIndex;
                        if (index == kNoIndex || matrix == nullptr || matrix->size() != 16) {
                            continue;
                        }
                        ModelNode& node = m_nodes[static_cast<std::size_t>(index)];
                        if (!node.m_hasBind) {
                            node.m_rest = FbxMatrix::FromFile(*matrix);
                            node.m_hasBind = true;
                        }
                    }
                }
                for (ModelNode& node : m_nodes) {
                    if (!node.m_hasBind) {
                        node.m_rest = node.m_parent == kNoIndex ? node.m_local : node.m_local * m_nodes[static_cast<std::size_t>(node.m_parent)].m_rest;
                    }
                }
            }

            [[nodiscard]] std::vector<ModelNode>& GetNodes() { return m_nodes; }
            [[nodiscard]] const std::vector<ModelNode>& GetNodes() const { return m_nodes; }

            /// @brief 物の番号の Model の節の番号（無ければ kNoIndex）。
            [[nodiscard]] std::int32_t FindNode(std::int64_t id) const {
                const auto found = std::lower_bound(m_nodeOfId.begin(), m_nodeOfId.end(), std::pair<std::int64_t, std::int32_t>(id, kNoIndex));
                return found != m_nodeOfId.end() && found->first == id ? found->second : kNoIndex;
            }

            /// @brief 節と、その先祖の全部を、骨にする。
            void MarkBone(std::int32_t index) {
                while (index != kNoIndex && !m_nodes[static_cast<std::size_t>(index)].m_isBone) {
                    m_nodes[static_cast<std::size_t>(index)].m_isBone = true;
                    index = m_nodes[static_cast<std::size_t>(index)].m_parent;
                }
            }

            /// @brief 骨にした節に、節の順（親が先）で骨の番号を振る。
            /// @return 骨の数
            [[nodiscard]] std::uint32_t AssignBones() {
                std::uint32_t count = 0;
                for (ModelNode& node : m_nodes) {
                    if (node.m_isBone) {
                        node.m_bone = static_cast<std::int32_t>(count);
                        ++count;
                    }
                }
                return count;
            }

        private:
            std::vector<ModelNode> m_nodes;                                ///< 親が先の順
            std::vector<std::pair<std::int64_t, std::int32_t>> m_nodeOfId; ///< 物の番号 → 節の番号（番号の順）
        };

        /// @brief 骨の、休みの姿勢のローカルの値（直した軸と単位。double）。
        struct BoneRest final {
            FbxMatrix m_localRotation;     ///< 親の空間での休みの回転（左上の 3×3）
            FbxVector3 m_localTranslation; ///< 親の空間での休みの位置（m）
        };

        /// @brief 骨にした節から、骨の表の材料を作る（骨の番号の順）。
        /// @param outRests 骨ごとの、休みの姿勢のローカルの値（モーションの読み手が、曲線の無い骨の既定の値と比べるのに使う。要らなければ nullptr）
        [[nodiscard]] std::vector<ModelBone> BuildBones(const ModelTree& tree, const FbxAxisConversion& axis, Notices& notices, std::vector<BoneRest>* outRests) {
            std::vector<ModelBone> bones;
            const std::vector<ModelNode>& nodes = tree.GetNodes();
            for (const ModelNode& node : nodes) {
                if (!node.m_isBone) {
                    continue;
                }
                const FbxMatrix rigid = MakeRigidMatrix(node.m_rest);
                FbxMatrix local = rigid;
                ModelBone bone;
                if (node.m_parent != kNoIndex) {
                    const ModelNode& parent = nodes[static_cast<std::size_t>(node.m_parent)];
                    bone.m_parentIndex = parent.m_bone;
                    local = rigid * MakeRigidMatrix(parent.m_rest).Inverse();
                    if (!parent.m_rest.IsUniformScaleRotation(kUniformScaleTolerance)) {
                        notices.Add(Notice::NonUniformBoneScale);
                    }
                }
                const FbxMatrix localRotation = axis.ConvertRotation(local);
                const FbxVector3 localTranslation = axis.ConvertPosition(local.GetTranslation());
                bone.m_name = MakeName(node.m_object->m_name, notices);
                bone.m_restRotation = MakeQuaternionFromFbxRotation(localRotation);
                bone.m_restTranslation = ToVector3(localTranslation);
                bone.m_isTranslatable = true;
                if (!IsFinite(bone.m_restTranslation)) {
                    bone.m_restTranslation = Vector3();
                }
                bones.push_back(std::move(bone));
                if (outRests != nullptr) {
                    outRests->push_back({ localRotation, localTranslation });
                }
            }
            return bones;
        }

        /// @brief 多角形の向き（Newell の式。長さは面積の 2 倍。つぶれた多角形は 0）。
        [[nodiscard]] FbxVector3 ComputeNewellNormal(std::span<const FbxVector3> points) {
            FbxVector3 normal;
            const std::size_t count = points.size();
            for (std::size_t i = 0; i < count; ++i) {
                const FbxVector3& p = points[i];
                const FbxVector3& q = points[(i + 1) % count];
                normal.x += (p.y - q.y) * (p.z + q.z);
                normal.y += (p.z - q.z) * (p.x + q.x);
                normal.z += (p.x - q.x) * (p.y + q.y);
            }
            return normal;
        }

        /// @brief 多角形（3 角以上）を三角形に分ける。4 角以上は、多角形の面に落として耳を切る（凹んだ多角形も分けられる）。
        /// @param points       角の位置（形の空間）
        /// @param normal       ComputeNewellNormal(points)
        /// @param budget       耳を切る作業の残りの予算（kEarClippingBudget から減らす。足りなければ扇の形に分け、Notice::EarClippingBudget を数える）
        /// @param outTriangles 角の番号の 3 つ組を、ここに入れる（前の中身は消す）
        void TriangulatePolygon(std::span<const FbxVector3> points, const FbxVector3& normal, std::uint64_t& budget, Notices& notices, std::vector<std::uint32_t>& outTriangles) {
            outTriangles.clear();
            const std::size_t count = points.size();
            if (count == 3) {
                outTriangles.insert(outTriangles.end(), { 0u, 1u, 2u });
                return;
            }
            const double ax = std::abs(normal.x);
            const double ay = std::abs(normal.y);
            const double az = std::abs(normal.z);
            const double largest = std::max({ ax, ay, az });
            if (!(largest > 0.0) || !std::isfinite(largest) || count > kMaxEarClippingCorners) {
                // つぶれた多角形と、角の多すぎる多角形は、扇の形に分ける
                for (std::size_t k = 1; k + 1 < count; ++k) {
                    outTriangles.insert(outTriangles.end(), { 0u, static_cast<std::uint32_t>(k), static_cast<std::uint32_t>(k + 1) });
                }
                return;
            }
            // いちばん大きい成分の軸を落とす（落とした後の向きが、左回りになるように、残す 2 つの軸の順を選ぶ）
            std::size_t u = 0;
            std::size_t v = 1;
            if (ax >= ay && ax >= az) {
                u = normal.x > 0.0 ? 1 : 2;
                v = normal.x > 0.0 ? 2 : 1;
            }
            else if (ay >= az) {
                u = normal.y > 0.0 ? 2 : 0;
                v = normal.y > 0.0 ? 0 : 2;
            }
            else {
                u = normal.z > 0.0 ? 0 : 1;
                v = normal.z > 0.0 ? 1 : 0;
            }
            const auto component = [](const FbxVector3& point, std::size_t axis) {
                if (axis == 0) {
                    return point.x;
                }
                return axis == 1 ? point.y : point.z;
            };
            std::array<std::array<double, 2>, kMaxEarClippingCorners> flat{};
            std::array<std::uint32_t, kMaxEarClippingCorners> remaining{};
            for (std::size_t i = 0; i < count; ++i) {
                flat[i] = { component(points[i], u), component(points[i], v) };
                remaining[i] = static_cast<std::uint32_t>(i);
            }
            const auto orient = [](const std::array<double, 2>& a, const std::array<double, 2>& b, const std::array<double, 2>& c) {
                return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
            };
            std::size_t size = count;
            while (size > 3) {
                // 1 回の耳の探しは、多くて size × size 回の調べ。予算に足りなければ、残りを扇の形に分ける
                const std::uint64_t cost = static_cast<std::uint64_t>(size) * size;
                if (budget < cost) {
                    notices.Add(Notice::EarClippingBudget);
                    for (std::size_t k = 1; k + 1 < size; ++k) {
                        outTriangles.insert(outTriangles.end(), { remaining[0], remaining[k], remaining[k + 1] });
                    }
                    return;
                }
                budget -= cost;
                bool isFound = false;
                for (std::size_t k = 0; k < size; ++k) {
                    const std::uint32_t i0 = remaining[(k + size - 1) % size];
                    const std::uint32_t i1 = remaining[k];
                    const std::uint32_t i2 = remaining[(k + 1) % size];
                    const std::array<double, 2>& a = flat[i0];
                    const std::array<double, 2>& b = flat[i1];
                    const std::array<double, 2>& c = flat[i2];
                    if (!(orient(a, b, c) > 0.0)) {
                        continue;
                    }
                    bool isBlocked = false;
                    for (std::size_t m = 0; m < size; ++m) {
                        const std::uint32_t other = remaining[m];
                        if (other == i0 || other == i1 || other == i2) {
                            continue;
                        }
                        const std::array<double, 2>& p = flat[other];
                        if (orient(a, b, p) >= 0.0 && orient(b, c, p) >= 0.0 && orient(c, a, p) >= 0.0) {
                            isBlocked = true;
                            break;
                        }
                    }
                    if (isBlocked) {
                        continue;
                    }
                    outTriangles.insert(outTriangles.end(), { i0, i1, i2 });
                    for (std::size_t m = k; m + 1 < size; ++m) {
                        remaining[m] = remaining[m + 1];
                    }
                    --size;
                    isFound = true;
                    break;
                }
                if (!isFound) {
                    // 耳が見つからない（つぶれた多角形、重なる点）: 残りを扇の形に分ける
                    for (std::size_t k = 1; k + 1 < size; ++k) {
                        outTriangles.insert(outTriangles.end(), { remaining[0], remaining[k], remaining[k + 1] });
                    }
                    return;
                }
            }
            outTriangles.insert(outTriangles.end(), { remaining[0], remaining[1], remaining[2] });
        }

        /// @brief 形の、頂点ごとの値の 1 組（LayerElementNormal か LayerElementUV。割り当ての形と参照の形）。
        struct AttributeLayer final {
            enum class Mapping : std::uint8_t {
                None,
                ByPolygonVertex,
                ByControlPoint,
                ByPolygon,
                AllSame,
            };

            const std::vector<double>* m_values = nullptr;
            const std::vector<std::int64_t>* m_indices = nullptr;
            Mapping m_mapping = Mapping::None;
            bool m_isIndexed = false; ///< 参照の形が IndexToDirect か Index
            std::size_t m_stride = 0;

            AttributeLayer(const FbxNode* layer, std::string_view valuesName, std::string_view indexName, std::size_t stride) : m_stride(stride) {
                if (layer == nullptr) {
                    return;
                }
                m_values = layer->FindChildReals(valuesName);
                m_indices = layer->FindChildIntegers(indexName);
                const std::string_view mapping = layer->FindChildString("MappingInformationType");
                const std::string_view reference = layer->FindChildString("ReferenceInformationType");
                m_isIndexed = reference == "IndexToDirect" || reference == "Index";
                if (m_values == nullptr) {
                    return;
                }
                if (mapping == "ByPolygonVertex") {
                    m_mapping = Mapping::ByPolygonVertex;
                }
                else if (mapping == "ByVertice" || mapping == "ByVertex" || mapping == "ByControlPoint") {
                    m_mapping = Mapping::ByControlPoint;
                }
                else if (mapping == "ByPolygon") {
                    m_mapping = Mapping::ByPolygon;
                }
                else if (mapping == "AllSame") {
                    m_mapping = Mapping::AllSame;
                }
            }

            /// @brief 1 つの角の値の先頭（m_stride 個が並ぶ。値が無いか、番号が範囲の外なら nullptr）。
            [[nodiscard]] const double* Fetch(std::size_t corner, std::size_t controlPoint, std::size_t polygon) const {
                if (m_mapping == Mapping::None) {
                    return nullptr;
                }
                std::int64_t key = 0;
                if (m_mapping == Mapping::ByPolygonVertex) {
                    key = static_cast<std::int64_t>(corner);
                }
                else if (m_mapping == Mapping::ByPolygon) {
                    key = static_cast<std::int64_t>(polygon);
                }
                else if (m_mapping == Mapping::ByControlPoint) {
                    key = static_cast<std::int64_t>(controlPoint);
                }
                if (m_isIndexed) {
                    if (m_indices == nullptr || static_cast<std::size_t>(key) >= m_indices->size()) {
                        return nullptr;
                    }
                    key = (*m_indices)[static_cast<std::size_t>(key)];
                }
                // 掛けずに割って比べる（IndexToDirect の番号はファイルの値のままなので、(key + 1) × stride は 64 ビットであふれることがある。単位 ① のレビューの C1）
                if (key < 0 || m_stride == 0 || static_cast<std::uint64_t>(key) >= m_values->size() / m_stride) {
                    return nullptr;
                }
                return m_values->data() + static_cast<std::size_t>(key) * m_stride;
            }
        };

        /// @brief 頂点を分ける鍵（制御点の番号と、法線と UV の値の float のビット）。
        struct VertexKey final {
            std::uint32_t m_controlPoint = 0;
            std::array<std::uint32_t, 5> m_bits{};

            friend bool operator==(const VertexKey&, const VertexKey&) = default;
        };

        struct VertexKeyHash final {
            [[nodiscard]] std::size_t operator()(const VertexKey& key) const noexcept {
                // FNV-1a（64 ビット）
                std::uint64_t value = 14695981039346656037ull;
                const auto mix = [&value](std::uint32_t word) {
                    for (std::uint32_t shift = 0; shift < 32; shift += 8) {
                        value ^= (word >> shift) & 0xFFu;
                        value *= 1099511628211ull;
                    }
                };
                mix(key.m_controlPoint);
                for (const std::uint32_t bits : key.m_bits) {
                    mix(bits);
                }
                return static_cast<std::size_t>(value);
            }
        };

        [[nodiscard]] std::uint32_t GetFloatBits(double value) {
            const float narrowed = static_cast<float>(value);
            std::uint32_t bits = 0;
            std::memcpy(&bits, &narrowed, sizeof(bits));
            return bits;
        }

        /// @brief 1 つの制御点の重み（重い順に 4 つまで）。
        struct Influences final {
            std::array<std::uint16_t, kMaxInfluences> m_bones{};
            std::array<double, kMaxInfluences> m_weights{};
            std::uint32_t m_count = 0;
        };

        /// @brief 形のスキンの 1 つのクラスター（骨の Model につながる物だけ）。
        struct SkinCluster final {
            const FbxObject* m_cluster = nullptr;
            std::int32_t m_node = kNoIndex; ///< 骨の Model の節の番号
        };

        /// @brief 形のスキンのクラスターを集める。
        [[nodiscard]] std::vector<SkinCluster> FindSkinClusters(const FbxScene& scene, const ModelTree& tree, const FbxObject& geometry, Notices& notices) {
            std::vector<SkinCluster> clusters;
            const FbxObject* skin = nullptr;
            for (const FbxObject* deformer : scene.GetChildren(geometry.m_id, "Deformer")) {
                if (deformer->m_subType == "Skin") {
                    if (skin == nullptr) {
                        skin = deformer;
                    }
                    else {
                        notices.Add(Notice::ExtraSkins);
                    }
                }
                else if (deformer->m_subType == "BlendShape") {
                    notices.Add(Notice::BlendShapes);
                }
            }
            if (skin == nullptr) {
                return clusters;
            }
            for (const FbxObject* cluster : scene.GetChildren(skin->m_id, "Deformer")) {
                if (cluster->m_subType != "Cluster") {
                    continue;
                }
                const std::vector<const FbxObject*> bones = scene.GetChildren(cluster->m_id, "Model");
                const std::int32_t node = bones.empty() ? kNoIndex : tree.FindNode(bones.front()->m_id);
                if (node != kNoIndex) {
                    clusters.push_back({ cluster, node });
                }
            }
            return clusters;
        }

        /// @brief 制御点ごとの重みを集める（重い 4 本にして、和を 1 に直す。重みの無い制御点は m_count が 0）。
        [[nodiscard]] std::vector<Influences> CollectControlPointWeights(const ModelTree& tree, std::span<const SkinCluster> clusters, std::size_t controlPointCount, Notices& notices) {
            std::vector<Influences> result(controlPointCount);
            std::uint64_t droppedCount = 0;
            for (const SkinCluster& cluster : clusters) {
                const std::uint16_t bone = static_cast<std::uint16_t>(tree.GetNodes()[static_cast<std::size_t>(cluster.m_node)].m_bone);
                const std::vector<std::int64_t>* indices = cluster.m_cluster->m_node->FindChildIntegers("Indexes");
                const std::vector<double>* weights = cluster.m_cluster->m_node->FindChildReals("Weights");
                const std::size_t indexCount = indices != nullptr ? indices->size() : 0;
                const std::size_t weightCount = weights != nullptr ? weights->size() : 0;
                if (indexCount != weightCount) {
                    notices.Add(Notice::ClusterLengthMismatch);
                }
                for (std::size_t k = 0; k < std::min(indexCount, weightCount); ++k) {
                    const std::int64_t controlPoint = (*indices)[k];
                    const double weight = (*weights)[k];
                    if (controlPoint < 0 || static_cast<std::uint64_t>(controlPoint) >= controlPointCount) {
                        notices.Add(Notice::WeightOutOfRange);
                        continue;
                    }
                    if (!std::isfinite(weight) || !(weight > 0.0)) {
                        continue;
                    }
                    Influences& entry = result[static_cast<std::size_t>(controlPoint)];
                    bool isMerged = false;
                    for (std::uint32_t i = 0; i < entry.m_count; ++i) {
                        if (entry.m_bones[i] == bone) {
                            entry.m_weights[i] += weight;
                            isMerged = true;
                            break;
                        }
                    }
                    if (isMerged) {
                        continue;
                    }
                    // 重い順に並ぶ所へ入れる（同じ重みは、先に来た方が前）。5 本目は捨てる
                    std::uint32_t position = entry.m_count;
                    for (std::uint32_t i = 0; i < entry.m_count; ++i) {
                        if (entry.m_weights[i] < weight) {
                            position = i;
                            break;
                        }
                    }
                    if (entry.m_count == kMaxInfluences) {
                        ++droppedCount;
                        if (position == entry.m_count) {
                            continue;
                        }
                    }
                    else {
                        ++entry.m_count;
                    }
                    for (std::uint32_t i = entry.m_count - 1; i > position; --i) {
                        entry.m_bones[i] = entry.m_bones[i - 1];
                        entry.m_weights[i] = entry.m_weights[i - 1];
                    }
                    entry.m_bones[position] = bone;
                    entry.m_weights[position] = weight;
                }
            }
            if (droppedCount != 0) {
                notices.Add(Notice::DroppedInfluences, droppedCount);
            }
            for (Influences& entry : result) {
                double total = 0.0;
                for (std::uint32_t i = 0; i < entry.m_count; ++i) {
                    total += entry.m_weights[i];
                }
                if (entry.m_count == 0 || !(total > 0.0)) {
                    entry.m_count = 0;
                    continue;
                }
                for (std::uint32_t i = 0; i < entry.m_count; ++i) {
                    entry.m_weights[i] /= total;
                }
            }
            return result;
        }

        /// @brief 全部の形をまとめた頂点・重み・サブメッシュ。
        struct MeshBuilder final {
            std::vector<VertexPositionNormalTexture> m_vertices;
            std::vector<VertexSkinWeights> m_skinWeights;                      ///< スキンのあるファイルだけ（頂点と同じ数と順）
            std::vector<std::int64_t> m_subMeshMaterials;                      ///< サブメッシュの材質の物の番号（材質の無い形は 0）
            std::vector<std::vector<std::uint32_t>> m_subMeshIndices;          ///< サブメッシュごとのインデックス
            std::unordered_map<std::int64_t, std::size_t> m_subMeshOfMaterial; ///< 材質の物の番号 → サブメッシュの番号（多角形ごとに引くので表にする。レビューの C3）
            std::uint64_t m_earClippingBudget = kEarClippingBudget;            ///< 耳を切る作業の残りの予算（ファイル全体で 1 つ）

            /// @brief 材質のサブメッシュの番号（無ければ足す。最初に出た順）。
            [[nodiscard]] std::size_t FindOrAddSubMesh(std::int64_t material) {
                const auto [found, isInserted] = m_subMeshOfMaterial.try_emplace(material, m_subMeshMaterials.size());
                if (isInserted) {
                    m_subMeshMaterials.push_back(material);
                    m_subMeshIndices.emplace_back();
                }
                return found->second;
            }

            /// @brief 材質のサブメッシュの番号（無ければ std::nullopt）。
            [[nodiscard]] std::optional<std::size_t> FindSubMesh(std::int64_t material) const {
                const auto found = m_subMeshOfMaterial.find(material);
                return found != m_subMeshOfMaterial.end() ? std::optional<std::size_t>(found->second) : std::nullopt;
            }
        };

        /// @brief 1 つの Mesh の Model の形を、頂点とインデックスにして足す。
        /// @param clusters        形のスキンのクラスター（スキンの無い形と、スキンを使わないファイルでは空）
        /// @param isSkinnedFile   ファイルにスキンがあるか（あれば、どの頂点にも重みを持たせる。スキンの無い形は、自分のノードの骨に重み 1 で付ける）
        /// @param outError        形の誤り（読むのをやめる理由。英語）
        /// @return 形の誤りなら false
        [[nodiscard]] bool AppendMeshInstance(const FbxScene& scene, const ModelTree& tree, const FbxAxisConversion& axis, std::int32_t nodeIndex, const FbxObject& geometry,
            std::span<const SkinCluster> clusters, bool isSkinnedFile, MeshBuilder& builder, Notices& notices, std::string& outError) {
            const ModelNode& node = tree.GetNodes()[static_cast<std::size_t>(nodeIndex)];
            const std::vector<double>* vertices = geometry.m_node->FindChildReals("Vertices");
            const std::vector<std::int64_t>* polygonIndices = geometry.m_node->FindChildIntegers("PolygonVertexIndex");
            if (vertices == nullptr || polygonIndices == nullptr || vertices->size() % 3 != 0) {
                notices.Add(Notice::GeometryWithoutArrays);
                return true;
            }
            const std::size_t controlPointCount = vertices->size() / 3;
            const AttributeLayer normalLayer(geometry.m_node->FindChild("LayerElementNormal"), "Normals", "NormalsIndex", 3);
            const AttributeLayer uvLayer(geometry.m_node->FindChild("LayerElementUV"), "UV", "UVIndex", 2);
            const FbxNode* materialLayer = geometry.m_node->FindChild("LayerElementMaterial");
            const std::string_view materialMapping = materialLayer != nullptr ? materialLayer->FindChildString("MappingInformationType") : std::string_view{};
            const std::vector<std::int64_t>* materialSlots = materialLayer != nullptr ? materialLayer->FindChildIntegers("Materials") : nullptr;
            const std::vector<const FbxObject*> materials = scene.GetChildren(node.m_object->m_id, "Material");
            // 形を置く行列: スキンのある形はバインドのときのワールド（クラスターの Transform × TransformLink）、ほかは休みの姿勢のワールド（スキンの無いファイルは既定の値のワールド）
            FbxMatrix meshWorld = isSkinnedFile ? node.m_rest : node.m_world;
            std::vector<Influences> weightsOfControlPoint;
            std::uint16_t rigidBone = 0;
            if (!clusters.empty()) {
                for (const SkinCluster& cluster : clusters) {
                    const std::vector<double>* transform = cluster.m_cluster->m_node->FindChildReals("Transform");
                    const std::vector<double>* link = cluster.m_cluster->m_node->FindChildReals("TransformLink");
                    if (transform != nullptr && link != nullptr && transform->size() == 16 && link->size() == 16) {
                        meshWorld = FbxMatrix::FromFile(*transform) * FbxMatrix::FromFile(*link);
                        break;
                    }
                }
                weightsOfControlPoint = CollectControlPointWeights(tree, clusters, controlPointCount, notices);
            }
            else if (isSkinnedFile) {
                rigidBone = static_cast<std::uint16_t>(node.m_bone);
            }
            const FbxMatrix matrix = ReadFbxGeometricMatrix(scene, *node.m_object) * meshWorld;
            bool isInvertible = false;
            const FbxMatrix inverse = matrix.Inverse(&isInvertible);
            if (!isInvertible) {
                notices.Add(Notice::SingularMeshMatrix);
                return true;
            }
            const bool isFlipped = axis.m_isMirrored != (matrix.GetDeterminant3() < 0.0);

            std::unordered_map<VertexKey, std::uint32_t, VertexKeyHash> vertexOfKey;
            std::vector<FbxVector3> points;
            std::vector<std::uint32_t> controlPoints;
            std::vector<std::uint32_t> vertexIndices;
            std::vector<std::uint32_t> triangles;
            std::size_t polygon = 0;
            std::size_t start = 0;
            for (std::size_t position = 0; position < polygonIndices->size(); ++position) {
                if ((*polygonIndices)[position] >= 0) {
                    continue;
                }
                // 負の値が、多角形の最後の角（ビットを反転した値が、制御点の番号）
                const std::size_t cornerCount = position + 1 - start;
                const std::size_t firstCorner = start;
                const std::size_t polygonNumber = polygon;
                start = position + 1;
                ++polygon;
                if (cornerCount < 3) {
                    notices.Add(Notice::SmallPolygon);
                    continue;
                }
                points.clear();
                controlPoints.clear();
                for (std::size_t offset = 0; offset < cornerCount; ++offset) {
                    const std::int64_t raw = (*polygonIndices)[firstCorner + offset];
                    // 多角形の終わりの印（負の値。-(番号 + 1)）は、ビットの反転で戻す（-raw - 1 と同じ値で、INT64_MIN でもあふれない。レビューの C4）
                    const std::int64_t controlPoint = raw >= 0 ? raw : ~raw;
                    if (static_cast<std::uint64_t>(controlPoint) >= controlPointCount) {
                        outError = std::format("a polygon of the geometry '{}' refers to a control point out of range", MakeName(geometry.m_name, notices));
                        return false;
                    }
                    controlPoints.push_back(static_cast<std::uint32_t>(controlPoint));
                    const std::size_t base = static_cast<std::size_t>(controlPoint) * 3;
                    points.push_back({ (*vertices)[base], (*vertices)[base + 1], (*vertices)[base + 2] });
                }
                const FbxVector3 faceNormal = ComputeNewellNormal(points);
                TriangulatePolygon(points, faceNormal, builder.m_earClippingBudget, notices, triangles);
                // 材質（多角形ごとか、全部同じ。Model につながる材質の並びの番号）
                std::int64_t slot = 0;
                if (materialSlots != nullptr && !materialSlots->empty()) {
                    if (materialMapping == "ByPolygon" && polygonNumber < materialSlots->size()) {
                        slot = (*materialSlots)[polygonNumber];
                    }
                    else if (materialMapping == "AllSame") {
                        slot = materialSlots->front();
                    }
                }
                const std::int64_t material = slot >= 0 && static_cast<std::uint64_t>(slot) < materials.size() ? materials[static_cast<std::size_t>(slot)]->m_id : 0;
                const std::size_t subMesh = builder.FindOrAddSubMesh(material);
                vertexIndices.clear();
                for (std::size_t offset = 0; offset < cornerCount; ++offset) {
                    const std::uint32_t controlPoint = controlPoints[offset];
                    // 法線（無いか、長さが 0 か、有限でなければ、面の法線）と UV（無ければ (0, 0)）
                    FbxVector3 normal = faceNormal;
                    if (const double* values = normalLayer.Fetch(firstCorner + offset, controlPoint, polygonNumber)) {
                        const FbxVector3 candidate{ values[0], values[1], values[2] };
                        if (std::isfinite(candidate.x) && std::isfinite(candidate.y) && std::isfinite(candidate.z) && Dot(candidate, candidate) > 0.0) {
                            normal = candidate;
                        }
                    }
                    double uvU = 0.0;
                    double uvV = 0.0;
                    if (const double* values = uvLayer.Fetch(firstCorner + offset, controlPoint, polygonNumber)) {
                        if (std::isfinite(values[0]) && std::isfinite(values[1])) {
                            uvU = values[0];
                            uvV = values[1];
                        }
                    }
                    VertexKey key;
                    key.m_controlPoint = controlPoint;
                    key.m_bits = { GetFloatBits(normal.x), GetFloatBits(normal.y), GetFloatBits(normal.z), GetFloatBits(uvU), GetFloatBits(uvV) };
                    const auto [found, isNew] = vertexOfKey.try_emplace(key, static_cast<std::uint32_t>(builder.m_vertices.size()));
                    if (isNew) {
                        VertexPositionNormalTexture vertex;
                        vertex.m_position = ToVector3(axis.ConvertPosition(matrix.TransformPoint(points[offset])));
                        if (!IsFinite(vertex.m_position)) {
                            outError = std::format("a vertex of the geometry '{}' is not finite", MakeName(geometry.m_name, notices));
                            return false;
                        }
                        // 法線は、行列の逆の転置で移す（行ベクトル: n × (L⁻¹)ᵀ）。float に丸めた元の値から作る（同じ鍵の頂点は、どの角から作っても同じ値）
                        const FbxVector3 source{ static_cast<double>(static_cast<float>(normal.x)), static_cast<double>(static_cast<float>(normal.y)),
                            static_cast<double>(static_cast<float>(normal.z)) };
                        const FbxVector3 moved = axis.ConvertDirection({
                            source.x * inverse.Get(0, 0) + source.y * inverse.Get(0, 1) + source.z * inverse.Get(0, 2),
                            source.x * inverse.Get(1, 0) + source.y * inverse.Get(1, 1) + source.z * inverse.Get(1, 2),
                            source.x * inverse.Get(2, 0) + source.y * inverse.Get(2, 1) + source.z * inverse.Get(2, 2),
                        });
                        const double length = std::sqrt(Dot(moved, moved));
                        vertex.m_normal = length > 0.0 && std::isfinite(length) ? ToVector3({ moved.x / length, moved.y / length, moved.z / length }) : Vector3(0.0f, 1.0f, 0.0f);
                        // UV は下が原点なので、V を 1 − V にする
                        vertex.m_texCoord = Vector2(static_cast<float>(uvU), static_cast<float>(1.0 - static_cast<double>(static_cast<float>(uvV))));
                        builder.m_vertices.push_back(vertex);
                        if (isSkinnedFile) {
                            VertexSkinWeights skinWeights;
                            if (!clusters.empty()) {
                                const Influences& influences = weightsOfControlPoint[controlPoint];
                                if (influences.m_count == 0) {
                                    notices.Add(Notice::UnweightedVertices);
                                    skinWeights.m_weights[0] = 1.0f;
                                }
                                for (std::uint32_t i = 0; i < influences.m_count; ++i) {
                                    skinWeights.m_boneIndices[i] = influences.m_bones[i];
                                    skinWeights.m_weights[i] = static_cast<float>(influences.m_weights[i]);
                                }
                            }
                            else {
                                skinWeights.m_boneIndices[0] = rigidBone;
                                skinWeights.m_weights[0] = 1.0f;
                            }
                            builder.m_skinWeights.push_back(skinWeights);
                        }
                    }
                    vertexIndices.push_back(found->second);
                }
                // 鏡に写す直し（か、行列式が負の行列）のときは、三角形の順を逆にする
                std::vector<std::uint32_t>& indices = builder.m_subMeshIndices[subMesh];
                for (std::size_t k = 0; k + 2 < triangles.size(); k += 3) {
                    const std::uint32_t a = vertexIndices[triangles[k]];
                    const std::uint32_t b = vertexIndices[triangles[k + 1]];
                    const std::uint32_t c = vertexIndices[triangles[k + 2]];
                    if (isFlipped) {
                        indices.insert(indices.end(), { a, c, b });
                    }
                    else {
                        indices.insert(indices.end(), { a, b, c });
                    }
                }
            }
            if (start != polygonIndices->size()) {
                notices.Add(Notice::UnfinishedPolygon);
            }
            return true;
        }

        /// @brief 0〜1 に収める（有限でなければ fallback）。
        [[nodiscard]] float Saturate(double value, float fallback) {
            return std::isfinite(value) ? static_cast<float>(std::clamp(value, 0.0, 1.0)) : fallback;
        }

        /// @brief テクスチャの物のファイルのパス（FBX のフォルダからの相対パス）。RelativeFilename が、`..` を含まずルートの付かない相対パスならそのまま、
        ///        ほかはファイルの名前だけにする（`..` を含むパスは、Assets の中に留まる物でも名前だけ）。名前が空・"."・".." になるパスは、テクスチャ無し
        ///        （フォルダを画像として読もうとしない。単位 ① のレビューの C13）。
        [[nodiscard]] std::filesystem::path MakeTexturePath(const FbxObject& texture) {
            std::string text(texture.m_node->FindChildString("RelativeFilename"));
            if (text.empty()) {
                text = texture.m_node->FindChildString("FileName");
            }
            std::replace(text.begin(), text.end(), '\\', '/');
            const std::optional<std::filesystem::path> path = TryUtf8ToPath(text);
            if (!path.has_value() || path->empty()) {
                return {};
            }
            const bool isClean = !path->has_root_name() && !path->has_root_directory() &&
                std::none_of(path->begin(), path->end(), [](const std::filesystem::path& part) { return part == ".."; });
            std::filesystem::path result = isClean ? path->lexically_normal() : path->filename();
            const std::filesystem::path name = result.filename();
            if (name.empty() || name == "." || name == "..") {
                return {};
            }
            return result;
        }

        /// @brief 埋め込みの画像の表（材質が初めて使った順。同じ Video は 1 つ）。
        struct ImageTable final {
            std::vector<GltfImageData> m_images;
            std::vector<std::int64_t> m_videoIds; ///< m_images と同じ順の、Video の物の番号
        };

        /// @brief 材質の欄のテクスチャ（外のファイルのパスか、埋め込みの画像）を読む。
        void ReadTexture(const FbxScene& scene, const FbxObject& material, std::string_view property, std::filesystem::path& outPath, std::optional<std::uint32_t>& outImage,
            ImageTable& images, Notices& notices) {
            const std::vector<const FbxObject*> textures = scene.GetChildren(material.m_id, "Texture", property);
            if (textures.empty()) {
                return;
            }
            const FbxObject& texture = *textures.front();
            for (const FbxObject* video : scene.GetChildren(texture.m_id, "Video")) {
                const FbxNode* content = video->m_node->FindChild("Content");
                const std::string_view bytes = content != nullptr ? content->GetString(0) : std::string_view{};
                if (bytes.empty()) {
                    continue;
                }
                const auto known = std::find(images.m_videoIds.begin(), images.m_videoIds.end(), video->m_id);
                if (known != images.m_videoIds.end()) {
                    outImage = static_cast<std::uint32_t>(known - images.m_videoIds.begin());
                    return;
                }
                const bool isPng = bytes.starts_with("\x89PNG\r\n\x1a\n");
                const bool isJpeg = bytes.starts_with("\xFF\xD8\xFF");
                if (!isPng && !isJpeg) {
                    notices.Add(Notice::UnsupportedEmbeddedImage);
                    continue;
                }
                GltfImageData image;
                image.m_imageIndex = static_cast<std::uint32_t>(images.m_images.size());
                image.m_mimeType = isPng ? "image/png" : "image/jpeg";
                image.m_bytes.assign(bytes.begin(), bytes.end());
                outImage = image.m_imageIndex;
                images.m_images.push_back(std::move(image));
                images.m_videoIds.push_back(video->m_id);
                return;
            }
            outPath = MakeTexturePath(texture);
        }

        /// @brief 材質の物から、Material に写す値を作る（material が nullptr なら、白の不透明の材質）。
        [[nodiscard]] GltfMaterialData MakeMaterial(const FbxScene& scene, const FbxObject* material, ImageTable& images, Notices& notices) {
            GltfMaterialData data;
            // FBX の材質は金属でない物として写す（Phong の鏡面の色は使わない）
            data.m_metallic = 0.0f;
            if (material == nullptr) {
                return data;
            }
            data.m_name = MakeName(material->m_name, notices);
            // 色は、見た目の色としてそのまま持つ（DiffuseColor × DiffuseFactor。推測: FBX の色の空間は書き手で違い、Blender は線形の値を書く見込みで、そうなら暗く濃く出る。
            // Blender で書き出した FBX と glTF の同じ色の見比べで確かめる。単位 ① のレビューの D3）
            const FbxVector3 diffuse = scene.GetVector3(*material, "DiffuseColor", { 0.8, 0.8, 0.8 });
            const double diffuseFactor = scene.GetNumber(*material, "DiffuseFactor", 1.0);
            // 不透明度: Opacity の欄があればその値、無ければ 1 − TransparentColor の平均 × TransparencyFactor
            double opacity = 1.0;
            if (scene.FindProperty(*material, "Opacity") != nullptr) {
                opacity = scene.GetNumber(*material, "Opacity", 1.0);
            }
            else {
                const FbxVector3 transparent = scene.GetVector3(*material, "TransparentColor", {});
                opacity = 1.0 - (transparent.x + transparent.y + transparent.z) / 3.0 * scene.GetNumber(*material, "TransparencyFactor", 0.0);
            }
            const float alpha = Saturate(opacity, 1.0f);
            const bool isBlended = alpha < 0.999f;
            data.m_alphaMode = isBlended ? GltfAlphaMode::Blend : GltfAlphaMode::Opaque;
            data.m_baseColor = Vector4(Saturate(diffuse.x * diffuseFactor, 1.0f), Saturate(diffuse.y * diffuseFactor, 1.0f), Saturate(diffuse.z * diffuseFactor, 1.0f), isBlended ? alpha : 1.0f);
            // 発光（EmissiveColor × EmissiveFactor。1 を超える成分は、色合いを残して強さに回す）
            const FbxVector3 emissive = scene.GetVector3(*material, "EmissiveColor", {});
            const double emissiveFactor = scene.GetNumber(*material, "EmissiveFactor", 1.0);
            const double emissiveMax = std::max({ emissive.x * emissiveFactor, emissive.y * emissiveFactor, emissive.z * emissiveFactor, 0.0 });
            if (std::isfinite(emissiveMax) && emissiveMax > 0.0) {
                const double divisor = std::max(emissiveMax, 1.0);
                data.m_emissiveColor = Vector3(Saturate(emissive.x * emissiveFactor / divisor, 0.0f), Saturate(emissive.y * emissiveFactor / divisor, 0.0f),
                    Saturate(emissive.z * emissiveFactor / divisor, 0.0f));
                data.m_emissiveStrength = static_cast<float>(divisor);
                data.m_emissionStrength = static_cast<float>(emissiveMax);
            }
            // 粗さ: Phong の Shininess（指数 n）から (2 / (n + 2))^(1/4)（推測の式。Lambert と、鏡面の無い材質は 1）
            const std::string_view shadingModel = material->m_node->FindChildString("ShadingModel");
            const FbxVector3 specular = scene.GetVector3(*material, "SpecularColor", {});
            const double specularLevel = std::max({ specular.x, specular.y, specular.z }) * scene.GetNumber(*material, "SpecularFactor", 1.0);
            const double shininess = scene.GetNumber(*material, "Shininess", scene.GetNumber(*material, "ShininessExponent", 0.0));
            data.m_roughness = 1.0f;
            if (shadingModel != "lambert" && shadingModel != "Lambert" && specularLevel > 0.0 && std::isfinite(shininess) && shininess > 0.0) {
                data.m_roughness = Saturate(std::pow(2.0 / (shininess + 2.0), 0.25), 1.0f);
            }
            ReadTexture(scene, *material, "DiffuseColor", data.m_baseColorTexturePath, data.m_baseColorImage, images, notices);
            ReadTexture(scene, *material, "NormalMap", data.m_normalTexture.m_path, data.m_normalTexture.m_image, images, notices);
            data.m_normalTexture.m_isSpecified = !data.m_normalTexture.IsEmpty();
            return data;
        }

        /// @brief バイトを木に読む（読めなければ Error を出して false）。
        [[nodiscard]] bool ReadDocument(std::span<const std::byte> bytes, const std::string& pathText, FbxDocument& outDocument) {
            FbxBinaryResult result = ReadFbxBinary(bytes);
            if (!result.m_document.has_value()) {
                ENGINE_LOG_ERROR(std::format("failed: cannot read the FBX file ({}: {} at byte {}).", pathText, result.m_error, result.m_errorOffset));
                return false;
            }
            outDocument = std::move(*result.m_document);
            return true;
        }

        /// @brief アニメの 1 本の曲線（キーの時刻と値と、キーごとの補い方）。
        struct Curve final {
            std::vector<std::int64_t> m_times;
            std::vector<double> m_values;
            std::vector<std::uint8_t> m_isStep;  ///< キーから次のキーまでを、段（前のキーの値のまま）にするか
            std::vector<std::uint8_t> m_isCubic; ///< キーから次のキーまでが、3 次の補間か（線形で読む）

            Curve(const FbxNode& node, Notices& notices) {
                const std::vector<std::int64_t>* times = node.FindChildIntegers("KeyTime");
                const std::vector<double>* values = node.FindChildReals("KeyValueFloat");
                const std::size_t count = times != nullptr && values != nullptr ? std::min(times->size(), values->size()) : 0;
                // キーごとの補い方（KeyAttrFlags の値が、KeyAttrRefCount の数だけ続くキーに掛かる。bit1 = 段、bit2 = 線形、bit3 = 3 次）
                std::vector<std::uint8_t> isStep(count, 0);
                std::vector<std::uint8_t> isCubic(count, 0);
                const std::vector<std::int64_t>* flags = node.FindChildIntegers("KeyAttrFlags");
                const std::vector<std::int64_t>* counts = node.FindChildIntegers("KeyAttrRefCount");
                if (flags != nullptr && counts != nullptr) {
                    std::size_t key = 0;
                    for (std::size_t i = 0; i < std::min(flags->size(), counts->size()) && key < count; ++i) {
                        for (std::int64_t k = 0; k < (*counts)[i] && key < count; ++k) {
                            isStep[key] = ((*flags)[i] & 0x2) != 0 ? 1 : 0;
                            isCubic[key] = ((*flags)[i] & 0x8) != 0 ? 1 : 0;
                            ++key;
                        }
                    }
                }
                // 0 から遠すぎる時刻（時刻の差を取る式があふれないように。レビューの C5）、値が有限でないキー、時刻が増える順でないキー（前のキーより
                // 後のキーだけを残す）は使わない。捨てた数は、原因ごとに Warn で知らせる（レビューの C9）
                for (std::size_t i = 0; i < count; ++i) {
                    const std::int64_t time = (*times)[i];
                    if (time >= kMaxKeyTimeMagnitude || time <= -kMaxKeyTimeMagnitude) {
                        notices.Add(Notice::OutOfRangeKeyTimes);
                        continue;
                    }
                    if (!std::isfinite((*values)[i])) {
                        notices.Add(Notice::NonFiniteKeys);
                        continue;
                    }
                    if (!m_times.empty() && time <= m_times.back()) {
                        notices.Add(Notice::UnorderedKeys);
                        continue;
                    }
                    m_times.push_back(time);
                    m_values.push_back((*values)[i]);
                    m_isStep.push_back(isStep[i]);
                    m_isCubic.push_back(isCubic[i]);
                }
            }

            /// @brief 時刻の値（最初のキーより前は最初の値、最後のキーより後は最後の値、間は線形か段）。キーが 1 つ以上あること。
            [[nodiscard]] double Evaluate(std::int64_t time) const {
                if (time <= m_times.front()) {
                    return m_values.front();
                }
                if (time >= m_times.back()) {
                    return m_values.back();
                }
                std::size_t low = 0;
                std::size_t high = m_times.size() - 1;
                while (high - low > 1) {
                    const std::size_t middle = (low + high) / 2;
                    if (m_times[middle] <= time) {
                        low = middle;
                    }
                    else {
                        high = middle;
                    }
                }
                if (m_isStep[low] != 0 || m_times[low] == time) {
                    return m_values[low];
                }
                const double ratio = static_cast<double>(time - m_times[low]) / static_cast<double>(m_times[high] - m_times[low]);
                return m_values[low] + (m_values[high] - m_values[low]) * ratio;
            }

            /// @brief 3 次の補間のキーの間が、interval より空いている所があるか。
            [[nodiscard]] bool HasSparseCubicKeys(double interval) const {
                for (std::size_t k = 0; k + 1 < m_times.size(); ++k) {
                    if (m_isCubic[k] != 0 && static_cast<double>(m_times[k + 1] - m_times[k]) > interval) {
                        return true;
                    }
                }
                return false;
            }
        };

        /// @brief 1 つの Model の、移動と回転の曲線（成分ごと。無ければ空）と、曲線の無い成分の値。
        struct NodeChannels final {
            std::array<std::array<std::optional<Curve>, 3>, 2> m_curves; ///< [0] 移動、[1] 回転（度）の X・Y・Z
            std::array<std::array<double, 3>, 3> m_defaults{};           ///< 移動・回転・大きさの、曲線の無い成分の値
            bool m_isUsed = false;                                       ///< 曲線の節がつながっていたか

            [[nodiscard]] bool IsAnimated() const {
                for (const std::array<std::optional<Curve>, 3>& kind : m_curves) {
                    for (const std::optional<Curve>& curve : kind) {
                        if (curve.has_value()) {
                            return true;
                        }
                    }
                }
                return false;
            }
        };
    } // namespace

    std::optional<FbxModelData> TryParseFbxModel(std::span<const std::byte> bytes, const std::filesystem::path& sourcePath) {
        const std::string pathText = PathToUtf8(sourcePath);
        FbxDocument document;
        if (!ReadDocument(bytes, pathText, document)) {
            return std::nullopt;
        }
        const FbxScene scene(document);
        Notices notices;
        const FbxAxisConversion axis = ReadFbxAxisConversion(scene);
        if (axis.m_hasInvalidAxes) {
            notices.Add(Notice::InvalidAxes);
        }
        ModelTree tree(scene, notices);

        // 読まない物を知らせる（説明の「読まない物」。単位 ① のレビューの C8）: Mesh の形の 2 組目からの UV と頂点の色、Mesh でない形（NURBS、パッチ、
        // 線など。ブレンドシェイプの Shape は BlendShapes で数える）、カメラと光の Model
        for (const FbxObject& object : scene.GetObjects()) {
            if (object.m_class == "Geometry" && object.m_node != nullptr) {
                if (object.m_subType == "Mesh") {
                    std::size_t uvSetCount = 0;
                    bool hasColors = false;
                    for (const FbxNode& child : object.m_node->m_children) {
                        if (child.m_name == "LayerElementUV") {
                            ++uvSetCount;
                        }
                        else if (child.m_name == "LayerElementColor") {
                            hasColors = true;
                        }
                    }
                    if (uvSetCount > 1) {
                        notices.Add(Notice::ExtraUvSets);
                    }
                    if (hasColors) {
                        notices.Add(Notice::VertexColors);
                    }
                }
                else if (object.m_subType != "Shape") {
                    notices.Add(Notice::NonMeshGeometry);
                }
            }
            else if (object.m_class == "Model" && (object.m_subType == "Camera" || object.m_subType == "Light")) {
                notices.Add(Notice::CamerasAndLights);
            }
        }

        // Mesh の Model と、その形（とスキンのクラスター）
        struct MeshInstance final {
            std::int32_t m_node = kNoIndex;
            const FbxObject* m_geometry = nullptr;
            std::vector<SkinCluster> m_clusters;
        };
        std::vector<MeshInstance> instances;
        for (std::size_t i = 0; i < tree.GetNodes().size(); ++i) {
            const ModelNode& node = tree.GetNodes()[i];
            if (node.m_object->m_subType != "Mesh") {
                continue;
            }
            for (const FbxObject* geometry : scene.GetChildren(node.m_object->m_id, "Geometry")) {
                if (geometry->m_subType == "Mesh") {
                    instances.push_back({ static_cast<std::int32_t>(i), geometry, FindSkinClusters(scene, tree, *geometry, notices) });
                    break;
                }
            }
        }
        if (instances.empty()) {
            ENGINE_LOG_ERROR(std::format("failed: cannot read the FBX file ({}: the file has no mesh).", pathText));
            return std::nullopt;
        }
        bool isSkinnedFile = std::any_of(instances.begin(), instances.end(), [](const MeshInstance& instance) { return !instance.m_clusters.empty(); });
        if (isSkinnedFile) {
            // 骨: クラスターが指す Model、LimbNode と Root の Model、スキンの無い形の Model と、その先祖
            for (std::size_t i = 0; i < tree.GetNodes().size(); ++i) {
                const ModelNode& node = tree.GetNodes()[i];
                if (node.m_isClusterBone || node.m_object->m_subType == "LimbNode" || node.m_object->m_subType == "Root") {
                    tree.MarkBone(static_cast<std::int32_t>(i));
                }
            }
            for (const MeshInstance& instance : instances) {
                if (instance.m_clusters.empty()) {
                    tree.MarkBone(instance.m_node);
                }
            }
            const std::uint32_t boneCount = tree.AssignBones();
            if (boneCount > kMaxSkinBones) {
                ENGINE_LOG_ERROR(std::format("failed: the FBX file has {} bones, more than the limit of {}; it is read as a mesh that does not move ({}).", boneCount, kMaxSkinBones,
                    pathText));
                isSkinnedFile = false;
            }
        }

        // 作る前に、出す量を数えて断る（1 つの形を多くの Model が指すと、Model の数だけ積む。壊れた入力で大きく確保しない。レビューの C2）
        std::uint64_t totalCorners = 0;
        for (const MeshInstance& instance : instances) {
            if (const std::vector<std::int64_t>* corners = instance.m_geometry->m_node->FindChildIntegers("PolygonVertexIndex")) {
                totalCorners += corners->size();
            }
        }
        if (totalCorners > kMaxMeshCorners) {
            ENGINE_LOG_ERROR(std::format("failed: cannot read the FBX file ({}: the meshes have {} polygon corners in all, counting each model that uses a geometry; the limit is {}).",
                pathText, totalCorners, kMaxMeshCorners));
            return std::nullopt;
        }

        MeshBuilder builder;
        std::string error;
        for (const MeshInstance& instance : instances) {
            const std::span<const SkinCluster> clusters = isSkinnedFile ? std::span<const SkinCluster>(instance.m_clusters) : std::span<const SkinCluster>();
            if (!AppendMeshInstance(scene, tree, axis, instance.m_node, *instance.m_geometry, clusters, isSkinnedFile, builder, notices, error)) {
                ENGINE_LOG_ERROR(std::format("failed: cannot read the FBX file ({}: {}).", pathText, error));
                return std::nullopt;
            }
        }
        std::size_t indexCount = 0;
        for (const std::vector<std::uint32_t>& indices : builder.m_subMeshIndices) {
            indexCount += indices.size();
        }
        if (builder.m_vertices.empty() || indexCount == 0) {
            notices.Log(pathText);
            ENGINE_LOG_ERROR(std::format("failed: cannot read the FBX file ({}: the file has no triangles).", pathText));
            return std::nullopt;
        }

        FbxModelData data;
        ImageTable images;
        data.m_mesh.m_indices.reserve(indexCount);
        for (std::size_t i = 0; i < builder.m_subMeshIndices.size(); ++i) {
            const FbxObject* material = builder.m_subMeshMaterials[i] != 0 ? scene.FindObject(builder.m_subMeshMaterials[i]) : nullptr;
            data.m_materials.push_back(MakeMaterial(scene, material, images, notices));
            SubMesh subMesh;
            subMesh.m_name = data.m_materials.back().m_name;
            subMesh.m_startIndex = static_cast<std::uint32_t>(data.m_mesh.m_indices.size());
            subMesh.m_indexCount = static_cast<std::uint32_t>(builder.m_subMeshIndices[i].size());
            data.m_mesh.m_subMeshes.push_back(std::move(subMesh));
            data.m_mesh.m_indices.insert(data.m_mesh.m_indices.end(), builder.m_subMeshIndices[i].begin(), builder.m_subMeshIndices[i].end());
        }
        // Culling が CullingOff の Model の材質は、両面にする
        for (const MeshInstance& instance : instances) {
            const ModelNode& node = tree.GetNodes()[static_cast<std::size_t>(instance.m_node)];
            if (node.m_object->m_node->FindChildString("Culling") != "CullingOff") {
                continue;
            }
            for (const FbxObject* material : scene.GetChildren(node.m_object->m_id, "Material")) {
                if (const std::optional<std::size_t> subMesh = builder.FindSubMesh(material->m_id)) {
                    data.m_materials[*subMesh].m_isDoubleSided = true;
                }
            }
        }
        data.m_images = std::move(images.m_images);
        data.m_mesh.m_vertices = std::move(builder.m_vertices);
        if (isSkinnedFile) {
            data.m_mesh.m_skinWeights = std::move(builder.m_skinWeights);
            // 人型の骨の印は Mixamo の名前の表で付ける（9m6）
            std::vector<ModelBone> bones = BuildBones(tree, axis, notices, nullptr);
            AssignMixamoHumanoidBones(bones);
            data.m_mesh.m_skeleton = std::make_shared<const ModelSkeleton>(std::move(bones), ModelSkeletonKind::General);
        }
        notices.Log(pathText);
        return data;
    }

    std::optional<MotionClip> TryParseFbxMotion(std::span<const std::byte> bytes, const std::filesystem::path& sourcePath) {
        const std::string pathText = PathToUtf8(sourcePath);
        FbxDocument document;
        if (!ReadDocument(bytes, pathText, document)) {
            return std::nullopt;
        }
        const FbxScene scene(document);
        Notices notices;
        const FbxAxisConversion axis = ReadFbxAxisConversion(scene);
        if (axis.m_hasInvalidAxes) {
            notices.Add(Notice::InvalidAxes);
        }
        ModelTree tree(scene, notices);
        std::vector<ModelNode>& nodes = tree.GetNodes();

        // 最初の AnimationStack の、最初の AnimationLayer
        const FbxObject* stack = nullptr;
        for (const FbxObject& object : scene.GetObjects()) {
            if (object.m_class == "AnimationStack") {
                if (stack == nullptr) {
                    stack = &object;
                }
                else {
                    notices.Add(Notice::ExtraStacks);
                }
            }
        }
        if (stack == nullptr) {
            ENGINE_LOG_ERROR(std::format("failed: cannot read the FBX motion ({}: the file has no animation stack).", pathText));
            return std::nullopt;
        }
        const std::vector<const FbxObject*> layers = scene.GetChildren(stack->m_id, "AnimationLayer");
        if (layers.empty()) {
            ENGINE_LOG_ERROR(std::format("failed: cannot read the FBX motion ({}: the animation stack has no layer).", pathText));
            return std::nullopt;
        }
        if (layers.size() > 1) {
            notices.Add(Notice::ExtraLayers, layers.size() - 1);
        }

        // Model の節ごとの、移動・回転の曲線と、曲線の無い成分の値（曲線の節の d|X・d|Y・d|Z。無ければ Model の値）
        std::vector<NodeChannels> channels(nodes.size());
        std::uint64_t totalCurveKeys = 0;
        constexpr std::array<std::string_view, 3> kChannelProperties = { "Lcl Translation", "Lcl Rotation", "Lcl Scaling" };
        constexpr std::array<std::string_view, 3> kComponentNames = { "d|X", "d|Y", "d|Z" };
        for (const FbxObject* curveNode : scene.GetChildren(layers.front()->m_id, "AnimationCurveNode")) {
            for (const FbxConnection& connection : scene.GetConnectionsOfChild(curveNode->m_id)) {
                const auto kindFound = std::find(kChannelProperties.begin(), kChannelProperties.end(), connection.m_property);
                const std::int32_t nodeIndex = tree.FindNode(connection.m_parent);
                if (kindFound == kChannelProperties.end() || nodeIndex == kNoIndex) {
                    continue;
                }
                const std::size_t kind = static_cast<std::size_t>(kindFound - kChannelProperties.begin());
                const ModelNode& node = nodes[static_cast<std::size_t>(nodeIndex)];
                NodeChannels& entry = channels[static_cast<std::size_t>(nodeIndex)];
                if (!entry.m_isUsed) {
                    entry.m_isUsed = true;
                    entry.m_defaults[0] = { node.m_transform.m_translation.x, node.m_transform.m_translation.y, node.m_transform.m_translation.z };
                    entry.m_defaults[1] = { node.m_transform.m_rotation.x, node.m_transform.m_rotation.y, node.m_transform.m_rotation.z };
                    entry.m_defaults[2] = { node.m_transform.m_scaling.x, node.m_transform.m_scaling.y, node.m_transform.m_scaling.z };
                }
                for (std::size_t component = 0; component < 3; ++component) {
                    entry.m_defaults[kind][component] = scene.GetNumber(*curveNode, kComponentNames[component], entry.m_defaults[kind][component]);
                    const std::vector<const FbxObject*> curves = scene.GetChildren(curveNode->m_id, "AnimationCurve", kComponentNames[component]);
                    if (curves.empty()) {
                        continue;
                    }
                    Curve curve(*curves.front()->m_node, notices);
                    // 曲線は、つなぐ Model ごとに写すので、写したキーの数の合計で断る（1 つの曲線の節を多くの Model がつなぐ壊れた列で、大きく確保しない。C2）
                    totalCurveKeys += curve.m_times.size();
                    if (totalCurveKeys > kMaxMotionCurveKeys) {
                        ENGINE_LOG_ERROR(std::format("failed: cannot read the FBX file ({}: the animation curves have more than {} keys in all, counting each model they are "
                                                     "connected to).",
                            pathText, kMaxMotionCurveKeys));
                        return std::nullopt;
                    }
                    if (curve.m_times.empty()) {
                        continue;
                    }
                    if (kind == 2) {
                        notices.Add(Notice::ScalingCurves);
                    }
                    else {
                        entry.m_curves[kind][component] = std::move(curve);
                    }
                }
            }
        }

        // 骨: 曲線のある Model、クラスターが指す Model、LimbNode と Root の Model と、その先祖
        bool hasCurve = false;
        std::int64_t startTime = 0;
        for (std::size_t i = 0; i < nodes.size(); ++i) {
            const bool isAnimated = channels[i].IsAnimated();
            if (isAnimated || nodes[i].m_isClusterBone || nodes[i].m_object->m_subType == "LimbNode" || nodes[i].m_object->m_subType == "Root") {
                tree.MarkBone(static_cast<std::int32_t>(i));
            }
            if (!isAnimated) {
                continue;
            }
            for (const std::array<std::optional<Curve>, 3>& kind : channels[i].m_curves) {
                for (const std::optional<Curve>& curve : kind) {
                    if (curve.has_value() && (!hasCurve || curve->m_times.front() < startTime)) {
                        startTime = curve->m_times.front();
                        hasCurve = true;
                    }
                }
            }
        }
        if (!hasCurve) {
            notices.Log(pathText);
            ENGINE_LOG_ERROR(std::format("failed: cannot read the FBX motion ({}: the animation has no translation or rotation curve).", pathText));
            return std::nullopt;
        }
        const std::uint32_t boneCount = tree.AssignBones();
        std::vector<BoneRest> rests;
        rests.reserve(boneCount);
        // 人型の骨の印（Mixamo の名前の表。9m6）をトラックに写し、休みの hips の高さをクリップに渡す
        std::vector<ModelBone> bones = BuildBones(tree, axis, notices, &rests);
        AssignMixamoHumanoidBones(bones);
        const ModelSkeleton skeleton(std::move(bones), ModelSkeletonKind::General);

        // 骨ごとのトラック: その骨の曲線のキーの時刻を合わせた時刻で、ローカルの行列を作り、そのファイルの骨の休みの姿勢からの差にする
        const double frameInterval = static_cast<double>(kTicksPerSecond) / static_cast<double>(kMotionFramesPerSecond);
        std::vector<MotionSampledBoneTrack> tracks;
        std::vector<std::int64_t> times;
        for (std::size_t i = 0; i < nodes.size(); ++i) {
            const ModelNode& node = nodes[i];
            if (!node.m_isBone) {
                continue;
            }
            const NodeChannels& entry = channels[i];
            const bool isAnimated = entry.IsAnimated();
            // 親の大きさ（一様と見て、休みの姿勢のワールドの 3 つの行の長さの平均）を、ローカルの移動に掛ける（骨の表は大きさを持たない）
            const double parentScale = node.m_parent != kNoIndex ? nodes[static_cast<std::size_t>(node.m_parent)].m_rest.GetAverageScale() : 1.0;
            times.clear();
            if (isAnimated) {
                for (const std::array<std::optional<Curve>, 3>& kind : entry.m_curves) {
                    for (const std::optional<Curve>& curve : kind) {
                        if (curve.has_value()) {
                            times.insert(times.end(), curve->m_times.begin(), curve->m_times.end());
                            // 段のキー（次のキーまで値が変わらない）は、次のキーの少し前にも標本を置く（標本の間は線形に補うので、置かないと、次のキーまで
                            // 少しずつ動いてしまう。「少し前」は、近すぎる時刻をまとめる幅の 2 倍）
                            for (std::size_t k = 0; k + 1 < curve->m_times.size(); ++k) {
                                const std::int64_t hold = curve->m_times[k + 1] - 2 * kMergeKeyTicks;
                                if (curve->m_isStep[k] != 0 && hold > curve->m_times[k] + kMergeKeyTicks) {
                                    times.push_back(hold);
                                }
                            }
                            if (curve->HasSparseCubicKeys(frameInterval * 1.5)) {
                                notices.Add(Notice::SparseCubicCurves);
                            }
                        }
                    }
                }
                std::sort(times.begin(), times.end());
                // 近すぎる時刻は、前の時刻にまとめる
                std::size_t kept = 0;
                for (std::size_t k = 0; k < times.size(); ++k) {
                    if (kept == 0 || times[k] - times[kept - 1] > kMergeKeyTicks) {
                        times[kept] = times[k];
                        ++kept;
                    }
                }
                times.resize(kept);
            }
            MotionSampledBoneTrack track;
            const std::uint32_t boneIndex = static_cast<std::uint32_t>(node.m_bone);
            const std::size_t sampleCount = isAnimated ? times.size() : 1;
            float lastFrame = -1.0f;
            FbxMatrix firstRotation;
            FbxVector3 firstTranslation;
            for (std::size_t sample = 0; sample < sampleCount; ++sample) {
                std::array<FbxVector3, 2> values = { node.m_transform.m_translation, node.m_transform.m_rotation };
                if (entry.m_isUsed) {
                    for (std::size_t kind = 0; kind < 2; ++kind) {
                        const auto pick = [&](std::size_t component) {
                            const std::optional<Curve>& curve = entry.m_curves[kind][component];
                            return curve.has_value() && isAnimated ? curve->Evaluate(times[sample]) : entry.m_defaults[kind][component];
                        };
                        values[kind] = { pick(0), pick(1), pick(2) };
                    }
                }
                const FbxMatrix local = node.m_transform.ComputeLocalMatrix(values[0], values[1], node.m_transform.m_scaling);
                const FbxMatrix rotation = axis.ConvertRotation(MakeRigidMatrix(local));
                const FbxVector3 localTranslation = local.GetTranslation();
                const FbxVector3 translation = axis.ConvertPosition({ localTranslation.x * parentScale, localTranslation.y * parentScale, localTranslation.z * parentScale });
                if (sample == 0) {
                    firstRotation = rotation;
                    firstTranslation = translation;
                }
                const float frame = isAnimated ? static_cast<float>(static_cast<double>(times[sample] - startTime) / static_cast<double>(kTicksPerSecond) * static_cast<double>(kMotionFramesPerSecond)) : 0.0f;
                if (!(frame >= 0.0f) || frame < lastFrame) {
                    continue;
                }
                const BoneLocalPose pose = MakeBoneLocalPose(skeleton, boneIndex, MakeQuaternionFromFbxRotation(rotation), ToVector3(translation));
                if (!IsFinite(pose.m_translation) || !IsFinite(pose.m_rotation)) {
                    notices.Add(Notice::NonFiniteKeys);
                    continue;
                }
                MotionSampledBoneKey key;
                key.m_frame = frame;
                key.m_rotation = pose.m_rotation;
                key.m_translation = pose.m_translation;
                // 前の標本と同じ float のフレームに丸まったら（長いクリップ。32768 フレームを超えると、float の刻みが段の手前の標本の幅より粗い）、後の値で
                // 上書きする（段の次の値や、最後のキーの値を落とさない。単位 ① のレビューの C6）
                if (frame == lastFrame && !track.m_keys.empty()) {
                    track.m_keys.back() = key;
                }
                else {
                    track.m_keys.push_back(key);
                }
                lastFrame = frame;
            }
            if (!isAnimated) {
                // 曲線の無い骨: 既定の値が休みの姿勢と違うときだけ、1 つのキーのトラックにする
                const BoneRest& rest = rests[boneIndex];
                double rotationDifference = 0.0;
                for (std::size_t row = 0; row < 3; ++row) {
                    for (std::size_t column = 0; column < 3; ++column) {
                        rotationDifference = std::max(rotationDifference, std::abs(firstRotation.Get(row, column) - rest.m_localRotation.Get(row, column)));
                    }
                }
                const double translationDifference = std::max({ std::abs(firstTranslation.x - rest.m_localTranslation.x), std::abs(firstTranslation.y - rest.m_localTranslation.y),
                    std::abs(firstTranslation.z - rest.m_localTranslation.z) });
                if (rotationDifference <= kRestRotationTolerance && translationDifference <= kRestTranslationTolerance) {
                    continue;
                }
            }
            if (track.m_keys.empty()) {
                continue;
            }
            track.m_name = MakeName(node.m_object->m_name, notices);
            track.m_humanoidBone = skeleton.GetBones()[boneIndex].m_humanoidBone;
            tracks.push_back(std::move(track));
        }
        std::string clipName = MakeName(stack->m_name, notices);
        notices.Log(pathText);
        if (tracks.empty()) {
            ENGINE_LOG_ERROR(std::format("failed: cannot read the FBX motion ({}: no key could be read).", pathText));
            return std::nullopt;
        }
        return MotionClip::CreateSampled(sourcePath, std::move(clipName), std::move(tracks), {}, skeleton.GetHumanoidHipsHeight());
    }
} // namespace Engine
